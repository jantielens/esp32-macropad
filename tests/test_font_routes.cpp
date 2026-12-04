#include "font_store.h"
extern "C" unsigned long millis() { return 0; }
size_t heap_caps_get_free_size(uint32_t) { return 8192; }
size_t heap_caps_get_largest_free_block(uint32_t) { return 4096; }
#include "web_portal_fonts.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <esp_heap_caps.h>
#include "../src/app/button_defaults.h"
#include "../src/app/pad_layout.h"
#include "../src/app/named_colors.h"

bool psramFound() { return true; }
void* config_psram_alloc(size_t size, const char*) { return calloc(1, size); }
void pad_config_rebuild_all_caches() {}

FakeFontStorage LittleFS;
FakeFontStorage SD_MMC;
bool storage_mount() { return true; }
void storage_publish_usage(bool) {}
static bool defaults_write_fails = false;
bool storage_write_atomic(const char* path, const uint8_t* data, size_t length) {
    if (defaults_write_fails) return false;
    Storage.files[path] = std::vector<uint8_t>(data, data + length);
    return true;
}
bool ota_activity_is_active() { return false; }
uint32_t ota_activity_epoch() { return 0; }
static bool psram_available = true;
static bool palette_allocation_checks = false;
static bool palette_allocation_fails = false;
static size_t checked_allocation_count = 0;
static int allocation_fail_after = -1;
size_t heap_caps_get_total_size(uint32_t) { return psram_available ? 1024 * 1024 : 0; }
void* heap_caps_malloc(size_t size, uint32_t caps) {
    if (palette_allocation_checks) {
        assert(caps & MALLOC_CAP_SPIRAM);
        assert(!(caps & MALLOC_CAP_INTERNAL));
        ++checked_allocation_count;
        if (palette_allocation_fails) return nullptr;
    }
    if (allocation_fail_after == 0) return nullptr;
    if (allocation_fail_after > 0) --allocation_fail_after;
    return malloc(size);
}
void heap_caps_free(void* pointer) { free(pointer); }
bool portal_auth_gate(AsyncWebServerRequest* request) {
    if (!request->authorized) request->send(401);
    return request->authorized;
}
static uint8_t fixture[] = {
#include "fixtures/BebasNeue.inc"
};
static AsyncWebServerRequest upload_request(const char* name) {
    AsyncWebServerRequest request;
    request.parameters["name"].text = name;
    request.body_length = sizeof(fixture);
    return request;
}
int main() {
    lv_init();
    palette_allocation_checks = true;
    auto save_colors = [](const char* text) {
        return named_colors_save_raw(reinterpret_cast<const uint8_t*>(text), strlen(text));
    };
    char color[8];
    named_colors_init();
    assert(!named_color_get("media-bg", color, sizeof(color)));
    assert(save_colors("{\"media-bg\":\"#263238\",\"warning\":\"#EF4444\"}"));
    assert(named_color_get("media-bg", color, sizeof(color)) && strcmp(color, "#263238") == 0);
    assert(!named_color_get("media-bg", color, 7));
    named_colors_init();
    assert(named_color_get("warning", color, sizeof(color)) && strcmp(color, "#EF4444") == 0);
    assert(save_colors("{\"media-bg\":\"#123456\"}"));
    assert(named_color_get("media-bg", color, sizeof(color)) && strcmp(color, "#123456") == 0);
    assert(!named_color_get("warning", color, sizeof(color)));
    const auto palette_saved = Storage.files["/config/named_colors.json"];
    for (const char* invalid : {"[]", "{\"Bad Name\":\"#FFFFFF\"}", "{\"x\":\"[color:y]\"}",
                                "{\"x\":123}", "{\"x\":\"#FFF\"}"}) assert(!save_colors(invalid));
    defaults_write_fails = true;
    assert(!save_colors("{\"media-bg\":\"#FFFFFF\"}"));
    defaults_write_fails = false;
    palette_allocation_fails = true;
    assert(!save_colors("{\"media-bg\":\"#FFFFFF\"}"));
    palette_allocation_fails = false;
    assert(Storage.files["/config/named_colors.json"] == palette_saved);
    assert(named_color_get("media-bg", color, sizeof(color)) && strcmp(color, "#123456") == 0);
    assert(save_colors("{}"));
    assert(!named_color_get("media-bg", color, sizeof(color)));
    std::string full_palette = "{";
    for (size_t i = 0; i < NAMED_COLOR_MAX_COUNT; ++i) {
        if (i) full_palette += ',';
        full_palette += "\"color-" + std::to_string(i) + "\":\"#123456\"";
    }
    full_palette += '}';
    assert(save_colors(full_palette.c_str()));
    assert(named_color_get("color-31", color, sizeof(color)));
    full_palette.pop_back();
    full_palette += ",\"overflow\":\"#FFFFFF\"}";
    assert(!save_colors(full_palette.c_str()));
    assert(save_colors("{}"));
    palette_allocation_checks = false;
    JsonDocument overrides;
    assert(button_defaults_load_overrides(overrides));
    assert(overrides.is<JsonObject>() && overrides.size() == 0);
    button_defaults_init();
    assert(strcmp(button_defaults_get()->default_font, "@builtin") == 0);
    assert(button_defaults_get()->icon_position == ICON_POS_LEFT);
    auto save_defaults = [](const char* text) {
        return button_defaults_save_raw(reinterpret_cast<const uint8_t*>(text), strlen(text));
    };
    assert(button_defaults_get()->bg_opacity == 100);
    assert(save_defaults("{\"bg_opacity\":0}"));
    button_defaults_init();
    assert(button_defaults_get()->bg_opacity == 0);
    assert(save_defaults("{\"bg_opacity\":60}"));
    assert(button_defaults_get()->bg_opacity == 60);
    assert(!save_defaults("{\"bg_opacity\":101}"));
    assert(!save_defaults("{\"bg_opacity\":-1}"));
    assert(!save_defaults("{\"bg_opacity\":50.5}"));
    assert(!save_defaults("{\"bg_opacity\":\"50\"}"));
    assert(!save_defaults("{\"bg_color\":\"transparent\"}"));
    assert(button_defaults_get()->bg_opacity == 60);
    assert(save_defaults("{}"));
    assert(button_defaults_get()->bg_opacity == 100);
    assert(button_defaults_get()->icon_badge_padding == 0);
    assert(save_defaults("{\"icon_position\":\"above\"}"));
    button_defaults_init();
    assert(button_defaults_get()->icon_position == ICON_POS_ABOVE);
    assert(save_defaults("{}"));
    assert(button_defaults_get()->icon_position == ICON_POS_LEFT);
    assert(save_defaults("{\"icon_badge_padding\":12,\"icon_badge_color\":\"[health:color]\",\"icon_color\":\"[health:color]\"}"));
    button_defaults_init();
    assert(button_defaults_get()->icon_badge_padding == 12);
    assert(strcmp(button_defaults_get()->icon_badge_color, "[health:color]") == 0);
    assert(strcmp(button_defaults_get()->icon_color, "[health:color]") == 0);
    assert(!save_defaults("{\"icon_badge_padding\":65}"));
    assert(!save_defaults("{\"icon_badge_padding\":1.5}"));
    assert(!save_defaults("{\"icon_badge_color\":\"red\"}"));
    assert(!save_defaults("{\"icon_color\":\"red\"}"));
    const auto saved_defaults = Storage.files["/config/button_defaults.json"];
    assert(!save_defaults(R"({"icon_badge_padding":12,"icon_badge_padding\u0000x":65})"));
    defaults_write_fails = true;
    assert(!save_defaults("{\"icon_badge_padding\":1}"));
    defaults_write_fails = false;
    assert(Storage.files["/config/button_defaults.json"] == saved_defaults);
    assert(button_defaults_get()->icon_badge_padding == 12);
    Storage.short_read_path = "/config/button_defaults.json";
    assert(!button_defaults_load_overrides(overrides));
    assert(save_defaults("{\"icon_badge_padding\":7}"));
    assert(button_defaults_get()->icon_badge_padding == 7);
    Storage.short_read_path.clear();
    assert(save_defaults("{\"icon_badge_padding\":0,\"icon_badge_color\":\"auto\"}"));
    button_defaults_init();
    assert(button_defaults_get()->icon_badge_padding == 0);
    assert(strcmp(button_defaults_get()->icon_badge_color, "auto") == 0);
    assert(save_defaults("{\"default_font\":\"missing\",\"base_text_size\":30}"));
    assert(strcmp(button_defaults_get()->default_font, "missing") == 0);
    assert(button_defaults_get()->base_text_size == 30);
    assert(device_typography_get().base_size == 0);
    JsonDocument status;
    button_defaults_typography_status(status.to<JsonObject>());
    assert(status["reboot_required"].as<bool>());
    button_defaults_init();
    device_typography_init(button_defaults_get()->default_font, button_defaults_get()->base_text_size);
    assert(device_typography_get().base_size == 30);
    assert(pad_typography_font(&lv_font_montserrat_14) == pad_nearest_bitmap_font(14 * 30, pad_font_pixel_size(pad_get_scale_info().font_medium)));
    for (const char* invalid : {"{\"base_text_size\":-1}", "{\"base_text_size\":65536}",
                               "{\"base_text_size\":1.5}", "{\"base_text_size\":true}",
                               "{\"default_font\":\"../font\"}", "{\"default_font\":null}"})
        assert(!save_defaults(invalid));
    assert(button_defaults_get()->base_text_size == 30);
    assert(save_defaults("{}"));
    assert(button_defaults_get()->base_text_size == 0);
    assert(strcmp(button_defaults_get()->default_font, "@builtin") == 0);
    assert(device_typography_get().base_size == 30);
    device_typography_fonts().clear();
    device_typography_init("@builtin", 0);
    auto save_section = [](DefaultsSection section, const char* text) {
        return button_defaults_save_section(reinterpret_cast<const uint8_t*>(text), strlen(text), section);
    };
    assert(save_defaults(R"({"default_font":"custom","base_text_size":32,"bg_color":"#112233","default_pad_bg_color":"#445566","label_top_style":"font_size:24"})"));
    assert(save_section(DefaultsSection::Pad, R"({"button_spacing_px":12,"bg_color":"#000000","base_text_size":64})"));
    assert(strcmp(button_defaults_get()->bg_color, "#112233") == 0);
    assert(button_defaults_get()->base_text_size == 32);
    assert(button_defaults_get()->layout.spacing_px == 12);
    assert(strcmp(button_defaults_get()->default_pad_bg_color, "") == 0);
    assert(save_section(DefaultsSection::Button, "{}"));
    assert(strcmp(button_defaults_get()->bg_color, "") == 0);
    assert(strcmp(button_defaults_get()->label_top_style, "") == 0);
    assert(button_defaults_get()->layout.spacing_px == 12);
    assert(button_defaults_get()->base_text_size == 32);
    defaults_write_fails = true;
    assert(!save_section(DefaultsSection::Typography, R"({"base_text_size":40})"));
    defaults_write_fails = false;
    assert(button_defaults_get()->base_text_size == 32);
    assert(save_section(DefaultsSection::Typography, "{}"));
    assert(button_defaults_get()->base_text_size == 0);
    assert(strcmp(button_defaults_get()->default_font, "@builtin") == 0);
    assert(button_defaults_get()->layout.spacing_px == 12);
    Storage.short_read_path = "/config/button_defaults.json";
    assert(!save_section(DefaultsSection::Pad, "{}"));
    Storage.short_read_path.clear();
    assert(button_defaults_get()->layout.spacing_px == 12);
    palette_allocation_checks = true;
    const size_t previous_allocations = checked_allocation_count;
    assert(save_section(DefaultsSection::Pad, R"({"button_spacing_px":12})"));
    const size_t scoped_allocations = checked_allocation_count - previous_allocations;
    assert(scoped_allocations > 1);
    const auto scoped_saved_defaults = Storage.files["/config/button_defaults.json"];
    // Fail the first JSON pool, then the final serialized buffer.
    for (int fail_after : {0, static_cast<int>(scoped_allocations - 1)}) {
        allocation_fail_after = fail_after;
        assert(!save_section(DefaultsSection::Pad, R"({"button_spacing_px":12})"));
        allocation_fail_after = -1;
        assert(Storage.files["/config/button_defaults.json"] == scoped_saved_defaults);
        assert(button_defaults_get()->layout.spacing_px == 12);
    }
    palette_allocation_checks = false;
    const uint32_t initial_generation = font_store_generation();
    auto first = upload_request("first");
    auto second = upload_request("second");
    const size_t split = sizeof(fixture) / 2;
    handleFontUploadBody(&first, fixture, split, 0, sizeof(fixture));
    handleFontUploadBody(&second, fixture, sizeof(fixture), 0, sizeof(fixture));
    handleFontUploadComplete(&second);
    assert(second.response_code == 409 && second._tempObject == nullptr);
    handleFontUploadBody(&first, fixture + split, sizeof(fixture) - split, split, sizeof(fixture));
    assert(!Storage.exists("/fonts/first.ttf"));
    handleFontUploadComplete(&first);
    assert(first.response_code == 200 && first._tempObject == nullptr && Storage.exists("/fonts/first.ttf"));
    assert(font_store_generation() == initial_generation + 1);
    auto duplicate = upload_request("first");
    handleFontUploadBody(&duplicate, fixture, sizeof(fixture), 0, sizeof(fixture));
    handleFontUploadComplete(&duplicate);
    assert(duplicate.response_code == 409 && duplicate._tempObject == nullptr);
    assert(font_store_generation() == initial_generation + 1);
    first.disconnect();
    auto interrupted = upload_request("interrupted");
    handleFontUploadBody(&interrupted, fixture, split, 0, sizeof(fixture));
    interrupted.disconnect();
    assert(!interrupted._tempObject && !Storage.exists("/fonts/.upload.tmp"));
    auto incomplete = upload_request("incomplete");
    handleFontUploadBody(&incomplete, fixture, split, 0, sizeof(fixture));
    handleFontUploadComplete(&incomplete);
    assert(incomplete.response_code == 507 && !Storage.exists("/fonts/incomplete.ttf"));
    auto reordered = upload_request("reordered");
    handleFontUploadBody(&reordered, fixture, split, 0, sizeof(fixture));
    handleFontUploadBody(&reordered, fixture + split, sizeof(fixture) - split, split + 1, sizeof(fixture));
    handleFontUploadComplete(&reordered);
    assert(reordered.response_code == 400 && !Storage.exists("/fonts/.upload.tmp"));
    auto invalid = upload_request("invalid");
    uint8_t unsupported[] = {'O', 'T', 'T', 'O'};
    handleFontUploadBody(&invalid, unsupported, sizeof(unsupported), 0, sizeof(unsupported));
    handleFontUploadComplete(&invalid);
    assert(invalid.response_code == 400 && !Storage.exists("/fonts/invalid.ttf"));
    auto next = upload_request("different-name");
    handleFontUploadBody(&next, fixture, sizeof(fixture), 0, sizeof(fixture));
    handleFontUploadComplete(&next);
    assert(next.response_code == 200);
    AsyncWebServerRequest list;
    handleGetFonts(&list);
    JsonDocument fonts;
    assert(!deserializeJson(fonts, list.response_body));
    assert(fonts.size() == 2);
    assert(strcmp(fonts[0]["name"], "different-name") == 0 && strcmp(fonts[1]["name"], "first") == 0);
    auto unauthorized = upload_request("denied");
    unauthorized.authorized = false;
    handleFontUploadBody(&unauthorized, fixture, sizeof(fixture), 0, sizeof(fixture));
    handleFontUploadComplete(&unauthorized);
    assert(unauthorized.response_code == 401 && unauthorized._tempObject == nullptr);
    handleDeleteFont(&unauthorized);
    assert(unauthorized.response_code == 401);
    psram_available = false;
    auto unavailable = upload_request("unavailable");
    handleFontUploadBody(&unavailable, fixture, sizeof(fixture), 0, sizeof(fixture));
    handleFontUploadComplete(&unavailable);
    assert(unavailable.response_code == 503 && unavailable._tempObject == nullptr);
    handleGetFonts(&unavailable);
    assert(unavailable.response_code == 503);
    psram_available = true;
    auto remove = upload_request("first");
    handleDeleteFont(&remove);
    assert(remove.response_code == 200);
    assert(font_store_generation() == initial_generation + 3);
    handleDeleteFont(&remove);
    assert(remove.response_code == 404);
    assert(font_store_generation() == initial_generation + 3);
}