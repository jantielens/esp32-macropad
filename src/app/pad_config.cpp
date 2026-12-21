#include "pad_config.h"
#include "board_config.h"
#include "fill_pattern.h"

#if HAS_DISPLAY

#include "action_list.h"
#include "action_parse.h"
#include "button_defaults.h"
#include "fs_health.h"
#include "icon_store.h"
#include "json_key_validation.h"
#include "log_manager.h"
#include "pad_cycle.h"
#include "pad_composition.h"
#include "pad_validate.h"
#include "widgets/widget.h"

#include <ArduinoJson.h>
#include "psram_json_allocator.h"
#include "storage.h"

#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <stdio.h>
#include <atomic>
#include <ctype.h>
#include <string.h>
#include <memory>

#define TAG "PadCfg"

static bool g_fs_mounted = false;
static std::atomic<SemaphoreHandle_t> g_mutation_mutex{nullptr};
static std::atomic<uint32_t> g_generation{0};
static std::atomic<uint32_t> g_eligible_mask{0};

// In-RAM cache so the LVGL render task (PSRAM stack) never touches flash.
// Flash reads require disabling cache, which is incompatible with PSRAM stacks.
static PadConfig* g_cache[MAX_PADS] = {};
static portMUX_TYPE g_cache_mux = portMUX_INITIALIZER_UNLOCKED;

static void cache_lock() {
    portENTER_CRITICAL(&g_cache_mux);
}

static void cache_unlock() {
    portEXIT_CRITICAL(&g_cache_mux);
}

static void publish_eligibility(uint8_t page, bool eligible) {
    uint32_t bit = (uint32_t)1U << page;
    if (eligible) {
        g_eligible_mask.fetch_or(bit, std::memory_order_release);
    } else {
        g_eligible_mask.fetch_and(~bit, std::memory_order_release);
    }
}

// Forward declaration — defined after pad_config_init().
static PadConfig* pad_config_load_from_flash(uint8_t page,
                                             bool* owned_failure = nullptr);
static const char* read_pad_document(uint8_t page, JsonDocument& document);
static const char* read_template_document(JsonObjectConst pad, int page, JsonDocument& document,
                                           bool recover = true);

// ============================================================================
// Helpers
// ============================================================================

void pad_config_path(uint8_t page, char* buf, size_t buf_len) {
    snprintf(buf, buf_len, "/config/pad_%u.json", page);
}

static void recover_pad_config_file(uint8_t page) {
    const StorageMutationGuard guard;
    if (!guard) return;
    char path[32], temporary[40], backup[40];
    pad_config_path(page, path, sizeof(path));
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    snprintf(backup, sizeof(backup), "%s.bak", path);
    if (Storage.exists(temporary)) Storage.remove(temporary);
    if (!Storage.exists(backup)) return;
    if (Storage.exists(path)) Storage.remove(backup);
    else Storage.rename(backup, path);
}

static PadConfig* pad_config_create(uint8_t button_capacity, const char* name = "") {
    if (button_capacity > MAX_PAD_BUTTONS) return nullptr;

    const size_t name_size = strlen(name) + 1;
    const size_t size = sizeof(PadConfig) +
                        (size_t)button_capacity * sizeof(ScreenButtonConfig) + name_size;
    PadConfig* config = nullptr;
    if (psramFound()) {
        config = (PadConfig*)heap_caps_malloc(
            size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!config) config = (PadConfig*)malloc(size);
    if (!config) return nullptr;

    memset(config, 0, size);
    config->ref_count = 1;
    config->button_capacity = button_capacity;
    config->buttons = (ScreenButtonConfig*)(config + 1);
    char* stored_name = (char*)(config->buttons + button_capacity);
    memcpy(stored_name, name, name_size);
    config->name = stored_name;
    return config;
}

static void pad_config_destroy(PadConfig* config) {
    for (uint8_t index = 0; index < config->button_count; ++index) {
#if HAS_DISPLAY
        WidgetConfig& widget = config->buttons[index].widget;
        const WidgetType* type = widget_find(widget.type);
        if (type && type->releaseConfig) type->releaseConfig(widget.data);
#endif
        free(config->buttons[index].fill_style);
    }
#if HAS_DISPLAY || HAS_BUTTON
    action_storage_clear(config->action_storage);
#endif
    free(config);
}

static bool pad_config_resize(PadConfig** config_ptr, uint8_t button_capacity) {
    PadConfig* config = *config_ptr;
    if (!config || button_capacity < config->button_count ||
        button_capacity > MAX_PAD_BUTTONS) {
        return false;
    }
    if (button_capacity == config->button_capacity) return true;

    PadConfig* replacement = pad_config_create(button_capacity, config->name);
    if (!replacement) return false;
    const char* replacement_name = replacement->name;
    memcpy(replacement, config, sizeof(PadConfig));
    replacement->ref_count = 1;
    replacement->button_capacity = button_capacity;
    replacement->buttons = (ScreenButtonConfig*)(replacement + 1);
    replacement->name = replacement_name;
    memcpy(replacement->buttons, config->buttons,
           (size_t)config->button_count * sizeof(ScreenButtonConfig));
    config->button_count = 0;
#if HAS_DISPLAY || HAS_BUTTON
    config->action_storage = {};
#endif
    pad_config_destroy(config);
    *config_ptr = replacement;
    return true;
}

static uint16_t parse_track_size(JsonVariantConst value) {
    if (!value.is<uint32_t>()) return UINT16_MAX;
    const uint32_t size = value.as<uint32_t>();
    return size <= UINT16_MAX ? (uint16_t)size : UINT16_MAX;
}

static void cache_replace(uint8_t page, PadConfig* replacement) {
    cache_lock();
    PadConfig* old = g_cache[page];
    g_cache[page] = replacement;
    cache_unlock();
    if (old) pad_config_release(old);
}

static bool cache_uses_template(uint8_t page, uint8_t template_page) {
    cache_lock();
    const PadConfig* config = g_cache[page];
    const bool uses_template = config &&
                               config->template_pad == (int8_t)template_page;
    cache_unlock();
    return uses_template;
}

// ============================================================================
// Label Style DSL parser
// ============================================================================
// label_style_parse() lives in label_style.cpp (extracted so host-native tests
// can exercise the DSL tokenizer + binding-color capture without pulling in the
// full pad_config translation unit).

static void init_button_defaults(ScreenButtonConfig* btn) {
    memset(btn, 0, sizeof(ScreenButtonConfig));
    btn->col_span = 1;
    btn->row_span = 1;
    strlcpy(btn->bg_color, DEFAULT_BUTTON_BG_COLOR, CONFIG_COLOR_MAX_LEN);
    btn->bg_opacity = 100;
    strlcpy(btn->fg_color, DEFAULT_BUTTON_FG_COLOR, CONFIG_COLOR_MAX_LEN);
    strlcpy(btn->border_color, DEFAULT_BUTTON_BORDER_COLOR, CONFIG_COLOR_MAX_LEN);
    strlcpy(btn->border_width, DEFAULT_BUTTON_BORDER_WIDTH, CONFIG_BINDABLE_SHORT_LEN);
    strlcpy(btn->corner_radius, DEFAULT_BUTTON_CORNER_RADIUS, CONFIG_BINDABLE_SHORT_LEN);
    strlcpy(btn->content_pad, DEFAULT_BUTTON_CONTENT_PAD, CONFIG_BINDABLE_SHORT_LEN);
}

static void parse_ui_offset_field(JsonVariant v, int16_t* out_x, int16_t* out_y) {
    *out_x = 0;
    *out_y = 0;
    if (v.isNull() || !v.is<const char*>()) return;

    const char* raw = v.as<const char*>();
    if (!raw || !raw[0]) return;

    char buf[32];
    strlcpy(buf, raw, sizeof(buf));

    char* semi = strchr(buf, ';');
    char* x_part = buf;
    char* y_part = nullptr;
    if (semi) {
        *semi = '\0';
        y_part = semi + 1;
    }

    auto parse_int_part = [](char* s, int16_t* out_val) {
        if (!s) return;
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s) return;
        char* end = nullptr;
        long val = strtol(s, &end, 10);
        if (end == s) return;
        *out_val = (int16_t)val;
    };

    parse_int_part(x_part, out_x);
    parse_int_part(y_part, out_y);
}

// Parse a bindable field from JSON into a string.
// For colors (is_color=true): integers → "#RRGGBB", strings stored as-is.
// For numbers (is_color=false): integers → decimal string, strings stored as-is.
static void parse_bindable_field(JsonVariant v, char* out, size_t out_len, const char* default_str, bool is_color = true) {
    if (v.isNull()) {
        strlcpy(out, default_str, out_len);
        return;
    }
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
        if (s && s[0]) {
            strlcpy(out, s, out_len);
            return;
        }
    }
    strlcpy(out, default_str, out_len);
}

static void parse_pad_action(JsonVariant v, ButtonAction* act) {
    memset(act, 0, sizeof(ButtonAction));

    if (v.is<JsonObject>()) {
#if HAS_DISPLAY
        action_parse(v.as<JsonObject>(), *act);
#endif
    }
}

// Helper: resolve a fallback default string from ButtonDefaults (if non-empty),
// otherwise use the hardcoded default.
static const char* btn_default(const char* pad_default, const char* hardcoded) {
    return (pad_default && pad_default[0]) ? pad_default : hardcoded;
}

static ButtonShadowMode parse_button_shadow_mode(JsonVariant v) {
    const char* value = v | "";
    if (strcmp(value, "enabled") == 0) return BUTTON_SHADOW_ENABLED;
    if (strcmp(value, "disabled") == 0) return BUTTON_SHADOW_DISABLED;
    return BUTTON_SHADOW_INHERIT;
}

static bool parse_button_fill_style(JsonObject obj, ScreenButtonConfig* btn) {
    const char* widget_type = obj["widget_type"] | "";
    const bool outline_widget = strcmp(widget_type, "gauge") == 0 || strcmp(widget_type, "bar_chart") == 0;
    const int default_outline_width = outline_widget ? DEFAULT_WIDGET_TRACK_OUTLINE_WIDTH : 0;
    const char* pattern_fields[] = {"bg_pattern", "widget_bar_pattern", "widget_bar_pattern_2",
        "widget_bar_pattern_3", "widget_bar_pattern_4", "widget_bar_bg_pattern"};
    const char* color_fields[] = {"bg_pattern_color", "widget_bar_pattern_color", "widget_bar_pattern_color_2",
        "widget_bar_pattern_color_3", "widget_bar_pattern_color_4", "widget_bar_bg_pattern_color",
        "widget_track_outline_color"};
    bool configured = default_outline_width > 0 || obj.containsKey("pattern_spacing") || obj.containsKey("pattern_stroke_width") ||
                      obj.containsKey("widget_track_outline_width") || obj.containsKey("widget_bar_track_radius");
    for (unsigned index = 0; index < 7; ++index) configured |= obj.containsKey(color_fields[index]);
    for (unsigned index = 0; index < 6; ++index) configured |= obj.containsKey(pattern_fields[index]);
    if (!configured) return true;

    ButtonFillStyle header{};
    header.spacing = fill_geometry_clamp(obj["pattern_spacing"] | 8, 2, 64);
    header.stroke = fill_geometry_clamp(obj["pattern_stroke_width"] | 1, 1,
                                       header.spacing < 8 ? header.spacing : 8);
    header.outline_width = fill_geometry_clamp(obj["widget_track_outline_width"] | default_outline_width, 0, 8);
    header.track_radius = fill_geometry_clamp(obj["widget_bar_track_radius"] | 4, 0, 64);
    char color[CONFIG_COLOR_MAX_LEN];
    size_t bytes = sizeof(header);
    for (unsigned index = 0; index < 7; ++index) {
        if (index < 6) header.patterns[index] = fill_pattern_parse(obj[pattern_fields[index]] | "none");
        parse_bindable_field(obj[color_fields[index]], color,
                             index < 5 ? CONFIG_COLOR_MAX_LEN : CONFIG_BINDABLE_SHORT_LEN,
                             index == 6 ? DEFAULT_WIDGET_TRACK_OUTLINE_COLOR : "#000000");
        header.color_offsets[index] = bytes;
        bytes += strlen(color) + 1;
    }
    header.bytes = bytes;
    ButtonFillStyle* style = nullptr;
    if (psramFound()) style = static_cast<ButtonFillStyle*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!style) style = static_cast<ButtonFillStyle*>(malloc(bytes));
    if (!style) return false;
    memcpy(style, &header, sizeof(header));
    for (unsigned index = 0; index < 7; ++index) {
        parse_bindable_field(obj[color_fields[index]], color,
                             index < 5 ? CONFIG_COLOR_MAX_LEN : CONFIG_BINDABLE_SHORT_LEN,
                             index == 6 ? DEFAULT_WIDGET_TRACK_OUTLINE_COLOR : "#000000");
        memcpy(reinterpret_cast<char*>(style) + header.color_offsets[index], color, strlen(color) + 1);
    }
    btn->fill_style = style;
    return true;
}

static bool parse_button(JsonObject obj, ScreenButtonConfig* btn, const ButtonDefaults* defs,
                         bool* owned_failure) {
    init_button_defaults(btn);

    btn->col = obj["col"] | (uint8_t)0;
    btn->row = obj["row"] | (uint8_t)0;
    btn->col_span = obj["col_span"] | (uint8_t)1;
    btn->row_span = obj["row_span"] | (uint8_t)1;

    if (btn->col_span < 1) btn->col_span = 1;
    if (btn->row_span < 1) btn->row_span = 1;

    strlcpy(btn->label_top, obj["label_top"] | "", CONFIG_LABEL_MAX_LEN);
    strlcpy(btn->label_center, obj["label_center"] | "", CONFIG_LABEL_MAX_LEN);
    strlcpy(btn->label_bottom, obj["label_bottom"] | "", CONFIG_LABEL_MAX_LEN);

    // Per-label style overrides: button JSON → device button_defaults → empty (auto)
    const char* dsl_top = obj["label_top_style"] | "";
    const char* dsl_ctr = obj["label_center_style"] | "";
    const char* dsl_bot = obj["label_bottom_style"] | "";
    if (!dsl_top[0] && defs) dsl_top = defs->label_top_style;
    if (!dsl_ctr[0] && defs) dsl_ctr = defs->label_center_style;
    if (!dsl_bot[0] && defs) dsl_bot = defs->label_bottom_style;
    label_style_parse(dsl_top, &btn->style_top,
                      btn->label_top_color_bind, sizeof(btn->label_top_color_bind));
    label_style_parse(dsl_ctr, &btn->style_center,
                      btn->label_center_color_bind, sizeof(btn->label_center_color_bind));
    label_style_parse(dsl_bot, &btn->style_bottom,
                      btn->label_bottom_color_bind, sizeof(btn->label_bottom_color_bind));

    JsonObjectConst icon = obj["icon"].as<JsonObjectConst>();
    if (!icon.isNull()) {
        strlcpy(btn->icon_source_id, icon["source_id"] | "",
                CONFIG_ICON_SOURCE_ID_MAX_LEN);
        btn->icon_kind = strcmp(icon["kind"] | "", "mono") == 0
            ? ICON_KIND_MONO : ICON_KIND_COLOR;
    }
    btn->icon_scale_pct = obj["icon_scale_pct"] | (uint8_t)0;
    btn->icon_badge_padding = defs ? defs->icon_badge_padding : DEFAULT_ICON_BADGE_PADDING;
    if (!obj["icon_badge_padding"].isNull()) {
        if (obj["icon_badge_padding"].is<uint8_t>() &&
            obj["icon_badge_padding"].as<uint8_t>() <= MAX_ICON_BADGE_PADDING)
            btn->icon_badge_padding = obj["icon_badge_padding"].as<uint8_t>();
        else
            LOGW(TAG, "Invalid icon badge padding; using device default");
    }
    parse_bindable_field(obj["icon_badge_color"], btn->icon_badge_color, CONFIG_COLOR_MAX_LEN,
                         btn_default(defs ? defs->icon_badge_color : nullptr, DEFAULT_ICON_BADGE_COLOR));
    parse_bindable_field(obj["icon_color"], btn->icon_color, CONFIG_COLOR_MAX_LEN,
                         btn_default(defs ? defs->icon_color : nullptr, DEFAULT_ICON_COLOR));
    uint8_t position = defs ? defs->icon_position : DEFAULT_ICON_POSITION;
    const char* icon_position = obj["icon_position"] | "";
    if (icon_position[0] && !button_position_parse(icon_position, &position))
        LOGW(TAG, "Invalid icon position: %s", icon_position);
    btn->icon_position = static_cast<ButtonGroupIconPosition>(position);
    position = static_cast<uint8_t>(ButtonWidgetPosition::Right);
    const char* widget_position = obj["widget_position"] | "right";
    if (!button_widget_position_parse(widget_position, &position))
        LOGW(TAG, "Invalid widget position: %s", widget_position);
    btn->widget_position = static_cast<ButtonWidgetPosition>(position);
    btn->group_size_pct = obj["group_size_pct"] | (uint8_t)0;
    btn->reserve_label_slots = obj["reserve_label_slots"] | false;
    btn->overlay_backdrop = obj["overlay_backdrop"] | false;
    btn->rocker_group_beside = strcmp(obj["rocker_group_layout"] | "center", "beside") == 0;
    parse_ui_offset_field(obj["ui_offset"], &btn->ui_offset_x, &btn->ui_offset_y);

    // Appearance fields: button JSON → device button_defaults → hardcoded default
    parse_bindable_field(obj["bg_color"], btn->bg_color, CONFIG_COLOR_MAX_LEN,
                         btn_default(defs ? defs->bg_color : nullptr, DEFAULT_BUTTON_BG_COLOR));
    const bool background_override = obj["bg_color"].is<const char*>()
        ? obj["bg_color"].as<const char*>()[0] != '\0' : !obj["bg_color"].isNull();
    btn->bg_opacity = background_override
        ? (obj["bg_opacity"] | uint8_t(100)) : (defs ? defs->bg_opacity : uint8_t(100));
    parse_bindable_field(obj["fg_color"], btn->fg_color, CONFIG_COLOR_MAX_LEN,
                         btn_default(defs ? defs->fg_color : nullptr, DEFAULT_BUTTON_FG_COLOR));
    parse_bindable_field(obj["border_color"], btn->border_color, CONFIG_COLOR_MAX_LEN,
                         btn_default(defs ? defs->border_color : nullptr, DEFAULT_BUTTON_BORDER_COLOR));
    parse_bindable_field(obj["border_width"], btn->border_width, CONFIG_BINDABLE_SHORT_LEN,
                         btn_default(defs ? defs->border_width : nullptr, DEFAULT_BUTTON_BORDER_WIDTH), false);
    parse_bindable_field(obj["corner_radius"], btn->corner_radius, CONFIG_BINDABLE_SHORT_LEN,
                         btn_default(defs ? defs->corner_radius : nullptr, DEFAULT_BUTTON_CORNER_RADIUS), false);
    parse_bindable_field(obj["content_pad"], btn->content_pad, CONFIG_BINDABLE_SHORT_LEN,
                         btn_default(defs ? defs->content_pad : nullptr, DEFAULT_BUTTON_CONTENT_PAD), false);
    btn->button_shadow = parse_button_shadow_mode(obj["button_shadow"]);

    // Up to MAX_BUTTON_ACTIONS sequential operations per gesture.
    btn->action_count = 0;
    btn->lp_action_count = 0;
    memset(btn->actions, 0, sizeof(btn->actions));
    memset(btn->lp_actions, 0, sizeof(btn->lp_actions));

    {
        JsonVariant v = obj["actions"];
        if (v.is<JsonArray>()) {
            JsonArray arr = v.as<JsonArray>();
            for (size_t i = 0; i < arr.size() && btn->action_count < MAX_BUTTON_ACTIONS; i++) {
                parse_pad_action(arr[i], &btn->actions[btn->action_count]);
                if (btn->actions[btn->action_count].type[0]) btn->action_count++;
            }
        }
    }
    {
        JsonVariant v = obj["lp_actions"];
        if (v.is<JsonArray>()) {
            JsonArray arr = v.as<JsonArray>();
            for (size_t i = 0; i < arr.size() && btn->lp_action_count < MAX_BUTTON_ACTIONS; i++) {
                parse_pad_action(arr[i], &btn->lp_actions[btn->lp_action_count]);
                if (btn->lp_actions[btn->lp_action_count].type[0]) btn->lp_action_count++;
            }
        }
    }


    // Background image fields
    strlcpy(btn->bg_image_url, obj["bg_image_url"] | "", CONFIG_BG_IMAGE_URL_MAX_LEN);
    strlcpy(btn->bg_image_path, obj["bg_image_path"] | "", CONFIG_BG_IMAGE_PATH_MAX_LEN);
    strlcpy(btn->bg_image_user, obj["bg_image_user"] | "", CONFIG_BG_IMAGE_USER_MAX_LEN);
    strlcpy(btn->bg_image_password, obj["bg_image_password"] | "", CONFIG_BG_IMAGE_PASS_MAX_LEN);
    btn->bg_image_interval_ms = obj["bg_image_interval_ms"] | (uint32_t)0;
    btn->bg_image_fit = IMAGE_SCALE_COVER;
    const char* image_fit = obj["bg_image_fit"] | "fill-center";
    if (strcmp(image_fit, "letterbox") == 0) btn->bg_image_fit = IMAGE_SCALE_LETTERBOX;
    else if (strcmp(image_fit, "fill-top") == 0) btn->bg_image_fit = IMAGE_SCALE_COVER_TOP;
    else if (strcmp(image_fit, "fill-bottom") == 0) btn->bg_image_fit = IMAGE_SCALE_COVER_BOTTOM;
    else if (strcmp(image_fit, "fill-left") == 0) btn->bg_image_fit = IMAGE_SCALE_COVER_LEFT;
    else if (strcmp(image_fit, "fill-right") == 0) btn->bg_image_fit = IMAGE_SCALE_COVER_RIGHT;

    // Widget type (bar_chart, gauge, etc.)
    const char* wtype = obj["widget_type"] | "";
    strlcpy(btn->widget.type, wtype, CONFIG_WIDGET_TYPE_MAX_LEN);
    btn->widget.disable_pad_swipes = obj["widget_disable_pad_swipes"] | false;
    // Data bindings: data_binding[0] from "widget_data_binding",
    // data_binding[1..3] from "widget_data_binding_2..4"
    strlcpy(btn->widget.data_binding[0], obj["widget_data_binding"] | "", CONFIG_LABEL_MAX_LEN);
    strlcpy(btn->widget.data_binding[1], obj["widget_data_binding_2"] | "", CONFIG_LABEL_MAX_LEN);
    strlcpy(btn->widget.data_binding[2], obj["widget_data_binding_3"] | "", CONFIG_LABEL_MAX_LEN);
    strlcpy(btn->widget.data_binding[3], obj["widget_data_binding_4"] | "", CONFIG_LABEL_MAX_LEN);
    memset(btn->widget.data, 0, WIDGET_CONFIG_MAX_BYTES);
#if HAS_DISPLAY
    if (wtype[0]) {
        const WidgetType* wt = widget_find(wtype);
        if (wt && wt->parseConfig) {
            wt->parseConfig(obj, btn->widget.data);
        }
        if (wt && wt->parseOwnedConfig && !wt->parseOwnedConfig(obj, btn->widget.data)) {
            LOGE(TAG, "Cannot allocate configuration for widget %s", wtype);
            if (owned_failure) *owned_failure = true;
            return false;
        }
    }
#endif

    // Button state (tri-state: "enabled", "disabled", "hidden"; empty = enabled)
    strlcpy(btn->btn_state, obj["btn_state"] | "", CONFIG_BTN_STATE_MAX_LEN);
    if (parse_button_fill_style(obj, btn)) return true;
#if HAS_DISPLAY
    const WidgetType* wt = widget_find(btn->widget.type);
    if (wt && wt->releaseConfig) wt->releaseConfig(btn->widget.data);
#endif
    return false;
}

// ============================================================================
// Public API
// ============================================================================

bool pad_config_init() {
    SemaphoreHandle_t mutex = g_mutation_mutex.load(std::memory_order_acquire);
    if (!mutex) {
        mutex = xSemaphoreCreateMutex();
        if (!mutex) {
            LOGE(TAG, "Failed to create pad mutation mutex");
            return false;
        }
        g_mutation_mutex.store(mutex, std::memory_order_release);
    }
    if (xSemaphoreTake(mutex, portMAX_DELAY) != pdTRUE) {
        LOGE(TAG, "Failed to lock pad configuration for initialization");
        return false;
    }
    if (g_fs_mounted) {
        xSemaphoreGive(mutex);
        return true;
    }

    if (!storage_mount()) {
        LOGW(TAG, "Storage mount failed — pad configs will not persist");
        xSemaphoreGive(mutex);
        return false;
    }
    g_fs_mounted = true;
    g_eligible_mask.store(0, std::memory_order_release);

    button_defaults_init();
    for (uint8_t page = 0; page < MAX_PADS; ++page) recover_pad_config_file(page);

    // Pre-load all existing page configs into RAM cache.
    // This runs on the main task (internal stack) so flash access is safe.
    bool any_loaded = false;
    for (uint8_t i = 0; i < MAX_PADS; i++) {
        char path[32];
        pad_config_path(i, path, sizeof(path));
        if (Storage.exists(path)) {
            bool owned_failure = false;
            PadConfig* cfg = pad_config_load_from_flash(i, &owned_failure);
            if (cfg) {
                g_cache[i] = cfg;
                publish_eligibility(i, cfg->button_count > 0 ||
                                       cfg->pad_action_count > 0);
                any_loaded = true;
                LOGT(TAG, "Cached pad %u", i);
            } else if (owned_failure) {
                publish_eligibility(i, true);
                any_loaded = true;
            }
        }
    }

    // Bump generation so subsystems that depend on pad configs (data stream
    // registry, pad screens) detect that configs are now available.  The LVGL
    // task may have already run data_stream_rebuild() before LittleFS was
    // mounted and found zero configs — this ensures it re-scans.
    if (any_loaded) {
        [[maybe_unused]] const uint32_t generation = g_generation.fetch_add(1, std::memory_order_release) + 1;
        LOGI(TAG, "Configs cached, gen=%u", generation);
    }

    xSemaphoreGive(mutex);
    return true;
}

bool pad_config_lock_mutations() {
    SemaphoreHandle_t mutex = g_mutation_mutex.load(std::memory_order_acquire);
    if (!mutex || xSemaphoreTake(mutex, portMAX_DELAY) != pdTRUE) {
        LOGW(TAG, "Pad configuration lock unavailable");
        return false;
    }
    if (!g_fs_mounted) {
        xSemaphoreGive(mutex);
        LOGW(TAG, "Pad configuration is not initialized");
        return false;
    }
    return true;
}

void pad_config_unlock_mutations() {
    xSemaphoreGive(g_mutation_mutex.load(std::memory_order_acquire));
}

// Internal: read and parse page config from flash. Only call from a task
// with an internal-RAM stack (main task, web server tasks). Never from the
// LVGL render task whose stack may live in PSRAM.

static int select_template_buttons(const PadConfig& out, const PadConfig& tpl,
                                   uint8_t* selected) {
    PadTemplateSelection selection(out.cols, out.rows, out.button_count);
    for (uint8_t i = 0; i < out.main_button_count; i++) {
        const ScreenButtonConfig& b = out.buttons[i];
        selection.occupy(b.col, b.row, b.col_span ? b.col_span : 1, b.row_span ? b.row_span : 1);
    }

    uint8_t merged = 0;
    for (uint8_t i = 0; i < tpl.main_button_count; i++) {
        const ScreenButtonConfig& tb = tpl.buttons[i];
        const int result = selection.select(tb.col, tb.row, tb.col_span ? tb.col_span : 1,
                                             tb.row_span ? tb.row_span : 1);
        if (result < 0) return -1;
        if (!result) continue;
        if (selected) selected[merged] = i;
        merged++;
    }
    return merged;
}

// Merge buttons from a template pad into empty grid positions.
// Target pad's own buttons always win on col/row conflict.
static bool merge_template_buttons(uint8_t page, PadConfig** out_ptr, PadConfig* tpl_cfg) {
    PadConfig* out = *out_ptr;
    const int8_t tpl = out->template_pad;
    if (tpl < 0 || tpl >= MAX_PADS || tpl == (int8_t)page) return true;

    if (!tpl_cfg) {
        if (!pad_config_exists((uint8_t)tpl)) return true;
        LOGE(TAG, "Pad %u: template pad %d could not be loaded", page, tpl);
        return false;
    }
    uint8_t selected[MAX_PAD_BUTTONS];
    const int merged = select_template_buttons(*out, *tpl_cfg, selected);
    if (merged < 0 || !pad_config_resize(out_ptr, out->button_count + merged)) {
        LOGW(TAG, "Pad %u: template merge exceeds capacity or allocation failed", page);
        return false;
    }
    out = *out_ptr;
    const uint8_t insertion = out->main_button_count;
    const uint8_t overlay_count = out->button_count - insertion;
    if (merged) {
        memmove(&out->buttons[insertion + merged], &out->buttons[insertion],
                (size_t)overlay_count * sizeof(ScreenButtonConfig));
        for (int index = 0; index < merged; ++index) {
            ScreenButtonConfig& inherited = tpl_cfg->buttons[selected[index]];
            memcpy(&out->buttons[insertion + index], &inherited, sizeof(ScreenButtonConfig));
            inherited.fill_style = nullptr;
#if HAS_DISPLAY
            const WidgetType* type = widget_find(inherited.widget.type);
            if (type && type->releaseConfig) memset(inherited.widget.data, 0, sizeof(inherited.widget.data));
#endif
        }
        out->main_button_count += merged;
        out->button_count += merged;
#if HAS_DISPLAY || HAS_BUTTON
        action_storage_move(out->action_storage, tpl_cfg->action_storage);
#endif
    }

    // Merge template bindings (target wins on name collision)
    for (uint8_t i = 0; i < tpl_cfg->binding_count; i++) {
        const PadBinding& tb = tpl_cfg->bindings[i];
        pad_binding_add(out->bindings, out->binding_count, tb.name, tb.value);
    }

    if (merged > 0) {
        LOGT(TAG, "Pad %u: merged %u buttons from template pad %d", page, merged, tpl);
    }

    return true;
}

static PadConfig* pad_config_parse(uint8_t page, JsonDocument& doc, bool* owned_failure = nullptr) {
    const char* action_error = pad_validate_action_version(doc.as<JsonObjectConst>(), false);
    if (action_error) {
        LOGE(TAG, "Pad %u: %s", page, action_error);
        return nullptr;
    }
    JsonArray buttons = doc["buttons"].as<JsonArray>();
    JsonArray overlay_buttons = doc["overlay_buttons"].as<JsonArray>();
    if ((doc.containsKey("buttons") && buttons.isNull()) ||
        (doc.containsKey("overlay_buttons") && overlay_buttons.isNull()) ||
        buttons.size() + overlay_buttons.size() > MAX_PAD_BUTTONS) {
        LOGW(TAG, "Pad %u: invalid button collections or combined capacity", page);
        return nullptr;
    }
    const uint8_t button_capacity = (uint8_t)(buttons.size() + overlay_buttons.size());
    PadConfig* out = pad_config_create(button_capacity, doc["name"] | "");
    if (!out) {
        LOGE(TAG, "Pad %u: OOM for %u buttons", page, button_capacity);
        return nullptr;
    }
#if HAS_DISPLAY || HAS_BUTTON
    ActionStorageScope action_storage_scope(&out->action_storage);
#endif
    strlcpy(out->layout, "grid", CONFIG_LAYOUT_NAME_MAX_LEN);
    out->cols = 3;
    out->rows = 3;
    out->template_pad = -1;
    out->button_shadow = BUTTON_SHADOW_INHERIT;
    out->shadow = button_defaults_get()->shadow;
    out->layout_settings = button_defaults_get()->layout;

    strlcpy(out->layout, doc["layout"] | "grid", CONFIG_LAYOUT_NAME_MAX_LEN);
    out->cols = doc["cols"] | (uint8_t)3;
    out->rows = doc["rows"] | (uint8_t)3;
    JsonArrayConst column_widths = doc["column_widths_px"].as<JsonArrayConst>();
    for (uint8_t i = 0; i < column_widths.size() && i < MAX_GRID_COLS; i++)
        out->column_widths_px[i] = parse_track_size(column_widths[i]);
    JsonArrayConst row_heights = doc["row_heights_px"].as<JsonArrayConst>();
    for (uint8_t i = 0; i < row_heights.size() && i < MAX_GRID_ROWS; i++)
        out->row_heights_px[i] = parse_track_size(row_heights[i]);
    strlcpy(out->wake_screen, doc["wake_screen"] | "", CONFIG_SCREEN_ID_MAX_LEN);
    strlcpy(out->bg_image_path, doc["bg_image_path"] | "", sizeof(out->bg_image_path));
    parse_bindable_field(doc["bg_color"], out->bg_color, CONFIG_COLOR_MAX_LEN,
                         btn_default(button_defaults_get()->default_pad_bg_color, DEFAULT_PAD_BG_COLOR));
    out->button_shadow = parse_button_shadow_mode(doc["button_shadow"]);
    out->template_pad = doc["template_pad"] | (int8_t)-1;
    if (out->template_pad >= MAX_PADS) out->template_pad = -1;

    // Parse named page-level bindings: { "bindings": { "name": "template", ... } }
    out->binding_count = 0;
    JsonObject bindings_obj = doc["bindings"];
    if (!bindings_obj.isNull()) {
        for (JsonPair kv : bindings_obj) {
            if (out->binding_count >= PAD_MAX_BINDINGS) {
                LOGW(TAG, "Pad %u: max %d bindings reached, skipping rest", page, PAD_MAX_BINDINGS);
                break;
            }
            const char* name = kv.key().c_str();
            const char* value = kv.value().as<const char*>();
            if (!name || !value) continue;
            if (!pad_binding_name_valid(name)) {
                LOGW(TAG, "Pad %u: skipping invalid binding name '%s'", page, name);
                continue;
            }
            pad_binding_add(out->bindings, out->binding_count, name, value);
        }
        if (out->binding_count > 0) {
            LOGT(TAG, "Pad %u: %u named bindings loaded", page, out->binding_count);
        }
    }

    if (out->cols < 1) out->cols = 1;
    if (out->cols > MAX_GRID_COLS) out->cols = MAX_GRID_COLS;
    if (out->rows < 1) out->rows = 1;
    if (out->rows > MAX_GRID_ROWS) out->rows = MAX_GRID_ROWS;

    // Full-screen actions are deliberately parsed before template buttons are
    // merged so template_pad contributes only buttons and named bindings.
    out->pad_action_count = action_list_parse(doc["pad_actions"], out->pad_actions,
                                              MAX_BUTTON_ACTIONS);

    // Use device-level pad and button defaults for cascading to buttons
#if HAS_DISPLAY
    const ButtonDefaults* defs = button_defaults_get();
#else
    const ButtonDefaults* defs = nullptr;
#endif

    out->button_count = 0;
    for (JsonObject btn_obj : buttons) {
        if (!parse_button(btn_obj, &out->buttons[out->button_count], defs, owned_failure)) {
            LOGE(TAG, "Pad %u: failed to load button configuration", page);
            pad_config_destroy(out);
            return nullptr;
        }
        out->button_count++;
    }
    out->main_button_count = out->button_count;
    for (JsonObject btn_obj : overlay_buttons) {
        if (!parse_button(btn_obj, &out->buttons[out->button_count], defs, owned_failure)) {
            LOGE(TAG, "Pad %u: failed to load button configuration", page);
            pad_config_destroy(out);
            return nullptr;
        }
        out->button_count++;
    }

#if HAS_DISPLAY || HAS_BUTTON
    if (out->action_storage.failed) {
        LOGE(TAG, "Pad %u: failed to allocate or parse operation arguments", page);
        pad_config_destroy(out);
        return nullptr;
    }
#endif
    LOGT(TAG, "Pad %u loaded: layout=%s cols=%u rows=%u buttons=%u",
         page, out->layout, out->cols, out->rows, out->button_count);
    return out;
}

static PadConfig* pad_config_load_from_flash(uint8_t page, bool* owned_failure) {
    if (page >= MAX_PADS || !g_fs_mounted || !pad_config_exists(page)) return nullptr;
    BasicJsonDocument<PsramJsonAllocator> doc(256), template_doc(256);
    const char* error = read_pad_document(page, doc);
    if (!error) error = read_template_document(doc.as<JsonObjectConst>(), page, template_doc, false);
    unsigned reset_count = 0;
    if (!error) error = pad_reset_unavailable_content(doc.as<JsonObject>(), reset_count,
                                                      template_doc.as<JsonObject>());
    if (error) {
        LOGE(TAG, "Pad %u: %s", page, error);
        return nullptr;
    }
    if (reset_count)
        LOGW(TAG, "Pad %u: reset %u unavailable action lists or widgets; saved files unchanged",
             page, reset_count);
    const int template_page = doc["template_pad"] | -1;
    const bool has_template = template_page >= 0 && template_page < MAX_PADS &&
        template_page != page && pad_config_exists(template_page);
    std::unique_ptr<PadConfig, decltype(&pad_config_release)> template_config(
        has_template ? pad_config_parse(template_page, template_doc, owned_failure) : nullptr,
        pad_config_release);
    PadConfig* config = pad_config_parse(page, doc, owned_failure);
    if (config && !merge_template_buttons(page, &config, template_config.get())) {
        pad_config_destroy(config);
        return nullptr;
    }
    return config;
}

// Update the in-RAM cache for a page (parse from flash).
// Call from a task with internal-RAM stack (web server, main task).
static bool cache_update(uint8_t page) {
    bool owned_failure = false;
    PadConfig* replacement = pad_config_load_from_flash(page, &owned_failure);
    if (!replacement) {
        LOGE(TAG, "Pad %u: cache load failed", page);
        if (owned_failure) {
            cache_replace(page, nullptr);
            publish_eligibility(page, true);
        }
        return false;
    }
    cache_replace(page, replacement);
    publish_eligibility(page, replacement->button_count > 0 ||
                               replacement->pad_action_count > 0);
    return true;
}

void pad_config_rebuild_all_caches() {
    const PadConfigMutationGuard guard;
    if (!guard) return;
    bool refresh_ok = true;
    for (uint8_t i = 0; i < MAX_PADS; i++) {
        if (!pad_config_exists(i)) continue;
        if (!cache_update(i)) refresh_ok = false;
    }
    g_generation.fetch_add(1, std::memory_order_release);
    if (refresh_ok) {
        LOGI(TAG, "Rebuilt all pad caches");
    } else {
        LOGE(TAG, "Pad cache rebuild incomplete; retained previous entries");
    }
}

const PadConfig* pad_config_acquire(uint8_t page) {
    if (page >= MAX_PADS) return nullptr;

    cache_lock();
    PadConfig* config = g_cache[page];
    if (config) config->ref_count++;
    cache_unlock();
    return config;
}

void pad_config_release(const PadConfig* config) {
    if (!config) return;

    PadConfig* mutable_config = const_cast<PadConfig*>(config);
    bool destroy = false;
    cache_lock();
    if (mutable_config->ref_count > 0) {
        mutable_config->ref_count--;
        destroy = mutable_config->ref_count == 0;
    }
    cache_unlock();
    if (destroy) pad_config_destroy(mutable_config);
}

bool pad_config_get_data_stream_snapshot(uint8_t page,
                                         PadDataStreamSnapshot* out) {
    if (!out || page >= MAX_PADS) return false;

    const PadConfig* config = pad_config_acquire(page);
    if (!config) return false;

    out->binding_count = config->binding_count;
    memcpy(out->bindings, config->bindings, sizeof(out->bindings));
    out->button_count = config->button_count;
    for (uint8_t button = 0; button < out->button_count; button++) {
        out->widgets[button] = config->buttons[button].widget;
#if HAS_DISPLAY
        const WidgetType* type = widget_find(out->widgets[button].type);
        if (type && !type->getStreamParams) {
            out->widgets[button].type[0] = '\0';
            memset(out->widgets[button].data, 0, sizeof(out->widgets[button].data));
        }
#endif
    }
    pad_config_release(config);
    return true;
}

static const char* validate_pad_icon_artifact(JsonObjectConst pad, JsonObjectConst button,
                                              JsonObjectConst icon, uint8_t page,
                                              const char* layer, uint8_t slot) {
    const int template_page = pad["template_pad"] | -1;
    const char* source_id = icon["source_id"] | "";
    const char* catalog_id = icon.containsKey("catalog_id")
        ? icon["catalog_id"].as<const char*>() : nullptr;
    const char* kind_name = icon["kind"] | "";
    const uint8_t col = button["col"] | (uint8_t)0;
    const uint8_t row = button["row"] | (uint8_t)0;
    const uint8_t col_span = button["col_span"] | (uint8_t)1;
    const uint8_t row_span = button["row_span"] | (uint8_t)1;
    if ((uint16_t)col + col_span > (uint8_t)(pad["cols"] | (uint8_t)3) ||
        (uint16_t)row + row_span > (uint8_t)(pad["rows"] | (uint8_t)3))
        return icon_store_source_matches_metadata(source_id, catalog_id, kind_name)
            ? nullptr : "icon source is missing or does not match kind and optional catalog_id";
    const WidgetType* type = widget_find(button["widget_type"] | "");
    const uint32_t render_key = slot && type && type->iconRenderKey
        ? type->iconRenderKey(pad, button, slot)
        : slot ? pad_option_icon_render_key(pad, button, slot) : pad_icon_render_key(pad, button);
    char key[CONFIG_ICON_KEY_MAX_LEN];
    if (slot) icon_store_build_option_key(page, layer, col, row, slot, key, sizeof(key));
    else icon_store_build_key(page, layer, col, row, key, sizeof(key));
    char fallback[CONFIG_ICON_KEY_MAX_LEN] = {};
    if (strcmp(layer, "main") == 0 && template_page >= 0 && template_page < MAX_PADS) {
        if (slot) icon_store_build_option_key((uint8_t)template_page, "main", col, row, slot, fallback, sizeof(fallback));
        else icon_store_build_key((uint8_t)template_page, "main", col, row, fallback, sizeof(fallback));
    }
    const IconArtifactValidation result = icon_store_validate_artifact(
        key, fallback[0] ? fallback : nullptr, source_id, catalog_id, kind_name, render_key);
    if (result == ICON_ARTIFACT_VALID) return nullptr;
    if (result == ICON_ARTIFACT_INVALID_SOURCE)
        return "icon source is missing or does not match kind and optional catalog_id";
    return "icon PNG is not prepared for its source, position, and layout; save through the portal";
}

static const char* validate_pad_button_icon(JsonObjectConst pad, JsonObjectConst button,
                                           uint8_t page, const char* layer) {
    JsonVariantConst icon = button["icon"];
    if (!icon.isNull()) {
        if (!icon.is<JsonObjectConst>()) return "icon must be an object";
        const char* error = validate_pad_icon_artifact(pad, button, icon.as<JsonObjectConst>(), page, layer, 0);
        if (error) return error;
    }
    const WidgetType* type = widget_find(button["widget_type"] | "");
    if (!type || !type->visitIconMetadata) return nullptr;
    struct Context {
        JsonObjectConst pad, button;
        uint8_t page;
        const char* layer;
        const char* error;
    } context{pad, button, page, layer, nullptr};
    type->visitIconMetadata(button,
        [](uint8_t slot, JsonObjectConst icon, void* opaque) {
            auto& context = *static_cast<Context*>(opaque);
            if (!context.error)
                context.error = validate_pad_icon_artifact(context.pad, context.button, icon,
                    context.page, context.layer, slot);
        }, &context);
    return context.error;
}

static const char* validate_inherited_icon_artifacts(JsonObjectConst pad, uint8_t page,
                                                    const PadConfig& config,
                                                    JsonObjectConst template_pad,
                                                    const PadConfig& template_config) {
    uint8_t selected[MAX_PAD_BUTTONS];
    const int count = select_template_buttons(config, template_config, selected);
    if (count < 0) return "template buttons exceed capacity";
    JsonArrayConst buttons = template_pad["buttons"].as<JsonArrayConst>();
    for (int index = 0; index < count; ++index) {
        const char* error = validate_pad_button_icon(pad, buttons[selected[index]], page, "main");
        if (error) return error;
    }
    return nullptr;
}

static const char* read_pad_document(uint8_t page, JsonDocument& document) {
    char path[32];
    pad_config_path(page, path, sizeof(path));
    File file = Storage.open(path, "r");
    if (!file) return "could not read pad configuration";
    if (!file.size() || file.size() > 64 * 1024) return "invalid pad configuration size";
    const JsonKeyScanResult scan = json_stream_scan_keys(file);
    if (scan == JsonKeyScanResult::InvalidNul) return "pad JSON contains an invalid NUL";
    if (scan != JsonKeyScanResult::Valid) return "could not read pad configuration";
    const auto error = deserializeJson(document, file);
    if (error || !document.is<JsonObject>()) return "could not parse pad configuration";
    return nullptr;
}

static const char* read_template_document(JsonObjectConst pad, int page, JsonDocument& document,
                                           bool recover) {
    document.to<JsonObject>();
    const int template_page = pad["template_pad"] | -1;
    if (template_page < 0 || template_page >= MAX_PADS || template_page == page ||
        !pad_config_exists(template_page)) return nullptr;
    const char* error = read_pad_document(template_page, document);
    unsigned reset_count = 0;
    if (!error && recover)
        error = pad_reset_unavailable_content(document.as<JsonObject>(), reset_count,
                                               JsonObject(), pad);
    if (reset_count)
        LOGW(TAG, "Pad %d: reset %u unavailable template action lists or widgets; saved file unchanged",
             page, reset_count);
    return error;
}

const char* pad_validate_with_template(JsonObjectConst pad, int page, bool tolerate_offgrid,
                                       const PadValidationGeometry* geometry) {
    const char* action_error = pad_validate_action_version(pad);
    if (action_error) return action_error;
    if (!pad_validation_needs_context())
        return pad_validate(pad, tolerate_offgrid, geometry);

    BasicJsonDocument<PsramJsonAllocator> template_doc(256);
    const char* error = read_template_document(pad, page, template_doc);
    if (error) return error;
    return pad_validate(pad, tolerate_offgrid, geometry, template_doc.as<JsonObjectConst>());
}

bool pad_config_save_raw(uint8_t page, const uint8_t* json, size_t len,
                         const char** error, const PadValidationGeometry* geometry) {
    if (error) *error = nullptr;
    const StorageMutationGuard storage_guard;
    if (!storage_guard) return false;
    if (page >= MAX_PADS) return false;
    if (!json || len == 0 || len > 64 * 1024) return false;
    if (!json_keys_valid(json, len)) {
        if (error) *error = "pad JSON contains an invalid NUL";
        return false;
    }
    const PadConfigMutationGuard guard;
    if (!guard) {
        if (error) *error = "pad configuration unavailable";
        return false;
    }

    [[maybe_unused]] const uint32_t started_ms = millis();
    BasicJsonDocument<PsramJsonAllocator> doc(len * 2 + 256);
    if (deserializeJson(doc, json, len)) {
        if (error) *error = "Invalid JSON";
        return false;
    }
    const char* action_error = pad_validate_action_version(doc.as<JsonObjectConst>());
    if (action_error) {
        if (error) *error = action_error;
        return false;
    }
    BasicJsonDocument<PsramJsonAllocator> template_doc(256);
    const char* validation_error = read_template_document(doc.as<JsonObjectConst>(), page, template_doc);
    if (!validation_error) {
        validation_error = pad_validate(doc.as<JsonObjectConst>(), true, geometry,
                                         template_doc.as<JsonObjectConst>());
    }
    if (validation_error) {
        if (error) *error = validation_error;
        return false;
    }
    PadConfig* replacement = pad_config_parse(page, doc);
    if (!replacement) return false;
    LOGI(TAG, "Pad %u save parsed at %lu ms", page, (unsigned long)(millis() - started_ms));
    auto reject_icon_error = [&](const char* icon_error) {
        if (error) *error = icon_error;
        pad_config_release(replacement);
        return false;
    };
    for (const char* layer : {"main", "overlay"}) {
        JsonArrayConst buttons = doc[strcmp(layer, "main") == 0 ? "buttons" : "overlay_buttons"];
        for (JsonObjectConst button : buttons) {
            const char* icon_error = validate_pad_button_icon(doc.as<JsonObjectConst>(), button, page, layer);
            if (icon_error) return reject_icon_error(icon_error);
        }
    }
    std::unique_ptr<PadConfig, decltype(&pad_config_release)> template_config(nullptr, pad_config_release);
    if (replacement->template_pad >= 0 && replacement->template_pad != page &&
        pad_config_exists(replacement->template_pad)) {
        template_config.reset(pad_config_parse(replacement->template_pad, template_doc));
        if (!template_config) return reject_icon_error("could not load template pad");
        const char* icon_error = validate_inherited_icon_artifacts(
            doc.as<JsonObjectConst>(), page, *replacement,
            template_doc.as<JsonObjectConst>(), *template_config);
        if (icon_error) return reject_icon_error(icon_error);
    }
    for (uint8_t dependent_page = 0; dependent_page < MAX_PADS; ++dependent_page) {
        if (dependent_page == page || !cache_uses_template(dependent_page, page)) continue;
        BasicJsonDocument<PsramJsonAllocator> dependent_doc(256), previous_template_doc(256);
        const char* icon_error = read_pad_document(dependent_page, dependent_doc);
        unsigned reset_count = 0;
        if (!icon_error)
            icon_error = read_template_document(dependent_doc.as<JsonObjectConst>(), dependent_page,
                                                 previous_template_doc, false);
        if (!icon_error)
            icon_error = pad_reset_unavailable_content(dependent_doc.as<JsonObject>(), reset_count,
                                                        previous_template_doc.as<JsonObject>());
        if (reset_count)
            LOGW(TAG, "Pad %u: reset %u unavailable action lists or widgets; saved file unchanged",
                 dependent_page, reset_count);
        PadConfig* dependent = icon_error ? nullptr : pad_config_parse(dependent_page, dependent_doc);
        if (!icon_error) icon_error = dependent
            ? validate_inherited_icon_artifacts(dependent_doc.as<JsonObjectConst>(), dependent_page,
                *dependent, doc.as<JsonObjectConst>(), *replacement)
            : "could not validate dependent pad icons";
        if (!icon_error)
            icon_error = pad_validate_context(dependent_doc.as<JsonObjectConst>(), doc.as<JsonObjectConst>());
        pad_config_release(dependent);
        if (icon_error) return reject_icon_error(icon_error);
    }
    if (!merge_template_buttons(page, &replacement, template_config.get())) {
        pad_config_release(replacement);
        return false;
    }
    template_config.reset();
    template_doc.clear();
    LOGI(TAG, "Pad %u save icons validated at %lu ms", page, (unsigned long)(millis() - started_ms));

    char path[32];
    pad_config_path(page, path, sizeof(path));
    if (!storage_write_atomic(path, json, len)) {
        LOGE(TAG, "Pad %u: atomic JSON write failed", page);
        pad_config_release(replacement);
        return false;
    }
    LOGI(TAG, "Pad %u save written at %lu ms", page, (unsigned long)(millis() - started_ms));

    // Update RAM cache BEFORE bumping generation so the LVGL task
    // always reads fresh data when it detects the new generation.
    cache_replace(page, replacement);
    publish_eligibility(page, replacement->button_count > 0 || replacement->pad_action_count > 0);

    // Preload icons for this pad (picks up template button icons that
    // aren't yet in the PSRAM icon cache, e.g. after template_pad change).
#if HAS_DISPLAY
    icon_store_preload_pad(page);
#endif
    LOGI(TAG, "Pad %u save icons preloaded at %lu ms", page, (unsigned long)(millis() - started_ms));

    // Also refresh any pad that references this page as its template_pad
    bool refresh_ok = true;
    for (uint8_t i = 0; i < MAX_PADS; i++) {
        if (i == page) continue;
        if (cache_uses_template(i, page)) {
            if (!cache_update(i)) {
                refresh_ok = false;
                continue;
            }
#if HAS_DISPLAY
            icon_store_preload_pad(i);
#endif
        }
    }

    [[maybe_unused]] const uint32_t generation = g_generation.fetch_add(1, std::memory_order_release) + 1;
    LOGI(TAG, "Pad %u save dependents refreshed at %lu ms", page, (unsigned long)(millis() - started_ms));

    // Update fs_health stats
    storage_publish_usage(false);
    LOGI(TAG, "Pad %u save storage usage updated at %lu ms", page, (unsigned long)(millis() - started_ms));

    LOGI(TAG, "Pad %u saved (%u bytes, gen=%u)", page, (unsigned)len, generation);
    if (!refresh_ok) {
        LOGE(TAG, "Pad %u: dependent cache refresh incomplete", page);
    }
#if HAS_DISPLAY
    if (refresh_ok) icon_store_retire_unused_pad_icons(page);
#endif
    LOGI(TAG, "Pad %u save cleanup finished at %lu ms", page, (unsigned long)(millis() - started_ms));
    return refresh_ok;
}

bool pad_config_delete(uint8_t page) {
    if (page >= MAX_PADS) return false;
    const StorageMutationGuard storage_guard;
    if (!storage_guard) return false;
    const PadConfigMutationGuard guard;
    if (!guard) return false;

    char path[32];
    pad_config_path(page, path, sizeof(path));

    bool existed = Storage.exists(path);
    if (existed && !Storage.remove(path)) {
        LOGE(TAG, "Pad %u: delete failed", page);
        return false;
    }

    // Clear RAM cache before bumping generation (same ordering rationale as save)
    cache_lock();
    PadConfig* old = g_cache[page];
    g_cache[page] = nullptr;
    cache_unlock();
    pad_config_release(old);
    publish_eligibility(page, false);
    icon_store_delete_page_icons(page);

    // Refresh any pad that referenced this page as its template_pad
    bool refresh_ok = true;
    for (uint8_t i = 0; i < MAX_PADS; i++) {
        if (i == page) continue;
        if (cache_uses_template(i, page)) {
            if (!cache_update(i)) refresh_ok = false;
        }
    }

    [[maybe_unused]] const uint32_t generation = g_generation.fetch_add(1, std::memory_order_release) + 1;

    storage_publish_usage(false);

    LOGI(TAG, "Pad %u %s (gen=%u)", page,
         existed ? "deleted" : "cache reconciled", generation);
    if (!refresh_ok) {
        LOGE(TAG, "Pad %u: dependent cache refresh incomplete", page);
    }
    return refresh_ok;
}

bool pad_config_exists(uint8_t page) {
    if (page >= MAX_PADS) return false;
    if (!g_fs_mounted) return false;

    char path[32];
    pad_config_path(page, path, sizeof(path));
    return Storage.exists(path);
}

char* pad_config_read_raw(uint8_t page, size_t* out_len) {
    if (!g_fs_mounted) {
        if (out_len) *out_len = 0;
        return nullptr;
    }
    return pad_config_read_raw_mounted(page, out_len);
}

char* pad_config_read_raw_mounted(uint8_t page, size_t* out_len) {
    if (out_len) *out_len = 0;
    if (page >= MAX_PADS) return nullptr;

    char path[32];
    pad_config_path(page, path, sizeof(path));

    File f = Storage.open(path, "r");
    if (!f) return nullptr;

    size_t file_size = f.size();
    if (file_size == 0 || file_size > 64 * 1024) {
        f.close();
        return nullptr;
    }

    char* buf = nullptr;
    if (psramFound()) {
        buf = (char*)heap_caps_malloc(file_size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!buf) {
        buf = (char*)malloc(file_size + 1);
    }
    if (!buf) {
        f.close();
        return nullptr;
    }

    size_t read = f.readBytes(buf, file_size);
    f.close();
    if (read != file_size) {
        LOGE(TAG, "Pad %u: incomplete raw read", page);
        free(buf);
        return nullptr;
    }
    if (!json_keys_valid(reinterpret_cast<const uint8_t*>(buf), read)) {
        LOGE(TAG, "Pad %u: stored JSON contains an invalid NUL", page);
        free(buf);
        return nullptr;
    }
    buf[read] = '\0';

    if (out_len) *out_len = read;
    return buf;
}

uint32_t pad_config_get_generation() {
    return g_generation.load(std::memory_order_acquire);
}

uint32_t pad_config_get_eligible_mask() {
    return g_eligible_mask.load(std::memory_order_acquire);
}

bool pad_config_read_name(uint8_t page, char* out, size_t out_len) {
    if (out && out_len) out[0] = '\0';
    if (!out || out_len == 0 || page >= MAX_PADS) return false;
    const PadConfig* config = pad_config_acquire(page);
    if (!config) return false;
    const bool ok = config->name && config->name[0];
    if (ok) strlcpy(out, config->name, out_len);
    pad_config_release(config);
    return ok;
}

int pad_config_resolve_ref(const char* ref, char* err, size_t err_len) {
    if (err && err_len) err[0] = '\0';
    if (!ref || !ref[0]) { if (err) strlcpy(err, "missing pad reference (id 'pad_N' or friendly name)", err_len); return -1; }

    // Canonical id form: pad_<digits>.
    if (strncmp(ref, "pad_", 4) == 0) {
        const char* d = ref + 4;
        bool all_digits = d[0] != '\0';
        for (const char* p = d; *p; ++p) if (!isdigit((unsigned char)*p)) { all_digits = false; break; }
        if (all_digits) {
            int pg = atoi(d);
            if (pg >= 0 && pg < MAX_PADS) return pg;
            if (err) snprintf(err, err_len, "pad id out of range (0..%d)", MAX_PADS - 1);
            return -1;
        }
    }

    // Friendly-name lookup (case-insensitive) among existing pads.
    int found = -1, count = 0;
    char name[64], cand[120];
    size_t cl = 0; cand[0] = '\0';
    for (uint8_t pg = 0; pg < MAX_PADS; ++pg) {
        if (!pad_config_exists(pg)) continue;
        if (!pad_config_read_name(pg, name, sizeof(name))) continue;
        if (strcasecmp(name, ref) != 0) continue;
        found = pg; count++;
        int n = snprintf(cand + cl, sizeof(cand) - cl, "%spad_%u", cl ? ", " : "", (unsigned)pg);
        if (n > 0 && (size_t)n < sizeof(cand) - cl) cl += (size_t)n;
    }
    if (count == 1) return found;
    if (count == 0) { if (err) snprintf(err, err_len, "no pad with id or name '%s'", ref); return -1; }
    if (err) snprintf(err, err_len, "ambiguous pad name '%s' matches %s — use the pad id", ref, cand);
    return -1;
}

#endif // HAS_DISPLAY
