#include "ha_satellite.h"

#if HAS_HA_ASSIST_SATELLITE
#include "config_manager.h"
#include "ha_assist.h"
#include "ha_native.h"
#include "ha_native_api.h"
#include "ha_native_proto.h"
#include "log_manager.h"

#include <atomic>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <new>
#include <string.h>

namespace {
namespace api = ha_native_api;
namespace proto = ha_native_proto;
using ha_assist_pipeline::SatelliteEvent;
using ha_assist_pipeline::SatelliteRun;

constexpr const char* TAG = "HA Satellite";

struct Boot {
    bool selected = false;
    bool allow_start_conversation = false;
} boot;

class Lock {
public:
    explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) { xSemaphoreTake(mutex_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex_); }
private:
    SemaphoreHandle_t mutex_;
};

// Lock order: the native API connection lock before state_mutex.
StaticSemaphore_t state_mutex_storage;
SemaphoreHandle_t state_mutex = nullptr;

struct State {
    SatelliteRun run;
    bool run_active = false;
    bool subscribed = false;
};
State* state = nullptr; // PSRAM; published before the server task starts and never freed.
std::atomic<bool> ready{false};

// Announcement awaiting completion on the active link. Accessed with the connection
// lock held, or by the server task after the link has been detached.
uint32_t announcement = 0;
uint32_t next_announcement = 0;

bool send_announcement_result(api::Connection& connection, bool success) {
    const bool sent = connection.send_encoded(proto::VoiceAssistantAnnounceFinished,
                                              [success](uint8_t* out, size_t capacity, size_t& size) {
        return proto::encode_announce_finished(out, capacity, size, success);
    });
    if (!sent) LOGW(TAG, "Could not report announcement completion");
    return sent;
}

bool subscribed() {
    Lock lock(state_mutex);
    return state->subscribed;
}

void receive_announcement(api::Connection& connection, const uint8_t* payload, size_t size) {
    void* memory = heap_caps_malloc(sizeof(proto::Announcement), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        LOGE(TAG, "Not enough memory for an announcement");
        send_announcement_result(connection, false);
        return;
    }
    auto* request = new (memory) proto::Announcement;
    const bool valid = proto::decode_announcement(payload, size, *request) &&
        (!request->start_conversation || boot.allow_start_conversation);
    if (!valid || !subscribed()) {
        send_announcement_result(connection, false);
    } else {
        if (!++next_announcement) ++next_announcement;
        const uint32_t id = next_announcement;
        if (ha_assist_announce(*request, id)) {
            const bool replaced = announcement != 0;
            announcement = id;
            if (replaced) send_announcement_result(connection, false);
        } else {
            send_announcement_result(connection, false);
        }
    }
    request->~Announcement();
    heap_caps_free(request);
}

void visit_event(void* context, const char* name, size_t name_size, const char* value, size_t value_size) {
    static_cast<SatelliteEvent*>(context)->field(name, name_size, value, value_size);
}

using Encode = bool (*)(uint8_t* out, size_t capacity, size_t& size, const void* context);

bool send_message(uint16_t type, Encode encode, const void* context) {
    struct Message {
        uint16_t type;
        Encode encode;
        const void* context;
    } message{type, encode, context};
    return ha_native_with_connection([](api::Connection& connection, void* data) {
        const auto& m = *static_cast<const Message*>(data);
        return connection.send_encoded(m.type, [&m](uint8_t* out, size_t capacity, size_t& size) {
            return m.encode(out, capacity, size, m.context);
        });
    }, &message);
}
} // namespace

void ha_satellite_init(const DeviceConfig& config) {
    boot.selected = config.ha_assist_transport == CONFIG_HA_ASSIST_TRANSPORT_SATELLITE;
    boot.allow_start_conversation = config.ha_satellite_allow_start_conversation;
}

bool ha_satellite_selected() { return boot.selected; }
bool ha_satellite_allows_start_conversation() { return boot.allow_start_conversation; }

void ha_satellite_server_begin() {
    if (!boot.selected || ready.load(std::memory_order_acquire)) return;
    state_mutex = xSemaphoreCreateMutexStatic(&state_mutex_storage);
    void* memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!state_mutex || !memory) {
        LOGE(TAG, "Initialization failed");
        heap_caps_free(memory);
        return;
    }
    state = new (memory) State;
    ready.store(true, std::memory_order_release);
}

uint32_t ha_satellite_voice_features() {
    if (!ready.load(std::memory_order_acquire)) return 0;
    return proto::voice_feature_voice_assistant | proto::voice_feature_api_audio | proto::voice_feature_announce |
        (boot.allow_start_conversation ? proto::voice_feature_start_conversation : 0);
}

bool ha_satellite_on_message(api::Connection& connection, uint16_t type, const uint8_t* payload, size_t size) {
    if (!ready.load(std::memory_order_acquire)) return true;
    switch (type) {
    case proto::SubscribeVoiceAssistantRequest: {
        proto::VoiceSubscription subscription;
        if (!proto::decode_voice_subscription(payload, size, subscription)) return false;
        Lock lock(state_mutex);
        state->subscribed = subscription.subscribe && (subscription.flags & proto::subscribe_flag_api_audio);
        if (!state->subscribed && state->run_active) state->run.disconnect();
        LOGI(TAG, "Home Assistant %s", state->subscribed ? "subscribed to voice" : "unsubscribed from voice");
        return true;
    }
    case proto::VoiceAssistantResponse: {
        proto::VoiceResponse response;
        if (!proto::decode_voice_response(payload, size, response)) return false;
        Lock lock(state_mutex);
        if (state->run_active) state->run.accept(response.error);
        return true;
    }
    case proto::VoiceAssistantEventResponse: {
        SatelliteEvent event;
        if (!proto::decode_voice_event(payload, size, event.type, visit_event, &event)) {
            LOGW(TAG, "Ignored malformed voice event");
            return true;
        }
        const uint32_t now = millis();
        Lock lock(state_mutex);
        if (state->run_active) state->run.apply(event, now);
        return true;
    }
    case proto::VoiceAssistantAnnounceRequest:
        receive_announcement(connection, payload, size);
        return true;
    case proto::VoiceAssistantConfigurationRequest: {
        proto::Reader reader(payload, size);
        proto::Field field;
        while (reader.next(field)) {}
        return !reader.error() && connection.send(proto::VoiceAssistantConfigurationResponse, nullptr, 0);
    }
    default:
        return true;
    }
}

void ha_satellite_link_closed() {
    if (!ready.load(std::memory_order_acquire)) return;
    announcement = 0;
    {
        Lock lock(state_mutex);
        state->subscribed = false;
        if (state->run_active) state->run.disconnect();
    }
}

const char* ha_satellite_unavailable_reason() {
    if (ha_native_state() != HaNativeState::Connected) return ha_native_status_text();
    if (!ready.load(std::memory_order_acquire)) return "HA satellite could not start. Restart the device.";
    if (!subscribed()) return "Home Assistant has not enabled voice for this device. Check the ESPHome integration.";
    return nullptr;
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
    if (!ready.load(std::memory_order_acquire)) return false;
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
    if (!ready.load(std::memory_order_acquire)) return;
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
    if (!ready.load(std::memory_order_acquire)) return;
    ha_native_with_connection([](api::Connection& connection, void* context) {
        return !announcement && send_announcement_result(connection, *static_cast<bool*>(context));
    }, &success);
}

bool ha_satellite_complete_announcement(uint32_t request, bool success) {
    if (!ready.load(std::memory_order_acquire)) return false;
    struct Completion { uint32_t request; bool success; } completion{request, success};
    return ha_native_with_connection([](api::Connection& connection, void* context) {
        const auto& c = *static_cast<const Completion*>(context);
        if (announcement != c.request) return false;
        announcement = 0;
        return send_announcement_result(connection, c.success);
    }, &completion);
}

bool ha_satellite_announcement_current(uint32_t request) {
    if (!ready.load(std::memory_order_acquire) || !request) return false;
    return ha_native_with_connection([](api::Connection&, void* context) {
        return announcement == *static_cast<uint32_t*>(context) && subscribed();
    }, &request);
}

#endif
