#include "ha_live_native.h"

#if HAS_HA_LIVE && HAS_HA_NATIVE_API
#include "ha_live.h"
#include "ha_live_state.h"
#include "ha_lookup.h"
#include "ha_native.h"
#include "ha_native_api.h"
#include "ha_native_proto.h"
#include "log_manager.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <string.h>

// [ha:] values forwarded by Home Assistant over the ESPHome connection. Each
// binding reference (entity plus optional top-level attribute) is subscribed on
// first read. HA cannot unsubscribe, so a slot is reused only after it is unread.
namespace {
constexpr const char* TAG = "HALive";
constexpr size_t attribute_bytes = 64;
constexpr size_t value_bytes = 256; // HA limits states to 255 characters.
constexpr uint32_t reuse_after_ms = 60000;

struct Entry {
    char entity[HA_LIVE_ENTITY_BYTES];
    char attribute[attribute_bytes];
    char value[value_bytes];
    uint32_t last_read;
    bool subscribed; // Sent on the current link.
    bool available;
    bool overflow;
};

StaticSemaphore_t mutex_storage;
SemaphoreHandle_t mutex = nullptr;
// Guarded by mutex.
Entry* entries = nullptr; // PSRAM, allocated on first read and kept.
bool linked = false;
bool pending = false;
uint16_t used = 0;
uint32_t updates = 0;
uint32_t links = 0;
const char* error = "";

class Lock {
public:
    Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex); }
};

// Accepts an empty path, ".", or "state" for the state, or "attributes.<name>".
bool parse_path(const char* path, char* attribute) {
    attribute[0] = '\0';
    if (!path[0] || !strcmp(path, ".") || !strcmp(path, "state")) return true;
    static constexpr char prefix[] = "attributes.";
    if (strncmp(path, prefix, sizeof(prefix) - 1)) return false;
    const char* name = path + sizeof(prefix) - 1;
    if (!name[0] || strchr(name, '.') || strlen(name) >= attribute_bytes) return false;
    strlcpy(attribute, name, attribute_bytes);
    return true;
}

bool missing(const Entry& entry) {
    // HA sends "None" when an entity or attribute is removed.
    if (!entry.value[0] || !strcmp(entry.value, "None")) return true;
    return !entry.attribute[0] && (!strcmp(entry.value, "unknown") || !strcmp(entry.value, "unavailable"));
}

// Caller holds the lock.
Entry* find_or_add(const char* entity, const char* attribute, uint32_t now) {
    Entry* empty = nullptr;
    Entry* oldest = nullptr;
    for (size_t i = 0; i < HA_LIVE_MAX_ENTITIES; ++i) {
        Entry& entry = entries[i];
        if (!entry.entity[0]) {
            if (!empty) empty = &entry;
            continue;
        }
        if (!strcmp(entry.entity, entity) && !strcmp(entry.attribute, attribute)) return &entry;
        if (now - entry.last_read >= reuse_after_ms && (!oldest || int32_t(entry.last_read - oldest->last_read) < 0))
            oldest = &entry;
    }
    Entry* slot = empty ? empty : oldest;
    if (!slot) {
        if (strcmp(error, "HA entity capacity exceeded (64)")) {
            error = "HA entity capacity exceeded (64)";
            LOGW(TAG, "%s", error);
        }
        return nullptr;
    }
    if (slot == empty) ++used;
    *slot = {};
    strlcpy(slot->entity, entity, sizeof(slot->entity));
    strlcpy(slot->attribute, attribute, sizeof(slot->attribute));
    pending = true;
    return slot;
}

bool matches(const char* stored, const char* text, size_t size) {
    return strlen(stored) == size && (!size || !memcmp(stored, text, size));
}
} // namespace

void ha_live_init(const char* url, const char* token) {
    if (mutex) return;
    mutex = xSemaphoreCreateMutexStatic(&mutex_storage);
    if (!mutex) LOGE(TAG, "Mutex initialization failed");
    ha_lookup_configure(url, token);
}

void ha_live_configure(const char* url, const char* token) {
    ha_lookup_configure(url, token);
}

void ha_live_tick() {}

HaLiveRead ha_live_read(const char* entity, const char* path, char* value, size_t size) {
    char attribute[attribute_bytes];
    if (!ha_live_valid_entity(entity) || !parse_path(path, attribute)) return HaLiveRead::Invalid;
    if (!mutex || !value || !size) return HaLiveRead::Unavailable;
    Lock lock;
    if (!entries) {
        entries = static_cast<Entry*>(heap_caps_calloc(HA_LIVE_MAX_ENTITIES, sizeof(Entry),
                                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!entries) {
            if (strcmp(error, "PSRAM allocation failed")) LOGE(TAG, "PSRAM allocation failed");
            error = "PSRAM allocation failed";
            return HaLiveRead::Unavailable;
        }
    }
    Entry* entry = find_or_add(entity, attribute, millis());
    if (!entry) return HaLiveRead::Unavailable;
    entry->last_read = millis();
    if (!linked || !entry->available) return HaLiveRead::Unavailable;
    if (entry->overflow || strlen(entry->value) >= size) return HaLiveRead::Overflow;
    strlcpy(value, entry->value, size);
    return HaLiveRead::Ok;
}

void ha_live_status(HaLiveStatus& status) {
    const HaNativeState state = ha_native_state();
    const char* text = state == HaNativeState::NotConfigured ? "unconfigured"
        : state == HaNativeState::Failed ? "error"
        : state == HaNativeState::Offline ? "offline"
        : state == HaNativeState::Waiting ? "waiting" : "connecting";
    status = {state != HaNativeState::NotConfigured, false, 0, 0, 0, text, ""};
    if (!mutex) return;
    Lock lock;
    status.connected = linked;
    if (linked) status.state = "connected";
    status.entity_count = used;
    status.messages = updates;
    status.reconnects = links ? links - 1 : 0;
    status.last_error = error;
}

bool ha_live_native_send_subscriptions(ha_native_api::Connection& connection) {
    if (!mutex) return true;
    {
        Lock lock;
        if (!linked) {
            linked = true;
            ++links;
        }
        if (!pending || !entries) return true;
        pending = false;
    }
    for (size_t i = 0; i < HA_LIVE_MAX_ENTITIES; ++i) {
        char entity[HA_LIVE_ENTITY_BYTES];
        char attribute[attribute_bytes];
        {
            Lock lock;
            Entry& entry = entries[i];
            if (!entry.entity[0] || entry.subscribed) continue;
            entry.subscribed = true;
            strlcpy(entity, entry.entity, sizeof(entity));
            strlcpy(attribute, entry.attribute, sizeof(attribute));
        }
        // Sent without the entry lock so a slow socket does not block display reads.
        if (!connection.send_encoded(ha_native_proto::SubscribeHomeAssistantStateResponse,
                                     [&](uint8_t* out, size_t capacity, size_t& size) {
                return ha_native_proto::encode_state_subscription(out, capacity, size, entity, attribute);
            }))
            return false;
    }
    return true;
}

bool ha_live_native_on_state(const uint8_t* payload, size_t size) {
    ha_native_proto::HomeAssistantState state;
    if (!ha_native_proto::decode_home_assistant_state(payload, size, state)) return false;
    if (!mutex) return true;
    Lock lock;
    if (!entries) return true;
    for (size_t i = 0; i < HA_LIVE_MAX_ENTITIES; ++i) {
        Entry& entry = entries[i];
        if (!entry.entity[0] || !matches(entry.entity, state.entity, state.entity_size) ||
            !matches(entry.attribute, state.attribute, state.attribute_size))
            continue;
        entry.overflow = state.state_size >= sizeof(entry.value);
        const size_t copied = entry.overflow ? 0 : state.state_size;
        if (copied) memcpy(entry.value, state.state, copied);
        entry.value[copied] = '\0';
        entry.available = entry.overflow || !missing(entry);
        ++updates;
        return true;
    }
    return true; // A reused slot's old subscription still delivers; ignore it.
}

void ha_live_native_link_closed() {
    if (!mutex) return;
    Lock lock;
    linked = false;
    if (!entries) return;
    for (size_t i = 0; i < HA_LIVE_MAX_ENTITIES; ++i) {
        entries[i].subscribed = false;
        entries[i].available = false;
    }
    pending = true;
}
#endif
