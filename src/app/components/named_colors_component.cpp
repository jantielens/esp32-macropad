#include "component_registry.h"
#include "bounded_psram_json_allocator.h"
#include "named_colors.h"
#include "web_portal_json.h"

namespace {
struct NamedColorsResponse {
    BoundedPsramJsonAllocator allocator{NAMED_COLOR_JSON_BUDGET};
    JsonDocument document{&allocator};
};

void named_colors_get_config(AsyncWebServerRequest* request) {
    auto response = std::make_shared<NamedColorsResponse>();
    if (!named_colors_load(response->document)) {
        web_portal_send_json_error(request, 500, "Failed to load named colors");
        return;
    }
    request->send(request->beginChunkedResponse("application/json",
        [response](uint8_t* buffer, size_t maximum, size_t index) -> size_t {
            const size_t total = measureJson(response->document);
            if (index >= total) return 0;
            const size_t count = maximum < total - index ? maximum : total - index;
            ChunkPrint output(buffer, index, count);
            serializeJson(response->document, output);
            return count;
        }));
}

void named_colors_save_config(AsyncWebServerRequest* request, uint8_t* data,
                              size_t length, size_t index, size_t total) {
    component_handle_save_body(request, data, length, index, total, named_colors_save_raw, 4096,
        "{\"success\":false,\"error\":\"Palette save failed: use up to 32 names (1-24 lowercase letters, digits, _ or -) with #RRGGBB values; PSRAM and writable storage are required\"}",
        500, [](size_t size) { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); },
        heap_caps_free);
}

ComponentDef named_colors_component = {
    "named-colors", "pads", "Named colors", 25,
    named_colors_get_config, nullptr, named_colors_save_config, nullptr, nullptr, 0,
    "named-colors", nullptr, nullptr,
};
REGISTER_COMPONENT(named_colors);
}
