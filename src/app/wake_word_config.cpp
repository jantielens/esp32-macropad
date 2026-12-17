#include "wake_word_config.h"

#if HAS_WAKE_WORD

#include "action_dispatch.h"
#include "action_list.h"
#include "action_parse.h"
#include "action_registry.h"
#include "action_storage.h"
#include "action_validate.h"
#include "config_psram.h"
#include "json_key_validation.h"
#include "log_manager.h"
#include "main_loop_bridge.h"
#include "pad_config.h"
#include "psram_json_allocator.h"
#include "storage.h"
#include "wake_word.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr const char* kConfigPath = "/config/wake_word.json";
constexpr size_t kJsonCapacity = 4096;
constexpr uint32_t kSaveTimeoutMs = 5000;

struct WakeWordConfig {
    bool enabled;
    char model[24];
    ButtonAction actions[WAKE_WORD_MAX_ACTIONS];
    uint8_t action_count;
};

WakeWordConfig* s_config = nullptr;
ActionStorage s_storage = {};
SemaphoreHandle_t s_lock = nullptr;
bool s_config_valid = false;
bool s_config_reset = false;

struct SaveRequest {
    const uint8_t* json;
    size_t len;
};

void apply_defaults(WakeWordConfig* config) {
    if (!config) return;
    memset(config, 0, sizeof(*config));
    strlcpy(config->model, wake_word_default_model_id(), sizeof(config->model));
}

bool parse_document(JsonDocument& doc, WakeWordConfig& config, ActionStorage& storage, bool validate_bindings) {
    if (!doc["action_format_version"].is<int>() || doc["action_format_version"].as<int>() != 1) return false;
    if (!doc["enabled"].is<bool>()) return false;
    const char* model = doc["model"] | "";
    if (!wake_word_model_known(model)) {
        LOGW("WakeWord", "Unknown wake word model");
        return false;
    }
    JsonArray actions = doc["actions"].as<JsonArray>();
    if (actions.isNull() || actions.size() > WAKE_WORD_MAX_ACTIONS) {
        LOGW("WakeWord", "Invalid wake word action list");
        return false;
    }
    config.enabled = doc["enabled"].as<bool>();
    strlcpy(config.model, model, sizeof(config.model));
    ActionStorageScope scope(&storage);
    for (JsonVariant value : actions) {
        if (!value.is<JsonObject>()) return false;
        JsonObject action = value.as<JsonObject>();
        const char* error = validate_bindings ? action_validate_json(action)
                                              : action_operation_validate_json(action, false);
        const char* operation = action["op"] | "";
        if (!error && (action.containsKey("type") || !operation[0])) error = "legacy action is not supported";
        if (error) {
            LOGW("WakeWord", "Invalid wake word action: %s", error);
            return false;
        }
        action_parse(action, config.actions[config.action_count]);
        if (storage.failed || !config.actions[config.action_count].type[0]) {
            LOGW("WakeWord", "Cannot parse wake word action");
            return false;
        }
        ++config.action_count;
    }
    return true;
}

bool load_from_storage() {
    s_config_reset = false;
    apply_defaults(s_config);
    if (!Storage.exists(kConfigPath)) return true;
    File file = Storage.open(kConfigPath, "r");
    if (!file) return false;
    if (file.size() == 0 || file.size() > kJsonCapacity) {
        file.close();
        return false;
    }
    if (json_stream_scan_keys(file) != JsonKeyScanResult::Valid) {
        file.close();
        return false;
    }
    BasicJsonDocument<PsramJsonAllocator> doc(kJsonCapacity);
    const DeserializationError error = deserializeJson(doc, file);
    file.close();
    if (error || doc.overflowed()) {
        LOGW("WakeWord", "Wake word JSON parse error: %s", error.c_str());
        return false;
    }
    ActionStorage storage = {};
    if (!parse_document(doc, *s_config, storage, false)) {
        const bool allocation_failed = storage.failed;
        action_storage_clear(storage);
        apply_defaults(s_config);
        if (allocation_failed) return false;
        s_config_reset = true;
        LOGW("WakeWord", "Unsupported wake word config cleared in memory; save to replace stored config");
        return true;
    }
    action_storage_move(s_storage, storage);
    LOGI("WakeWord", "Loaded wake word config (enabled=%d, %u action(s))", s_config->enabled, s_config->action_count);
    return true;
}

bool save_raw_on_main(const uint8_t* json, size_t len) {
    if (!json || !len || len > kJsonCapacity || !s_lock || !s_config) return false;
    if (!json_keys_valid(json, len)) return false;
    BasicJsonDocument<PsramJsonAllocator> doc(kJsonCapacity);
    const DeserializationError error = deserializeJson(doc, json, len);
    if (error || doc.overflowed()) {
        LOGW("WakeWord", "Invalid wake word JSON: %s", error.c_str());
        return false;
    }
    auto* replacement = static_cast<WakeWordConfig*>(config_psram_alloc(sizeof(WakeWordConfig), "wake_word_save"));
    if (!replacement) return false;
    apply_defaults(replacement);
    ActionStorage storage = {};
    if (!parse_document(doc, *replacement, storage, true)) {
        action_storage_clear(storage);
        free(replacement);
        return false;
    }
    // Write outside the lock: SD I/O can be slow and the detector reads the config.
    const bool saved = storage_write_atomic(kConfigPath, json, len);
    if (saved && xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        // A deliberate save becomes the runtime state too.
        wake_word_set_enabled(replacement->enabled);
        action_storage_clear(s_storage);
        *s_config = *replacement;
        action_storage_move(s_storage, storage);
        s_config_valid = true;
        s_config_reset = false;
        xSemaphoreGive(s_lock);
    }
    action_storage_clear(storage);
    free(replacement);
    if (!saved) {
        LOGW("WakeWord", "Failed to write wake word config");
        return false;
    }
    storage_publish_usage(false);
    return true;
}

void cleanup_save_request(const void* opaque) {
    free(const_cast<uint8_t*>(static_cast<const SaveRequest*>(opaque)->json));
}

void save_on_main(const void* opaque, bool* ok, char* message, size_t message_len) {
    const SaveRequest* request = static_cast<const SaveRequest*>(opaque);
    if (!request || !save_raw_on_main(request->json, request->len)) {
        strlcpy(message, "wake word settings could not be saved", message_len);
        return;
    }
    *ok = true;
}

} // namespace

void wake_word_config_init() {
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    s_config = static_cast<WakeWordConfig*>(config_psram_alloc(sizeof(WakeWordConfig), "wake_word_config"));
    if (!s_config) return;
    storage_mount();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_config_valid = load_from_storage();
    xSemaphoreGive(s_lock);
}

bool wake_word_config_enabled() {
    if (!s_config || !s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return false;
    const bool enabled = s_config_valid && s_config->enabled;
    xSemaphoreGive(s_lock);
    return enabled;
}

bool wake_word_config_model(char* out, size_t out_len) {
    if (!out || !out_len || !s_config || !s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return false;
    strlcpy(out, s_config->model, out_len);
    xSemaphoreGive(s_lock);
    return true;
}

bool wake_word_config_to_json(JsonObject root) {
    if (!s_config || !s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return false;
    if (!s_config_valid) {
        xSemaphoreGive(s_lock);
        return false;
    }
    root["action_format_version"] = 1;
    root["enabled"] = s_config->enabled;
    root["model"] = s_config->model;
    JsonArray actions = root.createNestedArray("actions");
    for (uint8_t index = 0; index < s_config->action_count && index < WAKE_WORD_MAX_ACTIONS; ++index) {
        JsonObject action = actions.createNestedObject();
        action_to_json(s_config->actions[index], action);
    }
    if (s_config_reset) root["config_reset"] = true;
    xSemaphoreGive(s_lock);
    return true;
}

bool wake_word_config_save_raw(const uint8_t* json, size_t len) {
    if (!json || !len || len > kJsonCapacity) return false;
    auto* owned = static_cast<uint8_t*>(config_psram_alloc(len, "wake_word_request"));
    if (!owned) return false;
    memcpy(owned, json, len);
    const SaveRequest request = {.json = owned, .len = len};
    if (loop_bridge_is_consumer()) {
        // The bridge rejects its own consumer; the loop task can save directly.
        const bool direct = save_raw_on_main(owned, len);
        free(owned);
        return direct;
    }
    bool saved = false;
    char message[64] = {};
    const LoopBridgeResult result = loop_bridge_dispatch(save_on_main, &request, sizeof(request), kSaveTimeoutMs,
                                &saved, message, sizeof(message), cleanup_save_request);
    if (result != LOOP_BRIDGE_TIMEOUT) free(owned);
    return result == LOOP_BRIDGE_OK && saved;
}

bool wake_word_config_set_enabled(bool enabled) {
    BasicJsonDocument<PsramJsonAllocator> doc(kJsonCapacity);
    JsonObject root = doc.to<JsonObject>();
    if (!wake_word_config_to_json(root)) return false;
    root.remove("config_reset");
    root["enabled"] = enabled;
    const size_t length = measureJson(doc);
    if (!length || length > kJsonCapacity) return false;
    auto* buffer = static_cast<uint8_t*>(config_psram_alloc(length + 1, "wake_word_enable"));
    if (!buffer) return false;
    serializeJson(doc, buffer, length + 1);
    const bool saved = wake_word_config_save_raw(buffer, length);
    free(buffer);
    return saved;
}

void wake_word_config_dispatch() {
    if (!s_config || !s_lock) return;
    auto* snapshot = static_cast<WakeWordConfig*>(config_psram_alloc(sizeof(WakeWordConfig), "wake_word_dispatch"));
    if (!snapshot) return;
    ActionStorage storage = {};
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        free(snapshot);
        return;
    }
    const uint8_t count = s_config_valid ? s_config->action_count : 0;
    const bool copied = action_storage_copy_actions(storage, snapshot->actions, s_config->actions, count);
    xSemaphoreGive(s_lock);
    if (!copied) LOGE("WakeWord", "Failed to copy wake word actions");
    else if (count) action_list_dispatch(snapshot->actions, count, "Wake word");
    action_storage_clear(storage);
    free(snapshot);
}

#endif // HAS_WAKE_WORD
