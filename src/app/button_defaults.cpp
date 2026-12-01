#include "button_defaults.h"

#if HAS_DISPLAY

#include "log_manager.h"
#include "fs_health.h"
#include "json_key_validation.h"
#include "pad_config.h"
#include "psram_json_allocator.h"
#include "bounded_psram_json_allocator.h"
#include "config_psram.h"
#include "pad_layout.h"
#include "font_store.h"

#include <ArduinoJson.h>
#include "storage.h"
#include <string.h>
#include <memory>

#define TAG "BtnDef"

static const char* BTN_DEFAULTS_PATH = "/config/button_defaults.json";

static ButtonDefaults* g_defaults = nullptr;
static const ButtonDefaults g_empty_defaults = {
    "", "", "", "", "", "", "", "", "", "", DEFAULT_ICON_POSITION, DEFAULT_ICON_BADGE_PADDING, "", "",
    {DEFAULT_BUTTON_SHADOW_ENABLED, DEFAULT_BUTTON_SHADOW_TYPE, DEFAULT_BUTTON_SHADOW_COLOR_MODE,
     DEFAULT_BUTTON_SHADOW_COLOR, DEFAULT_BUTTON_SHADOW_DARKEN_PCT,
     DEFAULT_BUTTON_SHADOW_OFFSET_X_PX, DEFAULT_BUTTON_SHADOW_OFFSET_Y_PX, DEFAULT_BUTTON_SHADOW_DROP_BLUR_PX},
    {DEFAULT_BUTTON_SPACING_PX, DEFAULT_PAD_INSET_TOP_PX, DEFAULT_PAD_INSET_RIGHT_PX,
        DEFAULT_PAD_INSET_BOTTOM_PX, DEFAULT_PAD_INSET_LEFT_PX, DEFAULT_PIXEL_SHIFT_DISTANCE}, "@builtin", 0, 100
};

static bool ensure_defaults() {
    if (!g_defaults) {
        g_defaults = static_cast<ButtonDefaults*>(config_psram_alloc(sizeof(ButtonDefaults), "button_defaults"));
        if (!g_defaults) return false;
        *g_defaults = g_empty_defaults;
    }
    return true;
}

// Forward declaration of parse helper from pad_config.cpp — we duplicate the
// minimal parsing logic here to stay self-contained.
static void parse_bindable(JsonVariant v, char* out, size_t out_len, const char* def, bool is_color = true) {
    if (v.isNull()) { strlcpy(out, def, out_len); return; }
    if (v.is<unsigned long>() || v.is<long>()) {
        if (is_color) {
            uint32_t val = (uint32_t)v.as<unsigned long>();
            snprintf(out, out_len, "#%06X", val & 0xFFFFFF);
        } else {
            long val = v.as<long>();
            snprintf(out, out_len, "%ld", val);
        }
        return;
    }
    if (v.is<const char*>()) {
        const char* s = v.as<const char*>();
        if (s && s[0]) { strlcpy(out, s, out_len); return; }
    }
    strlcpy(out, def, out_len);
}

bool button_defaults_load_overrides(JsonDocument& doc) {
    if (!Storage.exists(BTN_DEFAULTS_PATH)) {
        LOGD(TAG, "No pad and button defaults file, using empty defaults");
        doc.to<JsonObject>();
        return !doc.overflowed();
    }

    File f = Storage.open(BTN_DEFAULTS_PATH, "r");
    if (!f) {
        LOGW(TAG, "Failed to open pad and button defaults");
        return false;
    }

    size_t file_size = f.size();
    if (file_size == 0 || file_size > 4096) {
        LOGW(TAG, "Invalid pad and button defaults size: %u", (unsigned)file_size);
        f.close();
        return false;
    }

    if (json_stream_scan_keys(f) != JsonKeyScanResult::Valid) {
        LOGW(TAG, "Pad and button defaults contain an invalid JSON NUL or could not be read");
        f.close();
        return false;
    }
    DeserializationError err = deserializeJson(doc, f);
    f.close();

    if (err) {
        LOGE(TAG, "JSON parse error: %s", err.c_str());
        doc.clear();
        return false;
    }
    if (!doc.is<JsonObject>()) {
        LOGE(TAG, "Pad and button defaults must be a JSON object");
        return false;
    }
    return true;
}

static void parse_defaults(JsonDocument& doc, ButtonDefaults* d) {
    *d = g_empty_defaults;
    const char* font = doc["default_font"] | "@builtin";
    if (strcmp(font, "@builtin") == 0 || font_store_validate_name(font))
        strlcpy(d->default_font, font, sizeof(d->default_font));
    if (doc["base_text_size"].is<uint16_t>()) d->base_text_size = doc["base_text_size"].as<uint16_t>();

    parse_bindable(doc["bg_color"], d->bg_color, CONFIG_COLOR_MAX_LEN, "");
    d->bg_opacity = doc["bg_opacity"] | g_empty_defaults.bg_opacity;
    parse_bindable(doc["default_pad_bg_color"], d->default_pad_bg_color,
                   CONFIG_COLOR_MAX_LEN, "");
    parse_bindable(doc["fg_color"], d->fg_color, CONFIG_COLOR_MAX_LEN, "");
    if (doc["icon_badge_padding"].is<uint8_t>() &&
        doc["icon_badge_padding"].as<uint8_t>() <= MAX_ICON_BADGE_PADDING)
        d->icon_badge_padding = doc["icon_badge_padding"].as<uint8_t>();
    parse_bindable(doc["icon_badge_color"], d->icon_badge_color, CONFIG_COLOR_MAX_LEN, "");
    parse_bindable(doc["icon_color"], d->icon_color, CONFIG_COLOR_MAX_LEN, "");
    parse_bindable(doc["border_color"], d->border_color, CONFIG_COLOR_MAX_LEN, "");
    parse_bindable(doc["border_width"], d->border_width, CONFIG_BINDABLE_SHORT_LEN, "", false);
    parse_bindable(doc["corner_radius"], d->corner_radius, CONFIG_BINDABLE_SHORT_LEN, "", false);
    parse_bindable(doc["content_pad"], d->content_pad, CONFIG_BINDABLE_SHORT_LEN, "", false);
    d->shadow.enabled = doc["button_shadow_enabled"] | g_empty_defaults.shadow.enabled;
    const char* shadow_type = doc["button_shadow_type"] |
        (g_empty_defaults.shadow.type == BUTTON_SHADOW_TYPE_DROP ? "drop" : "opaque");
    d->shadow.type = strcmp(shadow_type, "drop") == 0
        ? BUTTON_SHADOW_TYPE_DROP : BUTTON_SHADOW_TYPE_OPAQUE;
    const char* shadow_color_mode = doc["button_shadow_color_mode"] |
        (g_empty_defaults.shadow.color_mode == BUTTON_SHADOW_COLOR_DARKEN_BACKGROUND ? "darken_background" : "fixed");
    d->shadow.color_mode = strcmp(shadow_color_mode, "darken_background") == 0
        ? BUTTON_SHADOW_COLOR_DARKEN_BACKGROUND : BUTTON_SHADOW_COLOR_FIXED;
    parse_bindable(doc["button_shadow_color"], d->shadow.color,
                   sizeof(d->shadow.color), DEFAULT_BUTTON_SHADOW_COLOR);
    d->shadow.darken_pct = constrain(doc["button_shadow_darken_pct"] | DEFAULT_BUTTON_SHADOW_DARKEN_PCT, 0, 100);
    d->shadow.offset_x_px = constrain(doc["button_shadow_offset_x_px"] | DEFAULT_BUTTON_SHADOW_OFFSET_X_PX, -64, 64);
    d->shadow.offset_y_px = constrain(doc["button_shadow_offset_y_px"] | DEFAULT_BUTTON_SHADOW_OFFSET_Y_PX, -64, 64);
    d->shadow.drop_blur_px = constrain(doc["button_shadow_drop_blur_px"] | DEFAULT_BUTTON_SHADOW_DROP_BLUR_PX, 0, 32);
    d->layout.spacing_px = constrain(doc["button_spacing_px"] | DEFAULT_BUTTON_SPACING_PX, 0, 64);
    d->layout.inset_top_px = constrain(doc["pad_inset_top_px"] | DEFAULT_PAD_INSET_TOP_PX, 0, 64);
    d->layout.inset_right_px = constrain(doc["pad_inset_right_px"] | DEFAULT_PAD_INSET_RIGHT_PX, 0, 64);
    d->layout.inset_bottom_px = constrain(doc["pad_inset_bottom_px"] | DEFAULT_PAD_INSET_BOTTOM_PX, 0, 64);
    d->layout.inset_left_px = constrain(doc["pad_inset_left_px"] | DEFAULT_PAD_INSET_LEFT_PX, 0, 64);
    d->layout.pixel_shift_distance_px = constrain(doc["pixel_shift_distance_px"] | DEFAULT_PIXEL_SHIFT_DISTANCE, 0, 8);
    strlcpy(d->label_top_style, doc["label_top_style"] | "", CONFIG_LABEL_STYLE_MAX_LEN);
    strlcpy(d->label_center_style, doc["label_center_style"] | "", CONFIG_LABEL_STYLE_MAX_LEN);
    strlcpy(d->label_bottom_style, doc["label_bottom_style"] | "", CONFIG_LABEL_STYLE_MAX_LEN);
    {
        const char* ip = doc["icon_position"] | "";
        uint8_t position = DEFAULT_ICON_POSITION;
        if (button_position_parse(ip, &position)) d->icon_position = position;
        else d->icon_position = DEFAULT_ICON_POSITION;
    }

}

static bool load_from_flash(ButtonDefaults* d) {
    *d = g_empty_defaults;
    BasicJsonDocument<PsramJsonAllocator> doc(2048);
    if (!button_defaults_load_overrides(doc)) return false;
    parse_defaults(doc, d);
    LOGI(TAG, "Loaded device pad and button defaults");
    return true;
}

void button_defaults_init() {
    if (!ensure_defaults()) return;
    load_from_flash(g_defaults);
}

const ButtonDefaults* button_defaults_get() {
    return ensure_defaults() ? g_defaults : &g_empty_defaults;
}

uint8_t button_defaults_get_pixel_shift_distance() {
    return button_defaults_get()->layout.pixel_shift_distance_px;
}

const char* button_defaults_validate(JsonObjectConst config) {
    if (config.containsKey("bg_opacity") &&
        (!config["bg_opacity"].is<uint8_t>() || config["bg_opacity"].as<uint8_t>() > 100))
        return "bg_opacity must be a whole percentage from 0 to 100";
    if (config.containsKey("bg_color")) {
        const char* color = config["bg_color"] | "";
        uint32_t rgb;
        if (!config["bg_color"].is<const char*>() || strlen(color) >= CONFIG_COLOR_MAX_LEN ||
            (color[0] && !parse_hex_color(color, &rgb) && !strchr(color, '[')))
            return "bg_color must be hex or a binding";
    }
    if (config.containsKey("icon_badge_padding") &&
        (!config["icon_badge_padding"].is<uint8_t>() ||
         config["icon_badge_padding"].as<uint8_t>() > MAX_ICON_BADGE_PADDING))
        return "icon_badge_padding must be a whole number from 0 to 64";
    for (const char* field : {"icon_badge_color", "icon_color"}) {
        if (!config.containsKey(field)) continue;
        const char* color = config[field] | "";
        uint32_t rgb;
        if (!config[field].is<const char*>() ||
            strlen(color) >= CONFIG_COLOR_MAX_LEN ||
            (color[0] && strcmp(color, "auto") != 0 && !parse_hex_color(color, &rgb) && !strchr(color, '[')))
            return strcmp(field, "icon_color") == 0
                ? "icon_color must be auto, hex or a binding (max 191 chars)"
                : "icon_badge_color must be auto, hex or a binding (max 191 chars)";
    }
    if (config.containsKey("default_font")) {
        if (!config["default_font"].is<const char*>()) return "default_font must be @builtin or an uploaded font ID";
        const char* name = config["default_font"].as<const char*>();
        if (strcmp(name, "@builtin") != 0 && !font_store_validate_name(name))
            return "default_font must be @builtin or an uploaded font ID";
    }
    if (config.containsKey("base_text_size") && !config["base_text_size"].is<uint16_t>())
        return "base_text_size must be 0 (Automatic) or an integer from 1 to 65535";
    return nullptr;
}

void button_defaults_typography_status(JsonObject status) {
    const DeviceTypography& active = device_typography_get();
    const ButtonDefaults* saved = button_defaults_get();
    const char* active_font = active.font_name[0] ? active.font_name : "@builtin";
    status["active_font"] = active_font;
    status["active_base_text_size"] = active.base_size;
    status["board_medium_size"] = pad_font_pixel_size(pad_get_scale_info().font_medium);
    status["ttf_supported"] = bool(HAS_TTF_FONTS);
    status["reboot_required"] = strcmp(active_font, saved->default_font) != 0 || active.base_size != saved->base_text_size;
}

static bool parse_validated_defaults(const uint8_t* json, size_t len, JsonDocument& document) {
    if (!json || len == 0 || len > 4096) return false;
    if (!json_keys_valid(json, len)) {
        LOGW(TAG, "Pad and button defaults JSON contains an invalid NUL");
        return false;
    }
    if (deserializeJson(document, json, len) || document.overflowed() || !document.is<JsonObject>()) {
        LOGW(TAG, "Invalid pad and button defaults JSON");
        return false;
    }
    const char* error = button_defaults_validate(document.as<JsonObjectConst>());
    if (error) {
        LOGW(TAG, "Invalid pad and button defaults: %s", error);
        return false;
    }
    return true;
}

static bool save_defaults_document(JsonDocument& document, const uint8_t* json, size_t len) {
    if (!ensure_defaults()) return false;

    auto* replacement = static_cast<ButtonDefaults*>(
        config_psram_alloc(sizeof(ButtonDefaults), "button_defaults_save"));
    if (!replacement) return false;
    parse_defaults(document, replacement);
    if (!storage_write_atomic(BTN_DEFAULTS_PATH, json, len)) {
        LOGE(TAG, "Failed to save pad and button defaults");
        free(replacement);
        return false;
    }

    *g_defaults = *replacement;
    free(replacement);
    storage_publish_usage(false);

    // Rebuild all pad caches so they pick up the new defaults
    pad_config_rebuild_all_caches();

    LOGI(TAG, "Saved (%u bytes)", (unsigned)len);
    return true;
}

bool button_defaults_save_raw(const uint8_t* json, size_t len) {
    const StorageMutationGuard guard;
    if (!guard) return false;
    BasicJsonDocument<PsramJsonAllocator> document(2048);
    if (!parse_validated_defaults(json, len, document)) return false;
    return save_defaults_document(document, json, len);
}

bool button_defaults_save_section(const uint8_t* json, size_t len, DefaultsSection section) {
    const StorageMutationGuard guard;
    if (!guard) return false;
    BoundedPsramJsonAllocator allocator(32 * 1024);
    JsonDocument incoming(&allocator);
    JsonDocument merged(&allocator);
    if (!parse_validated_defaults(json, len, incoming)) {
        LOGE(TAG, "Scoped defaults rejected: invalid settings or insufficient PSRAM");
        return false;
    }
    if (!button_defaults_load_overrides(merged)) {
        LOGE(TAG, "Scoped defaults load failed: storage or PSRAM unavailable");
        return false;
    }

    static const char* const pad_fields[] = {
        "default_pad_bg_color", "button_spacing_px", "pixel_shift_distance_px",
        "pad_inset_top_px", "pad_inset_right_px", "pad_inset_bottom_px", "pad_inset_left_px"
    };
    static const char* const button_fields[] = {
        "bg_color", "bg_opacity", "fg_color", "border_color", "border_width",
        "corner_radius", "content_pad", "icon_color", "icon_badge_color",
        "icon_badge_padding", "icon_position", "label_top_style", "label_center_style",
        "label_bottom_style", "button_shadow_enabled", "button_shadow_type",
        "button_shadow_color_mode", "button_shadow_color", "button_shadow_darken_pct",
        "button_shadow_offset_x_px", "button_shadow_offset_y_px", "button_shadow_drop_blur_px"
    };
    static const char* const typography_fields[] = {"default_font", "base_text_size"};
    const char* const* fields = button_fields;
    size_t count = sizeof(button_fields) / sizeof(*button_fields);
    if (section == DefaultsSection::Pad) {
        fields = pad_fields;
        count = sizeof(pad_fields) / sizeof(*pad_fields);
    } else if (section == DefaultsSection::Typography) {
        fields = typography_fields;
        count = sizeof(typography_fields) / sizeof(*typography_fields);
    }
    for (size_t i = 0; i < count; ++i) {
        merged.remove(fields[i]);
        if (incoming.containsKey(fields[i])) merged[fields[i]] = incoming[fields[i]];
    }
    if (merged.overflowed()) {
        LOGE(TAG, "Insufficient PSRAM merging scoped defaults");
        return false;
    }
    const size_t size = measureJson(merged);
    if (size > 4096) return false;
    std::unique_ptr<char, decltype(&heap_caps_free)> buffer(
        static_cast<char*>(heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
        heap_caps_free);
    if (!buffer) {
        LOGE(TAG, "Insufficient PSRAM serializing scoped defaults");
        return false;
    }
    if (serializeJson(merged, buffer.get(), size + 1) != size) return false;
    return save_defaults_document(merged, reinterpret_cast<const uint8_t*>(buffer.get()), size);
}

#endif // HAS_DISPLAY
