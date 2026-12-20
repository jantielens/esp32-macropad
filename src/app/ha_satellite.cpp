#include "ha_satellite.h"

#if HAS_HA_ASSIST_SATELLITE
#include "audio.h"
#include "config_manager.h"
#include "ha_assist.h"
#include "ha_media_player.h"
#include "ha_satellite_api.h"
#include "ha_satellite_proto.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"
#include "version.h"
#include "wifi_manager.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <atomic>
#include <bootloader_random.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <initializer_list>
#include <lwip/sockets.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <new>
#include <string.h>

static_assert(!HAS_SENSOR_BATTERY_ADC, "The satellite entropy window must not overlap ADC sampling.");

namespace {
namespace api = ha_satellite_api;
namespace proto = ha_satellite_proto;
using ha_assist_pipeline::SatelliteEvent;
using ha_assist_pipeline::SatelliteRun;

constexpr const char* TAG = "HA Satellite";
constexpr uint16_t api_port = 6053;
constexpr uint32_t idle_timeout_ms = 90000; // HA pings every 20 s.
constexpr uint32_t handshake_timeout_ms = 10000;
constexpr size_t tx_capacity = 2048;
constexpr uint32_t stack_bytes = 12288;

struct Boot {
    bool selected = false;
    bool key_set = false;
    bool allow_start_conversation = false;
    uint8_t key[CONFIG_HA_SATELLITE_KEY_LEN]{};
    char friendly_name[CONFIG_DEVICE_NAME_MAX_LEN]{};
} boot;

class Lock {
public:
    explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) { xSemaphoreTake(mutex_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex_); }
private:
    SemaphoreHandle_t mutex_;
};

// Lock order: connection_mutex before state_mutex.
StaticSemaphore_t connection_mutex_storage, state_mutex_storage;
SemaphoreHandle_t connection_mutex = nullptr;
SemaphoreHandle_t state_mutex = nullptr;

struct State {
    SatelliteRun run;
    bool run_active = false;
    bool subscribed = false;
    bool listening = false;
};
State* state = nullptr; // PSRAM; published before the server task starts and never freed.
std::atomic<bool> started{false};
std::atomic<bool> playing{false};
std::atomic<bool> state_dirty{false};

mbedtls_entropy_context entropy;
mbedtls_ctr_drbg_context drbg;

class SocketTransport : public api::Transport {
public:
    int fd = -1;
    bool write(const uint8_t* data, size_t size) override {
        while (size) {
            const int sent = ::send(fd, data, size, 0);
            if (sent <= 0) return false;
            data += sent;
            size -= static_cast<size_t>(sent);
        }
        return true;
    }
};

struct Link;
Link* link = nullptr;      // Authenticated connection used for runs; guarded by connection_mutex.
Link* pending = nullptr;   // Newer connection still proving the key; promoted only when ready.
Link* receiving = nullptr; // Link whose bytes are being processed; server task only.
bool link_subscribed(Link* from);
void set_link_subscribed(Link* from, bool subscribed);
void receive_announcement(const uint8_t* payload, size_t size);

class Handler : public api::Handler {
public:
    void on_voice_subscription(bool subscribed, bool api_audio) override {
        set_link_subscribed(receiving, subscribed && api_audio);
        if (receiving != link) return;
        Lock lock(state_mutex);
        state->subscribed = subscribed && api_audio;
        if (!state->subscribed && state->run_active) state->run.disconnect();
        LOGI(TAG, "Home Assistant %s", state->subscribed ? "subscribed to voice" : "unsubscribed from voice");
    }

    void on_voice_response(bool error) override {
        if (receiving != link) return;
        Lock lock(state_mutex);
        if (state->run_active) state->run.accept(error);
    }

    void on_voice_event(const uint8_t* payload, size_t size) override {
        if (receiving != link) return;
        SatelliteEvent event;
        if (!proto::decode_voice_event(payload, size, event.type, visit, &event)) {
            LOGW(TAG, "Ignored malformed voice event");
            return;
        }
        const uint32_t now = millis();
        Lock lock(state_mutex);
        if (state->run_active) state->run.apply(event, now);
    }

    void on_announcement(const uint8_t* payload, size_t size) override {
        receive_announcement(payload, size);
    }

    void on_media_command(const uint8_t* payload, size_t size) override {
        if (receiving != link) return;
        proto::MediaPlayerCommand request;
        if (!proto::decode_media_player_command(payload, size, request) ||
            request.key != api::media_player_key ||
            (request.has_command && request.command != proto::media_player_command_stop &&
             !(request.has_media_url && request.command == 0)) ||
            (request.has_command && request.command == proto::media_player_command_stop && request.has_media_url) ||
            (request.has_announcement && !request.has_media_url)) {
            LOGW(TAG, "Rejected an invalid media player command");
            state_dirty.store(true, std::memory_order_release);
            return;
        }
        if (request.has_volume) audio_set_volume(static_cast<uint8_t>(request.volume * 100.0f + 0.5f));
        if (request.has_command && request.command == proto::media_player_command_stop) ha_media_player_stop();
        if (request.has_media_url && !ha_media_player_play(request.media_url, request.announcement))
            LOGW(TAG, "Could not start media playback");
        state_dirty.store(true, std::memory_order_release);
    }

    bool allow_start_conversation() const override { return boot.allow_start_conversation; }

    uint32_t media_player_state() override {
        return (playing.load(std::memory_order_acquire) || ha_media_player_active()) ? proto::media_player_state_playing :
            proto::media_player_state_idle;
    }

    float media_player_volume() override { return audio_get_volume() / 100.0f; }

private:
    static void visit(void* context, const char* name, size_t name_size, const char* value, size_t value_size) {
        static_cast<SatelliteEvent*>(context)->field(name, name_size, value, value_size);
    }
};
Handler handler;

// One HA connection; allocated in PSRAM on accept, freed on close. Created and destroyed by the server task.
struct Link {
    api::Connection connection;
    SocketTransport transport;
    api::Identity identity{};
    char name[CONFIG_DEVICE_NAME_MAX_LEN]{};
    char mac_compact[13]{};
    char mac_pretty[18]{};
    uint32_t accepted = 0;
    uint32_t last_receive = 0;
    bool subscribed = false;
    uint32_t announcement = 0;
    uint8_t rx[api::receive_buffer_size];
    uint8_t tx[tx_capacity];
};
int listener = -1;

bool link_subscribed(Link* from) { return from && from->subscribed; }
void set_link_subscribed(Link* from, bool subscribed) {
    if (from) from->subscribed = subscribed;
}
Link* current_link() { return link; }

uint32_t next_announcement = 0;

bool send_announcement_result(Link& target, bool success) {
    size_t size = 0;
    const bool sent = proto::encode_announce_finished(target.connection.payload_buffer(), target.connection.payload_capacity(),
                                                       size, success) &&
        target.connection.send(proto::VoiceAssistantAnnounceFinished, target.connection.payload_buffer(), size);
    if (!sent) LOGW(TAG, "Could not report announcement completion");
    return sent;
}

// Called only by the server while connection_mutex protects the receiving link.
void receive_announcement(const uint8_t* payload, size_t size) {
    void* memory = heap_caps_malloc(sizeof(proto::Announcement), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        LOGE(TAG, "Not enough memory for an announcement");
        if (receiving) send_announcement_result(*receiving, false);
        return;
    }
    auto* request = new (memory) proto::Announcement;
    const bool valid = proto::decode_announcement(payload, size, *request) &&
        (!request->start_conversation || boot.allow_start_conversation);
    if (!valid || receiving != link || !link_subscribed(receiving)) {
        if (receiving) send_announcement_result(*receiving, false);
    } else {
        if (!++next_announcement) ++next_announcement;
        const uint32_t id = next_announcement;
        if (ha_assist_announce(*request, id)) {
            const bool replaced = receiving->announcement != 0;
            receiving->announcement = id;
            if (replaced) send_announcement_result(*receiving, false);
        } else {
            send_announcement_result(*receiving, false);
        }
    }
    request->~Announcement();
    heap_caps_free(request);
}

void destroy(Link* closing) {
    closing->connection.end();
    ::close(closing->transport.fd);
    closing->~Link();
    heap_caps_free(closing);
}

void close_pending(const char* reason) {
    Link* closing = pending;
    if (!closing) return;
    pending = nullptr;
    destroy(closing);
    LOGI(TAG, "Pending connection closed: %s", reason);
}

void close_link(const char* reason) {
    Link* closing = nullptr;
    {
        Lock lock(connection_mutex);
        closing = link;
        link = nullptr;
    }
    {
        Lock lock(state_mutex);
        state->subscribed = false;
        if (state->run_active) state->run.disconnect();
    }
    if (!closing) return;
    ha_media_player_stop();
    destroy(closing);
    LOGI(TAG, "Home Assistant connection closed: %s", reason);
}

// A ready pending link replaces the active one, so a reconnecting HA is not blocked by a stale socket.
void promote_pending() {
    if (link) close_link("replaced by a new authenticated connection");
    Link* next = pending;
    pending = nullptr;
    {
        Lock lock(connection_mutex);
        link = next;
    }
    Lock lock(state_mutex);
    state->subscribed = link_subscribed(next);
}

void close_listener() {
    if (listener < 0) return;
    ::close(listener);
    listener = -1;
    Lock lock(state_mutex);
    state->listening = false;
}

bool open_listener() {
    listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (listener < 0) return false;
    const int enable = 1;
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(api_port);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || ::listen(listener, 1)) {
        LOGE(TAG, "Could not listen on port %u", static_cast<unsigned>(api_port));
        ::close(listener);
        listener = -1;
        return false;
    }
    Lock lock(state_mutex);
    state->listening = true;
    return true;
}

void identify(Link& next) {
    uint8_t mac[6]{};
    WiFi.macAddress(mac);
    snprintf(next.mac_compact, sizeof(next.mac_compact), "%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(next.mac_pretty, sizeof(next.mac_pretty), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    wifi_manager_get_mdns_hostname(next.name, sizeof(next.name));
    if (!next.name[0]) snprintf(next.name, sizeof(next.name), "macropad-%s", next.mac_compact + 6);
    next.identity.name = next.name;
    next.identity.friendly_name = boot.friendly_name[0] ? boot.friendly_name : next.name;
    next.identity.mac_compact = next.mac_compact;
    next.identity.mac_pretty = next.mac_pretty;
    next.identity.version = FIRMWARE_VERSION;
    next.identity.compilation_time = __DATE__ ", " __TIME__;
#ifdef BUILD_BOARD_NAME
    next.identity.model = BUILD_BOARD_NAME;
#else
    next.identity.model = "ESP32";
#endif
    next.identity.manufacturer = PROJECT_DISPLAY_NAME;
    next.identity.server_info = PROJECT_DISPLAY_NAME " " FIRMWARE_VERSION;
}

void accept_link() {
    const int fd = ::accept(listener, nullptr, nullptr);
    if (fd < 0) return;
    // Unauthenticated peers cannot displace the active link; only the newest pending one is kept.
    close_pending("replaced by a newer connection");
    void* memory = heap_caps_malloc(sizeof(Link), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        LOGE(TAG, "Not enough PSRAM for a Home Assistant connection");
        ::close(fd);
        return;
    }
    auto* next = new (memory) Link;
    const int enable = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable));
    timeval timeout{3, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    next->transport.fd = fd;
    next->accepted = millis();
    next->last_receive = next->accepted;
    identify(*next);
    if (!next->connection.begin(boot.key, next->identity, handler, next->transport, next->rx, sizeof(next->rx),
                                next->tx, sizeof(next->tx))) {
        ::close(fd);
        next->~Link();
        heap_caps_free(next);
        return;
    }
    pending = next;
}

const char* close_reason(api::Close reason) {
    switch (reason) {
    case api::Close::Plaintext: return "client did not use encryption";
    case api::Close::WrongKey: return "wrong encryption key";
    case api::Close::Handshake: return "handshake failed";
    case api::Close::Decrypt: return "decryption failed";
    case api::Close::TooLarge: return "frame too large";
    case api::Close::Disconnect: return "client disconnected";
    case api::Close::Write: return "send failed";
    case api::Close::Memory: return "out of memory";
    default: return "protocol error";
    }
}

// Processes one read from `from` (the active or pending link).
void receive_from(Link* from) {
    const bool active = from == link;
    uint8_t buffer[1460];
    const int received = ::recv(from->transport.fd, buffer, sizeof(buffer), 0);
    if (received <= 0) {
        if (active) close_link("peer closed");
        else close_pending("peer closed");
        return;
    }
    bool ok;
    api::Close reason;
    bool ready;
    {
        Lock lock(connection_mutex);
        receiving = from;
        from->last_receive = millis();
        ok = from->connection.receive(buffer, static_cast<size_t>(received));
        reason = from->connection.close_reason();
        ready = from->connection.ready();
        receiving = nullptr;
    }
    if (!ok) {
        if (active) close_link(close_reason(reason));
        else close_pending(close_reason(reason));
        return;
    }
    if (!active && ready) {
        promote_pending();
        LOGI(TAG, "Home Assistant connected; stack free=%u bytes",
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t)));
    }
}

void server(void*) {
    uint8_t reported_volume = audio_get_volume();
    for (;;) {
        if (WiFi.status() != WL_CONNECTED || ota_activity_is_active()) {
            const char* reason = ota_activity_is_active() ? "firmware update" : "Wi-Fi disconnected";
            close_pending(reason);
            if (link) close_link(reason);
            close_listener();
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (listener < 0 && !open_listener()) {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(listener, &readable);
        int highest = listener;
        for (Link* watched : {link, pending}) {
            if (!watched) continue;
            FD_SET(watched->transport.fd, &readable);
            if (watched->transport.fd > highest) highest = watched->transport.fd;
        }
        timeval wait{0, 50000};
        const int ready = ::select(highest + 1, &readable, nullptr, nullptr, &wait);
        if (ready < 0) {
            close_pending("socket error");
            close_link("socket error");
            close_listener();
            continue;
        }
        if (link && FD_ISSET(link->transport.fd, &readable)) receive_from(link);
        if (pending && FD_ISSET(pending->transport.fd, &readable)) receive_from(pending);
        if (FD_ISSET(listener, &readable)) accept_link();
        if (pending && millis() - pending->accepted >= handshake_timeout_ms) close_pending("handshake timeout");
        if (link && millis() - link->last_receive >= idle_timeout_ms) close_link("idle timeout");
        const uint8_t volume = audio_get_volume();
        if (volume != reported_volume) state_dirty.store(true, std::memory_order_release);
        reported_volume = volume;
        if (link && state_dirty.exchange(false, std::memory_order_acq_rel)) {
            Lock lock(connection_mutex);
            if (link->connection.ready()) link->connection.send_media_player_state();
        }
    }
}

bool send_message(uint16_t type, bool (*encode)(uint8_t*, size_t, size_t&, const void*), const void* context) {
    Lock lock(connection_mutex);
    if (!link || !link->connection.ready()) return false;
    size_t size = 0;
    return encode(link->connection.payload_buffer(), link->connection.payload_capacity(), size, context) &&
        link->connection.send(type, link->connection.payload_buffer(), size);
}

bool seed_random() {
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    static const char personalization[] = "macropad-ha-satellite";
    // The P4 has no local radio; enable the SAR ADC entropy source while seeding.
    bootloader_random_enable();
    const int result = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                             reinterpret_cast<const unsigned char*>(personalization),
                                             sizeof(personalization) - 1);
    bootloader_random_disable();
    return result == 0;
}
} // namespace

// Called by noise-c on the server task during the handshake only.
extern "C" void noise_rand_bytes(void* bytes, size_t size) {
    if (mbedtls_ctr_drbg_random(&drbg, static_cast<unsigned char*>(bytes), size)) abort();
}

void ha_satellite_init(const DeviceConfig& config) {
    boot.selected = config.ha_assist_transport == CONFIG_HA_ASSIST_TRANSPORT_SATELLITE;
    boot.key_set = config.ha_satellite_key_set;
    boot.allow_start_conversation = config.ha_satellite_allow_start_conversation;
    if (boot.key_set) memcpy(boot.key, config.ha_satellite_key, sizeof(boot.key));
    strlcpy(boot.friendly_name, config.device_name, sizeof(boot.friendly_name));
}

void ha_satellite_start() {
    if (!boot.selected || started.load(std::memory_order_acquire)) return;
    if (!boot.key_set) {
        LOGW(TAG, "Satellite mode needs an encryption key; the native API is not started");
        return;
    }
    if (!ha_media_player_init()) return;
    connection_mutex = xSemaphoreCreateMutexStatic(&connection_mutex_storage);
    state_mutex = xSemaphoreCreateMutexStatic(&state_mutex_storage);
    void* memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!connection_mutex || !state_mutex || !memory || !seed_random()) {
        LOGE(TAG, "Initialization failed");
        heap_caps_free(memory);
        return;
    }
    state = new (memory) State;
    TaskHandle_t task = nullptr;
    if (!rtos_create_task_psram_stack(server, "ha_satellite", stack_bytes, nullptr, 1, &task, nullptr)) {
        LOGE(TAG, "Could not start the native API server");
        return;
    }
    started.store(true, std::memory_order_release);
    LOGI(TAG, "Native API server started on port %u", static_cast<unsigned>(api_port));
}

bool ha_satellite_selected() { return boot.selected; }
bool ha_satellite_allows_start_conversation() { return boot.allow_start_conversation; }

const char* ha_satellite_unavailable_reason() {
    if (!boot.key_set) return "Set the satellite encryption key, then restart.";
    if (!started.load(std::memory_order_acquire)) return "HA satellite could not start. Restart the device.";
    Lock lock(state_mutex);
    if (!state->listening) return "HA satellite is offline. Connect to Wi-Fi.";
    if (!state->subscribed)
        return "Home Assistant is not connected. Add this device in the ESPHome integration.";
    return nullptr;
}

void ha_satellite_add_mdns() {
    if (!boot.selected || !boot.key_set) return;
    if (!MDNS.addService("esphomelib", "tcp", api_port)) {
        LOGW(TAG, "Could not advertise the native API");
        return;
    }
    String mac = WiFi.macAddress();
    mac.replace(":", "");
    mac.toLowerCase();
    MDNS.addServiceTxt("esphomelib", "tcp", "mac", mac.c_str());
    MDNS.addServiceTxt("esphomelib", "tcp", "version", FIRMWARE_VERSION);
    MDNS.addServiceTxt("esphomelib", "tcp", "friendly_name", static_cast<const char*>(boot.friendly_name));
    MDNS.addServiceTxt("esphomelib", "tcp", "api_encryption", "Noise_NNpsk0_25519_ChaChaPoly_SHA256");
}

const char* ha_satellite_run_begin(const char* conversation_id, bool speak) {
    if (const char* reason = ha_satellite_unavailable_reason()) return reason;
    {
        Lock lock(state_mutex);
        if (state->run_active) return "Another satellite run is active.";
        state->run = {};
        state->run.speak = speak;
        state->run_active = true;
    }
    const auto encode = [](uint8_t* out, size_t capacity, size_t& size, const void* context) {
        return proto::encode_voice_start(out, capacity, size, static_cast<const char*>(context));
    };
    if (send_message(proto::VoiceAssistantRequest, encode, conversation_id ? conversation_id : "")) return nullptr;
    Lock lock(state_mutex);
    state->run_active = false;
    return "Could not reach Home Assistant. Check the ESPHome integration.";
}

bool ha_satellite_run_copy(SatelliteRun& out) {
    Lock lock(state_mutex);
    if (!state->run_active || out.revision == state->run.revision) return false;
    out = state->run;
    return true;
}

bool ha_satellite_send_audio(const uint8_t* pcm, size_t size) {
    struct Audio { const uint8_t* pcm; size_t size; } audio{pcm, size};
    const auto encode = [](uint8_t* out, size_t capacity, size_t& length, const void* context) {
        const auto& data = *static_cast<const Audio*>(context);
        return proto::encode_voice_audio(out, capacity, length, data.pcm, data.size, false);
    };
    return send_message(proto::VoiceAssistantAudio, encode, &audio);
}

bool ha_satellite_end_audio() {
    const auto encode = [](uint8_t* out, size_t capacity, size_t& size, const void*) {
        return proto::encode_voice_audio(out, capacity, size, nullptr, 0, true);
    };
    return send_message(proto::VoiceAssistantAudio, encode, nullptr);
}

void ha_satellite_run_end(bool abort) {
    if (!started.load(std::memory_order_acquire)) return;
    {
        Lock lock(state_mutex);
        if (!state->run_active) return;
        state->run_active = false;
    }
    if (!abort) return;
    const auto encode = [](uint8_t* out, size_t capacity, size_t& size, const void*) {
        return proto::encode_voice_stop(out, capacity, size);
    };
    send_message(proto::VoiceAssistantRequest, encode, nullptr);
}

void ha_satellite_announce_finished(bool success) {
    if (!started.load(std::memory_order_acquire)) return;
    Lock lock(connection_mutex);
    auto* active = current_link();
    if (active && !active->announcement && active->connection.ready()) send_announcement_result(*active, success);
}

bool ha_satellite_complete_announcement(uint32_t request, bool success) {
    if (!started.load(std::memory_order_acquire)) return false;
    Lock lock(connection_mutex);
    auto* active = current_link();
    if (!active || active->announcement != request || !active->connection.ready()) return false;
    active->announcement = 0;
    return send_announcement_result(*active, success);
}

bool ha_satellite_announcement_current(uint32_t request) {
    if (!started.load(std::memory_order_acquire) || !request) return false;
    Lock lock(connection_mutex);
    auto* active = current_link();
    return active && active->subscribed && active->announcement == request && active->connection.ready();
}

void ha_satellite_set_playing(bool value) {
    if (playing.exchange(value, std::memory_order_acq_rel) != value) state_dirty.store(true, std::memory_order_release);
}
void ha_satellite_media_changed() { state_dirty.store(true, std::memory_order_release); }
#endif
