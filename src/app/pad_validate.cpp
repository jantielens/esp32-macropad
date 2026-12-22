// ============================================================================
// pad_validate.cpp — shared pad JSON validator (see pad_validate.h).
//
// Compiled directly (sketch root). Extracted from mcp_tools_pads.cpp so the web
// portal save path and the MCP tools validate through identical logic (no
// drift). Gated HAS_DISPLAY — pads require a display; independent of HAS_MCP.
// ============================================================================

#include "pad_validate.h"

#if HAS_DISPLAY

#include "pad_config.h"
#include "pad_composition.h"
#include "display_geometry.h"
#include "pad_track_layout.h"
#include "psram_json_allocator.h"
#include "widgets/widget_registry.h"
#include "action_validate.h"
#include "action_registry.h"
#include "binding_template.h"
#if HAS_PSRAM
#include "list_source.h"
#endif
#if HAS_IMAGE_LIBRARY
#include "image_library.h"
#endif

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <new>

uint32_t pad_icon_render_key(JsonObjectConst pad, JsonObjectConst button) {
    uint32_t hash = 2166136261u;
    const auto text = [&hash](const char* value) {
        do {
            hash ^= (uint8_t)*value;
            hash *= 16777619u;
        } while (*value++);
    };
    const auto number = [&text](int value) {
        char buffer[16];
        snprintf(buffer, sizeof(buffer), "%d", value);
        text(buffer);
    };
    const int cols = pad["cols"] | 3;
    const int rows = pad["rows"] | 3;
    // Keep the PNG generation version in sync with padIconRenderKey.
    number(2);
    number(cols);
    number(rows);
    number(button["col"] | 0);
    number(button["row"] | 0);
    number(button["col_span"] | 1);
    number(button["row_span"] | 1);
    number(button["icon_scale_pct"] | 0);
    number((button["label_top"] | "")[0] ? 1 : 0);
    number((button["label_bottom"] | "")[0] ? 1 : 0);
    const char* fields[] = {"border_width", "content_pad", "widget_type"};
    for (const char* field : fields) {
        JsonVariantConst value = button[field];
        if (value.isNull()) text("");
        else if (value.is<const char*>()) text(value.as<const char*>());
        else {
            char buffer[32];
            serializeJson(value, buffer, sizeof(buffer));
            text(buffer);
        }
    }
    for (int index = 0; index < cols && index < MAX_GRID_COLS; ++index)
        number(pad["column_widths_px"][index] | 0);
    for (int index = 0; index < rows && index < MAX_GRID_ROWS; ++index)
        number(pad["row_heights_px"][index] | 0);
    return hash ? hash : 1;
}

uint32_t pad_widget_icon_render_key(JsonObjectConst pad, JsonObjectConst button, uint8_t slot,
                                    unsigned size_pct, unsigned padding) {
    uint32_t hash = pad_icon_render_key(pad, button);
    const auto text = [&hash](const char* value) {
        do {
            hash ^= (uint8_t)*value;
            hash *= 16777619u;
        } while (*value++);
    };
    const auto number = [&text](int value) {
        char buffer[16];
        snprintf(buffer, sizeof(buffer), "%d", value);
        text(buffer);
    };
    number(slot);
    number(size_pct);
    number(padding);
    number(button["group_size_pct"] | 0);
    number((button["label_center"] | "")[0] ? 1 : 0);
    number(button["icon"].is<JsonObjectConst>() ? 1 : 0);
    text(button["widget_position"] | "");
    text(button["icon_position"] | "");
    if (button["reserve_label_slots"] | false) text("reserve_label_slots");
    return hash;
}

uint32_t pad_option_icon_render_key(JsonObjectConst pad, JsonObjectConst button, uint8_t slot) {
    uint32_t hash = pad_widget_icon_render_key(pad, button, slot,
        button["widget_option_icon_size_pct"] | 0U, button["widget_option_icon_badge_padding"] | 0U);
    const auto text = [&hash](const char* value) {
        do { hash ^= (uint8_t)*value; hash *= 16777619u; } while (*value++);
    };
    const auto number = [&text](int value) {
        char buffer[16];
        snprintf(buffer, sizeof(buffer), "%d", value);
        text(buffer);
    };
    for (unsigned index = 0; index < 5; ++index) {
        char label[32], icon[32], weight[32];
        if (index == 0) {
            snprintf(label, sizeof(label), "widget_option_label");
            snprintf(icon, sizeof(icon), "widget_option_icon");
            snprintf(weight, sizeof(weight), "widget_option_weight");
        } else {
            snprintf(label, sizeof(label), "widget_option_label_%u", index + 1);
            snprintf(icon, sizeof(icon), "widget_option_icon_%u", index + 1);
            snprintf(weight, sizeof(weight), "widget_option_weight_%u", index + 1);
        }
        const int default_weight = (button[label] | "")[0] || button[icon].is<JsonObjectConst>() ? 1 : 0;
        number(button[weight] | default_weight);
    }
    const int inset = button["widget_option_inset"] | 4;
    if (inset != 4) {
        text("inset");
        number(inset);
    }
    const int height = button["widget_option_height_pct"] | 100;
    if (height != 100) {
        text("height");
        number(height);
    }
    return hash ? hash : 1;
}

// A color is valid if it parses as hex or carries a binding template ([..]).
static bool color_ok(const char* s) {
    if (!s || !s[0]) return true;  // empty => default
    uint32_t tmp;
    if (parse_hex_color(s, &tmp)) return true;
    return strchr(s, '[') != nullptr;  // binding template
}

static const char* validate_icon(JsonObjectConst button) {
    if (button.containsKey("icon_id")) return "icon_id is no longer supported; use icon";
    if (!button.containsKey("icon")) return nullptr;
    if (!button["icon"].is<JsonObjectConst>()) return "icon must be an object";

    return pad_validate_icon_metadata(button["icon"].as<JsonObjectConst>());
}

// Return `msg` if b[key] would be truncated on store (>= cap, since strlcpy
// needs room for the NUL). Fields that hold binding templates can overflow when
// an LLM inlines a long [expr:..]/[ha:..]; the message steers it to factor the
// expression into a reusable pad-level [pad:name] binding.
static const char* check_max(JsonObjectConst b, const char* key, size_t cap, const char* msg) {
    const char* v = b[key] | "";
    return (strlen(v) >= cap) ? msg : nullptr;
}
static const char* LEN_MSG_LABEL = "field too long (max 191 chars); factor long binding expressions into a pad-level [pad:name] binding and reference it";
static const char* LEN_MSG_SHORT = "field too long (max 63 chars)";
// Single in-flight validation (web task), so a static buffer for a formatted
// validation message is safe (and the validator returns const char*).
static char s_len_err[96];

static const char* validate_track_sizes(JsonObjectConst pad, const char* field,
                                        uint8_t count, uint16_t safe_size,
                                        uint16_t gap) {
    if (!pad.containsKey(field)) return nullptr;
    JsonArrayConst values = pad[field].as<JsonArrayConst>();
    if (values.isNull()) return "track sizes must be an array";
    if (values.size() != count) return "track size count must match grid dimensions";

    const uint8_t track_capacity = MAX_GRID_COLS > MAX_GRID_ROWS
        ? MAX_GRID_COLS : MAX_GRID_ROWS;
    uint16_t overrides[track_capacity] = {};
    uint16_t computed[track_capacity] = {};
    bool has_auto = false;
    for (uint8_t track = 0; track < count; track++) {
        JsonVariantConst value = values[track];
        if (!value.is<uint32_t>()) return "track sizes must be positive whole pixels or 0 for Auto";
        const uint32_t size = value.as<uint32_t>();
        if (size > UINT16_MAX) return "track size exceeds supported pixel range";
        overrides[track] = (uint16_t)size;
        if (!size) has_auto = true;
    }
    if (!has_auto) return "track sizes must leave at least one Auto position";
    if (!pad_compute_axis_track_sizes(count, safe_size, gap, overrides, computed))
        return "track sizes leave less than one pixel for an Auto position";
    return nullptr;
}

static const char* validate_action_array(JsonArrayConst arr) {
    if (arr.size() > MAX_BUTTON_ACTIONS) return "too many actions (max 3)";
    for (JsonObjectConst a : arr) {
        const char* action_error = action_validate_json(a);
        if (action_error) return action_error;
    }
    return nullptr;
}

static const char* validate_versioned_action(JsonVariantConst value, bool versioned, bool validate_bindings,
                                              bool allow_unavailable) {
    if (value.isNull()) return nullptr;
    if (!value.is<JsonObjectConst>()) return "action must be an object";
    if (!versioned) return "action_format_version is required for actions";
    if (value.as<JsonObjectConst>().containsKey("type")) return "legacy actions are not supported in this format";
    if (allow_unavailable && !action_operation_find(value["op"] | ""))
        return action_operation_validate_envelope(value.as<JsonObjectConst>());
    return action_operation_validate_json(value.as<JsonObjectConst>(), validate_bindings);
}

static const char* validate_versioned_actions(JsonVariantConst value, bool versioned, bool validate_bindings,
                                               bool allow_unavailable) {
    if (value.isNull()) return nullptr;
    if (!value.is<JsonArrayConst>()) return "actions must be an array";
    if (value.as<JsonArrayConst>().size() > MAX_BUTTON_ACTIONS) return "too many actions (max 3)";
    for (JsonVariantConst action : value.as<JsonArrayConst>()) {
        if (action.isNull()) return "action must be an object";
        const char* error = validate_versioned_action(action, versioned, validate_bindings, allow_unavailable);
        if (error) return error;
    }
    return nullptr;
}

static const char* validate_pad_action_version(JsonObjectConst pad, bool validate_bindings,
                                                bool allow_unavailable) {
    const bool versioned = pad.containsKey("action_format_version");
    if (versioned && (!pad["action_format_version"].is<int>() ||
                      pad["action_format_version"].as<int>() != 1))
        return "unsupported action_format_version";
    const char* error = validate_versioned_actions(pad["pad_actions"], versioned, validate_bindings, allow_unavailable);
    if (error) return error;
    for (const char* layer : {"buttons", "overlay_buttons"}) {
        JsonVariantConst collection = pad[layer];
        if (!collection.isNull() && !collection.is<JsonArrayConst>()) return "buttons must be an array";
        for (JsonVariantConst entry : collection.as<JsonArrayConst>()) {
            if (!entry.is<JsonObjectConst>()) return "button must be an object";
            JsonObjectConst button = entry.as<JsonObjectConst>();
            if (button.containsKey("action") || button.containsKey("lp_action") ||
                button.containsKey("action_screen") || button.containsKey("lp_action_screen"))
                return "legacy action fields are not supported";
            for (const char* field : {"actions", "lp_actions"}) {
                error = validate_versioned_actions(button[field], versioned, validate_bindings, allow_unavailable);
                if (error) return error;
            }
            error = validate_versioned_action(button["widget_numericrocker_action"], versioned,
                                               validate_bindings, allow_unavailable);
            if (error) return error;
        }
    }
    return nullptr;
}

const char* pad_validate_action_version(JsonObjectConst pad, bool validate_bindings) {
    return validate_pad_action_version(pad, validate_bindings, false);
}

static void reset_action_lists(JsonObject pad, unsigned& reset_count,
                                const char* removed_list = nullptr) {
    const auto unavailable = [removed_list](JsonObjectConst action) {
        return !action_operation_find(action["op"] | "") ||
            (removed_list && action["op"] == "list.navigate" &&
             action["args"]["target"].is<const char*>() &&
             !strcmp(action["args"]["target"], removed_list));
    };
    const auto clear_list = [&reset_count, &unavailable](JsonObject owner, const char* field) {
        for (JsonObjectConst action : owner[field].as<JsonArrayConst>()) {
            if (unavailable(action)) {
                owner.remove(field);
                ++reset_count;
                break;
            }
        }
    };
    clear_list(pad, "pad_actions");
    for (const char* layer : {"buttons", "overlay_buttons"}) {
        for (JsonObject button : pad[layer].as<JsonArray>()) {
            clear_list(button, "actions");
            clear_list(button, "lp_actions");
            JsonObjectConst action = button["widget_numericrocker_action"];
            if (!action.isNull() && unavailable(action)) {
                button.remove("widget_numericrocker_action");
                ++reset_count;
            }
        }
    }
}

static const char* widget_needs_reset(JsonObjectConst button, bool& reset) {
    reset = false;
    if (!button.containsKey("widget_type")) return nullptr;
    if (!button["widget_type"].is<const char*>()) return "widget_type must be a string";
    const JsonString name = button["widget_type"].as<JsonString>();
    if (name.size() >= CONFIG_WIDGET_TYPE_MAX_LEN || strlen(name.c_str()) != name.size())
        return "invalid widget_type";
    if (!name.size()) return nullptr;
    const WidgetType* type = widget_find(name.c_str());
    if (!type) {
        reset = true;
        return nullptr;
    }
#if HAS_PSRAM
    if (type->collectionRequired) {
        if (!button["widget_data_binding"].is<const char*>())
            return "List source must be a collection token";
        const JsonString source = button["widget_data_binding"].as<JsonString>();
        if (!source.size() || source.size() >= CONFIG_LABEL_MAX_LEN ||
            strlen(source.c_str()) != source.size())
            return "invalid List collection source";
        if (!list_source_find(source.c_str())) {
            BindingTokenView token;
            if (!binding_template_well_formed(source.c_str()) ||
                !binding_template_single_token(source.c_str(), &token))
                return "List source must be a collection token";
            reset = true;
        }
    }
#endif
    return nullptr;
}

const char* pad_reset_unavailable_content(JsonObject pad, unsigned& reset_count,
                                          JsonObject template_pad, JsonObjectConst local_pad) {
    reset_count = 0;
    for (JsonObject document : {pad, template_pad}) {
        if (const char* error = validate_pad_action_version(document, false, true)) return error;
        reset_action_lists(document, reset_count);
    }
    const JsonObjectConst local = local_pad.isNull() ? JsonObjectConst(pad) : local_pad;
    PadTemplateSelection selection(local["cols"] | 3, local["rows"] | 3,
        local["buttons"].size() + local["overlay_buttons"].size());
    for (JsonObjectConst button : local["buttons"].as<JsonArrayConst>())
        selection.occupy(button["col"] | 0, button["row"] | 0,
                         button["col_span"] | 1, button["row_span"] | 1);
    for (JsonObject document : {pad, template_pad}) {
        for (const char* layer : {"buttons", "overlay_buttons"}) {
            for (JsonObject button : document[layer].as<JsonArray>()) {
                bool selected = local_pad.isNull() && document == pad;
                if (!selected && !strcmp(layer, "buttons")) {
                    const int result = selection.select(button["col"] | 0, button["row"] | 0,
                        button["col_span"] | 1, button["row_span"] | 1);
                    if (result < 0) return "template buttons exceed capacity";
                    selected = result > 0;
                }
                bool reset;
                if (const char* error = widget_needs_reset(button, reset)) return error;
                if (!reset) continue;
                const char* list_id = button["widget_list_id"] | "";
                if (selected && *list_id) {
                    reset_action_lists(pad, reset_count, list_id);
                    reset_action_lists(template_pad, reset_count, list_id);
                }
                for (auto field = button.begin(); field != button.end();) {
                    auto current = field;
                    ++field;
                    const char* name = current->key().c_str();
                    if (!strncmp(name, "widget_", 7) || !strncmp(name, "extension_", 10) ||
                        !strcmp(name, "rocker_group_layout") ||
                        !strcmp(name, "actions") || !strcmp(name, "lp_actions"))
                        button.remove(current);
                }
                ++reset_count;
            }
        }
    }
    return nullptr;
}

static const char* validate_button(JsonObjectConst b, int cols, int rows, bool tolerate_offgrid) {
    int col = b["col"] | 0;
    int row = b["row"] | 0;
    int cspan = b["col_span"] | 1;
    int rspan = b["row_span"] | 1;
    if (col < 0 || row < 0) return "button col/row negative";
    if (cspan < 1 || rspan < 1) return "span must be >= 1";
    if (!tolerate_offgrid) {
        if (col + cspan > cols) return "button overflows grid columns";
        if (row + rspan > rows) return "button overflows grid rows";
    }
    const char* icon_error = validate_icon(b);
    if (icon_error) return icon_error;
    if (b.containsKey("icon_badge_padding") &&
        (!b["icon_badge_padding"].is<uint8_t>() ||
         b["icon_badge_padding"].as<uint8_t>() > MAX_ICON_BADGE_PADDING))
        return "icon_badge_padding must be a whole number from 0 to 64";
    if (b.containsKey("icon_badge_color") &&
        (!b["icon_badge_color"].is<const char*>() && !b["icon_badge_color"].is<uint32_t>()))
        return "icon_badge_color must be auto, hex or a binding";
    const char* badge_color = b["icon_badge_color"] | "";
    if (strcmp(badge_color, "auto") != 0 && !color_ok(badge_color)) return "bad icon_badge_color";
    if (b.containsKey("icon_color") &&
        (!b["icon_color"].is<const char*>() && !b["icon_color"].is<uint32_t>()))
        return "icon_color must be auto, hex or a binding";
    const char* icon_color = b["icon_color"] | "";
    if (strcmp(icon_color, "auto") != 0 && !color_ok(icon_color)) return "bad icon_color";
    if (b.containsKey("widget_sparkline_fill_opacity") &&
        (!b["widget_sparkline_fill_opacity"].is<unsigned>() ||
         b["widget_sparkline_fill_opacity"].as<unsigned>() > 100))
        return "widget_sparkline_fill_opacity must be a whole percentage from 0 to 100";
    struct SparklineNumber { const char* key; unsigned min; unsigned max; };
    const SparklineNumber sparkline_numbers[] = {
        {"widget_sparkline_height_pct", 10, 100},
        {"widget_sparkline_line_width", 1, 10},
        {"widget_sparkline_current_dot", 0, 20},
        {"widget_sparkline_fill_opacity_1", 0, 100},
        {"widget_sparkline_fill_opacity_2", 0, 100},
        {"widget_sparkline_fill_opacity_3", 0, 100},
        {"widget_sparkline_line_width_1", 1, 10},
        {"widget_sparkline_line_width_2", 1, 10},
        {"widget_sparkline_line_width_3", 1, 10},
        {"widget_sparkline_current_dot_1", 0, 20},
        {"widget_sparkline_current_dot_2", 0, 20},
        {"widget_sparkline_current_dot_3", 0, 20}
    };
    for (const auto& field : sparkline_numbers) {
        if (b.containsKey(field.key) &&
            (!b[field.key].is<unsigned>() || b[field.key].as<unsigned>() < field.min ||
             b[field.key].as<unsigned>() > field.max))
            return "sparkline style value must be a whole number within its allowed range";
    }
    if (!color_ok(b["bg_color"] | "")) return "bad bg_color";
    if (b.containsKey("bg_opacity") &&
        (!b["bg_opacity"].is<uint8_t>() || b["bg_opacity"].as<uint8_t>() > 100))
        return "bg_opacity must be a whole percentage from 0 to 100";
    if (b.containsKey("bg_opacity") && !(b["bg_color"] | "")[0])
        return "bg_opacity requires bg_color; omit both to inherit the device background";
    if (!color_ok(b["fg_color"] | "")) return "bad fg_color";
    if (!color_ok(b["border_color"] | "")) return "bad border_color";
    const char* fill_colors[] = {"bg_pattern_color", "widget_bar_pattern_color", "widget_bar_pattern_color_2",
        "widget_bar_pattern_color_3", "widget_bar_pattern_color_4", "widget_bar_bg_pattern_color", "widget_track_outline_color"};
    for (unsigned index = 0; index < 7; ++index) {
        const char* color = b[fill_colors[index]] | "";
        const size_t capacity = index < 5 ? CONFIG_COLOR_MAX_LEN : CONFIG_BINDABLE_SHORT_LEN;
        if (strlen(color) >= capacity) return index < 5 ? LEN_MSG_LABEL : LEN_MSG_SHORT;
        if (!color_ok(color)) return "pattern/outline color must be hex or a binding";
    }
    const char* shadow = b["button_shadow"] | "";
    if (shadow[0] && strcmp(shadow, "enabled") != 0 && strcmp(shadow, "disabled") != 0)
        return "bad button_shadow";
    const char* wt = b["widget_type"] | "";
    const WidgetType* wtype = wt[0] ? widget_find(wt) : nullptr;
    if (wt[0] && !wtype) return "unknown widget type";
    uint8_t position;
    if (b.containsKey("icon_position") && !button_position_parse(b["icon_position"] | "", &position))
        return "icon_position must be above, below, left, or right";
    if (b.containsKey("widget_position") && !button_widget_position_parse(b["widget_position"] | "", &position))
        return "invalid widget_position";
    if (b.containsKey("group_size_pct")) {
        if (!b["group_size_pct"].is<int>()) return "group_size_pct must be 0 (auto) or 10-90";
        const int percent = b["group_size_pct"].as<int>();
        if (percent != 0 && (percent < 10 || percent > 90)) return "group_size_pct must be 0 (auto) or 10-90";
    }
    if (b.containsKey("reserve_label_slots") && !b["reserve_label_slots"].is<bool>())
        return "reserve_label_slots must be a boolean";
    if (b.containsKey("overlay_backdrop") && !b["overlay_backdrop"].is<bool>())
        return "overlay_backdrop must be a boolean";
    if (b.containsKey("rocker_group_layout")) {
        const char* layout = b["rocker_group_layout"] | "";
        if ((strcmp(wt, "rocker") != 0 && strcmp(wt, "numericrocker") != 0) ||
            (strcmp(layout, "center") != 0 && strcmp(layout, "beside") != 0))
            return "rocker_group_layout must be center or beside for a rocker";
    }
    if (b.containsKey("widget_disable_pad_swipes")) {
        if (!widget_supports_pad_swipe_control(wt))
            return "widget_disable_pad_swipes is only supported on mousepad, scrollpad, and gamepad widgets";
        if (!b["widget_disable_pad_swipes"].is<bool>())
            return "widget_disable_pad_swipes must be boolean";
    }
    if (wtype && wtype->validateConfig) {
        const char* widget_error = wtype->validateConfig(b);
        if (widget_error) return widget_error;
    }
    // Widget config field length limits, enforced from the widget's own
    // describeSchema (single source): each field may declare its own "max"
    // (e.g. caption fields are 63, others differ or declare none). Only fields
    // that declare a "max" are length-checked, so an over-long value is rejected
    // here instead of silently truncating on the device.
    if (wtype && wtype->describeSchema) {
        BasicJsonDocument<PsramJsonAllocator> sd(4096);
        JsonObject so = sd.to<JsonObject>();
        wtype->describeSchema(so);
        JsonArrayConst cf = so["config_fields"];
        for (JsonObjectConst f : cf) {
            const char* fname = f["name"] | "";
            if (!fname[0]) continue;
            // Action-typed fields (e.g. numericrocker's adjust action) are nested
            // action OBJECTS, not strings. Catch the common LLM mistake of passing
            // a bare string/number here so validate_pad rejects it up front,
            // instead of the device silently ignoring it at render time.
            if (strcmp(f["type"] | "", "action") == 0) {
                JsonVariantConst av = b[fname];
                if (!av.isNull()) {
                    if (!av.is<JsonObjectConst>()) {
                        snprintf(s_len_err, sizeof(s_len_err),
                                 "widget field '%s' must be a nested operation object, not a bare value", fname);
                        return s_len_err;
                    }
                    if (!av["op"].is<const char*>()) {
                        snprintf(s_len_err, sizeof(s_len_err),
                                 "widget field '%s' action is missing 'op'", fname);
                        return s_len_err;
                    }
                    const char* action_error = action_validate_json(av.as<JsonObjectConst>());
                    if (action_error) return action_error;
                }
                continue;  // action fields carry no length cap
            }
            int mx = f["max"] | 0;
            if (mx <= 0) continue;
            const char* fname_val = b[fname] | "";
            if ((int)strlen(fname_val) > mx) {
                snprintf(s_len_err, sizeof(s_len_err),
                         "widget field '%s' too long (max %d); factor a long binding into a [pad:name] binding",
                         fname, mx);
                return s_len_err;
            }
        }
    }
    // Length limits (truncation guard). Labels/bindings/state: 192-byte buffers;
    // border/radius: 64-byte; colors: 192-byte.
    const char* e;
    if ((e = check_max(b, "label_top",    CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "label_center", CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "label_bottom", CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "btn_state",    CONFIG_BTN_STATE_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "bg_color",     CONFIG_COLOR_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "fg_color",     CONFIG_COLOR_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "icon_badge_color", CONFIG_COLOR_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "icon_color", CONFIG_COLOR_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "border_color", CONFIG_COLOR_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "border_width", CONFIG_BINDABLE_SHORT_LEN, LEN_MSG_SHORT))) return e;
    if ((e = check_max(b, "corner_radius",CONFIG_BINDABLE_SHORT_LEN, LEN_MSG_SHORT))) return e;
    if ((e = check_max(b, "content_pad",  CONFIG_BINDABLE_SHORT_LEN, LEN_MSG_SHORT))) return e;
    if ((e = check_max(b, "bg_image_path", CONFIG_BG_IMAGE_PATH_MAX_LEN,
                       "bg_image_path too long (max 191 chars)"))) return e;
    if ((e = check_max(b, "bg_image_url", CONFIG_BG_IMAGE_URL_MAX_LEN,
                       "bg_image_url too long (max 255 chars)"))) return e;
    if (b.containsKey("bg_image_fit")) {
        const char* fit = b["bg_image_fit"].is<const char*>()
            ? b["bg_image_fit"].as<const char*>() : "";
        if (strcmp(fit, "fill-center") && strcmp(fit, "fill-top") &&
            strcmp(fit, "fill-bottom") && strcmp(fit, "fill-left") &&
            strcmp(fit, "fill-right") && strcmp(fit, "letterbox")) {
            return "bg_image_fit must be fill-center, fill-top, fill-bottom, fill-left, fill-right, or letterbox";
        }
    }
    const char* image_url = b["bg_image_url"] | "";
    if (binding_template_has_bindings(image_url) &&
        ((b["bg_image_user"] | "")[0] || (b["bg_image_password"] | "")[0] ||
         (b["bg_image_password_set"] | false))) {
        return "Image URL bindings do not support authentication";
    }
#if HAS_IMAGE_LIBRARY
    const char* bg_image_path = b["bg_image_path"] | "";
    if (bg_image_path[0] && !strchr(bg_image_path, '[') &&
        !ImageLibraryCatalog::is_image_path(bg_image_path)) {
        return "bg_image_path must be a canonical image library path or binding";
    }
#endif
    if ((e = check_max(b, "widget_data_binding",   CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "widget_data_binding_2", CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "widget_data_binding_3", CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if ((e = check_max(b, "widget_data_binding_4", CONFIG_LABEL_MAX_LEN, LEN_MSG_LABEL))) return e;
    if (b.containsKey("extension_config") && !b["extension_config"].is<const char*>()) return "extension_config must be a string";
    if ((e = check_max(b, "extension_config", CONFIG_EXTENSION_CONFIG_MAX_LEN, "extension_config is too long"))) return e;
    if (b.containsKey("extension_upscale")) {
        if (!b["extension_upscale"].is<int>() || b["extension_upscale"].as<int>() < 1 ||
            b["extension_upscale"].as<int>() > 4) return "extension_upscale must be an integer from 1 to 4";
    }
    if (b["actions"].is<JsonArrayConst>()) {
        JsonArrayConst actions = b["actions"].as<JsonArrayConst>();
        if (wtype && wtype->validateActions) {
            if (actions.size() > MAX_BUTTON_ACTIONS) return "too many actions (max 3)";
            const char* error = wtype->validateActions(b, actions);
            if (error) return error;
        } else {
            const char* error = validate_action_array(actions);
            if (error) return error;
        }
    }
    if (b["lp_actions"].is<JsonArrayConst>()) { const char* ae = validate_action_array(b["lp_actions"]); if (ae) return ae; }
    // Reject invalid binding tokens (unknown scheme, bad health key / list
    // provider / timer id) in any string field (labels, widget bindings...).
    for (JsonPairConst kv : b) {
        if (strcmp(kv.key().c_str(), "extension_config") == 0) continue;
#if HAS_PSRAM
        if (wtype && wtype->collectionBinding &&
            strcmp(kv.key().c_str(), "widget_data_binding") == 0 &&
            kv.value().is<const char*>() && list_source_find(kv.value().as<const char*>())) continue;
#endif
        if (kv.value().is<const char*>()) {
            const char* he = action_validate_binding_tokens(kv.value().as<const char*>());
            if (he) return he;
        }
    }
    return nullptr;
}

static const char* validate_button_layer(JsonArrayConst buttons, int cols, int rows,
                                         bool tolerate_offgrid) {
    for (size_t index = 0; index < buttons.size(); ++index) {
        JsonObjectConst button = buttons[index];
        const char* error = validate_button(button, cols, rows, tolerate_offgrid);
        if (error) return error;

        const int col = button["col"] | 0;
        const int row = button["row"] | 0;
        const int col_span = button["col_span"] | 1;
        const int row_span = button["row_span"] | 1;
        for (size_t prior = 0; prior < index; ++prior) {
            JsonObjectConst other = buttons[prior];
            const int other_col = other["col"] | 0;
            const int other_row = other["row"] | 0;
            const int other_col_span = other["col_span"] | 1;
            const int other_row_span = other["row_span"] | 1;
            if (col < other_col + other_col_span &&
                other_col < col + col_span &&
                row < other_row + other_row_span &&
                other_row < row + row_span) {
                return "buttons overlap within a layer";
            }
        }
    }
    return nullptr;
}

bool pad_validation_needs_context() {
    for (uint8_t index = 0; index < widget_count(); ++index) {
        const WidgetType* type = widget_at(index);
        if (type && type->validatePadContext) return true;
    }
    return false;
}

const char* pad_validate_context(JsonObjectConst pad, JsonObjectConst template_pad) {
    if (!pad_validation_needs_context()) return nullptr;
    PsramJsonAllocator allocator;
    void* memory = allocator.allocate(sizeof(PadComposedContext));
    if (!memory) return "pad contextual validation allocation failed";
    auto* context = new (memory) PadComposedContext;
    const char* error = pad_compose_context(pad, template_pad, *context);
    for (uint8_t index = 0; !error && index < widget_count(); ++index) {
        const WidgetType* type = widget_at(index);
        if (type && type->validatePadContext) error = type->validatePadContext(pad, *context);
    }
    context->~PadComposedContext();
    allocator.deallocate(context);
    return error;
}

// Validate a complete pad JSON (grid + buttons + collisions). nullptr = ok.
const char* pad_validate(JsonObjectConst pad, bool tolerate_offgrid,
                         const PadValidationGeometry* geometry, JsonObjectConst template_pad) {
    if (!pad["bg_image_path"].isNull()) {
        if (!pad["bg_image_path"].is<const char*>()) return "bg_image_path must be a string";
        const char* path = pad["bg_image_path"];
        if (strlen(path) >= CONFIG_BG_IMAGE_PATH_MAX_LEN) return "bg_image_path too long";
#if HAS_IMAGE_LIBRARY
        if (path[0] && !ImageLibraryCatalog::is_image_path(path))
            return "pad bg_image_path must be a canonical image library path";
#endif
    }
    const char* shadow = pad["button_shadow"] | "";
    if (shadow[0] && strcmp(shadow, "enabled") != 0 && strcmp(shadow, "disabled") != 0)
        return "bad button_shadow";
    const char* layout = pad["layout"] | "grid";
    int cols = pad["cols"] | 0;
    int rows = pad["rows"] | 0;
    bool is_grid = strcmp(layout, "grid") == 0;
    if (is_grid) {
        if (cols < 1 || cols > MAX_GRID_COLS) return "cols must be within device grid limits";
        if (rows < 1 || rows > MAX_GRID_ROWS) return "rows must be within device grid limits";
    } else {
        if (pad.containsKey("column_widths_px") || pad.containsKey("row_heights_px"))
            return "track sizes are only supported for grid layouts";
        cols = MAX_GRID_COLS; rows = MAX_GRID_ROWS;  // skip overflow checks for curated
    }
    if (is_grid && (pad.containsKey("column_widths_px") || pad.containsKey("row_heights_px"))) {
        uint16_t safe_width = UINT16_MAX;
        uint16_t safe_height = UINT16_MAX;
        uint16_t gap_x = 0;
        uint16_t gap_y = 0;
        if (geometry) {
            const DisplayContentRect content = display_safe_content_rect(
                geometry->display_width, geometry->display_height);
            const uint32_t horizontal_inset = 2U * geometry->pixel_shift_distance_px +
                geometry->inset_left_px + geometry->inset_right_px;
            const uint32_t vertical_inset = 2U * geometry->pixel_shift_distance_px +
                geometry->inset_top_px + geometry->inset_bottom_px;
            safe_width = content.w > horizontal_inset ? content.w - horizontal_inset : 0;
            safe_height = content.h > vertical_inset ? content.h - vertical_inset : 0;
            gap_x = gap_y = geometry->spacing_px;
        }
        const char* track_error = validate_track_sizes(
            pad, "column_widths_px", cols, safe_width, gap_x);
        if (track_error) return track_error;
        track_error = validate_track_sizes(
            pad, "row_heights_px", rows, safe_height, gap_y);
        if (track_error) return track_error;
    }
    if (pad.containsKey("template_pad")) {
        int tp = pad["template_pad"] | -1;
        if (tp < -1 || tp >= MAX_PADS) return "template_pad out of range";
    }
    if (pad.containsKey("pad_actions")) {
        if (!pad["pad_actions"].is<JsonArrayConst>()) return "pad_actions must be an array";
        const char* action_error = validate_action_array(pad["pad_actions"].as<JsonArrayConst>());
        if (action_error) return action_error;
    }
    if (pad["bindings"].size() > PAD_MAX_BINDINGS) return "too many bindings";
    // Pad-level binding name/value length limits.
    JsonObjectConst pbind = pad["bindings"];
    if (!pbind.isNull()) {
        for (JsonPairConst kv : pbind) {
            if (strlen(kv.key().c_str()) >= PAD_BINDING_NAME_MAX_LEN) return "binding name too long (max 31 chars)";
            const char* val = kv.value().as<const char*>();
            if (val && strlen(val) >= CONFIG_LABEL_MAX_LEN) return "binding value too long (max 191 chars)";
            const char* be = action_validate_binding_tokens(val);
            if (be) return be;
        }
    }
    JsonArrayConst btns = pad["buttons"].as<JsonArrayConst>();
    JsonArrayConst overlays;
    if (pad.containsKey("buttons") && btns.isNull()) return "buttons must be an array";
    if (pad.containsKey("overlay_buttons")) {
        overlays = pad["overlay_buttons"].as<JsonArrayConst>();
        if (overlays.isNull()) return "overlay_buttons must be an array";
    }
    if (btns.size() + overlays.size() > MAX_PAD_BUTTONS) return "too many buttons across layers";
    const char* button_error = validate_button_layer(btns, cols, rows, tolerate_offgrid);
    if (button_error) return button_error;
    button_error = validate_button_layer(overlays, cols, rows, tolerate_offgrid);
    if (button_error) return button_error;
    if (pad_validation_needs_context()) {
        if ((pad["template_pad"] | -1) >= 0 && template_pad.isNull())
            return "template pad is required for contextual validation";
        const char* error = pad_validate_context(pad, template_pad);
        if (error) return error;
    }
    return nullptr;
}

#endif // HAS_DISPLAY
