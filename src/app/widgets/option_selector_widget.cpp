#include "option_selector_widget.h"

#if HAS_DISPLAY

#include "option_selector_config.h"
#include "widget_value.h"
#include "../action_list.h"
#include "../device_dialog.h"
#include "../event_binding.h"
#include "../icon_store.h"
#include "../log_manager.h"
#include "../pad_binding.h"
#include "../pad_overlay.h"
#include "../pad_validate.h"
#include "../swipe_actions.h"
#if HAS_PSRAM
#include "../item_binding.h"
#include "../list_source.h"
#include <esp_heap_caps.h>
#endif
#include <new>
#include <stdio.h>
#include <string.h>

namespace option_selector_widget_impl {

constexpr uint8_t NO_SLOT = UINT8_MAX;

#if HAS_PSRAM
constexpr uint8_t PREVIOUS_PAGE = UINT8_MAX - 1;
constexpr uint8_t NEXT_PAGE = UINT8_MAX - 2;
struct CollectionState {
    OptionSelectorSlot slots[OPTION_SELECTOR_SLOTS];
    uint8_t items[OPTION_SELECTOR_SLOTS];
    ListSourceHandle* source;
    ListSourceSnapshot* snapshot;
    lv_obj_t* message;
    uint32_t revision;
    uint8_t page;
    bool have_revision;
    bool visible;
    char selected_id[LIST_SOURCE_MAX_ID_BYTES + 1];
};
#endif

struct SlotState {
    lv_obj_t* hit;
    lv_obj_t* badge;
    lv_obj_t* content;
    uint32_t foreground;
    uint32_t background;
    uint8_t state;
    bool icon_available;
    bool shown;
    bool background_visible;
    bool layout_visible;
};

struct State {
    const OptionSelectorConfig* config;
    const ButtonAction* actions;
    const PadBinding* bindings;
    lv_obj_t* parent;
#if HAS_PSRAM
    CollectionState* collection;
#endif
    SlotState slots[OPTION_SELECTOR_SLOTS];
    uint32_t group_color;
    uint32_t pending_since;
    uint8_t action_count;
    uint8_t selected;
    uint8_t pending;
    uint8_t pressed;
    uint8_t binding_count;
    bool overlay : 1;
    bool available : 1;
    bool layout_dirty : 1;
    bool press_feedback : 1;
};

static_assert(sizeof(State) <= WIDGET_STATE_MAX_BYTES, "Option selector state exceeds widget storage");

const char* validate(JsonObjectConst button) {
    const char* error = option_selector_validate_config(button);
    if (error) return error;
    if (button.containsKey("lp_actions") &&
        (!button["lp_actions"].is<JsonArrayConst>() || button["lp_actions"].size()))
        return "option selector does not support long-press actions";
    return nullptr;
}

const OptionSelectorSlot& slot_config(const State* state, unsigned index) {
#if HAS_PSRAM
    if (state->collection) return state->collection->slots[index];
#endif
    return state->config->slots[index];
}

lv_color_t color(uint32_t rgb) {
    return lv_color_make((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
}

void mark_layout(lv_event_t* event) {
    auto* state = static_cast<State*>(lv_event_get_user_data(event));
    if (state) state->layout_dirty = true;
}

void layout(State* state) {
    if (!state->parent) return;
    lv_obj_update_layout(state->parent);
    const int width = lv_obj_get_content_width(state->parent);
    const int height = lv_obj_get_content_height(state->parent);
    lv_obj_t* group = lv_obj_get_child(state->parent, 0);
    const int group_height = height > 0 ? LV_MAX(1, height * state->config->height_pct / 100) : 0;
    lv_obj_set_pos(group, 0, (height - group_height) / 2);
    lv_obj_set_size(group, width, group_height);
    unsigned total_weight = 0;
    for (unsigned index = 0; index < OPTION_SELECTOR_SLOTS; ++index)
        total_weight += slot_config(state, index).weight;
    unsigned position = 0;
    int group_radius = LV_RADIUS_CIRCLE;
    for (unsigned index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        const auto& config = slot_config(state, index);
        SlotState& slot = state->slots[index];
        const int start = total_weight && width > 0 ? width * position / total_weight : 0;
        position += config.weight;
        const int end = total_weight && width > 0 ? width * position / total_weight : 0;
        if (!slot.hit || config.kind == OptionSelectorContent::None) continue;
        const int cell_width = end - start;
        slot.layout_visible = cell_width > 0 && height > 0;
        if (cell_width <= 0 || height <= 0) {
            lv_obj_add_flag(slot.hit, LV_OBJ_FLAG_HIDDEN);
            slot.shown = false;
            continue;
        }
        lv_obj_set_pos(slot.hit, start, 0);
        lv_obj_set_size(slot.hit, cell_width, height);
        const int inset = state->config->option_inset;
        const int inset_x = inset < cell_width / 2 ? inset : (cell_width - 1) / 2;
        const int inset_y = inset < group_height / 2 ? inset : (group_height - 1) / 2;
        const int inner_width = cell_width - 2 * inset_x;
        const int inner_height = group_height - 2 * inset_y;
        const int badge_size = inner_width < inner_height ? inner_width : inner_height;
        if (badge_size / 2 < group_radius) group_radius = badge_size / 2;
        const bool icon = config.kind == OptionSelectorContent::Icon;
        lv_obj_set_size(slot.badge, inner_width, inner_height);
        lv_obj_center(slot.badge);
        if (icon && slot.icon_available && lv_obj_check_type(slot.content, &lv_image_class)) {
            const auto* image = static_cast<const lv_image_dsc_t*>(lv_image_get_src(slot.content));
            const int pad = state->config->icon_badge_padding;
            int usable_size = badge_size - 2 * pad;
            if (usable_size < 1) usable_size = 1;
            if (state->config->icon_size_pct)
                usable_size = usable_size * state->config->icon_size_pct / 100;
            if (image && image->header.w && image->header.h) {
                uint32_t sx = static_cast<uint32_t>(usable_size) * LV_SCALE_NONE / image->header.w;
                uint32_t sy = static_cast<uint32_t>(usable_size) * LV_SCALE_NONE / image->header.h;
                uint32_t scale = sx < sy ? sx : sy;
                lv_image_set_scale(slot.content, scale ? scale : 1);
            }
        } else if (slot.content) {
            lv_obj_set_width(slot.content, inner_width);
        }
        if (slot.content) lv_obj_center(slot.content);
    }
    lv_obj_set_style_radius(group, group_radius, 0);
    state->layout_dirty = false;
}

void feedback(State* state, uint8_t index, lv_event_code_t event) {
    const SlotState& slot = state->slots[index];
    WidgetPressFeedback message{
        event, slot.hit,
        slot.background_visible ? slot.background : state->group_color,
        slot.background_visible || state->config->group_background
    };
    lv_obj_send_event(lv_obj_get_parent(state->parent), LV_EVENT_VALUE_CHANGED, &message);
}

void end_feedback(State* state, uint8_t index, lv_event_code_t event) {
    if (!state->press_feedback) return;
    state->press_feedback = false;
    feedback(state, index, event);
}

void render(State* state) {
    if (!state->parent) return;
    const PadBinding* previous_bindings = nullptr;
    uint8_t previous_count = 0;
    pad_binding_get_bindings(&previous_bindings, &previous_count);
    pad_binding_set_bindings(state->bindings, state->binding_count);
    const auto& config = *state->config;
    const uint32_t track = widget_default_rgb(DEFAULT_WIDGET_TRACK_COLOR);
    const uint32_t default_fg = lv_color_to_u32(lv_obj_get_style_text_color(state->parent, LV_PART_MAIN)) & 0xFFFFFFu;
    const uint32_t selected_fg = resolve_color(config.selected_foreground, default_fg);
    const uint32_t selected_bg = resolve_color(config.selected_background, track);
    const uint32_t group = resolve_color(config.group_color, track);
    const uint32_t option_bg = resolve_color(config.option_background, track);
    if (state->group_color != group) {
        state->group_color = group;
        lv_obj_set_style_bg_color(lv_obj_get_child(state->parent, 0), color(group), 0);
    }
    for (unsigned index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        const auto& option = slot_config(state, index);
        SlotState& slot = state->slots[index];
        if (!slot.hit) continue;
        char resolved[CONFIG_LABEL_MAX_LEN];
        bool valid = true;
        if (option.state[0])
            valid = binding_template_resolve_checked(option.state, resolved, sizeof(resolved));
        else resolved[0] = '\0';
        const BtnState button_state = pad_overlay_resolve_state(resolved, valid, state->overlay, option.state[0]);
        const bool shown = option.kind != OptionSelectorContent::None &&
                           button_state != BTN_STATE_HIDDEN && slot.layout_visible;
        if (slot.shown != shown) {
            slot.shown = shown;
            if (shown) lv_obj_clear_flag(slot.hit, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(slot.hit, LV_OBJ_FLAG_HIDDEN);
        }
        bool interactive = true;
#if HAS_PSRAM
        if (state->collection && state->collection->snapshot) {
            const uint8_t item = state->collection->items[index];
            const size_t count = state->collection->snapshot->items().size();
            if (item == PREVIOUS_PAGE) interactive = state->collection->page > 0;
            else if (item == NEXT_PAGE)
                interactive = (static_cast<size_t>(state->collection->page) + 1) * 3 < count;
        }
#endif
        const uint8_t status = button_state == BTN_STATE_ENABLED && slot.icon_available && state->available && interactive &&
                               state->pending == NO_SLOT
            ? BTN_STATE_ENABLED : BTN_STATE_DISABLED;
        if (slot.state != status) {
            slot.state = status;
            lv_obj_set_style_opa(slot.hit, status == BTN_STATE_ENABLED ? LV_OPA_COVER : LV_OPA_50, 0);
        }
        if ((!shown || status != BTN_STATE_ENABLED) && state->pressed == index) {
            state->pressed = NO_SLOT;
            end_feedback(state, index, LV_EVENT_PRESS_LOST);
        }
        const bool selected = state->selected == index;
        const uint32_t foreground = resolve_color(option.foreground, selected ? selected_fg : default_fg);
        const uint32_t background = resolve_color(option.background, selected ? selected_bg : option_bg);
        const bool background_visible = config.option_backgrounds || selected;
        if (slot.foreground != foreground) {
            slot.foreground = foreground;
            if (option.kind == OptionSelectorContent::Icon && slot.icon_available && option.content.icon.mono)
                lv_obj_set_style_image_recolor(slot.content, color(foreground), 0);
            else if (slot.content)
                lv_obj_set_style_text_color(slot.content, color(foreground), 0);
        }
        if (slot.background != background) {
            slot.background = background;
            lv_obj_set_style_bg_color(slot.badge, color(background), 0);
        }
        if (slot.background_visible != background_visible) {
            slot.background_visible = background_visible;
            lv_obj_set_style_bg_opa(slot.badge, background_visible ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (option.kind == OptionSelectorContent::Label && slot.content) {
#if HAS_PSRAM
            if (state->collection) strlcpy(resolved, option.content.label, sizeof(resolved));
            else
#endif
            binding_template_resolve(option.content.label, resolved, sizeof(resolved));
            if (strcmp(lv_label_get_text(slot.content), resolved)) lv_label_set_text(slot.content, resolved);
        }
    }
    pad_binding_set_bindings(previous_bindings, previous_count);
}

void cancel(State* state) {
    if (state->pressed == NO_SLOT) return;
    const uint8_t index = state->pressed;
    state->pressed = NO_SLOT;
    end_feedback(state, index, LV_EVENT_PRESS_LOST);
    render(state);
}

#if HAS_PSRAM
void collection_message(CollectionState* collection, const char* text) {
    if (!collection->message) return;
    if (text) {
        lv_label_set_text(collection->message, text);
        lv_obj_center(collection->message);
        lv_obj_clear_flag(collection->message, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(collection->message, LV_OBJ_FLAG_HIDDEN);
    }
}

void collection_layout_slots(State* state) {
    CollectionState* collection = state->collection;
    const size_t count = collection->snapshot ? collection->snapshot->items().size() : 0;
    const bool pages = count > OPTION_SELECTOR_SLOTS;
    if (pages && collection->page * 3 >= count) collection->page = (count - 1) / 3;
    if (!pages) collection->page = 0;
    for (uint8_t index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        OptionSelectorSlot& slot = collection->slots[index];
        slot = {};
        collection->items[index] = NO_SLOT;
        if (pages && (index == 0 || index == OPTION_SELECTOR_SLOTS - 1)) {
            collection->items[index] = index == 0 ? PREVIOUS_PAGE : NEXT_PAGE;
            strlcpy(slot.content.label, index == 0 ? "<" : ">", sizeof(slot.content.label));
        } else {
            const size_t item_index = pages ? collection->page * 3 + index - 1 : index;
            if (item_index >= count) continue;
            JsonObjectConst item = collection->snapshot->items()[item_index];
            const char* id = item["id"] | "";
            const char* title = item["title"] | id;
            strlcpy(slot.value, id, sizeof(slot.value));
            strlcpy(slot.content.label, title, sizeof(slot.content.label));
            collection->items[index] = static_cast<uint8_t>(item_index);
        }
        slot.kind = OptionSelectorContent::Label;
        slot.weight = 1;
    }
    state->layout_dirty = true;
}

void collection_select(State* state) {
    CollectionState* collection = state->collection;
    state->selected = NO_SLOT;
    for (uint8_t index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        const uint8_t item = collection->items[index];
        if (item < LIST_SOURCE_MAX_ITEMS && collection->selected_id[0] &&
            !strcmp(collection->slots[index].value, collection->selected_id)) {
            state->selected = index;
            break;
        }
    }
}

void collection_poll(State* state) {
    CollectionState* collection = state->collection;
    if (!collection || !collection->visible || !collection->source) return;
    ListSourceSnapshot* next = nullptr;
    uint32_t revision = 0;
    const char* error = nullptr;
    const ListSourceState status = list_source_read(collection->source, &next, &revision, &error);
    if (collection->have_revision && revision == collection->revision) {
        if (next) next->release();
        return;
    }
    cancel(state);
    state->pending = NO_SLOT;
    state->selected = NO_SLOT;
    if (collection->snapshot) collection->snapshot->release();
    collection->snapshot = next;
    collection->revision = revision;
    collection->have_revision = true;
    collection_layout_slots(state);
    if (status == ListSourceState::Error) {
        LOGE("OptionSelector", "Source error: %s", error ? error : "unknown");
        collection_message(collection, error ? error : "Source error");
    } else if (status == ListSourceState::Loading) {
        collection_message(collection, "Loading");
    } else {
        collection_message(collection, next && next->items().size() ? nullptr : "No items");
    }
}

bool collection_current(const CollectionState* collection) {
    if (!collection || !collection->source || !collection->snapshot) return false;
    ListSourceSnapshot* snapshot = nullptr;
    uint32_t revision = 0;
    const ListSourceState status = list_source_read(collection->source, &snapshot, &revision, nullptr);
    const bool current = status == ListSourceState::Ready && snapshot == collection->snapshot &&
                         revision == collection->revision;
    if (snapshot) snapshot->release();
    return current;
}
#endif

void delete_guard(lv_event_t* event) {
    *static_cast<bool*>(lv_event_get_user_data(event)) = true;
}

void activate(State* state, uint8_t index) {
    if (index >= OPTION_SELECTOR_SLOTS || !state->available || state->pending != NO_SLOT ||
        state->slots[index].state != BTN_STATE_ENABLED || !state->slots[index].shown) return;
#if HAS_PSRAM
    CollectionState* collection = state->collection;
    if (collection) {
        if (!collection_current(collection)) {
            collection_poll(state);
            return;
        }
        const uint8_t item = collection->items[index];
        if (item == PREVIOUS_PAGE || item == NEXT_PAGE) {
            if (item == PREVIOUS_PAGE) --collection->page;
            else ++collection->page;
            collection_layout_slots(state);
            collection_select(state);
            layout(state);
            render(state);
            return;
        }
        if (item == NO_SLOT || item >= collection->snapshot->items().size()) return;
    }
#endif
    const auto mode = state->config->mode;
    if (mode == OptionSelectorMode::Bound && (state->selected == index || !state->action_count)) return;
    ButtonAction actions[MAX_BUTTON_ACTIONS];
    for (uint8_t action = 0; action < state->action_count; ++action)
        actions[action] = state->actions[action];
    const bool local_change = mode == OptionSelectorMode::Local && state->selected != index;
    if (mode == OptionSelectorMode::Local) state->selected = index;
#if HAS_PSRAM
    if (collection && mode == OptionSelectorMode::Local)
        strlcpy(collection->selected_id, slot_config(state, index).value, sizeof(collection->selected_id));
#endif
    if (mode == OptionSelectorMode::Bound) {
        state->pending = index;
        state->pending_since = lv_tick_get();
    }
    render(state);
    if (state->action_count || local_change) feedback(state, index, LV_EVENT_CLICKED);
    if (!state->action_count) return;
    lv_obj_t* parent = state->parent;
    bool deleted = false;
    lv_obj_add_event_cb(parent, delete_guard, LV_EVENT_DELETE, &deleted);
    char selected_value[CONFIG_BINDABLE_SHORT_LEN];
    strlcpy(selected_value, slot_config(state, index).value, sizeof(selected_value));
    const ActionEventData event = {selected_value, nullptr, BINDING_VALUE_KIND_TEXT};
    EventBindingScope event_scope(&event);
    ActionResult result;
#if HAS_PSRAM
    if (collection) {
        ItemBindingScope item(collection->snapshot, collection->items[index]);
        result = action_list_dispatch_result(actions, state->action_count, "OptionValue",
                                             ACTION_CONTINUATION_OWNER_LVGL, true,
                                             state->bindings, state->binding_count);
    } else
#endif
    result = action_list_dispatch_result(actions, state->action_count, "OptionValue",
                                         ACTION_CONTINUATION_OWNER_LVGL, true,
                                         state->bindings, state->binding_count);
    if (deleted) return;
    lv_obj_remove_event_cb_with_user_data(parent, delete_guard, &deleted);
    if (result == ACTION_FAILED) {
        state->pending = NO_SLOT;
        render(state);
        device_dialog_notify("Option action failed", 3000);
    }
}

void event(lv_event_t* event) {
    auto* state = static_cast<State*>(lv_event_get_user_data(event));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
    if (!state || !target) return;
    uint8_t index = NO_SLOT;
    for (uint8_t i = 0; i < OPTION_SELECTOR_SLOTS; ++i)
        if (state->slots[i].hit == target) index = i;
    if (index == NO_SLOT) return;
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t* input = lv_event_get_indev(event);
        if (!input || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER || device_dialog_active() ||
            !state->available || state->pending != NO_SLOT ||
            state->slots[index].state != BTN_STATE_ENABLED || !state->slots[index].shown) return;
        state->pressed = index;
        if (state->action_count &&
            !(state->config->mode == OptionSelectorMode::Bound && state->selected == index)) {
            state->press_feedback = true;
            feedback(state, index, LV_EVENT_PRESSED);
        }
    } else if (code == LV_EVENT_RELEASED) {
        if (state->pressed != index) return;
        lv_indev_t* input = lv_event_get_indev(event);
        lv_point_t point{};
        lv_area_t bounds{};
        if (input) lv_indev_get_point(input, &point);
        lv_obj_get_coords(target, &bounds);
        const bool inside = input && point.x >= bounds.x1 && point.x <= bounds.x2 &&
                            point.y >= bounds.y1 && point.y <= bounds.y2;
        state->pressed = NO_SLOT;
        end_feedback(state, index, LV_EVENT_RELEASED);
        if (inside && !device_dialog_active() && lv_tick_get() - swipe_actions_last_swipe_time() >= 300)
            activate(state, index);
    } else if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET) {
        cancel(state);
    }
}

void create(lv_obj_t* parent, const WidgetConfig* widget, const ScreenButtonConfig* button,
            const PadRect*, const UIScaleInfo* scale, WidgetState* runtime) {
    auto* state = new (runtime->data) State{};
    state->config = option_selector_config(widget->data);
    state->parent = parent;
    state->selected = state->pending = state->pressed = NO_SLOT;
    state->available = state->config && state->config->mode != OptionSelectorMode::Bound;
    state->group_color = UINT32_MAX;
    if (!state->config) return;
#if HAS_PSRAM
    if (state->config->collection) {
        void* memory = heap_caps_malloc(sizeof(CollectionState), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) {
            LOGE("OptionSelector", "Cannot allocate collection state in PSRAM");
            state->config = nullptr;
            lv_obj_t* error = lv_label_create(parent);
            if (error) {
                lv_label_set_text(error, "Option allocation error");
                lv_obj_center(error);
            }
            return;
        }
        state->collection = new (memory) CollectionState{};
        for (auto& slot : state->collection->slots) {
            slot.kind = OptionSelectorContent::Label;
            slot.weight = 1;
        }
    }
#endif
    lv_obj_set_style_bg_opa(parent, LV_OPA_TRANSP, 0);
    lv_obj_t* group = lv_obj_create(parent);
    lv_obj_remove_style_all(group);
    lv_obj_set_style_pad_all(group, 0, 0);
    lv_obj_set_style_bg_opa(group, state->config->group_background ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_SCROLLABLE);
    LabelStyle label_style = button->style_center;
    if (state->config->font_size) label_style.font_size = state->config->font_size;
    const lv_font_t* font = pad_resolve_font(label_style, scale->font_large, runtime->font_owner);
    for (unsigned index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        const auto& option = slot_config(state, index);
        if (option.kind == OptionSelectorContent::None) continue;
        SlotState& slot = state->slots[index];
        slot.hit = lv_obj_create(parent);
        slot.badge = lv_obj_create(slot.hit);
        slot.content = option.kind == OptionSelectorContent::Icon
            ? lv_image_create(slot.badge) : lv_label_create(slot.badge);
        slot.foreground = slot.background = UINT32_MAX;
        slot.state = UINT8_MAX;
        slot.icon_available = option.kind != OptionSelectorContent::Icon;
        for (lv_obj_t* object : {slot.hit, slot.badge}) {
            lv_obj_remove_style_all(object);
            lv_obj_set_style_pad_all(object, 0, 0);
            lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
        }
        lv_obj_set_style_radius(slot.badge, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_clip_corner(slot.hit, true, 0);
        lv_obj_clear_flag(slot.badge, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(slot.content, LV_OBJ_FLAG_CLICKABLE);
        if (option.kind == OptionSelectorContent::Label) {
            lv_label_set_long_mode(slot.content, LV_LABEL_LONG_CLIP);
            lv_obj_set_style_text_align(slot.content, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(slot.content, font, 0);
        }
        lv_obj_add_flag(slot.hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(slot.hit, event, LV_EVENT_ALL, state);
    }
#if HAS_PSRAM
    if (state->collection) {
        state->collection->message = lv_label_create(parent);
        if (state->collection->message) {
            lv_obj_clear_flag(state->collection->message, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(state->collection->message, font, 0);
            collection_message(state->collection, "Loading");
        } else LOGE("OptionSelector", "Cannot allocate collection message");
        collection_layout_slots(state);
    }
#endif
    lv_obj_add_event_cb(parent, mark_layout, LV_EVENT_SIZE_CHANGED, state);
    state->layout_dirty = true;
    layout(state);
    render(state);
}

void tick(lv_obj_t*, const WidgetConfig* widget, WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    if (!state->config || !state->parent) return;
#if HAS_PSRAM
    if (state->collection) collection_poll(state);
#endif
    if (state->config->mode != OptionSelectorMode::Bound) state->available = true;
    if (state->config->mode == OptionSelectorMode::Bound) {
        char value[BINDING_TEMPLATE_MAX_LEN];
        unsigned binding_index = 0;
#if HAS_PSRAM
        if (state->collection) binding_index = 1;
#endif
        state->available = widget->data_binding[binding_index][0] &&
            binding_template_resolve_checked(widget->data_binding[binding_index], value, sizeof(value));
        state->selected = NO_SLOT;
        if (state->available) {
#if HAS_PSRAM
            if (state->collection) {
                strlcpy(state->collection->selected_id, value, sizeof(state->collection->selected_id));
                collection_select(state);
            } else
#endif
            for (uint8_t index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
                if (slot_config(state, index).kind != OptionSelectorContent::None &&
                    widget_value_equal(value, slot_config(state, index).value)) {
                    state->selected = index;
                    break;
                }
            }
            if (state->pending == state->selected) state->pending = NO_SLOT;
        }
    }
#if HAS_PSRAM
    if (state->collection) {
        if (state->config->mode == OptionSelectorMode::Local) collection_select(state);
        state->available = state->available && state->collection->snapshot;
    }
#endif
    if (state->pending != NO_SLOT && uint32_t(lv_tick_get() - state->pending_since) >= 5000)
        state->pending = NO_SLOT;
    if (state->layout_dirty) layout(state);
    render(state);
}

void hide(WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    if (!state->config) return;
    cancel(state);
    state->pending = NO_SLOT;
    if (state->config->mode != OptionSelectorMode::None) state->selected = NO_SLOT;
    state->available = state->config->mode != OptionSelectorMode::Bound;
#if HAS_PSRAM
    if (state->collection) {
        CollectionState* collection = state->collection;
        collection->visible = false;
        if (collection->snapshot) collection->snapshot->release();
        collection->snapshot = nullptr;
        if (collection->source) list_source_release(collection->source);
        collection->source = nullptr;
        collection->have_revision = false;
        collection->page = 0;
        collection->selected_id[0] = '\0';
        collection_layout_slots(state);
        collection_message(collection, "Loading");
    }
#endif
}

void show(WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
    state->layout_dirty = true;
#if HAS_PSRAM
    if (state->collection && !state->collection->visible) {
        state->collection->visible = true;
        state->collection->source = list_source_acquire(state->config->collection);
        state->collection->have_revision = false;
        if (!state->collection->source) collection_message(state->collection, "Source allocation error");
    }
#endif
}

void destroy(WidgetState* runtime) {
    auto* state = reinterpret_cast<State*>(runtime->data);
#if HAS_PSRAM
    if (state->collection) {
        hide(runtime);
        if (state->collection->message) lv_obj_delete(state->collection->message);
        state->collection->~CollectionState();
        heap_caps_free(state->collection);
        state->collection = nullptr;
    }
#endif
    if (state->parent) lv_obj_remove_event_cb_with_user_data(state->parent, mark_layout, state);
    state->parent = nullptr;
}

void cancel_input(WidgetState* runtime) {
    cancel(reinterpret_cast<State*>(runtime->data));
}

#if HAS_MCP
void describe(JsonObject& out) {
    JsonArray fields = out.createNestedArray("config_fields");
    JsonObject mode = fields.createNestedObject();
    mode["name"] = "widget_option_mode"; mode["type"] = "string"; mode["default"] = "none";
    JsonArray modes = mode.createNestedArray("enum");
    for (const char* value : {"none", "bound", "local"}) modes.add(value);
    JsonObject source = fields.createNestedObject();
    source["name"] = "widget_data_binding"; source["type"] = "string"; source["max_length"] = 191;
#if HAS_PSRAM
    JsonObject selected_source = fields.createNestedObject();
    selected_source["name"] = "widget_data_binding_2"; selected_source["type"] = "string"; selected_source["max_length"] = 191;
#endif
    for (const char* name : {"widget_option_backgrounds", "widget_option_group_background"}) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "boolean"; field["default"] = false;
    }
    for (const char* name : {"widget_option_group_color", "widget_option_background_color",
                             "widget_option_selected_fg_color",
                             "widget_option_selected_bg_color"}) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name; field["type"] = "color";
        if (!strcmp(name, "widget_option_selected_fg_color")) field["default"] = DEFAULT_WIDGET_OPTION_SELECTED_FG_COLOR;
        if (!strcmp(name, "widget_option_selected_bg_color")) field["default"] = DEFAULT_WIDGET_OPTION_SELECTED_BG_COLOR;
    }
    const char* size_names[] = {"widget_option_font_size", "widget_option_icon_size_pct",
                                "widget_option_icon_badge_padding", "widget_option_inset"};
    const int size_maximums[] = {512, 100, MAX_ICON_BADGE_PADDING, OPTION_SELECTOR_MAX_INSET};
    for (unsigned index = 0; index < 4; ++index) {
        JsonObject field = fields.createNestedObject();
        field["name"] = size_names[index]; field["type"] = "number";
        field["minimum"] = 0; field["maximum"] = size_maximums[index];
        field["default"] = index == 3 ? OPTION_SELECTOR_DEFAULT_INSET : 0;
    }
    JsonObject height = fields.createNestedObject();
    height["name"] = "widget_option_height_pct"; height["type"] = "number";
    height["minimum"] = 1; height["maximum"] = 100; height["default"] = 100;
    const char* suffixes[] = {"label", "value", "fg_color", "bg_color", "state"};
    for (unsigned index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        for (const char* suffix : suffixes) {
            char field[48];
            if (index == 0) snprintf(field, sizeof(field), "widget_option_%s", suffix);
            else snprintf(field, sizeof(field), "widget_option_%s_%u", suffix, index + 1);
            JsonObject entry = fields.createNestedObject();
            entry["name"] = field;
            entry["type"] = "string";
            entry["max_length"] = !strcmp(suffix, "value") ? 63 : 191;
        }
        char icon[48];
        if (index == 0) snprintf(icon, sizeof(icon), "widget_option_icon");
        else snprintf(icon, sizeof(icon), "widget_option_icon_%u", index + 1);
        JsonObject entry = fields.createNestedObject();
        entry["name"] = icon; entry["type"] = "object";
        char weight[48];
        if (index == 0) snprintf(weight, sizeof(weight), "widget_option_weight");
        else snprintf(weight, sizeof(weight), "widget_option_weight_%u", index + 1);
        JsonObject weight_field = fields.createNestedObject();
        weight_field["name"] = weight; weight_field["type"] = "number";
        weight_field["minimum"] = 1; weight_field["maximum"] = OPTION_SELECTOR_MAX_WEIGHT;
    }
    out["note"] = "Five optional slots; label/icon options default to weight 1. An empty slot with an explicit weight reserves space. Use [event:value] in a dynamic action argument. Bound mode follows the reported selection. A List source in widget_data_binding supplies options by stable id; widget_data_binding_2 supplies the selected id in Bound mode, and actions may use [item:id].";
}
#endif

const WidgetPreview preview{"Option selector", "view_week"};

void visit_icon_metadata(JsonObjectConst button, WidgetIconMetadataVisitor visitor, void* context) {
    for (uint8_t index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        char field[48];
        if (index == 0) snprintf(field, sizeof(field), "widget_option_icon");
        else snprintf(field, sizeof(field), "widget_option_icon_%u", index + 1);
        if (button[field].is<JsonObjectConst>()) visitor(index + 1, button[field], context);
    }
}

} // namespace option_selector_widget_impl

static const WidgetType option_selector_widget_type = [] {
    WidgetType type{};
    type.name = "option_selector";
    type.createUI = option_selector_widget_impl::create;
    type.destroyUI = option_selector_widget_impl::destroy;
    type.tick = option_selector_widget_impl::tick;
    type.resolveInTick = true;
#if HAS_MCP
    type.describeSchema = option_selector_widget_impl::describe;
#endif
    type.onShow = option_selector_widget_impl::show;
    type.onHide = option_selector_widget_impl::hide;
    type.validateConfig = option_selector_widget_impl::validate;
    type.preview = &option_selector_widget_impl::preview;
    type.cancelInput = option_selector_widget_impl::cancel_input;
    type.parseOwnedConfig = option_selector_parse_config;
    type.retainConfig = option_selector_retain_config;
    type.releaseConfig = option_selector_release_config;
    type.visitResources = option_selector_visit_resources;
    type.collectionBinding = true;
    type.visitIconMetadata = option_selector_widget_impl::visit_icon_metadata;
    type.iconRenderKey = pad_option_icon_render_key;
    return type;
}();
static struct OptionSelectorRegistration {
    OptionSelectorRegistration() { widget_register(&option_selector_widget_type); }
} option_selector_registration;

void option_selector_attach(WidgetState* runtime, const ButtonAction* actions, uint8_t count,
                            uint8_t page, bool overlay, uint8_t col, uint8_t row,
                            lv_event_cb_t input_guard, void* context,
                            const PadBinding* bindings, uint8_t binding_count) {
    using namespace option_selector_widget_impl;
    auto* state = reinterpret_cast<State*>(runtime->data);
    if (!state->config) return;
    state->actions = actions;
    state->action_count = count > MAX_BUTTON_ACTIONS ? MAX_BUTTON_ACTIONS : count;
    state->bindings = bindings;
    state->binding_count = binding_count;
    state->overlay = overlay;
    for (uint8_t index = 0; index < OPTION_SELECTOR_SLOTS; ++index) {
        SlotState& slot = state->slots[index];
        const auto& option = slot_config(state, index);
        if (!slot.hit) continue;
        if (input_guard) lv_obj_add_event_cb(slot.hit, input_guard,
            static_cast<lv_event_code_t>(LV_EVENT_ALL | LV_EVENT_PREPROCESS), context);
        if (option.kind != OptionSelectorContent::Icon) continue;
        char key[CONFIG_ICON_KEY_MAX_LEN];
        icon_store_build_option_key(page, overlay ? "overlay" : "main", col, row, index + 1, key, sizeof(key));
        IconRef ref{};
        slot.icon_available = icon_store_lookup(key, &ref);
        if (slot.icon_available) {
            lv_image_set_src(slot.content, ref.dsc);
            if (option.content.icon.mono) lv_obj_set_style_image_recolor_opa(slot.content, LV_OPA_COVER, 0);
        } else {
            lv_obj_delete(slot.content);
            slot.content = lv_label_create(slot.badge);
            lv_label_set_text(slot.content, "?");
            lv_obj_clear_flag(slot.content, LV_OBJ_FLAG_CLICKABLE);
        }
        slot.foreground = UINT32_MAX;
    }
    state->layout_dirty = true;
    layout(state);
    render(state);
}

#endif
