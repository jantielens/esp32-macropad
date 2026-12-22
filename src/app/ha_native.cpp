#include "ha_native.h"

#if HAS_HOME_ASSISTANT
#include "config_manager.h"
#include "ha_native_api.h"
#include "ha_native_entities.h"
#include "ha_native_proto.h"
#include "ha_events.h"
#if HAS_PSRAM && (HAS_DISPLAY || HAS_BUTTON)
#include "bounded_psram_json_allocator.h"
#endif
#include "log_manager.h"
#include "ota_activity.h"
#include "power_manager.h"
#include "reboot_service.h"
#include "rtos_task_utils.h"
#include "version.h"
#include "wifi_manager.h"
#if HAS_HA_VOICE
#include "ha_satellite.h"
#endif
#if HAS_HA_MEDIA_PLAYER
#include "ha_media_player.h"
#endif
#if HAS_DISPLAY
#include "ha_live_native.h"
#endif

#include <ESPmDNS.h>
#include <WiFi.h>
#include <atomic>
#include <project_branding.h>
#include <bootloader_random.h>
#include <errno.h>
#include <esp_heap_caps.h>
#include <fcntl.h>
#include <freertos/semphr.h>
#include <initializer_list>
#include <ArduinoJson.h>
#include <lwip/sockets.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <new>
#include <Preferences.h>
#include <string.h>

namespace {
namespace api = ha_native_api;

constexpr const char* TAG = "HA API";
constexpr uint16_t api_port = 6053;
constexpr uint16_t outgoing_port = 6054;
constexpr uint32_t idle_timeout_ms = 90000; // HA pings every 20 s.
constexpr uint32_t handshake_timeout_ms = 10000;
constexpr size_t tx_capacity = 2048;
constexpr uint32_t stack_bytes = 12288;
constexpr uint32_t outgoing_connect_timeout_ms = 3000;
constexpr char outgoing_target_namespace[] = "ha_native";
constexpr char outgoing_target_key[] = "host_v4";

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
std::atomic<bool> duty_cycle_mode{false};
std::atomic<bool> state_delivery_complete{false};
std::atomic<bool> stop_requested{false};
std::atomic<bool> server_running{false};

mbedtls_entropy_context entropy;
mbedtls_ctr_drbg_context drbg;
StaticSemaphore_t key_request_mutex_storage;
StaticSemaphore_t key_request_result_storage;
SemaphoreHandle_t key_request_mutex = nullptr;
SemaphoreHandle_t key_request_result = nullptr;
bool key_request_pending = false;
bool key_request_processing = false;
bool key_request_complete = false;
bool key_request_succeeded = false;
bool key_request_clear = false;
uint8_t key_request[CONFIG_HA_API_KEY_LEN]{};

void clear_key(uint8_t* key, size_t size) {
    volatile uint8_t* bytes = key;
    for (size_t i = 0; i < size; ++i) bytes[i] = 0;
}

void clear_key_text(char* text, size_t size) {
    volatile char* bytes = text;
    for (size_t i = 0; i < size; ++i) bytes[i] = 0;
}

bool submit_key_request(bool clear, uint8_t* key) {
    if (!key_request_mutex || !key_request_result) return false;
    while (xSemaphoreTake(key_request_result, 0) == pdTRUE) {}
    if (xSemaphoreTake(key_request_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    if (key_request_pending || key_request_processing) {
        xSemaphoreGive(key_request_mutex);
        return false;
    }
    key_request_clear = clear;
    if (key) {
        memcpy(key_request, key, sizeof(key_request));
        clear_key(key, CONFIG_HA_API_KEY_LEN);
    }
    else clear_key(key_request, sizeof(key_request));
    key_request_pending = true;
    key_request_complete = false;
    key_request_succeeded = false;
    xSemaphoreGive(key_request_mutex);

    // Once queued, wait for the main-loop write result so a late save cannot follow a failure response.
    if (xSemaphoreTake(key_request_result, portMAX_DELAY) != pdTRUE) {
        LOGE(TAG, "Could not wait for ESPHome key persistence");
        return false;
    }

    if (xSemaphoreTake(key_request_mutex, portMAX_DELAY) != pdTRUE) {
        LOGE(TAG, "Could not read ESPHome key persistence result");
        return false;
    }
    const bool success = key_request_complete && key_request_succeeded;
    key_request_complete = false;
    xSemaphoreGive(key_request_mutex);
    return success;
}

void process_key_request() {
    if (!key_request_mutex) return;
    if (xSemaphoreTake(key_request_mutex, 0) != pdTRUE) return;
    if (!key_request_pending) {
        xSemaphoreGive(key_request_mutex);
        return;
    }
    const bool clear = key_request_clear;
    uint8_t key[CONFIG_HA_API_KEY_LEN]{};
    if (!clear) memcpy(key, key_request, sizeof(key));
    key_request_pending = false;
    key_request_processing = true;
    xSemaphoreGive(key_request_mutex);

    const bool saved = !ota_activity_is_active() &&
        config_manager_store_ha_api_key(clear ? nullptr : key);
    clear_key(key, sizeof(key));

    if (xSemaphoreTake(key_request_mutex, portMAX_DELAY) == pdTRUE) {
        key_request_processing = false;
        key_request_succeeded = saved;
        key_request_complete = true;
        clear_key(key_request, sizeof(key_request));
        xSemaphoreGive(key_request_mutex);
    }
    xSemaphoreGive(key_request_result);
}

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
#if HAS_DISPLAY || HAS_BUTTON
    HaEventQueue events;
    bool event_actions_subscribed = false;
    bool event_states_subscribed = false;
#endif
};
Link* active_link = nullptr; // Authenticated connection; guarded by connection_mutex.
#if HAS_DISPLAY || HAS_BUTTON
portMUX_TYPE event_mux = portMUX_INITIALIZER_UNLOCKED;
Link* event_link = nullptr; // Protected by event_mux, including the link's event queue.
#endif
Link* pending = nullptr;   // Newer connection still proving the key; promoted only when ready. Server task only.
Link* receiving = nullptr; // Link whose bytes are being processed; server task only.
int listener = -1;
uint32_t outgoing_target_v4 = 0;
std::atomic<uint32_t> pending_target_v4{0};

class Handler : public api::Handler {
public:
    uint32_t voice_feature_flags() override {
#if HAS_HA_VOICE
        return ha_satellite_voice_features();
#else
        return 0;
#endif
    }

    bool list_entities(api::Connection& connection) override { return ha_native_entities_list(connection); }

    bool send_states(api::Connection& connection) override {
        const bool sent = ha_native_entities_send_states(connection);
        if (sent && duty_cycle_mode.load(std::memory_order_acquire))
            state_delivery_complete.store(true, std::memory_order_release);
        return sent;
    }

    bool on_message(api::Connection& connection, uint16_t type, const uint8_t* payload, size_t size) override {
        // HA waits for the hello response before sending feature requests, so the link is active by then.
        if (receiving != active_link) return true;
        if (type == ha_native_proto::NoiseEncryptionSetKeyRequest) {
            char key_text[45]{};
            uint8_t new_key[CONFIG_HA_API_KEY_LEN]{};
            bool accepted = false;
            if (!duty_cycle_mode.load(std::memory_order_acquire) && connection.encrypted() &&
                ha_native_proto::decode_encryption_set_key_request(payload, size, key_text)) {
                const bool key_empty = !key_text[0];
                if (!boot.key_set && !key_empty &&
                    ha_native_proto::decode_key(key_text, new_key)) {
                    clear_key_text(key_text, sizeof(key_text));
                    uint8_t nonzero = 0;
                    for (uint8_t byte : new_key) nonzero |= byte;
                    if (nonzero) accepted = submit_key_request(false, new_key);
                } else if (boot.key_set && key_empty) {
                    clear_key_text(key_text, sizeof(key_text));
                    accepted = submit_key_request(true, nullptr);
                }
            }
            clear_key(new_key, sizeof(new_key));
            clear_key_text(key_text, sizeof(key_text));
            uint8_t response[4]{};
            size_t response_size = 0;
            if (!ha_native_proto::encode_encryption_set_key_response(
                    response, sizeof(response), response_size, accepted))
                return false;
            const bool sent = connection.send(ha_native_proto::NoiseEncryptionSetKeyResponse,
                                              response, response_size);
            if (sent && accepted) reboot_request(1000);
            return sent;
        }
#if HAS_DISPLAY
        if (type == ha_native_proto::HomeAssistantStateResponse) return ha_live_native_on_state(payload, size);
#endif
        bool handled = false;
        const bool ok = ha_native_entities_on_message(type, payload, size, handled);
        if (handled) return ok;
#if HAS_HA_VOICE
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

void* allocate_link() {
#if HAS_PSRAM
    return heap_caps_malloc(sizeof(Link), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return heap_caps_malloc(sizeof(Link), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
}

void remember_outgoing_target(Link& link) {
    if (!link.connection.outgoing_connection_target()) return;
    sockaddr_in peer{};
    socklen_t size = sizeof(peer);
    if (::getpeername(link.transport.fd, reinterpret_cast<sockaddr*>(&peer), &size) != 0 ||
        peer.sin_family != AF_INET || peer.sin_addr.s_addr == 0) {
        LOGW(TAG, "Could not remember the Home Assistant dial-back address");
        return;
    }
    if (peer.sin_addr.s_addr == outgoing_target_v4) return;
    outgoing_target_v4 = peer.sin_addr.s_addr;
    pending_target_v4.store(outgoing_target_v4, std::memory_order_release);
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
#if HAS_DISPLAY || HAS_BUTTON
    portENTER_CRITICAL(&event_mux);
    if (event_link == closing) event_link = nullptr;
    portEXIT_CRITICAL(&event_mux);
#endif
    if (!closing) return;
    connected.store(false, std::memory_order_release);
#if HAS_HA_VOICE
    ha_satellite_link_closed();
#endif
#if HAS_HA_MEDIA_PLAYER
    ha_media_player_stop();
#endif
#if HAS_DISPLAY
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
#if HAS_DISPLAY || HAS_BUTTON
    portENTER_CRITICAL(&event_mux);
    next->event_actions_subscribed = next->connection.actions_subscribed();
    next->event_states_subscribed = next->connection.states_subscribed();
    event_link = next;
    portEXIT_CRITICAL(&event_mux);
#endif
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
    next.identity.webserver_port = power_manager_get_current_mode() == PowerMode::AlwaysOn ? 80 : 0;
    next.identity.encryption_provisionable = !boot.key_set;
}

void accept_link() {
    const int fd = ::accept(listener, nullptr, nullptr);
    if (fd < 0) return;
#if !HAS_PSRAM
    if (pending || active_link) {
        ::close(fd);
        return;
    }
#endif
    // Unauthenticated peers cannot displace the active link; only the newest pending one is kept.
    close_pending("replaced by a newer connection");
    void* memory = allocate_link();
    if (!memory) {
        LOGE(TAG, "Not enough memory for a Home Assistant connection");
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

bool send_outgoing_hello(int fd) {
    char name[CONFIG_DEVICE_NAME_MAX_LEN]{};
    char mac[13]{};
    wifi_manager_get_mdns_hostname(name, sizeof(name));
    uint8_t address[6]{};
    WiFi.macAddress(address);
    if (!name[0]) {
        snprintf(name, sizeof(name), "macropad-%02x%02x%02x",
                 address[3], address[4], address[5]);
    }
    snprintf(mac, sizeof(mac), "%02x%02x%02x%02x%02x%02x",
             address[0], address[1], address[2], address[3], address[4], address[5]);

    uint8_t frame[3 + 1 + CONFIG_DEVICE_NAME_MAX_LEN + 1 + sizeof(mac)]{};
    size_t size = 3;
    frame[size++] = 0x01;
    const size_t name_size = strlen(name);
    memcpy(frame + size, name, name_size);
    size += name_size;
    frame[size++] = '\0';
    const size_t mac_size = strlen(mac);
    memcpy(frame + size, mac, mac_size);
    size += mac_size;
    frame[size++] = '\0';
    const size_t payload_size = size - 3;
    frame[0] = 0x01;
    frame[1] = static_cast<uint8_t>(payload_size >> 8);
    frame[2] = static_cast<uint8_t>(payload_size);
    size_t sent = 0;
    while (sent < size) {
        const int result = ::send(fd, frame + sent, size - sent, 0);
        if (result <= 0) return false;
        sent += static_cast<size_t>(result);
    }
    return true;
}

int connect_to_ha() {
    if (!outgoing_target_v4) return -1;
    const int fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (fd < 0) return -1;
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        ::close(fd);
        return -1;
    }
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(outgoing_port);
    target.sin_addr.s_addr = outgoing_target_v4;
    const int result = ::connect(fd, reinterpret_cast<sockaddr*>(&target), sizeof(target));
    if (result != 0 && errno != EINPROGRESS) {
        ::close(fd);
        return -1;
    }
    if (result != 0) {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(fd, &writable);
        timeval timeout{static_cast<time_t>(outgoing_connect_timeout_ms / 1000),
                        static_cast<suseconds_t>((outgoing_connect_timeout_ms % 1000) * 1000)};
        if (::select(fd + 1, nullptr, &writable, nullptr, &timeout) <= 0) {
            ::close(fd);
            return -1;
        }
        int error = 0;
        socklen_t error_size = sizeof(error);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_size) != 0 || error) {
            ::close(fd);
            return -1;
        }
    }
    if (fcntl(fd, F_SETFL, flags) < 0) {
        ::close(fd);
        return -1;
    }
    const int enable = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable));
    timeval timeout{3, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    if (!send_outgoing_hello(fd)) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool start_outgoing_link() {
    const int fd = connect_to_ha();
    if (fd < 0) {
        LOGW(TAG, "Home Assistant dial-back connection failed");
        return false;
    }
    void* memory = allocate_link();
    if (!memory) {
        LOGE(TAG, "Not enough memory for a Home Assistant connection");
        ::close(fd);
        return false;
    }
    auto* next = new (memory) Link;
    next->transport.fd = fd;
    next->accepted = millis();
    next->last_receive = next->accepted;
    identify(*next);
    if (!next->connection.begin(boot.key, next->identity, handler, next->transport, next->rx, sizeof(next->rx),
                                next->tx, sizeof(next->tx))) {
        LOGE(TAG, "Could not initialize the dial-back API connection");
        destroy(next);
        return false;
    }
    pending = next;
    return true;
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
#if HAS_DISPLAY || HAS_BUTTON
        if (active) {
            portENTER_CRITICAL(&event_mux);
            from->event_actions_subscribed = from->connection.actions_subscribed();
            from->event_states_subscribed = from->connection.states_subscribed();
            portEXIT_CRITICAL(&event_mux);
        }
#endif
        receiving = nullptr;
    }
    if (!ok) {
        if (active) close_link(close_reason(reason));
        else close_pending(close_reason(reason));
        return;
    }
    if (!active && ready) {
        remember_outgoing_target(*from);
        promote_pending();
        LOGI(TAG, "Home Assistant connected; stack free=%u bytes",
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t)));
    }
}

#if HAS_DISPLAY || HAS_BUTTON
bool send_event(Link& link, const HaEventRequest& event) {
    namespace proto = ha_native_proto;
    if (event.entity) {
        return link.connection.send_encoded(proto::EventResponse,
            [&](uint8_t* out, size_t capacity, size_t& size) {
                return proto::encode_event_state(out, capacity, size, proto::automation_event.key, event.name);
            });
    }

    constexpr size_t max_fields = HA_EVENT_DATA_MAX / 6 + 1;
    proto::ActionField fields[2 + max_fields] = {
        {"event_name", event.name, false}, {"source_id", link.mac_compact, false}
    };
    char literals[HA_EVENT_DATA_MAX * 2 + 1]{};
    size_t literal_used = 0;
    size_t count = 2;
#if HAS_PSRAM
    BoundedPsramJsonAllocator allocator(HA_EVENT_JSON_BUDGET);
    JsonDocument document(&allocator);
#else
    JsonDocument document;
#endif
    if (event.data[0] && (deserializeJson(document, event.data) || !document.is<JsonObjectConst>())) {
        LOGW(TAG, "Discarded invalid queued Home Assistant event data");
        return true;
    }
    for (JsonPairConst pair : document.as<JsonObjectConst>()) {
        if (count == 2 + max_fields) {
            LOGW(TAG, "Discarded Home Assistant event with too many data fields");
            return true;
        }
        const JsonVariantConst value = pair.value();
        proto::ActionField& field = fields[count++];
        field.key = pair.key().c_str();
        if (value.is<const char*>()) {
            field.value = value.as<const char*>();
            field.parsed = false;
        } else {
            const size_t remaining = sizeof(literals) - literal_used;
            char* destination = literals + literal_used;
            const size_t length = value.is<bool>()
                ? (value.as<bool>() ? 4 : 5) : measureJson(value);
            if (length >= remaining) {
                LOGW(TAG, "Discarded Home Assistant event with oversized data");
                return true;
            }
            if (value.is<bool>()) memcpy(destination, value.as<bool>() ? "True" : "False", length + 1);
            else serializeJson(value, destination, remaining);
            field.value = destination;
            field.parsed = true;
            literal_used += length + 1;
        }
    }
    const bool ota_active = ota_activity_is_active();
    const uint32_t epoch = ota_activity_epoch();
    if (!ha_event_deliverable(event, epoch, ota_active)) {
        LOGW(TAG, "Discarded Home Assistant event after OTA started");
        return true;
    }
    return link.connection.send_encoded(proto::HomeassistantActionRequest,
        [&](uint8_t* out, size_t capacity, size_t& size) {
            return proto::encode_action_request(out, capacity, size, "esphome.macropad", fields, count, true);
        });
}
#endif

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
#if HAS_DISPLAY
        if (ok && connection.home_states_subscribed()) ok = ha_live_native_send_subscriptions(connection);
#endif
#if HAS_DISPLAY || HAS_BUTTON
        HaEventRequest event;
        portENTER_CRITICAL(&event_mux);
        const bool queued = active_link->events.pop(event);
        portEXIT_CRITICAL(&event_mux);
        if (queued) {
            const bool ota_active = ota_activity_is_active();
            const uint32_t epoch = ota_activity_epoch();
            if (!ha_event_deliverable(event, epoch, ota_active))
                LOGW(TAG, "Discarded Home Assistant event after OTA started");
            else if (ok)
                ok = send_event(*active_link, event);
            else
                LOGW(TAG, "Discarded Home Assistant event after a connection send failure");
        }
#endif
    }
    if (!ok) close_link("send failed");
}

void server(void*) {
    server_running.store(true, std::memory_order_release);
#if HAS_HA_MEDIA_PLAYER
    ha_media_player_init(); // Logs failure; the speaker entity is then not listed.
#endif
#if HAS_HA_VOICE
    ha_satellite_server_begin();
#endif
    bool outgoing_attempted = false;
    for (;;) {
        if (stop_requested.load(std::memory_order_acquire)) break;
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
        if (!outgoing_attempted && outgoing_target_v4 && !pending && !active_link) {
            outgoing_attempted = true;
            start_outgoing_link();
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
    close_pending("duty-cycle session complete");
    close_link("duty-cycle session complete");
    close_listener();
    connected.store(false, std::memory_order_release);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    server_running.store(false, std::memory_order_release);
    started.store(false, std::memory_order_release);
    stop_requested.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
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

#if HAS_DISPLAY || HAS_BUTTON
bool ha_native_enqueue_event(bool entity, const char* name, const char* data) {
    if (!name || !name[0] || strlen(name) > HA_EVENT_NAME_MAX ||
        !data || strlen(data) > HA_EVENT_DATA_MAX) {
        LOGW(TAG, "Cannot queue an invalid Home Assistant event");
        return false;
    }
    const uint32_t epoch = ota_activity_epoch();
    if (ota_activity_is_active()) {
        LOGW(TAG, "Cannot queue a Home Assistant event during OTA");
        return false;
    }
    bool subscribed = false;
    bool accepted = false;
    portENTER_CRITICAL(&event_mux);
    if (event_link) {
        subscribed = entity ? event_link->event_states_subscribed : event_link->event_actions_subscribed;
        if (subscribed) accepted = event_link->events.push(entity, name, data, epoch);
    }
    portEXIT_CRITICAL(&event_mux);
    if (!accepted) {
        if (subscribed) LOGW(TAG, "Home Assistant event queue is full");
        else LOGW(TAG, "Home Assistant is not connected and subscribed for this event");
    }
    return accepted;
}
#endif

// Called by noise-c on the server task during the handshake only.
extern "C" void noise_rand_bytes(void* bytes, size_t size) {
    if (mbedtls_ctr_drbg_random(&drbg, static_cast<unsigned char*>(bytes), size)) abort();
}

void ha_native_init(const DeviceConfig& config) {
    boot.key_set = config.ha_api_key_set;
    clear_key(boot.key, sizeof(boot.key));
    if (boot.key_set) memcpy(boot.key, config.ha_api_key, sizeof(boot.key));
    strlcpy(boot.friendly_name, config.device_name, sizeof(boot.friendly_name));
}

void ha_native_start() {
    if (started.load(std::memory_order_acquire) || start_failed.load(std::memory_order_acquire)) return;
    stop_requested.store(false, std::memory_order_release);
    Preferences prefs;
    if (prefs.begin(outgoing_target_namespace, true)) {
        outgoing_target_v4 = prefs.getUInt(outgoing_target_key, 0);
        prefs.end();
    }
    connection_mutex = xSemaphoreCreateMutexStatic(&connection_mutex_storage);
    if (!key_request_mutex)
        key_request_mutex = xSemaphoreCreateMutexStatic(&key_request_mutex_storage);
    if (!key_request_result)
        key_request_result = xSemaphoreCreateBinaryStatic(&key_request_result_storage);
    if (!connection_mutex || !key_request_mutex || !key_request_result || !seed_random()) {
        LOGE(TAG, "Initialization failed");
        start_failed.store(true, std::memory_order_release);
        return;
    }
    TaskHandle_t task = nullptr;
    const bool task_created =
#if HAS_PSRAM
        rtos_create_task_psram_stack(server, "ha_native_api", stack_bytes, nullptr, 1, &task, nullptr);
#else
        rtos_create_task_internal_stack(server, "ha_native_api", stack_bytes, nullptr, 1, &task, nullptr);
#endif
    if (!task_created) {
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
        LOGE(TAG, "Could not start the native API server");
        start_failed.store(true, std::memory_order_release);
        return;
    }
    started.store(true, std::memory_order_release);
    LOGI(TAG, "Native API server started on port %u", static_cast<unsigned>(api_port));
}

bool ha_native_start_duty_cycle(uint32_t timeout_ms) {
    duty_cycle_mode.store(true, std::memory_order_release);
    state_delivery_complete.store(false, std::memory_order_release);
    ha_native_start();
    if (!started.load(std::memory_order_acquire)) {
        duty_cycle_mode.store(false, std::memory_order_release);
        return false;
    }
    {
        Lock lock(connection_mutex);
        if (active_link && active_link->connection.ready() &&
            active_link->connection.states_subscribed() &&
            ha_native_entities_send_states(active_link->connection))
            state_delivery_complete.store(true, std::memory_order_release);
    }
    const uint32_t started_at = millis();
    while (!server_running.load(std::memory_order_acquire) &&
           uint32_t(millis() - started_at) < timeout_ms)
        vTaskDelay(pdMS_TO_TICKS(20));
    while (!state_delivery_complete.load(std::memory_order_acquire) &&
           server_running.load(std::memory_order_acquire) &&
           uint32_t(millis() - started_at) < timeout_ms)
        vTaskDelay(pdMS_TO_TICKS(20));
    const bool delivered = state_delivery_complete.load(std::memory_order_acquire);
    stop_requested.store(true, std::memory_order_release);
    const uint32_t stop_at = millis();
    while (server_running.load(std::memory_order_acquire) &&
           uint32_t(millis() - stop_at) < 1000)
        vTaskDelay(pdMS_TO_TICKS(20));
    duty_cycle_mode.store(false, std::memory_order_release);
    ha_native_loop();
    return delivered;
}

#if IS_EPAPER_FRAME
void ha_native_set_epaper_refresh_result(bool available, uint8_t result) {
    if (!connection_mutex) return;
    Lock lock(connection_mutex);
    ha_native_entities_set_epaper_refresh_result(available, result);
}
#endif

void ha_native_loop() {
    process_key_request();
    if (ota_activity_is_active()) return;
    uint32_t target = pending_target_v4.load(std::memory_order_acquire);
    if (!target) return;
    Preferences prefs;
    if (!prefs.begin(outgoing_target_namespace, false)) {
        LOGW(TAG, "Could not open Home Assistant dial-back settings");
        return;
    }
    const size_t written = prefs.putUInt(outgoing_target_key, target);
    prefs.end();
    if (written != sizeof(target)) {
        LOGW(TAG, "Could not save the Home Assistant dial-back address");
        return;
    }
    if (pending_target_v4.compare_exchange_strong(target, 0, std::memory_order_acq_rel))
        LOGI(TAG, "Remembered Home Assistant dial-back target");
}

void ha_native_add_mdns() {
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
    if (boot.key_set) {
        MDNS.addServiceTxt("esphomelib", "tcp", "api_encryption", "Noise_NNpsk0_25519_ChaChaPoly_SHA256");
    } else {
        MDNS.addServiceTxt("esphomelib", "tcp", "api_encryption_supported",
                           "Noise_NNpsk0_25519_ChaChaPoly_SHA256");
        MDNS.addServiceTxt("esphomelib", "tcp", "api_provisioning", "zero-psk");
    }
}

HaNativeState ha_native_state() {
    if (start_failed.load(std::memory_order_acquire)) return HaNativeState::Failed;
    if (!boot.key_set) return HaNativeState::NotConfigured;
    if (connected.load(std::memory_order_acquire)) return HaNativeState::Connected;
    return listening.load(std::memory_order_acquire) ? HaNativeState::Waiting : HaNativeState::Offline;
}

const char* ha_native_status_text() {
    switch (ha_native_state()) {
    case HaNativeState::NotConfigured: return "Ready to add in Home Assistant.";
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
