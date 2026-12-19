#include "component_registry.h"

#if HAS_IMAGE_LIBRARY

#include "image_library.h"
#include "image_library_config.h"
#include "storage.h"
#include "web_portal_json.h"

#include <freertos/portmacro.h>

namespace {

portMUX_TYPE s_image_mutation_lock = portMUX_INITIALIZER_UNLOCKED;
bool s_image_mutation_active = false;

bool image_mutation_begin() {
    if (!storage_mutation_begin()) return false;
    portENTER_CRITICAL(&s_image_mutation_lock);
    const bool available = !s_image_mutation_active;
    if (available) s_image_mutation_active = true;
    portEXIT_CRITICAL(&s_image_mutation_lock);
    if (!available) storage_mutation_finish();
    return available;
}

void image_mutation_end() {
    portENTER_CRITICAL(&s_image_mutation_lock);
    s_image_mutation_active = false;
    portEXIT_CRITICAL(&s_image_mutation_lock);
    storage_mutation_finish();
}

void image_library_get_config(AsyncWebServerRequest* request) {
    ImageLibraryConfig config;
    if (!image_library_config_get(&config)) {
        web_portal_send_json_error(request, 503, "Image library configuration unavailable");
        return;
    }
    auto doc = make_psram_json_doc(256);
    (*doc)["directory"] = config.directory;
    (*doc)["interval_seconds"] = config.interval_seconds;
    web_portal_send_json_sized(request, doc);
}

void image_library_save_config(AsyncWebServerRequest* request, uint8_t* data,
                               size_t len, size_t index, size_t total) {
    component_handle_save_body(request, data, len, index, total, image_library_config_save_raw, 512);
}

} // namespace

bool image_library_mutation_begin() { return image_mutation_begin(); }
void image_library_mutation_end() { image_mutation_end(); }

static ComponentDef image_library_component = {
    .id = "image-library",
    .category = "display",
    .display_name = "Image Library",
    .nav_order = 40,
    .get_config = image_library_get_config,
    .save_config = nullptr,
    .save_config_body = image_library_save_config,
    .delete_config = nullptr,
    .custom_actions = nullptr,
    .num_custom_actions = 0,
    .fragment_id = "image-library",
};
REGISTER_COMPONENT(image_library);

#endif // HAS_IMAGE_LIBRARY
