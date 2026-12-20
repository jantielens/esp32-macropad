#pragma once

#include <ArduinoJson.h>
#include <stddef.h>
#include "ha_live.h"

struct HaLiveEntry {
    char entity[HA_LIVE_ENTITY_BYTES] = {};
    char snapshot[HA_LIVE_SNAPSHOT_BYTES] = {};
    uint32_t generation = 0;
    uint32_t preview_until = 0;
    bool saved = false;
    bool preview = false;
    bool available = false;

    void reference(bool persisted, uint32_t now);
    bool expire(uint32_t now);
};

struct HaLiveCommand {
    uint32_t id = 0;
    uint32_t subscription = 0; // Nonzero for unsubscribe_events.
    size_t slot = HA_LIVE_MAX_ENTITIES;
};

// Worker-owned protocol state; callers hold the entry mutex while consulting entries.
struct HaLiveSubscriptions {
    struct Subscription {
        uint32_t id = 0;
        uint32_t generation = 0;
        bool acknowledged = false;
    };
    Subscription slots[HA_LIVE_MAX_ENTITIES];
    HaLiveCommand pending;
    uint32_t last_id = 0;
    uint32_t pending_since = 0;

    void reset();
    const char* next(const HaLiveEntry* entries, uint32_t now, HaLiveCommand& command);
    bool awaiting(uint32_t id) const;
    bool issued(uint32_t id) const;
    void acknowledge();
    const char* result(ArduinoJson::JsonObjectConst message, bool& terminal);
    size_t event_slot(uint32_t id, const HaLiveEntry* entries) const;
};

bool ha_live_retryable_result(const char* code);
bool ha_live_context_current(uint32_t revision, uint32_t current_revision,
                             uint32_t epoch, uint32_t current_epoch,
                             bool ota_active, bool wifi_connected);

// Returns nullptr on success. On error, state may be partially modified;
// the caller must discard it and invalidate the affected cached entity.
const char* ha_live_apply_state(ArduinoJson::JsonDocument& state,
                               ArduinoJson::JsonObjectConst event,
                               const char* entity);
bool ha_live_state_available(ArduinoJson::JsonVariantConst state);
// Extracts path from an available entity snapshot.
HaLiveRead ha_live_extract(const char* snapshot, const char* path, char* value, size_t size);

struct HaLiveMessage {
    HaLiveMessage(char* buffer, size_t limit) : data(buffer), capacity(limit) {}
    char* data;
    size_t capacity; // Payload limit; data must provide capacity + 1 bytes for the NUL.
    size_t size = 0;
    bool fragmented = false;
    const char* append(const void* bytes, size_t length, bool start, bool more);
};
