#include "../board_config.h"

#if HAS_DISPLAY && HAS_PROGRESS_WIDGET

#include "widget.h"

#include "../icon_store.h"
#include "../log_manager.h"
#include "../pad_validate.h"
#include <esp_heap_caps.h>
#include <atomic>
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <new>
#include <stdlib.h>

#if HAS_LVGL_EPAPER
int display_manager_get_presentation_mode();
#endif

namespace progress_widget {

// This is a measurement candidate, not a hardware performance guarantee.
constexpr uint16_t candidate_limit = 1024;
constexpr uint32_t frame_interval = 33;

enum class Layout : uint8_t { Grid, Horizontal, Vertical };
enum class Shape : uint8_t { Circle, Block };
enum class Inactive : uint8_t { Auto, Filled, Outline, Hidden };
enum class Partial : uint8_t { Whole, Size, Fill };
enum class Order : uint8_t {
    Rows, Columns, SnakeRows, SnakeColumns, SpiralIn, SpiralOut,
    CenterOut, EdgesIn, Diagonal, Random
};
enum class Origin : uint8_t { TopLeft, TopRight, BottomLeft, BottomRight };
enum class Direction : uint8_t { Auto, Left, Right, Up, Down };
enum class Effect : uint8_t { None, Fade, Grow, Pop, Wipe, Flip };

constexpr const char* layouts[] = {"grid", "horizontal", "vertical"};
constexpr const char* shapes[] = {"circle", "block"};
constexpr const char* inactive_styles[] = {"auto", "filled", "outline", "hidden"};
constexpr const char* partials[] = {"whole", "size", "fill"};
constexpr const char* orders[] = {"rows", "columns", "snake_rows", "snake_columns",
    "spiral_in", "spiral_out", "center_out", "edges_in", "diagonal", "random"};
constexpr const char* origins[] = {"top_left", "top_right", "bottom_left", "bottom_right"};
constexpr const char* directions[] = {"auto", "left", "right", "up", "down"};
constexpr const char* effects[] = {"none", "fade", "grow", "pop", "wipe", "flip"};
constexpr const char* value_fields[] = {
    "widget_data_binding", "widget_data_binding_2", "widget_data_binding_3", "widget_data_binding_4"
};
constexpr const char* color_fields[] = {
    "widget_progress_active_color", "widget_progress_active_color_2",
    "widget_progress_active_color_3", "widget_progress_active_color_4"
};
constexpr const char* color_defaults[] = {
    "auto", DEFAULT_WIDGET_SERIES_COLOR_2, DEFAULT_WIDGET_SERIES_COLOR_3, DEFAULT_WIDGET_SERIES_COLOR_4
};
constexpr const char* icon_fields[] = {
    "widget_progress_icon", "widget_progress_icon_2",
    "widget_progress_icon_3", "widget_progress_icon_4"
};
struct IconSources {
    std::atomic<uint32_t> references{1};
    char source[MAX_WIDGET_BINDINGS][CONFIG_ICON_SOURCE_ID_MAX_LEN]{};
};
constexpr unsigned reference_count = 3;
constexpr const char* reference_values[] = {
    "widget_progress_ref_1_value", "widget_progress_ref_2_value", "widget_progress_ref_3_value"
};
constexpr const char* reference_colors[] = {
    "widget_progress_ref_1_color", "widget_progress_ref_2_color", "widget_progress_ref_3_color"
};
constexpr const char* reference_patterns[] = {
    "widget_progress_ref_1_pattern", "widget_progress_ref_2_pattern", "widget_progress_ref_3_pattern"
};

struct Reference {
    char value[CONFIG_BINDABLE_SHORT_LEN], color[CONFIG_BINDABLE_SHORT_LEN];
    uint8_t pattern;
};

struct Config {
    IconSources* icons;
    char minimum[CONFIG_BINDABLE_SHORT_LEN];
    char maximum[CONFIG_BINDABLE_SHORT_LEN];
    char units[CONFIG_BINDABLE_SHORT_LEN];
    char active_color[MAX_WIDGET_BINDINGS][CONFIG_COLOR_MAX_LEN];
    char inactive_color[CONFIG_COLOR_MAX_LEN];
    Reference references[reference_count];
    float aspect;
    uint32_t seed;
    uint16_t columns, duration, stagger;
    int16_t gap_x, gap_y;
    uint8_t thickness, rounding, inactive_size, inactive_outline_width;
    Layout layout;
    Shape shape;
    Inactive inactive;
    Partial partial;
    Order order;
    Origin origin;
    Direction direction;
    Effect effect;
    bool invert, match_spacing, auto_fit, valid;
};

struct Motion {
    float from, to, phase_from, phase_to;
    uint32_t started;
    uint16_t delay;
    bool running;
};

struct ColorMotion {
    float from[MAX_WIDGET_BINDINGS], to[MAX_WIDGET_BINDINGS];
    uint32_t started;
    bool running;
};

struct State {
    const lv_image_dsc_t** icons;
    lv_obj_t* object;
    lv_obj_t* parent;
    const Config* config;
    uint16_t* slots;
    Motion* motion;
    uint16_t count, columns, rows;
    uint16_t requested_count;
    double layout_zero_fraction;
    int32_t width, height, cell_w, cell_h, gap_x, gap_y, left, top;
    uint32_t active_color[MAX_WIDGET_BINDINGS], inactive_color, last_frame;
    ColorMotion colors;
    ColorMotion negative_colors;
    // Positions in the ordered unit field, not source values.
    double target, negative_target, zero;
    float reference_position[reference_count];
    uint32_t reference_color[reference_count];
    const char* error;
    uint8_t series_count;
    bool active, valid, layout_dirty, monochrome, diverging;
};

static_assert(sizeof(Config) <= WIDGET_CONFIG_MAX_BYTES, "Progress config too large");
static_assert(sizeof(State) <= WIDGET_STATE_MAX_BYTES, "Progress state too large");

template<size_t N>
int choice(const char* text, const char* const (&values)[N]) {
    if (!text) return -1;
    for (size_t i = 0; i < N; ++i) if (!strcmp(text, values[i])) return static_cast<int>(i);
    return -1;
}

bool number(const char* text, double* value) {
    if (!text) return false;
    while (isspace(static_cast<unsigned char>(*text))) ++text;
    char* end = nullptr;
    const double parsed = strtod(text, &end);
    if (end == text || !isfinite(parsed)) return false;
    while (isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end) return false;
    *value = parsed;
    return true;
}

bool resolve(const char* text, char* result, size_t size) {
    return text && binding_template_resolve_checked(text, result, size);
}

bool resolve_number(const char* text, double* value) {
    char result[BINDING_TEMPLATE_MAX_LEN];
    return resolve(text, result, sizeof(result)) && number(result, value);
}

bool resolve_color(const char* text, uint32_t* color) {
    char result[BINDING_TEMPLATE_MAX_LEN];
    if (!resolve(text, result, sizeof(result))) return false;
    const char* start = result;
    while (isspace(static_cast<unsigned char>(*start))) ++start;
    return parse_hex_color(start, color);
}

bool is_auto(JsonVariantConst value) {
    return value.isNull() || (value.is<const char*>() &&
        (!strcmp(value.as<const char*>(), "auto") || !value.as<const char*>()[0]));
}

bool valid_binding_field(JsonVariantConst value, size_t limit, bool color) {
    if (value.isNull()) return true;
    if (value.is<const char*>()) {
        const char* text = value.as<const char*>();
        if (strlen(text) >= limit || !*text) return false;
        if (color && !strcmp(text, "auto")) return true;
        if (binding_template_has_bindings(text)) return true;
        if (color) { uint32_t rgb; return parse_hex_color(text, &rgb); }
        double parsed;
        return number(text, &parsed);
    }
    return !color && !value.is<bool>() && value.is<double>() && isfinite(value.as<double>());
}

bool valid_integer(JsonVariantConst value, int minimum, int maximum, bool automatic = false) {
    if (automatic && is_auto(value)) return true;
    return value.isNull() || (!value.is<bool>() && value.is<int>() &&
        value.as<int>() >= minimum && value.as<int>() <= maximum);
}

bool literal_number(JsonVariantConst value, double fallback, double* output) {
    if (value.isNull()) { *output = fallback; return true; }
    if (value.is<const char*>()) {
        const char* text = value.as<const char*>();
        return !binding_template_has_bindings(text) && number(text, output);
    }
    *output = value.as<double>();
    return true;
}

template<size_t N>
bool valid_choice(JsonVariantConst value, const char* const (&choices)[N]) {
    return value.isNull() || (value.is<const char*>() && choice(value.as<const char*>(), choices) >= 0);
}

const char* validate(JsonObjectConst btn) {
    for (const char* field : icon_fields) {
        if (btn[field].isNull()) continue;
        if (!btn[field].is<JsonObjectConst>()) return "Progress icon must be an object";
        const JsonObjectConst icon = btn[field];
        if (const char* error = pad_validate_icon_metadata(icon)) return error;
        if (strcmp(icon["kind"] | "", "mono"))
            return "Progress supports Material icons only";
    }
    for (const char* field : {"widget_progress_min", "widget_progress_max", "widget_progress_units"}) {
        if (!strcmp(field, "widget_progress_units") && is_auto(btn[field])) continue;
        if (!valid_binding_field(btn[field], CONFIG_BINDABLE_SHORT_LEN, false))
            return "Progress range and count must be numbers or bindings of at most 63 bytes";
    }
    for (const char* field : color_fields) {
        if (!valid_binding_field(btn[field], CONFIG_COLOR_MAX_LEN, true))
            return "Progress colors must be Auto, colors, or bindings of at most 191 bytes";
    }
    if (!valid_binding_field(btn["widget_progress_inactive_color"], CONFIG_COLOR_MAX_LEN, true))
        return "Progress colors must be Auto, colors, or bindings of at most 191 bytes";
    bool stacked = false;
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
        JsonVariantConst value = btn[value_fields[i]];
        if (value.isNull()) continue;
        if (!value.is<const char*>() ||
            (*value.as<const char*>() && !valid_binding_field(value, CONFIG_LABEL_MAX_LEN, false)))
            return "Progress series value must be a number or binding";
        if (i && *value.as<const char*>()) stacked = true;
    }
    double min_value = 0, max_value = 100;
    const bool min_literal = literal_number(btn["widget_progress_min"], 0, &min_value);
    const bool max_literal = literal_number(btn["widget_progress_max"], 100, &max_value);
    if (min_literal && max_literal && max_value <= min_value)
        return "Progress maximum must be greater than minimum";
    const bool diverging = min_literal && max_literal && min_value < 0 && max_value > 0;
    const bool ordinary = (min_literal && min_value >= 0) || (max_literal && max_value <= 0);
    bool references = false;
    for (unsigned i = 0; i < reference_count; ++i) {
        JsonVariantConst value = btn[reference_values[i]];
        if (!value.isNull() && !(value.is<const char*>() && !*value.as<const char*>())) {
            if (!valid_binding_field(value, CONFIG_BINDABLE_SHORT_LEN, false))
                return "Progress references must be numbers or bindings of at most 63 bytes";
            references = true;
        }
        if (!valid_binding_field(btn[reference_colors[i]], CONFIG_BINDABLE_SHORT_LEN, true))
            return "Progress reference colors must be Auto, colors, or bindings of at most 63 bytes";
        if (!valid_integer(btn[reference_patterns[i]], 0, 2))
            return "Progress reference pattern must be solid (0), dotted (1), or dashed (2)";
    }
    if (diverging) {
        if (btn["widget_progress_invert"] == true)
            return "Diverging Progress cannot be inverted";
    } else if (stacked) {
        if (ordinary && min_literal && min_value != 0)
            return "Stacked Progress requires minimum zero";
        if (btn["widget_progress_invert"] == true)
            return "Stacked Progress cannot be inverted";
        if (ordinary) {
            for (const char* field : value_fields) {
                JsonVariantConst value = btn[field];
                if (value.isNull() || !*value.as<const char*>()) continue;
                double amount;
                if (literal_number(value, 0, &amount) && amount < 0)
                    return "Stacked Progress requires nonnegative series";
            }
        }
    }
    if (!valid_choice(btn["widget_progress_layout"], layouts) ||
        !valid_choice(btn["widget_progress_shape"], shapes) ||
        !valid_choice(btn["widget_progress_inactive_style"], inactive_styles) ||
        !valid_choice(btn["widget_progress_partial"], partials) ||
        !valid_choice(btn["widget_progress_order"], orders) ||
        !valid_choice(btn["widget_progress_origin"], origins) ||
        !valid_choice(btn["widget_progress_fill_direction"], directions) ||
        !valid_choice(btn["widget_progress_effect"], effects))
        return "Invalid Progress option";
    const char* order = btn["widget_progress_order"] | "rows";
    if ((diverging || references) && strcmp(order, "rows") && strcmp(order, "columns"))
        return "Diverging Progress and reference boundaries require Rows or Columns order";
    if (!valid_integer(btn["widget_progress_columns"], 1, candidate_limit, true) ||
        !valid_integer(btn["widget_progress_gap_x"], 0, 256, true) ||
        !valid_integer(btn["widget_progress_gap_y"], 0, 256, true) ||
        !valid_integer(btn["widget_progress_thickness"], 1, 100, true) ||
        !valid_integer(btn["widget_progress_rounding"], 0, 50) ||
        !valid_integer(btn["widget_progress_inactive_size"], 1, 100) ||
        !valid_integer(btn["widget_progress_inactive_outline_width"], 1, 10) ||
        !valid_integer(btn["widget_anim_ms"], 0, 5000) ||
        !valid_integer(btn["widget_progress_stagger_ms"], 0, 1000))
        return "Progress geometry or animation setting is outside its supported range";
    if (btn.containsKey("widget_progress_aspect") &&
        (btn["widget_progress_aspect"].is<bool>() || !btn["widget_progress_aspect"].is<double>() ||
         !isfinite(btn["widget_progress_aspect"].as<double>()) ||
         btn["widget_progress_aspect"].as<double>() < 0.1 ||
         btn["widget_progress_aspect"].as<double>() > 10))
        return "Progress aspect must be between 0.1 and 10";
    if (btn.containsKey("widget_progress_seed") &&
        (btn["widget_progress_seed"].is<bool>() || !btn["widget_progress_seed"].is<uint32_t>()))
        return "Progress seed must be an unsigned 32-bit integer";
    if (btn.containsKey("widget_progress_invert") && !btn["widget_progress_invert"].is<bool>())
        return "Progress inversion must be boolean";
    if (btn.containsKey("widget_progress_match_spacing") && !btn["widget_progress_match_spacing"].is<bool>())
        return "Progress spacing match must be boolean";
    if (btn.containsKey("widget_progress_auto_fit") && !btn["widget_progress_auto_fit"].is<bool>())
        return "Progress auto-fit must be boolean";
    if (diverging && (is_auto(btn["widget_progress_units"]) || btn["widget_progress_auto_fit"] == true) &&
        !strcmp(btn["widget_progress_layout"] | "grid", "grid") && !strcmp(order, "columns") &&
        !is_auto(btn["widget_progress_columns"]) && btn["widget_progress_columns"].as<int>() % 2)
        return "Progress auto-fit across zero requires Auto or even columns";
    for (const char* field : {"widget_progress_units"}) {
        JsonVariantConst value = btn[field];
        if (!is_auto(value) && !(value.is<const char*>() &&
            binding_template_has_bindings(value.as<const char*>()))) {
            double count;
            char text[64];
            if (value.is<const char*>()) strlcpy(text, value.as<const char*>(), sizeof(text));
            else snprintf(text, sizeof(text), "%.17g", value.as<double>());
            if (!number(text, &count) || count < 1 || count > candidate_limit || floor(count) != count)
                return "Progress unit count must be a supported positive integer";
        }
    }
    return nullptr;
}

int auto_int(JsonVariant value, int fallback) {
    return is_auto(value) ? fallback : value.as<int>();
}

void parse_number_field(JsonVariant value, char* output, size_t size, const char* fallback) {
    if (value.is<double>() && !value.is<const char*>())
        snprintf(output, size, "%.17g", value.as<double>());
    else
        widget_parse_field(value, output, size, fallback, false);
}

void parse(const JsonObject& btn, uint8_t* data) {
    auto* cfg = new (data) Config{};
    if (const char* error = validate(btn)) {
        LOGW("Progress", "Invalid configuration: %s", error);
        return;
    }
    parse_number_field(btn["widget_progress_min"], cfg->minimum, sizeof(cfg->minimum), "0");
    parse_number_field(btn["widget_progress_max"], cfg->maximum, sizeof(cfg->maximum), "100");
    if (is_auto(btn["widget_progress_units"])) strlcpy(cfg->units, "auto", sizeof(cfg->units));
    else parse_number_field(btn["widget_progress_units"], cfg->units, sizeof(cfg->units), "auto");
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
        widget_parse_field(btn[color_fields[i]], cfg->active_color[i], sizeof(cfg->active_color[i]), color_defaults[i]);
    widget_parse_field(btn["widget_progress_inactive_color"], cfg->inactive_color, sizeof(cfg->inactive_color), "auto");
    for (unsigned i = 0; i < reference_count; ++i) {
        parse_number_field(btn[reference_values[i]], cfg->references[i].value, sizeof(cfg->references[i].value), "");
        widget_parse_field(btn[reference_colors[i]], cfg->references[i].color, sizeof(cfg->references[i].color),
                           DEFAULT_WIDGET_REFERENCE_COLOR);
        cfg->references[i].pattern = btn[reference_patterns[i]] | 0;
    }
    cfg->layout = static_cast<Layout>(choice(btn["widget_progress_layout"] | "grid", layouts));
    cfg->shape = static_cast<Shape>(choice(btn["widget_progress_shape"] | "circle", shapes));
    cfg->inactive = static_cast<Inactive>(choice(btn["widget_progress_inactive_style"] | "auto", inactive_styles));
    cfg->partial = static_cast<Partial>(choice(btn["widget_progress_partial"] | "size", partials));
    cfg->order = static_cast<Order>(choice(btn["widget_progress_order"] | "rows", orders));
    cfg->origin = static_cast<Origin>(choice(btn["widget_progress_origin"] | "top_left", origins));
    cfg->direction = static_cast<Direction>(choice(btn["widget_progress_fill_direction"] | "auto", directions));
    cfg->effect = static_cast<Effect>(choice(btn["widget_progress_effect"] | "grow", effects));
    cfg->aspect = btn["widget_progress_aspect"] | 1.0f;
    cfg->seed = btn["widget_progress_seed"] | uint32_t(84721);
    cfg->columns = auto_int(btn["widget_progress_columns"], 0);
    cfg->gap_x = auto_int(btn["widget_progress_gap_x"], -1);
    cfg->gap_y = auto_int(btn["widget_progress_gap_y"], -1);
    cfg->thickness = auto_int(btn["widget_progress_thickness"], 0);
    cfg->rounding = btn["widget_progress_rounding"] | 0;
    cfg->inactive_size = btn["widget_progress_inactive_size"] | 25;
    cfg->inactive_outline_width = btn["widget_progress_inactive_outline_width"] | 2;
    cfg->duration = btn["widget_anim_ms"] | 300;
    cfg->stagger = btn["widget_progress_stagger_ms"] | 0;
    cfg->invert = btn["widget_progress_invert"] | false;
    cfg->match_spacing = btn["widget_progress_match_spacing"] | false;
    // Omitted on older saved widgets, whose numeric counts must stay exact.
    cfg->auto_fit = btn["widget_progress_auto_fit"] | false;
    cfg->valid = true;
}

bool parse_owned(const JsonObject& btn, uint8_t* data) {
    parse(btn, data);
    auto& cfg = *reinterpret_cast<Config*>(data);
    if (!cfg.valid) return false;
    bool has_icons = false;
    for (const char* field : icon_fields) has_icons |= !btn[field].isNull();
    if (!has_icons) return true;
    void* memory = heap_caps_malloc(sizeof(IconSources), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        LOGE("Progress", "PSRAM allocation failed for icon sources");
        cfg.valid = false;
        return false;
    }
    cfg.icons = new (memory) IconSources{};
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
        strlcpy(cfg.icons->source[i], btn[icon_fields[i]]["source_id"] | "",
                sizeof(cfg.icons->source[i]));
    return true;
}

void retain(uint8_t* data) {
    auto* icons = reinterpret_cast<Config*>(data)->icons;
    if (icons) icons->references.fetch_add(1, std::memory_order_relaxed);
}

void release(uint8_t* data) {
    auto& icons = reinterpret_cast<Config*>(data)->icons;
    if (icons && icons->references.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        icons->~IconSources();
        heap_caps_free(icons);
    }
    icons = nullptr;
}

void visit(const uint8_t* data, WidgetResourceVisitor visitor, void* context) {
    const auto& cfg = *reinterpret_cast<const Config*>(data);
    visitor(WidgetResourceKind::Binding, "widget_progress_min", 0, cfg.minimum, context);
    visitor(WidgetResourceKind::Binding, "widget_progress_max", 0, cfg.maximum, context);
    visitor(WidgetResourceKind::Binding, "widget_progress_units", 0, cfg.units, context);
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
        visitor(WidgetResourceKind::Binding, color_fields[i], i, cfg.active_color[i], context);
    if (cfg.icons) {
        for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
            if (cfg.icons->source[i][0])
                visitor(WidgetResourceKind::MonoIcon, icon_fields[i], i + 1,
                        cfg.icons->source[i], context);
    }
    visitor(WidgetResourceKind::Binding, "widget_progress_inactive_color", 0, cfg.inactive_color, context);
    for (unsigned i = 0; i < reference_count; ++i) {
        visitor(WidgetResourceKind::Binding, reference_values[i], i, cfg.references[i].value, context);
        if (cfg.references[i].value[0])
            visitor(WidgetResourceKind::Binding, reference_colors[i], i, cfg.references[i].color, context);
    }
}

void visit_metadata(JsonObjectConst button, WidgetIconMetadataVisitor visitor, void* context) {
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
        if (button[icon_fields[i]].is<JsonObjectConst>())
            visitor(i + 1, button[icon_fields[i]], context);
}

uint32_t render_key(JsonObjectConst pad, JsonObjectConst button, uint8_t slot) {
    const uint32_t hash = pad_widget_icon_render_key(pad, button, slot, 0, 0);
    return hash ? hash : 1;
}

void attach(WidgetState* runtime, uint8_t page, bool overlay, uint8_t col, uint8_t row) {
    auto& state = *reinterpret_cast<State*>(runtime->data);
    if (!state.icons) return;
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
        state.icons[i] = nullptr;
        if (!state.config->icons->source[i][0]) continue;
        char key[CONFIG_ICON_KEY_MAX_LEN];
        icon_store_build_option_key(page, overlay ? "overlay" : "main", col, row, i + 1, key, sizeof(key));
        IconRef ref{};
        if (icon_store_lookup(key, &ref) && ref.kind == ICON_KIND_MONO) state.icons[i] = ref.dsc;
        else LOGW("Progress", "Icon unavailable for series %u", i + 1);
    }
}

bool has_references(const Config& cfg) {
    for (const auto& reference : cfg.references) if (reference.value[0]) return true;
    return false;
}

struct SortSlot { uint16_t slot; uint32_t key, tie; };

int compare_slot(const void* first, const void* second) {
    const auto& a = *static_cast<const SortSlot*>(first);
    const auto& b = *static_cast<const SortSlot*>(second);
    if (a.key != b.key) return a.key < b.key ? -1 : 1;
    return a.tie < b.tie ? -1 : a.tie > b.tie ? 1 : 0;
}

uint32_t random_next(uint32_t& seed) {
    seed += 0x9e3779b9u;
    uint32_t x = seed;
    x = (x ^ (x >> 16)) * 0x85ebca6bu;
    x = (x ^ (x >> 13)) * 0xc2b2ae35u;
    return x ^ (x >> 16);
}

uint16_t transformed_slot(const State& state, int x, int y) {
    if (state.config->origin == Origin::TopRight || state.config->origin == Origin::BottomRight)
        x = state.columns - 1 - x;
    if (state.config->origin == Origin::BottomLeft || state.config->origin == Origin::BottomRight)
        y = state.rows - 1 - y;
    return static_cast<uint16_t>(y * state.columns + x);
}

bool make_order(State* state) {
    auto* entries = static_cast<SortSlot*>(lv_malloc(sizeof(SortSlot) * state->count));
    if (!entries) return false;
    const int columns = state->columns, rows = state->rows;
    const auto order = state->config->order;
    unsigned used = 0;
    auto append = [&](int x, int y, uint32_t key) {
        const int base = y * columns + x;
        const uint16_t slot = transformed_slot(*state, x, y);
        if (slot >= state->count) return;
        entries[used++] = {slot, key, static_cast<uint32_t>(base)};
    };
    if (order == Order::SpiralIn || order == Order::SpiralOut) {
        int left = 0, right = columns - 1, top = 0, bottom = rows - 1;
        uint32_t rank = 0;
        while (left <= right && top <= bottom) {
            for (int x = left; x <= right; ++x) append(x, top, rank++);
            ++top;
            for (int y = top; y <= bottom; ++y) append(right, y, rank++);
            --right;
            if (top <= bottom) { for (int x = right; x >= left; --x) append(x, bottom, rank++); --bottom; }
            if (left <= right) { for (int y = bottom; y >= top; --y) append(left, y, rank++); ++left; }
        }
    } else {
        uint32_t seed = state->config->seed;
        for (int y = 0; y < rows; ++y) for (int x = 0; x < columns; ++x) {
            uint32_t key = y * columns + x;
            if (order == Order::Columns) key = x * rows + y;
            else if (order == Order::SnakeRows) key = y * columns + (y % 2 ? columns - 1 - x : x);
            else if (order == Order::SnakeColumns) key = x * rows + (x % 2 ? rows - 1 - y : y);
            else if (order == Order::Diagonal) key = (x + y) * (rows + 1) + y;
            else if (order == Order::CenterOut || order == Order::EdgesIn) {
                const int dx = 2 * x - (columns - 1), dy = 2 * y - (rows - 1);
                key = static_cast<uint32_t>(dx * dx + dy * dy);
                if (order == Order::EdgesIn) key = UINT32_MAX - key;
            } else if (order == Order::Random) key = random_next(seed);
            append(x, y, key);
        }
    }
    qsort(entries, used, sizeof(SortSlot), compare_slot);
    for (unsigned rank = 0; rank < used; ++rank) {
        const unsigned source = order == Order::SpiralOut ? used - 1 - rank : rank;
        state->slots[rank] = entries[source].slot;
        // References compare neighboring regions through this inverse map.
        if (has_references(*state->config))
            state->slots[state->count + entries[source].slot] = rank;
    }
    lv_free(entries);
    return used == state->count;
}

void fail(State* state, const char* message) {
    if (!state->error || strcmp(state->error, message)) LOGW("Progress", "%s", message);
    const bool changed = state->valid || !state->error || strcmp(state->error, message);
    state->error = message;
    state->valid = false;
    if (changed && state->object) lv_obj_invalidate(state->object);
}

struct Geometry {
    int cell_w, cell_h, gap_x, gap_y;
};

bool geometry(const Config& cfg, int width, int height, int columns, int rows, Geometry* out) {
    const int auto_gap = static_cast<int>(fminf(width / static_cast<float>(columns),
                                                height / static_cast<float>(rows)) * 0.2f);
    int gap_x = cfg.gap_x < 0 ? auto_gap : cfg.gap_x;
    int gap_y = cfg.gap_y < 0 ? auto_gap : cfg.gap_y;
    if (cfg.gap_x < 0 && columns > 1)
        gap_x = clamp_val(gap_x, 0, (width - columns) / (columns - 1) > 0 ? (width - columns) / (columns - 1) : 0);
    if (cfg.gap_y < 0 && rows > 1)
        gap_y = clamp_val(gap_y, 0, (height - rows) / (rows - 1) > 0 ? (height - rows) / (rows - 1) : 0);
    const int available_w = width - (columns - 1) * gap_x;
    const int available_h = height - (rows - 1) * gap_y;
    if (available_w < columns || available_h < rows) return false;
    float cell_w = available_w / static_cast<float>(columns);
    float cell_h = available_h / static_cast<float>(rows);
    if (cfg.layout == Layout::Grid || cfg.shape == Shape::Circle) {
        const float aspect = cfg.shape == Shape::Circle ? 1 : cfg.aspect;
        cell_w = fminf(cell_w, cell_h * aspect);
        cell_h = cell_w / aspect;
    } else if (cfg.thickness) {
        if (cfg.layout == Layout::Horizontal) cell_h *= cfg.thickness / 100.0f;
        else cell_w *= cfg.thickness / 100.0f;
    }
    int cw = static_cast<int>(floorf(cell_w)), ch = static_cast<int>(floorf(cell_h));
    if (cw < 1 || ch < 1) return false;
    if (!cfg.match_spacing && cfg.gap_x < 0 && cfg.gap_y < 0) {
        if (columns > 1) gap_x = (width - columns * cw) / (columns - 1);
        if (rows > 1) gap_y = (height - rows * ch) / (rows - 1);
    }
    *out = {cw, ch, gap_x, gap_y};
    return true;
}

bool layout(State* state, uint16_t requested, double zero_fraction) {
    const Config& cfg = *state->config;
    const int width = lv_obj_get_content_width(state->parent);
    const int height = lv_obj_get_content_height(state->parent);
    if (width <= 0 || height <= 0) { fail(state, "Insufficient widget space"); return false; }
    const bool automatic = requested == 0;
    const bool fit = automatic || cfg.auto_fit;
    int count = requested, columns = 0, rows = 0;
    Geometry dimensions{};
    if (fit) {
        if (zero_fraction > 0 && cfg.layout == Layout::Grid && cfg.order == Order::Columns &&
            cfg.columns && cfg.columns % 2) {
            fail(state, "Progress auto-fit across zero requires Auto or even columns");
            return false;
        }
        // Grow the preferred pitch gently with the short side: 16..48 pixels.
        const double pitch = clamp_val(2.0 * sqrt(double(LV_MIN(width, height))), 16.0, 48.0);
        const double target = automatic ? clamp_val(
            cfg.layout == Layout::Grid ? double(width) * height / (pitch * pitch) :
            (cfg.layout == Layout::Horizontal ? width : height) / pitch,
            1.0, double(candidate_limit)) : requested;
        bool found = false, best_near = false, best_aligned = false;
        double best_score = DBL_MAX;
        for (int c = 1; c <= LV_MIN(width, int(candidate_limit)); ++c) {
            if ((cfg.layout == Layout::Vertical && c != 1) ||
                (cfg.layout == Layout::Grid && cfg.columns && c != cfg.columns)) continue;
            const int max_rows = cfg.layout == Layout::Horizontal ? 1 :
                LV_MIN(height, int(candidate_limit) / c);
            for (int r = 1; r <= max_rows; ++r) {
                const int n = c * r;
                const int axis = cfg.layout == Layout::Horizontal ? c :
                    cfg.layout == Layout::Vertical || cfg.order == Order::Rows ? r : c;
                if (zero_fraction > 0 && axis % 2) continue;
                Geometry candidate;
                if (!geometry(cfg, width, height, c, r, &candidate)) continue;
                const double distance = fabs(n - target) / target;
                const bool near = fabs(n - target) <= fmax(1.0, target * 0.25);
                if (!automatic && !near) continue;
                const bool aligned = zero_fraction == 0 ||
                    fabs(zero_fraction * axis - round(zero_fraction * axis)) < 1e-6;
                const double utilization = double(n) * candidate.cell_w * candidate.cell_h /
                    (double(width) * height);
                const double score = near ? 2 * distance + 1 - utilization : distance;
                if (!found || (near && !best_near) ||
                    (near == best_near && near && aligned && !best_aligned) ||
                    (near == best_near && (!near || aligned == best_aligned) && score < best_score)) {
                    found = true; best_near = near; best_aligned = aligned; best_score = score;
                    count = n; columns = c; rows = r; dimensions = candidate;
                }
            }
        }
        if (!found) {
            fail(state, automatic ? "Insufficient widget space for Progress auto-fit" :
                "Progress auto-fit cannot fit near the requested count; change count, columns, or spacing");
            return false;
        }
    } else {
        columns = cfg.layout == Layout::Horizontal ? count :
            cfg.layout == Layout::Vertical ? 1 : cfg.columns;
        if (!columns) {
            const float aspect = cfg.shape == Shape::Circle ? 1 : cfg.aspect;
            columns = static_cast<int>(lroundf(sqrtf(count * width / (height * aspect))));
        }
        columns = clamp_val(columns, 1, count);
        rows = (count + columns - 1) / columns;
        if (!geometry(cfg, width, height, columns, rows, &dimensions)) {
            fail(state, "Insufficient widget space"); return false;
        }
    }
    lv_obj_set_size(state->object, width, height);
    lv_obj_set_pos(state->object, 0, 0);
    const int cw = dimensions.cell_w, ch = dimensions.cell_h;
    const int gap_x = dimensions.gap_x, gap_y = dimensions.gap_y;
    const bool rebuild = state->count != count || state->columns != columns || state->rows != rows || !state->slots;
    const bool resized = state->width != width || state->height != height;
    state->width = width; state->height = height;
    state->requested_count = requested;
    state->layout_zero_fraction = zero_fraction;
    state->columns = columns; state->rows = rows;
    state->cell_w = cw; state->cell_h = ch; state->gap_x = gap_x; state->gap_y = gap_y;
    state->left = (width - (columns * cw + (columns - 1) * gap_x)) / 2;
    state->top = (height - (rows * ch + (rows - 1) * gap_y)) / 2;
    if (rebuild) {
        lv_free(state->slots); state->slots = nullptr;
        lv_free(state->motion); state->motion = nullptr;
        state->count = count;
        state->slots = static_cast<uint16_t*>(lv_malloc(sizeof(uint16_t) * count *
            (has_references(cfg) ? 2 : 1)));
        if (!state->slots || !make_order(state)) {
            lv_free(state->slots); state->slots = nullptr;
            fail(state, "Progress allocation failed");
            return false;
        }
        state->valid = false;
    }
    if (resized) state->valid = false;
    state->layout_dirty = false;
    return true;
}

struct UnitRange { double first, last; };

double negative_mirror(const State& state, unsigned rank) {
    if (state.config->layout != Layout::Grid) return 0;
    const unsigned slot = state.slots[rank], col = slot % state.columns, row = slot / state.columns;
    unsigned length, offset;
    if (state.config->order == Order::Rows) {
        length = LV_MIN(state.columns, state.count - row * state.columns);
        const bool right = state.config->origin == Origin::TopRight || state.config->origin == Origin::BottomRight;
        offset = right ? length - 1 - col : col;
    } else {
        length = (state.count - 1 - col) / state.columns + 1;
        const bool bottom = state.config->origin == Origin::BottomLeft || state.config->origin == Origin::BottomRight;
        offset = bottom ? length - 1 - row : row;
    }
    const unsigned first = rank - offset;
    return first + fmin(first + length, state.zero);
}

UnitRange unit_range(const State& state, unsigned rank, double first, double last, bool negative = false) {
    if (negative) {
        if (rank >= state.zero) return {double(rank), double(rank)};
        first = fmax(0, first);
        last = fmin(state.zero, last);
        // Reverse within each negative row/column, not across the whole field.
        // Keep fractional zero capacity in its original physical unit.
        const double mirror = negative_mirror(state, rank);
        if (mirror > 0) {
            const double reflected = mirror - last;
            last = mirror - first;
            first = reflected;
        }
        last = fmin(last, state.zero);
    }
    first = fmax(first, rank);
    last = fmin(last, rank + 1.0);
    return {first, fmax(first, last)};
}

float target_for(const State& state, unsigned rank, double target, double negative = 0) {
    double amount;
    if (state.diverging) {
        const UnitRange positive = unit_range(state, rank, state.zero, target);
        const UnitRange below = unit_range(state, rank, negative, state.zero, true);
        amount = clamp_val(positive.last - positive.first + below.last - below.first, 0.0, 1.0);
    } else {
        amount = clamp_val(target - rank, 0.0, 1.0);
    }
    if (state.config->partial == Partial::Whole) return amount >= 0.5 ? 1 : 0;
    return static_cast<float>(amount);
}

struct Sample { float value, phase; };
float transition(uint32_t elapsed, uint16_t duration) {
    const float t = duration ? clamp_val(elapsed / static_cast<float>(duration), 0.0f, 1.0f) : 1;
    return t * t * (3 - 2 * t);
}

Sample sample(const Motion& motion, uint32_t now, uint16_t duration) {
    if (!motion.running) return {motion.to, motion.phase_to};
    const uint32_t elapsed = now - motion.started;
    if (elapsed < motion.delay) return {motion.from, motion.phase_from};
    const float eased = transition(elapsed - motion.delay, duration);
    return {motion.from + (motion.to - motion.from) * eased,
            motion.phase_from + (motion.phase_to - motion.phase_from) * eased};
}

bool animate(const State& state) {
    return state.valid && state.config->effect != Effect::None && state.config->duration &&
        !DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER;
}

float color_boundary(const State& state, unsigned series, uint32_t now, bool negative = false) {
    const ColorMotion& motion = negative ? state.negative_colors : state.colors;
    const float t = motion.running ? transition(now - motion.started, state.config->duration) : 1;
    return motion.from[series] + (motion.to[series] - motion.from[series]) * t;
}

unsigned whole_series(const State& state, unsigned rank, uint32_t now) {
    unsigned selected = 0;
    double largest = 0;
    // Overlaps subtract rounded float boundaries; allow for both endpoints.
    const double tolerance = 2.0 * FLT_EPSILON * state.count;
    for (unsigned series = 0; series < state.series_count; ++series) {
        double amount = 0;
        for (unsigned side = 0; side < (state.diverging ? 2u : 1u); ++side) {
            const double previous = series ? color_boundary(state, series - 1, now, side != 0) :
                state.diverging ? state.zero : 0;
            const double next = !state.diverging && state.series_count == 1 ? state.count :
                color_boundary(state, series, now, side != 0);
            const UnitRange range = unit_range(state, rank, fmin(previous, next),
                fmax(previous, next), side != 0);
            amount += range.last - range.first;
        }
        if (amount > largest && (largest == 0 || amount - largest > tolerance)) {
            largest = amount;
            selected = series;
        }
    }
    return selected;
}

bool retarget_colors(State* state, const float* boundaries, uint32_t now, bool negative = false) {
    ColorMotion& colors = negative ? state->negative_colors : state->colors;
    bool changed = false;
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
        changed |= boundaries[i] != colors.to[i];
    if (!changed && state->valid) return false;
    bool visible = state->target > state->negative_target;
    for (unsigned i = 0; !visible && state->motion && i < state->count; ++i) {
        const Sample current = sample(state->motion[i], now, state->config->duration);
        visible = current.value > 0 && current.phase > 0;
    }
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
        colors.from[i] = color_boundary(*state, i, now, negative);
        colors.to[i] = boundaries[i];
    }
    colors.started = now;
    colors.running = changed && visible && animate(*state);
    return true;
}

void retarget(State* state, double target, uint32_t now, double negative = 0) {
    const Config& cfg = *state->config;
    if (!animate(*state)) {
        lv_free(state->motion); state->motion = nullptr;
        state->target = target;
        state->negative_target = negative;
        return;
    }
    if (!state->motion) {
        state->motion = static_cast<Motion*>(lv_malloc(sizeof(Motion) * state->count));
        if (!state->motion) { fail(state, "Progress animation allocation failed"); return; }
        for (unsigned i = 0; i < state->count; ++i) {
            const float value = target_for(*state, i, state->target, state->negative_target);
            state->motion[i] = {value, value, value > 0 ? 1.0f : 0.0f,
                                value > 0 ? 1.0f : 0.0f, now, 0, false};
        }
    }
    unsigned changed = 0;
    for (unsigned i = 0; i < state->count; ++i)
        if (target_for(*state, i, state->target, state->negative_target) != target_for(*state, i, target, negative)) ++changed;
    unsigned sequence = 0;
    const bool decreasing = target < state->target;
    for (unsigned j = 0; j < state->count; ++j) {
        unsigned i = decreasing ? state->count - 1 - j : j;
        if (state->diverging) {
            const unsigned pivot = static_cast<unsigned>(floor(state->zero));
            const unsigned positive_count = state->count - pivot;
            if (j < positive_count)
                i = decreasing ? state->count - 1 - j : pivot + j;
            else {
                const unsigned step = j - positive_count;
                i = negative > state->negative_target ? step : pivot - 1 - step;
                const double mirror = negative_mirror(*state, i);
                if (mirror > 0) i = static_cast<unsigned>(floor(mirror)) - 1 - i;
            }
        }
        const float old_target = target_for(*state, i, state->target, state->negative_target);
        const float new_target = target_for(*state, i, target, negative);
        if (old_target == new_target) continue;
        Motion& motion = state->motion[i];
        const Sample current = sample(motion, now, cfg.duration);
        const uint16_t delay = changed > 1 ? static_cast<uint16_t>(sequence * cfg.stagger / (changed - 1)) : 0;
        ++sequence;
        float from = current.value, to = new_target;
        if (cfg.effect == Effect::Pop) {
            if (current.phase == 0) from = new_target;
            if (new_target == 0) to = from;
        }
        motion = {from, to, current.phase, new_target > 0 ? 1.0f : 0.0f,
                  now, delay, true};
    }
    state->target = target;
    state->negative_target = negative;
}

Direction fill_direction(const State& state) {
    const Config& cfg = *state.config;
    if (cfg.direction != Direction::Auto) return cfg.direction;
    if (cfg.layout == Layout::Vertical || (cfg.layout == Layout::Grid && cfg.order == Order::Columns && state.diverging))
        return cfg.origin == Origin::BottomLeft || cfg.origin == Origin::BottomRight ? Direction::Up : Direction::Down;
    return cfg.origin == Origin::TopRight || cfg.origin == Origin::BottomRight ? Direction::Left : Direction::Right;
}

void draw_shape(lv_layer_t* layer, lv_area_t area, const Config& cfg, uint32_t color,
                uint8_t opacity, bool outline) {
    if (area.x2 < area.x1 || area.y2 < area.y1 || !opacity) return;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = cfg.shape == Shape::Circle ? LV_RADIUS_CIRCLE :
        LV_MIN(lv_area_get_width(&area), lv_area_get_height(&area)) * cfg.rounding / 100;
    dsc.bg_color = lv_color_hex(color);
    dsc.bg_opa = outline ? static_cast<uint8_t>(LV_OPA_TRANSP) : opacity;
    dsc.border_color = lv_color_hex(color);
    dsc.border_opa = opacity;
    dsc.border_width = outline ? LV_MIN(cfg.inactive_outline_width,
        LV_MIN(lv_area_get_width(&area), lv_area_get_height(&area))) : 0;
    lv_draw_rect(layer, &dsc, &area);
}

void draw_series(lv_layer_t* layer, const lv_area_t& area, const State& state,
                 unsigned series, uint8_t opacity) {
    if (!state.config->icons || !state.config->icons->source[series][0]) {
        draw_shape(layer, area, *state.config, state.active_color[series], opacity, false);
        return;
    }
    const lv_image_dsc_t* icon = state.icons ? state.icons[series] : nullptr;
    if (!icon || !icon->header.w || !icon->header.h ||
        area.x2 < area.x1 || area.y2 < area.y1 || !opacity) return;
    lv_draw_image_dsc_t dsc;
    lv_draw_image_dsc_init(&dsc);
    dsc.src = icon;
    dsc.recolor = lv_color_hex(state.active_color[series]);
    dsc.recolor_opa = LV_OPA_COVER;
    dsc.opa = opacity;
    const uint32_t scale = LV_MIN(
        static_cast<uint32_t>(state.cell_w) * LV_SCALE_NONE / icon->header.w,
        static_cast<uint32_t>(state.cell_h) * LV_SCALE_NONE / icon->header.h);
    dsc.scale_x = LV_MAX(1U, static_cast<uint32_t>(
        static_cast<uint64_t>(scale) * lv_area_get_width(&area) / state.cell_w));
    dsc.scale_y = LV_MAX(1U, static_cast<uint32_t>(
        static_cast<uint64_t>(scale) * lv_area_get_height(&area) / state.cell_h));
    dsc.pivot = {0, 0};
    lv_area_t image_area = area;
    const int width = icon->header.w * dsc.scale_x / LV_SCALE_NONE;
    const int height = icon->header.h * dsc.scale_y / LV_SCALE_NONE;
    image_area.x1 += (lv_area_get_width(&area) - width) / 2;
    image_area.y1 += (lv_area_get_height(&area) - height) / 2;
    image_area.x2 = image_area.x1 + icon->header.w - 1;
    image_area.y2 = image_area.y1 + icon->header.h - 1;
    lv_draw_image(layer, &dsc, &image_area);
}

lv_area_t scaled_area(lv_area_t area, float sx, float sy) {
    const int w = lv_area_get_width(&area), h = lv_area_get_height(&area);
    const int nw = clamp_val(static_cast<int>(lroundf(w * sx)), 0, w);
    const int nh = clamp_val(static_cast<int>(lroundf(h * sy)), 0, h);
    area.x1 += (w - nw) / 2; area.y1 += (h - nh) / 2;
    area.x2 = area.x1 + nw - 1; area.y2 = area.y1 + nh - 1;
    return area;
}

void clip_segment(lv_layer_t* layer, const lv_area_t& area, float start, float end, Direction direction) {
    const int w = lv_area_get_width(&area), h = lv_area_get_height(&area);
    const int length = direction == Direction::Up || direction == Direction::Down ? h : w;
    const int first = static_cast<int>(lroundf(length * start));
    const int last = static_cast<int>(lroundf(length * end));
    lv_area_t clip = area;
    if (direction == Direction::Right) { clip.x1 += first; clip.x2 = area.x1 + last - 1; }
    else if (direction == Direction::Left) { clip.x1 = area.x2 - last + 1; clip.x2 -= first; }
    else if (direction == Direction::Down) { clip.y1 += first; clip.y2 = area.y1 + last - 1; }
    else { clip.y1 = area.y2 - last + 1; clip.y2 -= first; }
    layer->_clip_area.x1 = LV_MAX(layer->_clip_area.x1, clip.x1);
    layer->_clip_area.y1 = LV_MAX(layer->_clip_area.y1, clip.y1);
    layer->_clip_area.x2 = LV_MIN(layer->_clip_area.x2, clip.x2);
    layer->_clip_area.y2 = LV_MIN(layer->_clip_area.y2, clip.y2);
}

void clip_fill(lv_layer_t* layer, const lv_area_t& area, float amount, Direction direction) {
    clip_segment(layer, area, 0, amount, direction);
}

struct ReferenceArea { float x1, y1, x2, y2; };

UnitRange reference_range(const State& state, unsigned rank, float position) {
    return unit_range(state, rank, 0, position, state.diverging && position < state.zero);
}

ReferenceArea reference_area(const State& state, unsigned slot, float position, bool tile = false) {
    const unsigned col = slot % state.columns, row = slot / state.columns;
    const int x = state.left + col * (state.cell_w + state.gap_x);
    const int y = state.top + row * (state.cell_h + state.gap_y);
    // Tiles meet halfway across gaps, independently of the drawn unit size.
    ReferenceArea area{
        float(col ? x - state.gap_x / 2 : x),
        float(row ? y - state.gap_y / 2 : y),
        float(x + state.cell_w + (col + 1 < state.columns ? state.gap_x - state.gap_x / 2 : 0)),
        float(y + state.cell_h + (row + 1 < state.rows ? state.gap_y - state.gap_y / 2 : 0))
    };
    if (tile) return area;
    const unsigned rank = state.slots[state.count + slot];
    const UnitRange range = reference_range(state, rank, position);
    const float first = range.first - rank, last = range.last - rank;
    if (last <= first) { area.x2 = area.x1; area.y2 = area.y1; }
    else {
        switch (fill_direction(state)) {
            case Direction::Right:
                if (first > 0) area.x1 = x + state.cell_w * first;
                if (last < 1) area.x2 = x + state.cell_w * last;
                break;
            case Direction::Left:
                if (first > 0) area.x2 = x + state.cell_w * (1 - first);
                if (last < 1) area.x1 = x + state.cell_w * (1 - last);
                break;
            case Direction::Down:
                if (first > 0) area.y1 = y + state.cell_h * first;
                if (last < 1) area.y2 = y + state.cell_h * last;
                break;
            default:
                if (first > 0) area.y2 = y + state.cell_h * (1 - first);
                if (last < 1) area.y1 = y + state.cell_h * (1 - last);
                break;
        }
    }
    return area;
}

void draw_reference(lv_layer_t* layer, const lv_area_t& bounds, const State& state, unsigned index) {
    const float position = state.reference_position[index];
    if (!isfinite(position)) return;
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(state.reference_color[index]);
    line.width = 2;
    const uint8_t pattern = state.config->references[index].pattern;
    line.dash_width = pattern == 1 ? 2 : pattern == 2 ? 6 : 0;
    line.dash_gap = pattern ? 4 : 0;
    auto segment = [&](float x1, float y1, float x2, float y2) {
        if (x1 == x2 && y1 == y2) return;
        line.p1 = {lv_value_precise_t(bounds.x1 + x1), lv_value_precise_t(bounds.y1 + y1)};
        line.p2 = {lv_value_precise_t(bounds.x1 + x2), lv_value_precise_t(bounds.y1 + y2)};
        lv_draw_line(layer, &line);
    };
    auto edge = [&](const ReferenceArea& a, const ReferenceArea& b, float coordinate, bool vertical) {
        auto coverage = [&](const ReferenceArea& area, float& first, float& last) {
            if (area.x2 <= area.x1 || area.y2 <= area.y1 ||
                (vertical ? coordinate < area.x1 || coordinate > area.x2 :
                            coordinate < area.y1 || coordinate > area.y2)) {
                first = last = 0;
                return;
            }
            first = vertical ? area.y1 : area.x1;
            last = vertical ? area.y2 : area.x2;
        };
        float a1, a2, b1, b2;
        coverage(a, a1, a2);
        coverage(b, b1, b2);
        auto difference = [&](float first, float last, float other_first, float other_last) {
            auto emit = [&](float start, float end) {
                if (end <= start) return;
                if (vertical) segment(coordinate, start, coordinate, end);
                else segment(start, coordinate, end, coordinate);
            };
            if (other_last <= first || other_first >= last) emit(first, last);
            else {
                emit(first, fminf(last, other_first));
                emit(fmaxf(first, other_last), last);
            }
        };
        difference(a1, a2, b1, b2);
        difference(b1, b2, a1, a2);
    };
    const Config& cfg = *state.config;
    const bool vertical = cfg.layout == Layout::Vertical ||
        (cfg.layout == Layout::Grid && cfg.order == Order::Rows);
    for (unsigned slot = 0; slot < state.count; ++slot) {
        const unsigned col = slot % state.columns;
        const ReferenceArea tile = reference_area(state, slot, position, true);
        const ReferenceArea area = reference_area(state, slot, position);
        if (col + 1 < state.columns && slot + 1 < state.count)
            edge(area, reference_area(state, slot + 1, position), tile.x2, true);
        if (slot + state.columns < state.count)
            edge(area, reference_area(state, slot + state.columns, position), tile.y2, false);
        const unsigned rank = state.slots[state.count + slot];
        const UnitRange range = reference_range(state, rank, position);
        if (range.last > range.first) {
            const Direction direction = fill_direction(state);
            auto cut = [&](double position, bool first) {
                if (position <= rank || position >= rank + 1.0) return;
                if (direction == Direction::Right || direction == Direction::Left) {
                    const float x = first == (direction == Direction::Right) ? area.x1 : area.x2;
                    segment(x, tile.y1, x, tile.y2);
                } else {
                    const float y = first == (direction == Direction::Down) ? area.y1 : area.y2;
                    segment(tile.x1, y, tile.x2, y);
                }
            };
            cut(range.first, true);
            cut(range.last, false);
        }
        if (position == 0 || position == state.count) {
            const bool start = position == 0;
            const unsigned end_slot = state.slots[start ? 0 : state.count - 1];
            const bool reverse = vertical ? cfg.origin == Origin::BottomLeft || cfg.origin == Origin::BottomRight :
                cfg.origin == Origin::TopRight || cfg.origin == Origin::BottomRight;
            if (vertical && slot / state.columns == end_slot / state.columns) {
                const float y = start != reverse ? tile.y1 : tile.y2;
                segment(tile.x1, y, tile.x2, y);
            } else if (!vertical && col == end_slot % state.columns) {
                const float x = start != reverse ? tile.x1 : tile.x2;
                segment(x, tile.y1, x, tile.y2);
            }
        }
    }
}

void draw(lv_event_t* event) {
    auto* state = static_cast<State*>(lv_event_get_user_data(event));
    lv_layer_t* layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(state->object, &bounds);
    if (!state->valid) {
        lv_draw_label_dsc_t label;
        lv_draw_label_dsc_init(&label);
        label.color = lv_obj_get_style_text_color(state->parent, LV_PART_MAIN);
        label.font = lv_obj_get_style_text_font(state->parent, LV_PART_MAIN);
        label.text = state->error ? state->error : "Progress unavailable";
        label.text_static = 1;
        label.align = LV_TEXT_ALIGN_CENTER;
        lv_draw_label(layer, &label, &bounds);
        return;
    }
    const Config& cfg = *state->config;
    const Inactive inactive = cfg.inactive == Inactive::Auto ?
        (state->monochrome ? Inactive::Outline : Inactive::Filled) : cfg.inactive;
    const uint32_t now = lv_tick_get();
    float boundaries[MAX_WIDGET_BINDINGS - 1];
    for (unsigned i = 0; i + 1 < state->series_count; ++i)
        boundaries[i] = color_boundary(*state, i, now);
    for (unsigned rank = 0; rank < state->count; ++rank) {
        const int slot = state->slots[rank], col = slot % state->columns, row = slot / state->columns;
        lv_area_t area{bounds.x1 + state->left + col * (state->cell_w + state->gap_x),
                       bounds.y1 + state->top + row * (state->cell_h + state->gap_y), 0, 0};
        area.x2 = area.x1 + state->cell_w - 1; area.y2 = area.y1 + state->cell_h - 1;
        Sample value{target_for(*state, rank, state->target, state->negative_target), 1};
        if (state->motion) value = sample(state->motion[rank], now, cfg.duration);
        const float phase = clamp_val(value.phase, 0.0f, 1.0f);
        const bool flip_back = cfg.effect == Effect::Flip && phase < 0.5f;
        if (inactive != Inactive::Hidden && (value.value < 1 || phase < 1)) {
            float scale = cfg.inactive_size / 100.0f;
            lv_area_t track = scaled_area(area, scale, scale);
            if (cfg.effect == Effect::Flip && state->motion && state->motion[rank].running) {
                if (!flip_back) track.x2 = track.x1 - 1;
                else track = scaled_area(track, 1 - phase * 2, 1);
            }
            const uint8_t opacity = !strcmp(cfg.inactive_color, "auto") && !state->monochrome
                ? 64 : 255;
            draw_shape(layer, track, cfg, state->inactive_color, opacity,
                       inactive == Inactive::Outline);
        }
        if (value.value <= 0 || phase <= 0) continue;
        float active = clamp_val(value.value, 0.0f, 1.0f);
        lv_area_t active_area = area;
        if (cfg.partial == Partial::Size) {
            const float base = inactive == Inactive::Hidden ? 0 : cfg.inactive_size / 100.0f;
            active_area = scaled_area(area, base + (1 - base) * active, base + (1 - base) * active);
        }
        float scale = 1;
        if (cfg.effect == Effect::Grow) scale = phase;
        else if (cfg.effect == Effect::Pop) scale = fminf(1.15f, phase + 0.555f * sinf(3.14159265f * phase));
        if (scale > 1) {
            const int free_left = col ? state->gap_x / 2 : state->left;
            const int free_right = col + 1 < state->columns ? state->gap_x / 2 :
                state->width - state->left - state->columns * state->cell_w -
                    (state->columns - 1) * state->gap_x;
            const int free_top = row ? state->gap_y / 2 : state->top;
            const int free_bottom = row + 1 < state->rows ? state->gap_y / 2 :
                state->height - state->top - state->rows * state->cell_h -
                    (state->rows - 1) * state->gap_y;
            const int dx = LV_MIN(LV_MIN(free_left, free_right),
                static_cast<int>(lroundf(lv_area_get_width(&active_area) * (scale - 1) / 2)));
            const int dy = LV_MIN(LV_MIN(free_top, free_bottom),
                static_cast<int>(lroundf(lv_area_get_height(&active_area) * (scale - 1) / 2)));
            active_area.x1 -= dx; active_area.x2 += dx; active_area.y1 -= dy; active_area.y2 += dy;
        } else if (scale < 1) active_area = scaled_area(active_area, scale, scale);
        if (cfg.effect == Effect::Flip) {
            if (flip_back) continue;
            active_area = scaled_area(active_area, phase * 2 - 1, 1);
        }
        const lv_area_t saved = layer->_clip_area;
        if (cfg.partial == Partial::Fill && !state->diverging) clip_fill(layer, active_area, active, fill_direction(*state));
        if (cfg.effect == Effect::Wipe && (!state->diverging || cfg.partial == Partial::Whole)) {
            const bool reverse = state->diverging && rank < state->zero && cfg.layout != Layout::Grid;
            clip_segment(layer, active_area, reverse ? 1 - phase : 0,
                         reverse ? 1 : phase, fill_direction(*state));
        }
        const uint8_t opacity = cfg.effect == Effect::Fade ? static_cast<uint8_t>(lroundf(phase * 255)) : 255;
        if (cfg.partial == Partial::Whole) {
            draw_series(layer, active_area, *state, whole_series(*state, rank, now), opacity);
            layer->_clip_area = saved;
            continue;
        }
        const lv_area_t visible = layer->_clip_area;
        if (state->diverging) {
            const UnitRange positive = unit_range(*state, rank, state->zero,
                color_boundary(*state, state->series_count - 1, now));
            const UnitRange negative = unit_range(*state, rank,
                color_boundary(*state, state->series_count - 1, now, true), state->zero, true);
            const double negative_size = negative.last - negative.first;
            const double total = positive.last - positive.first + negative_size;
            if (total <= 0) { layer->_clip_area = saved; continue; }
            for (unsigned side = 0; side < 2; ++side) {
                float previous = state->zero;
                for (unsigned series = 0; series < state->series_count; ++series) {
                    const float next = color_boundary(*state, series, now, side != 0);
                    const UnitRange range = unit_range(*state, rank, fminf(previous, next),
                        fmaxf(previous, next), side != 0);
                    previous = next;
                    if (range.last <= range.first) continue;
                    const double base = cfg.partial == Partial::Fill ? rank :
                        side ? negative.first : positive.first - negative_size;
                    const double span = cfg.partial == Partial::Fill ? 1 : total;
                    float start = (range.first - base) / span, end = (range.last - base) / span;
                    if (cfg.effect == Effect::Wipe) {
                        if (side && cfg.layout != Layout::Grid) start = end - (end - start) * phase;
                        else end = start + (end - start) * phase;
                    }
                    layer->_clip_area = visible;
                    clip_segment(layer, active_area, start, end, fill_direction(*state));
                    draw_series(layer, active_area, *state, series, opacity);
                }
            }
            layer->_clip_area = saved;
            continue;
        }
        float start = 0;
        for (unsigned series = 0; series < state->series_count; ++series) {
            // Size partitions the scaled shape; Fill partitions the full shape before clipping.
            const float end = series + 1 == state->series_count ? 1 :
                clamp_val((boundaries[series] - rank) /
                    (cfg.partial == Partial::Size ? active : 1), 0.0f, 1.0f);
            if (end > start) {
                layer->_clip_area = visible;
                clip_segment(layer, active_area, start, end, fill_direction(*state));
                draw_series(layer, active_area, *state, series, opacity);
            }
            start = end;
        }
        layer->_clip_area = saved;
    }
    for (unsigned i = 0; i < reference_count; ++i) {
        bool superseded = false;
        for (unsigned j = i + 1; j < reference_count; ++j)
            superseded |= state->reference_position[i] == state->reference_position[j];
        if (!superseded) draw_reference(layer, bounds, *state, i);
    }
}

void parent_event(lv_event_t* event) {
    auto* state = static_cast<State*>(lv_event_get_user_data(event));
    if (lv_event_get_target_obj(event) != state->parent) return;
    if (lv_event_get_code(event) == LV_EVENT_DELETE) state->parent = nullptr;
    else state->layout_dirty = true;
}

void object_deleted(lv_event_t* event) {
    auto* state = static_cast<State*>(lv_event_get_user_data(event));
    state->object = nullptr;
}

void create(lv_obj_t* parent, const WidgetConfig* widget, const ScreenButtonConfig*,
            const PadRect*, const UIScaleInfo*, WidgetState* runtime) {
    auto* state = new (runtime->data) State{};
    state->parent = parent;
    state->config = reinterpret_cast<const Config*>(widget->data);
    if (state->config->icons) {
        state->icons = static_cast<const lv_image_dsc_t**>(heap_caps_malloc(
            MAX_WIDGET_BINDINGS * sizeof(lv_image_dsc_t*), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!state->icons) {
            LOGE("Progress", "PSRAM allocation failed for icon references");
            return;
        }
        memset(state->icons, 0, MAX_WIDGET_BINDINGS * sizeof(lv_image_dsc_t*));
    }
    state->active = true;
    state->layout_dirty = true;
    state->object = lv_obj_create(parent);
    if (!state->object) { LOGE("Progress", "Cannot create drawing object"); return; }
    lv_obj_remove_style_all(state->object);
    lv_obj_remove_flag(state->object, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(state->object, LV_OBJ_FLAG_SCROLLABLE);
    if (!lv_obj_add_event_cb(state->object, draw, LV_EVENT_DRAW_MAIN, state) ||
        !lv_obj_add_event_cb(state->object, object_deleted, LV_EVENT_DELETE, state) ||
        !lv_obj_add_event_cb(parent, parent_event, LV_EVENT_SIZE_CHANGED, state) ||
        !lv_obj_add_event_cb(parent, parent_event, LV_EVENT_DELETE, state)) {
        LOGE("Progress", "Cannot register drawing callbacks");
        lv_obj_remove_event_cb_with_user_data(parent, parent_event, state);
        lv_obj_delete(state->object);
        state->object = nullptr;
    }
}

double scale_position(double value, double minimum, double maximum, uint16_t count) {
    if (value <= minimum) return 0;
    if (value >= maximum) return count;
    const double denominator = maximum - minimum;
    const double numerator = value - minimum;
    const double position = isfinite(denominator) && isfinite(numerator) && numerator <= DBL_MAX / count
        ? numerator * count / denominator
        : ((value / 2 - minimum / 2) / (maximum / 2 - minimum / 2)) * count;
    return clamp_val(position, 0.0, static_cast<double>(count));
}

void tick(lv_obj_t*, const WidgetConfig* widget, WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    if (!state->object || !state->parent || !state->active) return;
    const Config& cfg = *state->config;
    if (!cfg.valid) { fail(state, "Invalid Progress configuration"); return; }
    if (cfg.icons) {
        for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
            if ((i == 0 || widget->data_binding[i][0]) && cfg.icons->source[i][0] &&
                (!state->icons || !state->icons[i])) {
                fail(state, "Progress icon unavailable"); return;
            }
        }
    }
    double minimum, maximum, units = 0;
    const bool automatic = !strcmp(cfg.units, "auto");
    if (!resolve_number(cfg.minimum, &minimum) || !resolve_number(cfg.maximum, &maximum) ||
        (!automatic && (!resolve_number(cfg.units, &units) ||
            units < 1 || units > candidate_limit || floor(units) != units)) || maximum <= minimum) {
        fail(state, "Progress unavailable");
        return;
    }
    const uint16_t requested = static_cast<uint16_t>(units);
    state->series_count = 1;
    for (unsigned i = 1; i < MAX_WIDGET_BINDINGS; ++i)
        if (widget->data_binding[i][0]) state->series_count = i + 1;
    const bool stacked = state->series_count > 1;
    const bool diverging = minimum < 0 && maximum > 0;
    if (diverging && cfg.invert) {
        fail(state, "Diverging Progress cannot be inverted"); return;
    }
    if (diverging && cfg.order != Order::Rows && cfg.order != Order::Columns) {
        fail(state, "Diverging Progress requires Rows or Columns order"); return;
    }
    if (!diverging && stacked && (minimum != 0 || cfg.invert)) {
        fail(state, "Stacked Progress requires minimum zero and no inversion"); return;
    }
    const double zero_fraction = diverging ? scale_position(0, minimum, maximum, 1) : 0;
    const int w = lv_obj_get_content_width(state->parent), h = lv_obj_get_content_height(state->parent);
    if (state->layout_dirty || requested != state->requested_count ||
        zero_fraction != state->layout_zero_fraction || w != state->width || h != state->height || !state->slots) {
        if (!layout(state, requested, zero_fraction)) return;
    }
    const uint16_t count = state->count;
    const double zero = diverging ? scale_position(0, minimum, maximum, count) : 0;
    if (diverging != state->diverging || zero != state->zero) {
        state->valid = false;
        state->diverging = diverging;
        state->zero = zero;
    }
    double value = 0, negative_value = 0;
    float boundaries[MAX_WIDGET_BINDINGS]{}, negative_boundaries[MAX_WIDGET_BINDINGS]{};
    for (unsigned i = 0; i < state->series_count; ++i) {
        double amount = 0;
        if (widget->data_binding[i][0] && !resolve_number(widget->data_binding[i], &amount)) {
            fail(state, "Progress unavailable"); return;
        }
        if (!diverging && stacked && amount < 0) {
            fail(state, "Stacked Progress requires nonnegative series"); return;
        }
        // Saturate before adding so large finite contributions cannot overflow.
        if (diverging) {
            if (amount < 0) negative_value += fmin(-amount, -minimum - negative_value);
            else value += fmin(amount, maximum - value);
            boundaries[i] = zero + (count - zero) * (value / maximum);
            negative_boundaries[i] = zero - zero * (negative_value / -minimum);
        } else {
            value = stacked ? value + fmin(amount, maximum - value) : amount;
            boundaries[i] = stacked ? static_cast<float>(value / maximum * count) : 0;
        }
    }
    for (unsigned i = state->series_count; i < MAX_WIDGET_BINDINGS; ++i) {
        boundaries[i] = diverging ? boundaries[state->series_count - 1] : static_cast<float>(count);
        negative_boundaries[i] = diverging ? negative_boundaries[state->series_count - 1] : 0;
    }
    bool monochrome = false;
#if HAS_LVGL_EPAPER
    monochrome = display_manager_get_presentation_mode() == EPAPER_RENDER_MODE_BW;
#endif
    const lv_color_t foreground = lv_obj_get_style_text_color(state->parent, LV_PART_MAIN);
    uint32_t inactive = lv_color_to_u32(foreground) & 0xFFFFFFu;
    bool color_changed = false;
    for (unsigned i = 0; i < state->series_count; ++i) {
        uint32_t active = inactive;
        if ((i == 0 || widget->data_binding[i][0]) && strcmp(cfg.active_color[i], "auto") &&
            !resolve_color(cfg.active_color[i], &active)) {
            fail(state, "Progress color unavailable"); return;
        }
        color_changed |= state->active_color[i] != active;
        state->active_color[i] = active;
    }
    if (cfg.inactive != Inactive::Hidden) {
        if (strcmp(cfg.inactive_color, "auto")) {
            if (!resolve_color(cfg.inactive_color, &inactive)) { fail(state, "Progress color unavailable"); return; }
        }
    }
    color_changed |= state->inactive_color != inactive || state->monochrome != monochrome;
    state->inactive_color = inactive; state->monochrome = monochrome;
    for (unsigned i = 0; i < reference_count; ++i) {
        float position = NAN;
        uint32_t color = lv_color_to_u32(foreground) & 0xFFFFFFu;
        const auto& reference = cfg.references[i];
        if (reference.value[0]) {
            double reference_value;
            if (!resolve_number(reference.value, &reference_value)) {
                fail(state, "Progress reference unavailable"); return;
            }
            if (strcmp(reference.color, "auto") && !resolve_color(reference.color, &color)) {
                fail(state, "Progress reference color unavailable"); return;
            }
            if (reference_value >= minimum && reference_value <= maximum) {
                position = scale_position(reference_value, minimum, maximum, count);
                if (cfg.invert) position = count - position;
            }
        }
        color_changed |= (!(isnan(position) && isnan(state->reference_position[i])) &&
            position != state->reference_position[i]) || color != state->reference_color[i];
        state->reference_position[i] = position;
        state->reference_color[i] = color;
    }
    double target = diverging ? boundaries[state->series_count - 1] : scale_position(value, minimum, maximum, count);
    const double negative_target = diverging ? negative_boundaries[state->series_count - 1] : 0;
    if (!isfinite(target) || !isfinite(negative_target)) { fail(state, "Progress unavailable"); return; }
    if (cfg.invert) target = count - target;
    const bool first = !state->valid;
    bool changed = first || target != state->target || negative_target != state->negative_target;
    if (!diverging && changed && !first && cfg.partial == Partial::Whole &&
        round(target) == round(state->target)) {
        state->target = target;
        changed = false;
    }
    bool boundaries_changed = retarget_colors(state, boundaries, lv_tick_get());
    boundaries_changed |= retarget_colors(state, negative_boundaries, lv_tick_get(), true);
    if (changed) retarget(state, target, lv_tick_get(), negative_target);
    if (state->error && !state->valid && !first) return;
    if (first) { state->valid = true; state->error = nullptr; }
    if (changed || color_changed || boundaries_changed) lv_obj_invalidate(state->object);
    if (!state->motion && !state->colors.running && !state->negative_colors.running) return;
    const uint32_t now = lv_tick_get();
    if (now - state->last_frame < frame_interval) return;
    state->last_frame = now;
    bool moving = state->colors.running || state->negative_colors.running;
    if (state->colors.running && now - state->colors.started >= cfg.duration)
        state->colors.running = false;
    if (state->negative_colors.running && now - state->negative_colors.started >= cfg.duration)
        state->negative_colors.running = false;
    for (unsigned i = 0; state->motion && i < state->count; ++i) {
        Motion& motion = state->motion[i];
        if (!motion.running) continue;
        if (now - motion.started >= static_cast<uint32_t>(motion.delay) + cfg.duration) motion.running = false;
        moving = true;
    }
    if (moving) lv_obj_invalidate(state->object);
}

void hide(WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    state->active = false;
    state->valid = false;
    state->colors.running = false;
    lv_free(state->motion); state->motion = nullptr;
}

void show(WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    state->active = true;
    state->valid = false;
}

void destroy(WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    if (state->parent) lv_obj_remove_event_cb_with_user_data(state->parent, parent_event, state);
    if (state->object) lv_obj_delete(state->object);
    lv_free(state->slots); state->slots = nullptr;
    lv_free(state->motion); state->motion = nullptr;
    state->active = false;
    heap_caps_free(state->icons); state->icons = nullptr;
}

#if HAS_MCP
void describe(JsonObject& out) {
    JsonArray fields = out.createNestedArray("config_fields");
    auto add_choice = [&](const char* name, const char* initial, const auto& options) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "string"; field["default"] = initial;
        JsonArray values = field.createNestedArray("enum");
        for (const char* option : options) values.add(option);
        return field;
    };
    auto numeric = [&](const char* name, double low, double high, double initial) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "number"; field["minimum"] = low;
        field["maximum"] = high; field["default"] = initial;
    };
    for (const char* name : {"widget_progress_min", "widget_progress_max", "widget_progress_units"}) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "number"; field["bindable"] = true;
        field["max_length"] = CONFIG_BINDABLE_SHORT_LEN - 1;
        field["default"] = !strcmp(name, "widget_progress_min") ? 0 :
            !strcmp(name, "widget_progress_max") ? 100 : 0;
        if (!strcmp(name, "widget_progress_units")) {
            field["default"] = "auto";
            field["minimum"] = 1; field["maximum"] = candidate_limit;
            field["description"] = "Auto chooses density from available pixels and fits a complete grid. A positive integer or binding is exact unless widget_progress_auto_fit is true. Space and memory limits apply.";
        } else {
            field["description"] = "Finite number or binding. A resolved range with min < 0 < max automatically stacks each sign independently around zero; requires no inversion and Rows or Columns order.";
        }
    }
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
        JsonObject field = fields.createNestedObject();
        field["name"] = color_fields[i]; field["type"] = "color"; field["bindable"] = true;
        field["default"] = color_defaults[i]; field["max_length"] = CONFIG_COLOR_MAX_LEN - 1;
        JsonObject icon = fields.createNestedObject();
        icon["name"] = icon_fields[i]; icon["type"] = "object";
        icon["description"] = "Optional Material icon metadata (source_id, catalog_id, kind: mono). Overrides the shared active shape for this series; inactive units retain Circle/Block. Size and Fill clip icons at fractional series boundaries; Whole uses the largest contributor's entire icon.";
    }
    for (const char* name : {"widget_progress_inactive_color"}) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "color"; field["bindable"] = true;
        field["default"] = "auto"; field["max_length"] = CONFIG_COLOR_MAX_LEN - 1;
    }
    add_choice("widget_progress_layout", "grid", layouts);
    add_choice("widget_progress_shape", "circle", shapes);
    add_choice("widget_progress_inactive_style", "auto", inactive_styles);
    add_choice("widget_progress_partial", "size", partials)["description"] =
        "Whole rounds each position's combined coverage to the nearest full unit (50% rounds up), using its largest contributing series' full shape/icon and color; contributor ties go to the earlier series. Size and Fill retain fractional series boundaries. Animation effects still apply.";
    add_choice("widget_progress_order", "rows", orders);
    add_choice("widget_progress_origin", "top_left", origins);
    add_choice("widget_progress_fill_direction", "auto", directions);
    add_choice("widget_progress_effect", "grow", effects);
    numeric("widget_progress_aspect", 0.1, 10, 1);
    numeric("widget_progress_rounding", 0, 50, 0);
    numeric("widget_progress_inactive_size", 1, 100, 25);
    numeric("widget_progress_inactive_outline_width", 1, 10, 2);
    numeric("widget_anim_ms", 0, 5000, 300);
    numeric("widget_progress_stagger_ms", 0, 1000, 0);
    numeric("widget_progress_seed", 0, UINT32_MAX, 84721);
    for (const char* name : {"widget_progress_columns", "widget_progress_gap_x",
                             "widget_progress_gap_y", "widget_progress_thickness"}) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "number"; field["default"] = "auto";
        const bool gap = !strcmp(name, "widget_progress_gap_x") || !strcmp(name, "widget_progress_gap_y");
        field["minimum"] = gap ? 0 : 1;
        field["maximum"] = gap ? 256 : !strcmp(name, "widget_progress_thickness") ? 100 : candidate_limit;
        field["description"] = "Omit or use auto for adaptive geometry.";
    }
    JsonObject invert = fields.createNestedObject();
    invert["name"] = "widget_progress_invert"; invert["type"] = "boolean"; invert["default"] = false;
    JsonObject auto_fit = fields.createNestedObject();
    auto_fit["name"] = "widget_progress_auto_fit"; auto_fit["type"] = "boolean"; auto_fit["default"] = false;
    auto_fit["description"] = "Adjust numeric unit counts to complete grids within 25% (at least one unit), or report an error if none fit. Auto units always fit. Crossing-zero layouts require an even row/column count along the activation axis; asymmetric scales keep proportional zero.";
    for (unsigned i = 0; i < reference_count; ++i) {
        JsonObject value = fields.createNestedObject();
        value["name"] = reference_values[i]; value["type"] = "string"; value["bindable"] = true;
        value["max_length"] = CONFIG_BINDABLE_SHORT_LEN - 1; value["default"] = "";
        value["description"] = "Optional numeric reference or binding. Blank disables it; out-of-range references are hidden. Requires Rows or Columns order.";
        JsonObject color = fields.createNestedObject();
        color["name"] = reference_colors[i]; color["type"] = "color"; color["bindable"] = true;
        color["max_length"] = CONFIG_BINDABLE_SHORT_LEN - 1; color["default"] = DEFAULT_WIDGET_REFERENCE_COLOR;
        numeric(reference_patterns[i], 0, 2, 0);
    }
    JsonObject match_spacing = fields.createNestedObject();
    match_spacing["name"] = "widget_progress_match_spacing"; match_spacing["type"] = "boolean";
    match_spacing["default"] = false;
    match_spacing["description"] = "When false and both gaps are auto, spread units independently along each axis.";
    for (const char* name : value_fields) {
        JsonObject current = fields.createNestedObject();
        current["name"] = name; current["type"] = "string";
        current["bindable"] = true; current["max_length"] = CONFIG_LABEL_MAX_LEN - 1;
        current["default"] = "";
        current["description"] = "Finite numeric value or binding; blank contributes zero. Additional sources enable stacking.";
    }
    out["note"] = "Passive Progress with up to four ordered series. Ordinary stacking requires nonnegative values, minimum zero, and no inversion. A resolved range with min < 0 < max automatically stacks each sign independently around zero and disallows inversion. Other ranges use ordinary minimum-to-maximum progress. Crossing-zero ranges and three optional styled reference boundaries require Rows or Columns order. References never rescale the field. Overflow clips in series order; Size and Fill share shapes at fractional boundaries, while Whole rounds each position's combined coverage to the nearest full unit (50% rounds up) and assigns it to its largest contributor (ties to earlier series). Count is independent of range. E-paper and disabled animations snap. Unavailable inputs and insufficient space are reported.";
}
#endif

const WidgetPreview preview{"Progress", "more_horiz"};
} // namespace progress_widget

static const WidgetType progress_widget_type = [] {
    WidgetType type{};
    type.name = "progress";
    type.createUI = progress_widget::create;
    type.destroyUI = progress_widget::destroy;
    type.tick = progress_widget::tick;
    type.resolveInTick = true;
#if HAS_MCP
    type.describeSchema = progress_widget::describe;
#endif
    type.onShow = progress_widget::show;
    type.onHide = progress_widget::hide;
    type.validateConfig = progress_widget::validate;
    type.preview = &progress_widget::preview;
    type.parseOwnedConfig = progress_widget::parse_owned;
    type.retainConfig = progress_widget::retain;
    type.releaseConfig = progress_widget::release;
    type.visitResources = progress_widget::visit;
    type.visitIconMetadata = progress_widget::visit_metadata;
    type.iconRenderKey = progress_widget::render_key;
    type.attachIcons = progress_widget::attach;
    return type;
}();
static struct ProgressRegistration {
    ProgressRegistration() { widget_register(&progress_widget_type); }
} progress_registration;

#endif
