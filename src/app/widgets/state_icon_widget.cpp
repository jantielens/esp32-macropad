#include "../board_config.h"
#if HAS_DISPLAY && HAS_STATE_ICON_WIDGET
#include "state_icon_config.cpp"
#include "widget.h"
#include "../icon_store.h"
#include "../log_manager.h"
#include "../pad_validate.h"
#include <esp_heap_caps.h>
#include <new>

namespace state_icon_widget_impl {
struct State {
    const StateIconConfig* config;
    const lv_image_dsc_t** icons;
    lv_obj_t* parent;
    lv_obj_t* image;
    uint32_t foreground;
    int selected;
    bool layout_dirty;
};
static_assert(sizeof(State) <= WIDGET_STATE_MAX_BYTES, "State icon runtime budget");
static_assert(STATE_ICON_MAX_MAPPINGS <= ICON_MAX_WIDGET_SLOTS, "Icon namespace too small");

void mark_layout(lv_event_t* event) {
    static_cast<State*>(lv_event_get_user_data(event))->layout_dirty = true;
}

void layout(State& state) {
    state.layout_dirty = false;
    if (!state.image || state.selected < 0) return;
    const auto* source = state.icons[state.selected];
    if (!source || !source->header.w || !source->header.h) return;
    const int width = lv_obj_get_content_width(state.parent);
    const int height = lv_obj_get_content_height(state.parent);
    int size = LV_MAX(1, LV_MIN(width, height));
    if (state.config->size_pct) size = LV_MAX(1, size * state.config->size_pct / 100);
    const uint32_t scale = LV_MIN(static_cast<uint32_t>(size) * LV_SCALE_NONE / source->header.w,
                                 static_cast<uint32_t>(size) * LV_SCALE_NONE / source->header.h);
    lv_image_set_scale(state.image, LV_MAX(1U, scale));
    lv_obj_center(state.image);
}

void create(lv_obj_t* parent, const WidgetConfig* widget, const ScreenButtonConfig*,
            const PadRect*, const UIScaleInfo*, WidgetState* runtime) {
    auto* state = new (runtime->data) State{};
    state->selected = -1;
    state->foreground = UINT32_MAX;
    state->config = state_icon_config(widget->data);
    if (!state->config) return;
    state->icons = static_cast<const lv_image_dsc_t**>(heap_caps_malloc(
        state->config->count * sizeof(lv_image_dsc_t*), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!state->icons) {
        LOGE("StateIcon", "PSRAM allocation failed for %u icon mappings; widget remains empty",
             static_cast<unsigned>(state->config->count));
        return;
    }
    memset(state->icons, 0, state->config->count * sizeof(lv_image_dsc_t*));
    state->parent = parent;
    state->image = lv_image_create(parent);
    lv_obj_clear_flag(state->image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(state->image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(parent, mark_layout, LV_EVENT_SIZE_CHANGED, state);
}

void attach(WidgetState* runtime, uint8_t page, bool overlay, uint8_t col, uint8_t row) {
    auto& state = *reinterpret_cast<State*>(runtime->data);
    if (!state.icons) return;
    for (uint8_t i = 0; i < state.config->count; ++i) {
        char key[CONFIG_ICON_KEY_MAX_LEN];
        icon_store_build_option_key(page, overlay ? "overlay" : "main", col, row, i + 1, key, sizeof(key));
        IconRef ref{};
        if (icon_store_lookup(key, &ref)) state.icons[i] = ref.dsc;
    }
}

void tick(lv_obj_t*, const WidgetConfig* widget, WidgetState* runtime) {
    auto& state = *reinterpret_cast<State*>(runtime->data);
    if (!state.image) return;
    char value[BINDING_TEMPLATE_MAX_LEN];
    const bool available = widget->data_binding[0][0] &&
        binding_template_resolve_checked(widget->data_binding[0], value, sizeof(value));
    int selected = available ? state_icon_match(state.config, value) : -1;
    if (selected >= 0 && !state.icons[selected]) selected = -1;
    if (state.selected != selected) {
        state.selected = selected;
        if (selected < 0) {
            lv_obj_add_flag(state.image, LV_OBJ_FLAG_HIDDEN);
            lv_image_set_src(state.image, nullptr);
        } else {
            lv_image_set_src(state.image, state.icons[selected]);
            lv_obj_set_style_image_recolor_opa(state.image,
                state.config->mappings()[selected].mono ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(state.image, LV_OBJ_FLAG_HIDDEN);
        }
        state.layout_dirty = true;
    }
    const uint32_t inherited = lv_color_to_u32(lv_obj_get_style_text_color(state.parent, LV_PART_MAIN)) & 0xffffffu;
    const uint32_t color = resolve_color(state.config->color, inherited);
    if (color != state.foreground) {
        state.foreground = color;
        lv_obj_set_style_image_recolor(state.image,
            lv_color_make(color >> 16, (color >> 8) & 0xff, color & 0xff), 0);
    }
    if (state.layout_dirty) layout(state);
}

void destroy(WidgetState* runtime) {
    auto& state = *reinterpret_cast<State*>(runtime->data);
    if (state.parent) lv_obj_remove_event_cb_with_user_data(state.parent, mark_layout, &state);
    heap_caps_free(state.icons);
    state.icons = nullptr;
    state.parent = state.image = nullptr;
}

uint32_t render_key(JsonObjectConst pad, JsonObjectConst button, uint8_t slot) {
    const uint32_t hash = pad_widget_icon_render_key(pad, button, slot,
        button["widget_state_icon_size_pct"] | 0U, 0U);
    return hash ? hash : 1;
}

#if HAS_MCP
void describe(JsonObject& out) {
    JsonArray fields = out.createNestedArray("config_fields");
    for (const char* name : {"widget_data_binding", "widget_state_icon_color"}) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "string"; field["max_length"] = 191;
    }
    JsonObject size = fields.createNestedObject();
    size["name"] = "widget_state_icon_size_pct"; size["type"] = "number"; size["default"] = 0;
    size["minimum"] = 0; size["maximum"] = 100;
    JsonObject mappings = fields.createNestedObject();
    mappings["name"] = "widget_state_icon_mappings"; mappings["type"] = "array";
    mappings["min_items"] = 1; mappings["max_items"] = STATE_ICON_MAX_MAPPINGS;
    JsonObject item = mappings.createNestedObject("items");
    item["type"] = "object";
    JsonObject properties = item.createNestedObject("properties");
    properties["values"]["type"] = "string";
    properties["values"]["max_length"] = 191;
    properties["icon"]["type"] = "object";
    out["note"] = "One cached icon selected by exact CSV values. Trim whitespace; finite decimal numbers compare numerically, other strings ignore ASCII case. Double quotes protect commas; doubled quotes escape a quote. Empty, malformed or overlapping values are rejected. Unavailable/unmatched sources leave empty space. Ordinary button labels and actions are preserved.";
}
#endif
const WidgetPreview preview{"State icon", "image"};
}

static const WidgetType state_icon_widget_type = [] {
    WidgetType type{};
    type.name = "state_icon";
    type.createUI = state_icon_widget_impl::create;
    type.destroyUI = state_icon_widget_impl::destroy;
    type.tick = state_icon_widget_impl::tick;
    type.resolveInTick = true;
#if HAS_MCP
    type.describeSchema = state_icon_widget_impl::describe;
#endif
    type.validateConfig = state_icon_validate;
    type.preview = &state_icon_widget_impl::preview;
    type.parseOwnedConfig = state_icon_parse;
    type.retainConfig = state_icon_retain;
    type.releaseConfig = state_icon_release;
    type.visitResources = state_icon_visit;
    type.visitIconMetadata = state_icon_visit_metadata;
    type.iconRenderKey = state_icon_widget_impl::render_key;
    type.attachIcons = state_icon_widget_impl::attach;
    return type;
}();
static struct StateIconRegistration {
    StateIconRegistration() { widget_register(&state_icon_widget_type); }
} state_icon_registration;
#endif
