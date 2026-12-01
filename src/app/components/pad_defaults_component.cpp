#include "component_registry.h"
#include "button_defaults.h"

static void pad_defaults_save_config(AsyncWebServerRequest* request, uint8_t* data,
                                     size_t len, size_t index, size_t total) {
    component_handle_save_body(request, data, len, index, total,
        [](const uint8_t* json, size_t size) {
            return button_defaults_save_section(json, size, DefaultsSection::Pad);
        });
}

static ComponentDef pad_defaults_component = {
    .id = "pad-defaults",
    .category = "pads",
    .display_name = "Pad defaults",
    .nav_order = 20,
    .get_config = button_defaults_get_config,
    .save_config = nullptr,
    .save_config_body = pad_defaults_save_config,
    .delete_config = nullptr,
    .custom_actions = nullptr,
    .num_custom_actions = 0,
    .fragment_id = "pad-defaults"
};

REGISTER_COMPONENT(pad_defaults);
