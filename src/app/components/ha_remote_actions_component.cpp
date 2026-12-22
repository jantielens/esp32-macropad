#include "component_registry.h"
#include "ha_remote_actions.h"
#include "web_portal_json.h"

static void ha_remote_actions_get_config(AsyncWebServerRequest* request) {
    auto doc = make_psram_json_doc(12288);
    (*doc)["action_format_version"] = 1;
    JsonArray buttons = doc->createNestedArray("buttons");
    bool reset = false;
    if (!ha_remote_actions_to_json(buttons, &reset) || doc->overflowed()) {
        web_portal_send_json_error(request, 409, "Home Assistant actions unavailable; check the device log");
        return;
    }
    (*doc)["config_reset"] = reset;
    web_portal_send_json_chunked(request, doc);
}

static void ha_remote_actions_save_config(AsyncWebServerRequest* request, uint8_t* data,
                                          size_t len, size_t index, size_t total) {
    component_handle_save_body(request, data, len, index, total, ha_remote_actions_save_raw, 12288);
}

static ComponentDef ha_remote_actions_component = {
    .id = "ha-remote-actions",
    .category = "actions",
    .display_name = "Home Assistant Actions",
    .nav_order = 25,
    .get_config = ha_remote_actions_get_config,
    .save_config = nullptr,
    .save_config_body = ha_remote_actions_save_config,
    .delete_config = nullptr,
    .custom_actions = nullptr,
    .num_custom_actions = 0,
    .fragment_id = "ha-remote-actions"
};

REGISTER_COMPONENT(ha_remote_actions);
