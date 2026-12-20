#include "board_config.h"
#if HAS_HA_LIVE
#include "ha_live_state.h"
#include "binding_value.h"
#include <string.h>

bool ha_live_valid_entity(const char* entity) {
    if (!entity || !entity[0] || strlen(entity) >= HA_LIVE_ENTITY_BYTES) return false;
    const char* dot = strchr(entity, '.');
    if (!dot || dot == entity || !dot[1] || strchr(dot + 1, '.')) return false;
    for (const char* p = entity; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.'))
            return false;
    return true;
}

HaLiveRead ha_live_extract(const char* snapshot, const char* path, char* value, size_t size) {
    const char* key = !path[0] || strcmp(path, ".") == 0 ? "state" : path;
    switch (binding_value_extract_json_result(snapshot, key, value, size)) {
    case BINDING_VALUE_EXTRACT_OK: return HaLiveRead::Ok;
    case BINDING_VALUE_EXTRACT_OVERFLOW: return HaLiveRead::Overflow;
    default: return HaLiveRead::Unavailable;
    }
}

void HaLiveEntry::reference(bool persisted, uint32_t now) {
    if (persisted) {
        saved = true;
        preview = false;
        preview_until = 0;
    } else if (!saved) {
        preview = true;
        preview_until = now + 60000;
    }
}

bool HaLiveEntry::expire(uint32_t now) {
    if (!entity[0] || saved ||
        (preview && int32_t(preview_until - now) > 0)) return false;
    entity[0] = '\0';
    snapshot[0] = '\0';
    preview_until = 0;
    preview = false;
    available = false;
    return true;
}

void HaLiveSubscriptions::reset() {
    for (auto& slot : slots) slot = {};
    pending = {};
    last_id = 0;
    pending_since = 0;
}

const char* HaLiveSubscriptions::next(const HaLiveEntry* entries, uint32_t now,
                                      HaLiveCommand& command) {
    command = {};
    if (pending.id)
        return uint32_t(now - pending_since) >= 15000 ? "HA subscription acknowledgement timeout" : nullptr;
    // Retire old ownership before adding, keeping server subscriptions bounded to 64.
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < HA_LIVE_MAX_ENTITIES; ++i) {
            auto& slot = slots[i];
            const auto& entry = entries[i];
            const bool current = entry.entity[0] && slot.generation == entry.generation;
            const bool remove = slot.id && !current;
            const bool add = !slot.id && entry.entity[0];
            if (!(pass == 0 ? remove : add)) continue;
            if (last_id == INT32_MAX) return "HA request ID space exhausted";
            command = {++last_id, remove ? slot.id : 0, i};
            pending = command;
            pending_since = now;
            if (add) slot = {command.id, entry.generation, false};
            return nullptr;
        }
    }
    return nullptr;
}

bool HaLiveSubscriptions::awaiting(uint32_t id) const {
    return id && pending.id == id;
}

bool HaLiveSubscriptions::issued(uint32_t id) const {
    return id && id <= last_id;
}

void HaLiveSubscriptions::acknowledge() {
    if (!pending.id) return;
    auto& slot = slots[pending.slot];
    if (pending.subscription) slot = {};
    else slot.acknowledged = true;
    pending = {};
}

const char* HaLiveSubscriptions::result(ArduinoJson::JsonObjectConst message, bool& terminal) {
    terminal = true;
    const uint32_t id = message["id"].is<uint32_t>() ? message["id"].as<uint32_t>() : 0;
    if (!issued(id) || !message["success"].is<bool>()) return "HA invalid subscription result";
    if (!awaiting(id)) return nullptr;
    if (!message["success"].as<bool>()) {
        const char* code = message["error"]["code"] | "";
        if (!pending.subscription || strcmp(code, "not_found")) {
            terminal = !ha_live_retryable_result(code);
            return "HA subscription command rejected";
        }
    }
    acknowledge();
    return nullptr;
}

size_t HaLiveSubscriptions::event_slot(uint32_t id, const HaLiveEntry* entries) const {
    if (!id) return HA_LIVE_MAX_ENTITIES;
    for (size_t i = 0; i < HA_LIVE_MAX_ENTITIES; ++i) {
        const auto& slot = slots[i];
        if (slot.id == id && slot.acknowledged && entries[i].entity[0] &&
            slot.generation == entries[i].generation &&
            !(pending.subscription == id)) return i;
    }
    return HA_LIVE_MAX_ENTITIES;
}

bool ha_live_retryable_result(const char* code) {
    return !strcmp(code, "timeout") || !strcmp(code, "home_assistant_error") ||
           !strcmp(code, "unknown_error");
}

bool ha_live_context_current(uint32_t revision, uint32_t current_revision,
                             uint32_t epoch, uint32_t current_epoch,
                             bool ota_active, bool wifi_connected) {
    return revision == current_revision && epoch == current_epoch &&
           !ota_active && wifi_connected;
}

const char* HaLiveMessage::append(const void* bytes, size_t length, bool start, bool more) {
    if (start) {
        if (fragmented) return "HA overlapping fragments";
        size = 0;
    } else if (!fragmented) return "HA unexpected fragment";
    if (length > capacity - size) return "HA message exceeds 15 KiB";
    if (length) memcpy(data + size, bytes, length);
    size += length;
    data[size] = '\0';
    fragmented = more;
    return nullptr;
}

bool ha_live_state_available(ArduinoJson::JsonVariantConst state) {
    const char* value = state["state"] | "";
    return value[0] && strcmp(value, "unknown") && strcmp(value, "unavailable");
}

const char* ha_live_apply_state(ArduinoJson::JsonDocument& state,
                               ArduinoJson::JsonObjectConst event,
                               const char* entity) {
    for (auto removed : event["r"].as<ArduinoJson::JsonArrayConst>()) {
        if (removed == entity) { state.clear(); return nullptr; }
    }
    auto added = event["a"][entity];
    if (!added.isUnbound()) {
        if (!added["s"].is<const char*>() || !added["a"].is<ArduinoJson::JsonObjectConst>())
            return "invalid HA entity snapshot";
        state.clear();
        state["entity_id"] = entity;
        state["state"] = added["s"];
        state["attributes"] = added["a"];
        state["context"] = added["c"];
        state["last_changed"] = added["lc"];
        state["last_updated"] = added["lu"];
    }
    auto changed = event["c"][entity];
    if (!changed.isUnbound()) {
        if (!state["state"].is<const char*>()) return "HA delta without initial state";
        auto plus = changed["+"];
        if (!plus["s"].isUnbound()) {
            if (!plus["s"].is<const char*>()) return "invalid HA state delta";
            state["state"] = plus["s"];
        }
        if (!plus["a"].isUnbound()) {
            if (!plus["a"].is<ArduinoJson::JsonObjectConst>()) return "invalid HA attribute delta";
            for (ArduinoJson::JsonPairConst pair : plus["a"].as<ArduinoJson::JsonObjectConst>())
                state["attributes"][pair.key()] = pair.value();
        }
        if (!plus["c"].isUnbound()) state["context"] = plus["c"];
        if (!plus["lc"].isUnbound()) state["last_changed"] = plus["lc"];
        if (!plus["lu"].isUnbound()) state["last_updated"] = plus["lu"];
        auto minus = changed["-"]["a"];
        if (!minus.isUnbound()) {
            if (!minus.is<ArduinoJson::JsonArrayConst>()) return "invalid HA attribute removals";
            for (auto key : minus.as<ArduinoJson::JsonArrayConst>()) {
                if (!key.is<const char*>()) return "invalid HA attribute removal key";
                state["attributes"].remove(key.as<const char*>());
            }
        }
    }
    if (state.overflowed()) return "HA JSON allocation budget exceeded";
    const auto value = state["state"];
    if (value.is<const char*>() &&
        strlen(value.as<const char*>()) != value.as<ArduinoJson::JsonString>().size())
        return "HA state contains embedded NUL";
    return nullptr;
}
#endif
