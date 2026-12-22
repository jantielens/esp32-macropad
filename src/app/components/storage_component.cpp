#include "component_registry.h"

#include "board_config.h"

#if HAS_STORAGE_BROWSER

#include "storage_browser.h"
#include "web_portal_json.h"

namespace {
void storage_status_get(AsyncWebServerRequest* request) {
    auto doc = make_psram_json_doc(384);
    storage_browser_status_to_json(doc->to<JsonObject>());
    web_portal_send_json_sized(request, doc);
}

const ComponentAction storage_actions[] = {
    {"status", HTTP_GET, storage_status_get, nullptr},
};
} // namespace

static ComponentDef storage_component = {
    .id = "storage",
    .category = "device",
    .display_name = "Storage",
    .nav_order = 30,
    .get_config = nullptr,
    .save_config = nullptr,
    .save_config_body = nullptr,
    .delete_config = nullptr,
    .custom_actions = storage_actions,
    .num_custom_actions = sizeof(storage_actions) / sizeof(storage_actions[0]),
    .fragment_id = "storage",
};
REGISTER_COMPONENT(storage);
#endif // HAS_STORAGE_BROWSER