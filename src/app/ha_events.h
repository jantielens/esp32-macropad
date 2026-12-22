#pragma once

#include "board_config.h"

#if HAS_HOME_ASSISTANT && (HAS_DISPLAY || HAS_BUTTON)
#include <stddef.h>
#include <stdint.h>
#include <string.h>

constexpr size_t HA_EVENT_NAME_MAX = 63;
constexpr size_t HA_EVENT_DATA_MAX = 127;
constexpr size_t HA_EVENT_TYPE_COUNT = 20;
constexpr size_t HA_EVENT_JSON_BUDGET = 8192;

inline const char* const* ha_event_types() {
    static const char* const types[HA_EVENT_TYPE_COUNT] = {
        "event_01", "event_02", "event_03", "event_04", "event_05",
        "event_06", "event_07", "event_08", "event_09", "event_10",
        "event_11", "event_12", "event_13", "event_14", "event_15",
        "event_16", "event_17", "event_18", "event_19", "event_20"
    };
    return types;
}

struct HaEventRequest {
    char name[HA_EVENT_NAME_MAX + 1]{};
    char data[HA_EVENT_DATA_MAX + 1]{};
    uint32_t ota_epoch = 0;
    bool entity = false;
};

inline bool ha_event_deliverable(const HaEventRequest& event, uint32_t epoch, bool ota_active) {
    return !ota_active && event.ota_epoch == epoch;
}

// The owner provides synchronization. A queue belongs to exactly one connection.
class HaEventQueue {
public:
    static constexpr size_t capacity = 3;
    bool push(bool entity, const char* name, const char* data, uint32_t epoch) {
        if (count_ == capacity || !name || !name[0] || strlen(name) > HA_EVENT_NAME_MAX ||
            !data || strlen(data) > HA_EVENT_DATA_MAX) return false;
        HaEventRequest& item = items_[(head_ + count_) % capacity];
        strcpy(item.name, name);
        strcpy(item.data, data);
        item.ota_epoch = epoch;
        item.entity = entity;
        ++count_;
        return true;
    }
    bool pop(HaEventRequest& item) {
        if (!count_) return false;
        item = items_[head_];
        head_ = (head_ + 1) % capacity;
        --count_;
        return true;
    }
private:
    HaEventRequest items_[capacity]{};
    size_t head_ = 0;
    size_t count_ = 0;
};
#endif
