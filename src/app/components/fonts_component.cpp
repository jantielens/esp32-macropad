#include "component_registry.h"
#include "button_defaults.h"

static void typography_save_config(AsyncWebServerRequest* request, uint8_t* data,
                                   size_t len, size_t index, size_t total) {
    component_handle_save_body(request, data, len, index, total,
        [](const uint8_t* json, size_t size) {
            return button_defaults_save_section(json, size, DefaultsSection::Typography);
        });
}

static ComponentDef fonts_component = {
	"fonts", "display", "Fonts and typography", 40,
	button_defaults_get_config, nullptr, typography_save_config, nullptr, nullptr, 0,
	"fonts",
#if HAS_TTF_FONTS
	"/portal_fonts.js",
#else
	nullptr,
#endif
	nullptr
};
REGISTER_COMPONENT(fonts)
