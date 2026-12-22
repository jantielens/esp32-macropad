#include "ha_remote_actions.h"

#if HAS_HOME_ASSISTANT && (HAS_DISPLAY || HAS_BUTTON)

#include "action_list.h"
#include "action_parse.h"
#include "action_registry.h"
#include "action_storage.h"
#include "action_validate.h"
#include "config_psram.h"
#include "json_key_validation.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "psram_json_allocator.h"
#include "storage.h"

#include <atomic>
#include <freertos/semphr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
constexpr const char* TAG = "HARemote";
constexpr const char* config_path = "/config/ha_remote_actions.json";
constexpr const char* backup_path = "/config/ha_remote_actions.json.bak";
constexpr size_t config_capacity = 12288;

struct RemoteActions {
    ButtonAction actions[MAX_BUTTON_ACTIONS];
    uint8_t count;
};

struct RemoteSlot {
    std::atomic<bool> busy{false};
    std::atomic<bool> pending{false};
    uint32_t epoch = 0;
};

RemoteActions* config = nullptr;
ActionStorage config_storage = {};
SemaphoreHandle_t config_lock = nullptr;
bool config_valid = false;
bool config_reset = false;
RemoteSlot slots[HA_REMOTE_ACTION_COUNT];

bool parse_config(JsonDocument& doc, RemoteActions* replacement, ActionStorage& storage,
                  bool loading, bool& reset) {
    if (!doc.is<JsonObject>() || !doc["action_format_version"].is<int>() ||
        doc["action_format_version"].as<int>() != 1 || !doc["buttons"].is<JsonArray>() ||
        doc["buttons"].size() != HA_REMOTE_ACTION_COUNT) {
        LOGW(TAG, "Invalid remote action configuration");
        return false;
    }
    ActionStorageScope scope(&storage);
    for (uint8_t index = 0; index < HA_REMOTE_ACTION_COUNT; ++index) {
        JsonVariant button = doc["buttons"][index];
        if (!button.is<JsonObject>() || !button["actions"].is<JsonArray>() ||
            button["actions"].size() > MAX_BUTTON_ACTIONS) {
            LOGW(TAG, "Invalid remote action %u list", index + 1);
            return false;
        }
        JsonArray actions = button["actions"].as<JsonArray>();
        bool unavailable = false;
        for (JsonVariant value : actions) {
            if (!value.is<JsonObject>()) {
                LOGW(TAG, "Remote action must be an object");
                return false;
            }
            JsonObject action = value.as<JsonObject>();
            const char* error = action_operation_validate_envelope(action);
            if (!error && loading && !action_operation_find(action["op"] | "")) {
                unavailable = true;
                continue;
            }
            if (!error) error = loading ? action_operation_validate_json(action, false)
                                        : action_validate_json(action);
            if (error) {
                LOGW(TAG, "Invalid remote action: %s", error);
                return false;
            }
        }
        if (unavailable) {
            reset = true;
            LOGW(TAG, "Remote action %u cleared in memory: unavailable operation; save to replace", index + 1);
            continue;
        }
        for (JsonObject action : actions) {
            RemoteActions& target = replacement[index];
            action_parse(action, target.actions[target.count]);
            if (storage.failed || !target.actions[target.count].type[0]) {
                LOGE(TAG, "Cannot allocate remote action arguments");
                return false;
            }
            ++target.count;
        }
    }
    return true;
}

void replace_config(const RemoteActions* replacement, ActionStorage& storage, bool reset) {
    action_storage_clear(config_storage);
    memcpy(config, replacement, HA_REMOTE_ACTION_COUNT * sizeof(RemoteActions));
    action_storage_move(config_storage, storage);
    config_valid = true;
    config_reset = reset;
}

void release_slot(void* data) {
    static_cast<RemoteSlot*>(data)->busy.store(false, std::memory_order_release);
}
} // namespace

void ha_remote_actions_init() {
    if (!config_lock) config_lock = xSemaphoreCreateMutex();
    if (!config_lock) {
        LOGE(TAG, "Cannot allocate configuration lock");
        return;
    }
    if (!config) config = static_cast<RemoteActions*>(
        config_psram_alloc(HA_REMOTE_ACTION_COUNT * sizeof(RemoteActions), "ha_remote_actions"));
    if (!config) return;
    if (!storage_mount()) {
        LOGE(TAG, "Cannot mount remote action storage");
        return;
    }
    auto* replacement = static_cast<RemoteActions*>(
        config_psram_alloc(HA_REMOTE_ACTION_COUNT * sizeof(RemoteActions), "ha_remote_load"));
    if (!replacement) return;
    ActionStorage storage = {};
    bool valid = true;
    bool reset = false;
    const char* load_path = config_path;
    if (!Storage.exists(config_path) && Storage.exists(backup_path)) {
        load_path = backup_path;
        LOGW(TAG, "Loading remote action backup after interrupted replacement");
    }
    if (Storage.exists(load_path)) {
        File file = Storage.open(load_path, "r");
        BasicJsonDocument<PsramJsonAllocator> doc(config_capacity);
        valid = file && file.size() && file.size() <= config_capacity &&
                json_stream_scan_keys(file) == JsonKeyScanResult::Valid &&
                !deserializeJson(doc, file) && !doc.overflowed() &&
                parse_config(doc, replacement, storage, true, reset);
        if (file) file.close();
    }
    if (xSemaphoreTake(config_lock, portMAX_DELAY) == pdTRUE) {
        if (valid) replace_config(replacement, storage, reset);
        else {
            config_valid = false;
            LOGE(TAG, "Remote action configuration unavailable; saved file left unchanged");
        }
        xSemaphoreGive(config_lock);
    } else {
        LOGE(TAG, "Cannot lock remote action configuration");
    }
    action_storage_clear(storage);
    free(replacement);
}

bool ha_remote_actions_to_json(JsonArray buttons, bool* reset) {
    if (!config || !config_lock || buttons.isNull()) return false;
    if (xSemaphoreTake(config_lock, portMAX_DELAY) != pdTRUE) return false;
    const bool valid = config_valid;
    if (valid) {
        if (reset) *reset = config_reset;
        for (uint8_t index = 0; index < HA_REMOTE_ACTION_COUNT; ++index) {
            JsonArray actions = buttons.createNestedObject().createNestedArray("actions");
            for (uint8_t action = 0; action < config[index].count; ++action)
                action_to_json(config[index].actions[action], actions.createNestedObject());
        }
    }
    xSemaphoreGive(config_lock);
    return valid;
}

bool ha_remote_actions_save_raw(const uint8_t* json, size_t len) {
    if (!config || !config_lock || !json || !len || len > config_capacity ||
        !json_keys_valid(json, len)) {
        LOGW(TAG, "Remote action save unavailable or invalid");
        return false;
    }
    BasicJsonDocument<PsramJsonAllocator> doc(config_capacity);
    if (deserializeJson(doc, json, len) || doc.overflowed()) {
        LOGW(TAG, "Cannot parse remote action configuration");
        return false;
    }
    auto* replacement = static_cast<RemoteActions*>(
        config_psram_alloc(HA_REMOTE_ACTION_COUNT * sizeof(RemoteActions), "ha_remote_save"));
    if (!replacement) return false;
    ActionStorage storage = {};
    bool reset = false;
    bool saved = false;
    if (parse_config(doc, replacement, storage, false, reset)) {
        if (xSemaphoreTake(config_lock, portMAX_DELAY) == pdTRUE) {
            const StorageReplaceResult result = storage_write_atomic_detailed(config_path, json, len);
            saved = result == StorageReplaceResult::Committed ||
                    result == StorageReplaceResult::CommittedCleanupPending;
            if (saved) replace_config(replacement, storage, false);
            xSemaphoreGive(config_lock);
        }
        if (!saved) LOGE(TAG, "Cannot save remote action configuration");
    }
    action_storage_clear(storage);
    free(replacement);
    if (saved) storage_publish_usage(false);
    return saved;
}

bool ha_remote_actions_request(uint8_t index) {
    const uint32_t epoch = ota_activity_epoch();
    if (index >= HA_REMOTE_ACTION_COUNT || ota_activity_is_active()) {
        LOGW(TAG, "Remote action rejected: invalid slot or OTA active");
        return false;
    }
    RemoteSlot& slot = slots[index];
    bool idle = false;
    if (!slot.busy.compare_exchange_strong(idle, true, std::memory_order_acq_rel)) {
        LOGW(TAG, "Remote action %u ignored: already running", index + 1);
        return false;
    }
    slot.epoch = epoch;
    slot.pending.store(true, std::memory_order_release);
    return true;
}

void ha_remote_actions_loop() {
    for (uint8_t index = 0; index < HA_REMOTE_ACTION_COUNT; ++index) {
        RemoteSlot& slot = slots[index];
        if (!slot.pending.exchange(false, std::memory_order_acq_rel)) continue;
        if (ota_activity_is_active() || slot.epoch != ota_activity_epoch()) {
            LOGW(TAG, "Remote action %u discarded after OTA started", index + 1);
            release_slot(&slot);
            continue;
        }
        auto* snapshot = static_cast<RemoteActions*>(
            config_psram_alloc(sizeof(RemoteActions), "ha_remote_dispatch"));
        ActionStorage storage = {};
        bool copied = false;
        if (snapshot && config && config_lock &&
            xSemaphoreTake(config_lock, portMAX_DELAY) == pdTRUE) {
            if (config_valid) {
                snapshot->count = config[index].count;
                copied = action_storage_copy_actions(storage, snapshot->actions, config[index].actions,
                                                      snapshot->count);
            }
            xSemaphoreGive(config_lock);
        }
        if (!copied) {
            LOGE(TAG, "Cannot snapshot remote action %u", index + 1);
            release_slot(&slot);
        } else if (!snapshot->count) {
            release_slot(&slot);
        } else {
            char label[ACTION_CONTINUATION_LABEL_MAX_LEN];
            snprintf(label, sizeof(label), "Remote action %u", index + 1);
            const ActionRunObserver observer = {&slot, nullptr, nullptr, release_slot};
            if (action_list_dispatch_observed(snapshot->actions, snapshot->count, label,
                    ACTION_CONTINUATION_OWNER_LOOP, false, nullptr, 0, observer) == ACTION_FAILED)
                LOGW(TAG, "%s failed", label);
        }
        action_storage_clear(storage);
        free(snapshot);
    }
}

#endif
