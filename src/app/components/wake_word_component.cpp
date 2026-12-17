// Wake word component — settings, actions, and detector status

#include "component_registry.h"
#include "board_config.h"
#include "wake_word.h"
#include "wake_word_config.h"
#include "web_portal_cors.h"
#include "web_portal_json.h"

#include <ArduinoJson.h>

static void wake_word_get_config(AsyncWebServerRequest *request) {
    auto doc = make_psram_json_doc(4096);
    JsonObject root = doc->to<JsonObject>();
    if (!wake_word_config_to_json(root)) {
        web_portal_send_json_error(request, 503, "Wake word configuration unavailable; saved settings are protected");
        return;
    }
    JsonArray models = root.createNestedArray("models");
    for (size_t i = 0; i < wake_word_model_count(); ++i) {
        const WakeWordModelInfo info = wake_word_model_at(i);
        JsonObject model = models.createNestedObject();
        model["id"] = info.id;
        model["phrase"] = info.phrase;
    }
    const WakeWordStatus status = wake_word_status();
    JsonObject state = root.createNestedObject("status");
    state["state"] = status.state;
    state["enabled"] = status.enabled;
    state["detections"] = status.detections;
    state["last_probability"] = status.last_probability;
    state["inference_us"] = status.inference_us;
    if (status.detections) state["last_detection_age_ms"] = status.last_detection_age_ms;
    web_portal_send_json_chunked(request, doc);
}

static void wake_word_save_config(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
    component_handle_save_body(request, data, len, index, total, wake_word_config_save_raw);
}

static ComponentDef wake_word_component = {
    .id = "wake-word",
    .category = "actions",
    .display_name = "Wake word",
    .nav_order = 35,
    .get_config = wake_word_get_config,
    .save_config = nullptr,
    .save_config_body = wake_word_save_config,
    .delete_config = nullptr,
    .custom_actions = nullptr,
    .num_custom_actions = 0,
    .fragment_id = "wake-word"
};

REGISTER_COMPONENT(wake_word);
