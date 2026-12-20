#include "ha_native.h"

#if HAS_HA_NATIVE_API
#include "config_manager.h"
#include "ha_native_api.h"
#include "ha_native_entities.h"
#include "ha_native_proto.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"
#include "version.h"
#include "wifi_manager.h"
#if HAS_HA_ASSIST_SATELLITE
#include "ha_satellite.h"
#endif
#if HAS_HA_MEDIA_PLAYER
#include "ha_media_player.h"
#endif
#if HAS_HA_LIVE
#include "ha_live_native.h"
#endif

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

static_assert(!HAS_SENSOR_BATTERY_ADC, "The native API entropy window must not overlap ADC sampling.");

namespace {
namespace api = ha_native_api;

constexpr const char* TAG = "HA API";
constexpr uint16_t api_port = 6053;
constexpr uint32_t idle_timeout_ms = 90000; // HA pings every 20 s.
constexpr uint32_t handshake_timeout_ms = 10000;
constexpr size_t tx_capacity = 2048;
constexpr uint32_t stack_bytes = 12288;

struct Boot {
    bool key_set = false;
    uint8_t key[CONFIG_HA_API_KEY_LEN]{};
    char friendly_name[CONFIG_DEVICE_NAME_MAX_LEN]{};
} boot;

class Lock {
public:
    explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) { xSemaphoreTake(mutex_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex_); }
private:
    SemaphoreHandle_t mutex_;
};

// Guards `active_link` and its connection. Feature adapters may take their own locks after this one.
StaticSemaphore_t connection_mutex_storage;
SemaphoreHandle_t connection_mutex = nullptr;
std::atomic<bool> started{false};
std::atomic<bool> start_failed{false};
std::atomic<bool> listening{false};
std::atomic<bool> connected{false};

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
    uint8_t rx[api::receive_buffer_size];
    uint8_t tx[tx_capacity];
};
Link* active_link = nullptr; // Authenticated connection; guarded by connection_mutex.
Link* pending = nullptr;   // Newer connection still proving the key; promoted only when ready. Server task only.
Link* receiving = nullptr; // Link whose bytes are being processed; server task only.
int listener = -1;

class Handler : public api::Handler {
public:
    uint32_t voice_feature_flags() override {
#if HAS_HA_ASSIST_SATELLITE
        return ha_satellite_voice_features();
#else
        return 0;
#endif
    }

    bool list_entities(api::Connection& connection) override { return ha_native_entities_list(connection); }

    bool send_states(api::Connection& connection) override { return ha_native_entities_send_states(connection); }

    bool on_message(api::Connection& connection, uint16_t type, const uint8_t* payload, size_t size) override {
        // HA waits for the hello response before sending feature requests, so the link is active by then.
        if (receiving != active_link) return true;
#if HAS_HA_LIVE
        if (type == ha_native_proto::HomeAssistantStateResponse) return ha_live_native_on_state(payload, size);
#endif
        bool handled = false;
        const bool ok = ha_native_entities_on_message(type, payload, size, handled);
        if (handled) return ok;
#if HAS_HA_ASSIST_SATELLITE
        return ha_satellite_on_message(connection, type, payload, size);
#else
        (void)connection;
        return true; // Requests for unadvertised features are ignored.
#endif
    }
};
Handler handler;

void destroy(Link* closing) {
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
        closing = active_link;
        active_link = nullptr;
    }
    if (!closing) return;
    connected.store(false, std::memory_order_release);
#if HAS_HA_ASSIST_SATELLITE
    ha_satellite_link_closed();
#endif
#if HAS_HA_MEDIA_PLAYER
    ha_media_player_stop();
#endif
#if HAS_HA_LIVE
    ha_live_native_link_closed();
#endif
    destroy(closing);
    LOGI(TAG, "Home Assistant connection closed: %s", reason);
}

// A ready pending link replaces the active one, so a reconnecting HA is not blocked by a stale socket.
void promote_pending() {
    if (active_link) close_link("replaced by a new authenticated connection");
    Link* next = pending;
    pending = nullptr;
    {
        Lock lock(connection_mutex);
        active_link = next;
    }
    connected.store(true, std::memory_order_release);
}

void close_listener() {
    if (listener < 0) return;
    ::close(listener);
    listener = -1;
    listening.store(false, std::memory_order_release);
}

bool open_listener() {
    listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (listener < 0) {
        LOGE(TAG, "Could not open the native API socket");
        return false;
    }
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
    listening.store(true, std::memory_order_release);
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
        LOGE(TAG, "Could not initialize the native API connection");
        destroy(next);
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
    const bool active = from == active_link;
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

// Runs received commands, then sends state changes and HA state subscriptions. Server task only.
void update_states() {
    ha_native_entities_run_commands();
    if (!active_link) return;
    bool ok = true;
    {
        Lock lock(connection_mutex);
        api::Connection& connection = active_link->connection;
        if (!connection.ready()) return;
        if (connection.states_subscribed()) ok = ha_native_entities_update(connection);
#if HAS_HA_LIVE
        if (ok && connection.home_states_subscribed()) ok = ha_live_native_send_subscriptions(connection);
#endif
    }
    if (!ok) close_link("send failed");
}

void server(void*) {
#if HAS_HA_MEDIA_PLAYER
    ha_media_player_init(); // Logs failure; the speaker entity is then not listed.
#endif
#if HAS_HA_ASSIST_SATELLITE
    ha_satellite_server_begin();
#endif
    for (;;) {
        if (WiFi.status() != WL_CONNECTED || ota_activity_is_active()) {
            const char* reason = ota_activity_is_active() ? "firmware update" : "Wi-Fi disconnected";
            close_pending(reason);
            close_link(reason);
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
        for (Link* watched : {active_link, pending}) {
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
        if (ota_activity_is_active()) continue;
        if (active_link && FD_ISSET(active_link->transport.fd, &readable)) receive_from(active_link);
        if (pending && FD_ISSET(pending->transport.fd, &readable)) receive_from(pending);
        if (FD_ISSET(listener, &readable)) accept_link();
        if (pending && millis() - pending->accepted >= handshake_timeout_ms) close_pending("handshake timeout");
        if (active_link && millis() - active_link->last_receive >= idle_timeout_ms) close_link("idle timeout");
        update_states();
    }
}

int collect_entropy(void* context, unsigned char* output, size_t size) {
    // The P4 has no local radio; seed and reseed with the SAR ADC entropy source enabled.
#if CONFIG_IDF_TARGET_ESP32P4
    bootloader_random_enable();
#endif
    const int result = mbedtls_entropy_func(context, output, size);
#if CONFIG_IDF_TARGET_ESP32P4
    bootloader_random_disable();
#endif
    return result;
}

bool seed_random() {
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    static const char personalization[] = "macropad-ha-native-api";
    const int result = mbedtls_ctr_drbg_seed(&drbg, collect_entropy, &entropy,
                                            reinterpret_cast<const unsigned char*>(personalization),
                                            sizeof(personalization) - 1);
    if (result != 0) {
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
    }
    return result == 0;
}
} // namespace

// Called by noise-c on the server task during the handshake only.
extern "C" void noise_rand_bytes(void* bytes, size_t size) {
    if (mbedtls_ctr_drbg_random(&drbg, static_cast<unsigned char*>(bytes), size)) abort();
}

void ha_native_init(const DeviceConfig& config) {
    boot.key_set = config.ha_api_key_set;
    if (boot.key_set) memcpy(boot.key, config.ha_api_key, sizeof(boot.key));
    strlcpy(boot.friendly_name, config.device_name, sizeof(boot.friendly_name));
}

void ha_native_start() {
    if (started.load(std::memory_order_acquire) || start_failed.load(std::memory_order_acquire)) return;
    if (!boot.key_set) {
        LOGI(TAG, "No encryption key; the Home Assistant API is not started");
        return;
    }
    connection_mutex = xSemaphoreCreateMutexStatic(&connection_mutex_storage);
    if (!connection_mutex || !seed_random()) {
        LOGE(TAG, "Initialization failed");
        start_failed.store(true, std::memory_order_release);
        return;
    }
    TaskHandle_t task = nullptr;
    if (!rtos_create_task_psram_stack(server, "ha_native_api", stack_bytes, nullptr, 1, &task, nullptr)) {
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
        LOGE(TAG, "Could not start the native API server");
        start_failed.store(true, std::memory_order_release);
        return;
    }
    started.store(true, std::memory_order_release);
    LOGI(TAG, "Native API server started on port %u", static_cast<unsigned>(api_port));
}

void ha_native_add_mdns() {
    if (!boot.key_set) return;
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

HaNativeState ha_native_state() {
    if (!boot.key_set) return HaNativeState::NotConfigured;
    if (start_failed.load(std::memory_order_acquire)) return HaNativeState::Failed;
    if (connected.load(std::memory_order_acquire)) return HaNativeState::Connected;
    return listening.load(std::memory_order_acquire) ? HaNativeState::Waiting : HaNativeState::Offline;
}

const char* ha_native_status_text() {
    switch (ha_native_state()) {
    case HaNativeState::NotConfigured: return "No encryption key. Save a key, then restart.";
    case HaNativeState::Failed: return "The Home Assistant API could not start. Restart the device.";
    case HaNativeState::Offline: return "ESPHome API is offline. Check Wi-Fi and operating mode.";
    case HaNativeState::Waiting: return "Waiting for Home Assistant. Add this device in the ESPHome integration.";
    case HaNativeState::Connected: return "Connected to Home Assistant.";
    }
    return "";
}

bool ha_native_with_connection(bool (*fn)(api::Connection& connection, void* context), void* context) {
    if (!started.load(std::memory_order_acquire)) return false;
    Lock lock(connection_mutex);
    if (ota_activity_is_active() || !active_link || !active_link->connection.ready()) return false;
    return fn(active_link->connection, context);
}

bool ha_native_call_action(const char* action, const ha_native_proto::ActionField* fields, size_t count) {
    struct Call {
        const char* action;
        const ha_native_proto::ActionField* fields;
        size_t count;
    } call{action, fields, count};
    return ha_native_with_connection([](api::Connection& connection, void* context) {
        const auto& c = *static_cast<const Call*>(context);
        if (!connection.actions_subscribed()) return false;
        return connection.send_encoded(ha_native_proto::HomeassistantActionRequest,
                                       [&c](uint8_t* out, size_t capacity, size_t& size) {
            return ha_native_proto::encode_action_request(out, capacity, size, c.action, c.fields, c.count);
        });
    }, &call);
}
#endif
