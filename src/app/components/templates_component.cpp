#include "component_registry.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

static ComponentDef templates_component = {
    .id = "templates",
    .category = "pads",
    .display_name = "Widget Templates",
    .nav_order = 45,
    .get_config = nullptr,
    .save_config = nullptr,
    .save_config_body = nullptr,
    .delete_config = nullptr,
    .custom_actions = nullptr,
    .num_custom_actions = 0,
    .fragment_id = "templates",
    .portal_script = "/portal_templates.js",
};
REGISTER_COMPONENT(templates)

#endif
