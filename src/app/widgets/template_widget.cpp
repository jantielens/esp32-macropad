#include "../board_config.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "template_config.h"
#include "widget.h"
#include "template_widget_metrics.h"
#include "../action_list.h"
#include "../device_dialog.h"
#include "../event_binding.h"
#include "../item_binding.h"
#include "../log_manager.h"
#include "../ota_activity.h"
#include "../pad_binding.h"
#if HAS_EXTERNAL_DATA
#include "../external_data.h"
#endif
#include "../screens/pad_screen.h"
#include "../template_catalog_service.h"
#include "../touch_manager.h"
#include <esp_heap_caps.h>
#if defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM)
#include <freertos/FreeRTOS.h>
#else
#include <mutex>
#endif
#include <algorithm>
#include <cmath>
#include <new>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace template_widget_impl {

constexpr size_t renderer_max_nodes = 512;
constexpr size_t renderer_max_objects = 512;
constexpr size_t renderer_max_storage = 256 * 1024;
constexpr size_t renderer_max_draw_operations = 512;
constexpr size_t renderer_max_items = LIST_SOURCE_MAX_AGGREGATE_ITEMS;
constexpr uint32_t refresh_interval_ms = 100;
constexpr int32_t scrollbar_margin = 5;

lv_opa_t scrollbar_opacity(uint8_t percent) {
    return percent ? std::max<int>(LV_OPA_MIN + 1, percent * 255 / 100) : LV_OPA_TRANSP;
}

#if defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM)
static portMUX_TYPE metrics_mux = portMUX_INITIALIZER_UNLOCKED;
void lock_metrics() { portENTER_CRITICAL(&metrics_mux); }
void unlock_metrics() { portEXIT_CRITICAL(&metrics_mux); }
#else
static std::mutex metrics_mux;
void lock_metrics() { metrics_mux.lock(); }
void unlock_metrics() { metrics_mux.unlock(); }
#endif
static TemplateWidgetMetrics metrics = {};
static uint32_t last_metrics_log_ms = 0;
static uint32_t last_metrics_sample_ms = 0;

struct ItemFrame {
    ListSourceSnapshot** snapshot_slot = nullptr;
    ItemFrame* item_parent = nullptr;
    ItemFrame* previous = nullptr;
    const char* collection_field = nullptr;
    const char* name = nullptr;
    size_t index = 0;
    char id[LIST_SOURCE_MAX_ID_BYTES + 1] = {};

    JsonObjectConst item() const {
        if (snapshot_slot) {
            ListSourceSnapshot* snapshot = *snapshot_slot;
            if (!snapshot || index >= snapshot->items().size()) return {};
            return snapshot->items()[index].as<JsonObjectConst>();
        }
        if (item_parent && collection_field) {
            JsonArrayConst items = item_parent->item()[collection_field].as<JsonArrayConst>();
            if (index >= items.size()) return {};
            return items[index].as<JsonObjectConst>();
        }
        return {};
    }
};

struct State;

struct DrawRuntime {
    float points[TEMPLATE_DRAW_MAX_POINTS][2] = {};
    float pivot[2] = {}, center[2] = {};
    float radius = 0, start = 0, sweep = 0, angle = 0, step = 0, stroke = 1;
    uint32_t point_percent = 0;
    uint8_t other_percent = 0;
    uint32_t color = 0;
    bool valid = false;
};

struct Node {
    State* owner = nullptr;
    const TemplateNode* spec = nullptr;
    Node* next = nullptr;
    Node* children = nullptr;
    Node* ancestor = nullptr;
    lv_obj_t* object = nullptr;
    lv_obj_t* content_object = nullptr;
    DrawRuntime* drawing = nullptr;
    const lv_font_t* font = nullptr;
    const char* font_name = nullptr;
    uint16_t font_size = 0;
    ListSourceHandle* handle = nullptr;
    ListSourceSnapshot* snapshot = nullptr;
    uint32_t revision = 0;
    uint32_t source_revision = 0;
    ListSourceState status = ListSourceState::Loading;
    bool have_revision = false;
    bool message = false;
    ItemFrame item_frame;
    ItemFrame* item_scopes = nullptr;
    size_t expanded_item_count = 0;
    char text[BINDING_TEMPLATE_MAX_LEN] = {};
    uint32_t colors[6] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
    float geometry[4] = {};
    uint8_t geometry_percent = 0;
    bool geometry_valid = true;
    bool layout_visible = true;
    bool condition_visible = true;
    int32_t x = 0, y = 0, width = 0, height = 0, extent = 0;
};

struct State {
    ButtonTile* tile = nullptr;
    lv_obj_t* parent = nullptr;
    lv_obj_t* diagnostic = nullptr;
    const lv_font_t* font = nullptr;
    PadFontCache* font_owner = nullptr;
    TemplateCatalogGeneration* generation = nullptr;
    const TemplateCatalog* catalog = nullptr;
    Node* root = nullptr;
    Node* viewport = nullptr;
    Node* pressed = nullptr;
    lv_event_cb_t input_guard = nullptr;
    void* input_guard_context = nullptr;
    lv_point_t press_point{};
    char press_value[BINDING_TEMPLATE_MAX_LEN] = {};
    BindingResolvedValueKind press_value_kind = BINDING_VALUE_KIND_UNKNOWN;
    bool press_value_valid = false;
    char id[33] = {};
    // Structural indices and source tokens, copied before releasing a generation.
    char scroll_identity[640] = {};
    int32_t scroll = 0;
    uint32_t adopted = UINT32_MAX;
    uint32_t ota_epoch = 0;
    uint32_t last_refresh_ms = 0;
    bool refresh_pending = true;
    uint16_t active_view = UINT16_MAX;
    bool has_buttons = false;
    TemplateCatalogState service_state = TemplateCatalogState::Initializing;
    bool visible = true;
    bool restore_scroll = false;
    bool layout_dirty = true;
    bool layout_ok = false;
    bool drawing_dirty = true;
    bool drawing_geometry_error = false;
    size_t expanded_nodes = 0;
    size_t expanded_objects = 0;
    size_t renderer_storage = 0;
    size_t draw_operations = 0;
    size_t expanded_items = 0;
    uint32_t layout_us = 0;
    uint32_t resource_failure_revision = 0;
    bool resource_failure_blocked = false;
    int32_t width = -1, height = -1;
    const char* failure = nullptr;
    char failure_detail[192] = {};
    char failure_property_path[192] = {};
    char failure_binding[96] = {};
    char failure_item_path[192] = {};
    char transition[256] = {};
};

State* get(WidgetState* runtime) {
    State* state = nullptr;
    if (runtime) memcpy(&state, runtime->data, sizeof(state));
    return state;
}

void set(WidgetState* runtime, State* state) { memcpy(runtime->data, &state, sizeof(state)); }

void cancel(State* state) {
    if (!state || !state->pressed) return;
    lv_obj_t* object = state->pressed->object;
    state->pressed = nullptr;
    if (object) lv_obj_remove_state(object, LV_STATE_PRESSED);
}

bool within_pressed(State* state, const Node* node) {
    if (!state || !state->pressed) return false;
    for (; node; node = node->ancestor)
        if (node == state->pressed) return true;
    return false;
}

void button_event(lv_event_t* event);

void count_sources(Node* node, TemplateWidgetMetrics& output, uint8_t depth = 0) {
    for (; node; node = node->next) {
        if (node->message) continue;
        if (node->spec->type == TemplateNodeType::Repeat) {
            output.repeat_depth = std::max<uint8_t>(output.repeat_depth, depth + 1);
            if (node->status == ListSourceState::Ready) ++output.source_ready;
            else if (node->status == ListSourceState::Loading) ++output.source_loading;
            else ++output.source_errors;
            count_sources(node->children, output, depth + 1);
        } else {
            count_sources(node->children, output, depth);
        }
    }
}

void copy_item_path(const Node* node, char* output, size_t capacity) {
    if (!output || !capacity) return;
    output[0] = '\0';
    const ItemFrame* frames[LIST_SOURCE_MAX_NESTING] = {};
    size_t count = 0;
    for (const ItemFrame* frame = node ? node->item_scopes : nullptr;
         frame && count < LIST_SOURCE_MAX_NESTING; frame = frame->previous)
        frames[count++] = frame;
    while (count) {
        const ItemFrame* frame = frames[--count];
        const size_t used = strlen(output);
        if (used >= capacity) return;
        snprintf(output + used, capacity - used, "%s%s=%s",
                 used ? "/" : "", frame->name ? frame->name : "item",
                 frame->id[0] ? frame->id : "?");
    }
}

void capture_item_path(State* state, const Node* node) {
    copy_item_path(node, state->failure_item_path, sizeof(state->failure_item_path));
}

void publish_metrics(State* state, uint32_t update_us) {
    TemplateWidgetMetrics next{};
    lock_metrics();
    next = metrics;
    unlock_metrics();

    next.update_us = update_us;
    next.layout_us = state->layout_us;
    next.expanded_nodes = static_cast<uint16_t>(state->expanded_nodes);
    next.expanded_objects = static_cast<uint16_t>(state->expanded_objects);
    next.expanded_items = static_cast<uint16_t>(state->expanded_items);
    next.source_ready = next.source_loading = next.source_errors = next.repeat_depth = 0;
    count_sources(state->root, next);
    strlcpy(next.template_id, state->id, sizeof(next.template_id));
    if (state->failure_item_path[0])
        strlcpy(next.item_path, state->failure_item_path, sizeof(next.item_path));

    const uint32_t now = millis();
    if (!last_metrics_sample_ms || now - last_metrics_sample_ms >= 2000) {
        last_metrics_sample_ms = now;
        next.free_psram_bytes = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        next.min_psram_bytes = static_cast<uint32_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
        next.free_internal_bytes = static_cast<uint32_t>(
            heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        next.min_internal_bytes = static_cast<uint32_t>(
            heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    next.peak_update_us = std::max(next.peak_update_us, next.update_us);
    next.peak_layout_us = std::max(next.peak_layout_us, next.layout_us);
    next.peak_expanded_nodes = std::max(next.peak_expanded_nodes, next.expanded_nodes);
    next.peak_expanded_objects = std::max(next.peak_expanded_objects, next.expanded_objects);
    next.peak_expanded_items = std::max(next.peak_expanded_items, next.expanded_items);
    next.peak_repeat_depth = std::max(next.peak_repeat_depth, next.repeat_depth);
    lock_metrics();
    metrics = next;
    unlock_metrics();

    if (!last_metrics_log_ms || now - last_metrics_log_ms >= 30000) {
        last_metrics_log_ms = now;
        LOGI("Template",
             "metrics template=%s update=%luus layout=%luus nodes=%u objects=%u items=%u "
             "depth=%u sources=%u/%u/%u psram=%lu/%lu internal=%lu/%lu",
             next.template_id,
             static_cast<unsigned long>(next.update_us),
             static_cast<unsigned long>(next.layout_us), next.expanded_nodes,
             next.expanded_objects, next.expanded_items, next.repeat_depth,
             next.source_ready, next.source_loading, next.source_errors,
             static_cast<unsigned long>(next.free_psram_bytes),
             static_cast<unsigned long>(next.min_psram_bytes),
             static_cast<unsigned long>(next.free_internal_bytes),
             static_cast<unsigned long>(next.min_internal_bytes));
    }
}

struct MetricsScope {
    State* state;
    uint32_t started;
    explicit MetricsScope(State* state) : state(state), started(micros()) {}
    ~MetricsScope() { publish_metrics(state, micros() - started); }
};

uint32_t source_revision_signature() {
    uint32_t signature = 2166136261u;
    for (uint8_t i = 0; i < list_source_count(); ++i) {
        const auto* source = list_source_at(i);
        const uint32_t revision = source && source->revision ? source->revision() : 0;
        signature = (signature ^ revision) * 16777619u;
    }
    return signature;
}

void diagnostic(State* state, const char* message, const char* detail = "") {
    if (message) cancel(state);
    char transition[sizeof(state->transition)];
    snprintf(transition, sizeof(transition), "%s:%.190s", message ? message : "", detail);
    if (strcmp(transition, state->transition)) {
        strlcpy(state->transition, transition, sizeof(state->transition));
        if (message) {
            const bool binding_failure = !strcmp(message, "Binding error");
            lock_metrics();
            ++metrics.error_count;
            strlcpy(metrics.error_template_id, state->id, sizeof(metrics.error_template_id));
            strlcpy(metrics.last_error, message, sizeof(metrics.last_error));
            strlcpy(metrics.node_path, detail, sizeof(metrics.node_path));
            strlcpy(metrics.property_path, binding_failure ? state->failure_property_path : "",
                   sizeof(metrics.property_path));
            strlcpy(metrics.binding, binding_failure ? state->failure_binding : "",
                   sizeof(metrics.binding));
            strlcpy(metrics.item_path, state->failure_item_path, sizeof(metrics.item_path));
            unlock_metrics();
            LOGW("Template", "%s (%s): %.80s property=%.64s binding=%.48s item=%.64s",
                state->id, message, detail,
                binding_failure ? state->failure_property_path : "",
                binding_failure ? state->failure_binding : "",
                state->failure_item_path[0] ? state->failure_item_path : "-");
        }
    }
    if (state->diagnostic) {
        if (message && strcmp(lv_label_get_text(state->diagnostic), message))
            lv_label_set_text_static(state->diagnostic, message);
        lv_obj_set_hidden(state->diagnostic, !message);
        const int32_t width = lv_obj_get_content_width(state->parent);
        if (lv_obj_get_style_width(state->diagnostic, LV_PART_MAIN) != width)
            lv_obj_set_width(state->diagnostic, width);
    }
    if (state->root && state->root->object) lv_obj_set_hidden(state->root->object, message != nullptr);
}

void destroy_nodes(Node* node) {
    while (node) {
        Node* next = node->next;
        if (within_pressed(node->owner, node)) {
#if HAS_TOUCH
            lv_obj_t* target = node->owner->pressed->object;
#endif
            cancel(node->owner);
#if HAS_TOUCH
            if (target) touch_manager_cancel_object_input(target);
#endif
        }
        destroy_nodes(node->children);
        if (node->owner) {
            --node->owner->expanded_nodes;
            node->owner->renderer_storage -= sizeof(Node);
            if (node->drawing) node->owner->renderer_storage -= sizeof(DrawRuntime);
            if (node->drawing) {
                const auto& spec = *node->spec->drawing;
                const unsigned segments = node->spec->type == TemplateNodeType::Arc ? 1 :
                    node->spec->type == TemplateNodeType::Polygon ? spec.point_count - 2 : spec.point_count - 1;
                node->owner->draw_operations -= segments * spec.repeat;
            }
            node->owner->expanded_items -= node->expanded_item_count;
            if (node->object)
                node->owner->expanded_objects -= node->content_object ? 2 : 1;
        }
        if (node->object) lv_obj_delete(node->object);
        if (node->snapshot) node->snapshot->release();
        if (node->handle) list_source_release(node->handle);
        if (node->drawing) {
            node->drawing->~DrawRuntime();
            heap_caps_free(node->drawing);
        }
        node->~Node();
        heap_caps_free(node);
        node = next;
    }
}

void clear_repeat_children(State* state, Node* node) {
    destroy_nodes(node->children);
    node->children = nullptr;
    state->expanded_items -= node->expanded_item_count;
    node->expanded_item_count = 0;
}

void remember_scroll(State* state) {
    if (state->viewport && state->viewport->object)
        state->scroll = lv_obj_get_scroll_y(state->viewport->object);
}

void clear(State* state) {
    state->tile->touch_start_valid = false;
    remember_scroll(state);
    destroy_nodes(state->root);
    state->root = state->viewport = nullptr;
    if (state->generation) template_catalog_service_release(state->generation);
    state->generation = nullptr;
    state->catalog = nullptr;
    state->active_view = UINT16_MAX;
}

lv_obj_t* object(lv_obj_t* parent, bool label) {
    lv_obj_t* result = label ? lv_label_create(parent) : lv_obj_create(parent);
    if (!result) return nullptr;
    lv_obj_remove_style_all(result);
    lv_obj_set_scrollable(result, false);
    lv_obj_set_clickable(result, false);
    lv_obj_set_scroll_chain_hor(result, false);
    lv_obj_set_scroll_chain_ver(result, false);
    lv_obj_set_scroll_momentum(result, false);
    lv_obj_set_scroll_elastic(result, false);
    lv_obj_set_event_bubble(result, true);
    lv_obj_set_gesture_bubble(result, true);
    if (label) lv_label_set_long_mode(result, LV_LABEL_LONG_WRAP);
    return result;
}

void resource_failure(State* state, const TemplateNode* spec, const Node* node = nullptr) {
    state->failure = "Template resource limit";
    if (spec && spec->path)
        strlcpy(state->failure_detail, spec->path, sizeof(state->failure_detail));
    capture_item_path(state, node);
}

struct ItemFrameInit {
    ListSourceSnapshot** snapshot_slot;
    ItemFrame* item_parent;
    const char* collection_field;
    size_t index;
    const char* name;
};

ItemFrame* find_item_frame(ItemFrame* scopes, const char* name) {
    for (; scopes; scopes = scopes->previous)
        if (scopes->name && name && !strcmp(scopes->name, name)) return scopes;
    return nullptr;
}

uint16_t resolved_font_size(State* state, const TemplateStyle& style, uint16_t inherited,
                            int32_t overlay_shorter = -1) {
    if (style.font_reference == TemplateFontReference::None)
        return style.font_size ? style.font_size : inherited;
    if (style.font_reference == TemplateFontReference::Overlay && overlay_shorter < 0)
        return inherited;
    const int32_t dimension = style.font_reference == TemplateFontReference::Overlay ? overlay_shorter :
        style.font_reference == TemplateFontReference::Width ?
            lv_obj_get_content_width(state->parent) : lv_obj_get_content_height(state->parent);
    const float scaled = std::max<int32_t>(0, dimension) * style.font_scale;
    return static_cast<uint16_t>(std::max<float>(style.font_min,
        std::min<float>(style.font_max, std::floor(scaled + 0.5f))));
}

float draw_coordinate(float value, bool percent, int32_t axis) {
    return percent ? value * axis / 100.0f : value;
}

int32_t drawing_stroke(const DrawRuntime& value, int32_t width, int32_t height) {
    const float stroke = draw_coordinate(value.stroke, value.other_percent & 32, std::min(width, height));
    return std::max<int32_t>(1, std::min<int32_t>(64, lroundf(stroke)));
}

bool drawing_geometry_valid(const Node* node) {
    const auto& spec = *node->spec->drawing;
    const auto& value = *node->drawing;
    const int32_t width = node->width, height = node->height;
    auto bounded = [](float number) { return std::isfinite(number) && fabsf(number) <= 4096; };
    if (!value.valid || width <= 0 || height <= 0) return false;
    if (node->spec->type == TemplateNodeType::Arc) {
        const float x = draw_coordinate(value.center[0], value.other_percent & 4, width);
        const float y = draw_coordinate(value.center[1], value.other_percent & 8, height);
        const float radius = draw_coordinate(value.radius, value.other_percent & 16, std::min(width, height));
        return std::isfinite(radius) && radius >= 0.5f && radius <= 4096 &&
            bounded(x - radius) && bounded(x + radius) && bounded(y - radius) && bounded(y + radius);
    }
    float x[TEMPLATE_DRAW_MAX_POINTS], y[TEMPLATE_DRAW_MAX_POINTS];
    for (unsigned i = 0; i < spec.point_count; ++i) {
        x[i] = draw_coordinate(value.points[i][0], value.point_percent & (1u << (i * 2)), width);
        y[i] = draw_coordinate(value.points[i][1], value.point_percent & (1u << (i * 2 + 1)), height);
        if (!bounded(x[i]) || !bounded(y[i])) return false;
    }
    if (node->spec->type == TemplateNodeType::Polygon) {
        float sign = 0;
        for (unsigned i = 0; i < spec.point_count; ++i) {
            const unsigned j = (i + 1) % spec.point_count;
            for (unsigned k = i + 1; k < spec.point_count; ++k)
                if (x[i] == x[k] && y[i] == y[k]) return false;
            for (unsigned k = 0; k < spec.point_count; ++k) {
                if (k == i || k == j) continue;
                const float cross = (x[j] - x[i]) * (y[k] - y[i]) - (y[j] - y[i]) * (x[k] - x[i]);
                if (fabsf(cross) < 0.001f) continue;
                if (sign && (cross > 0) != (sign > 0)) return false;
                sign = cross;
            }
        }
        if (!sign) return false;
    }
    const float px = draw_coordinate(value.pivot[0], value.other_percent & 1, width);
    const float py = draw_coordinate(value.pivot[1], value.other_percent & 2, height);
    if (!bounded(px) || !bounded(py)) return false;
    for (unsigned repeat = 0; repeat < spec.repeat; ++repeat) {
        const float radians = (value.angle + repeat * value.step) * 0.017453292519943295f;
        const float c = cosf(radians), s = sinf(radians);
        for (unsigned i = 0; i < spec.point_count; ++i) {
            const float dx = x[i] - px, dy = y[i] - py;
            if (!bounded(px + dx * c - dy * s) || !bounded(py + dx * s + dy * c)) return false;
        }
    }
    return true;
}

Node* invalid_drawing(Node* node) {
    for (; node; node = node->next) {
        if (!node->message && node->spec->type == TemplateNodeType::Repeat) {
            if (Node* invalid = invalid_drawing(node->children)) return invalid;
            continue;
        }
        if (!node->layout_visible || (!node->message && !node->condition_visible)) continue;
        if (node->drawing && !drawing_geometry_valid(node)) return node;
        if (Node* invalid = invalid_drawing(node->children)) return invalid;
    }
    return nullptr;
}

bool validate_drawings(State* state) {
    state->drawing_dirty = false;
    Node* invalid = invalid_drawing(state->root);
    state->drawing_geometry_error = invalid != nullptr;
    if (!invalid) return true;
    state->layout_ok = false;
    capture_item_path(state, invalid);
    strlcpy(state->failure_detail, invalid->spec->path, sizeof(state->failure_detail));
    diagnostic(state, "Invalid drawing geometry", state->failure_detail);
    return false;
}

void draw_primitive(lv_event_t* event) {
    auto* node = static_cast<Node*>(lv_event_get_user_data(event));
    const auto& spec = *node->spec->drawing;
    const auto& value = *node->drawing;
    if (!value.valid) return;
    lv_area_t bounds;
    lv_obj_get_coords(node->object, &bounds);
    const int32_t width = lv_area_get_width(&bounds), height = lv_area_get_height(&bounds);
    auto* layer = lv_event_get_layer(event);
    const lv_color_t color = lv_color_hex(value.color);
    if (node->spec->type == TemplateNodeType::Arc) {
        const float x = draw_coordinate(value.center[0], value.other_percent & 4, width);
        const float y = draw_coordinate(value.center[1], value.other_percent & 8, height);
        const float radius = draw_coordinate(value.radius, value.other_percent & 16, std::min(width, height));
        if (value.sweep <= 0) return;
        lv_draw_arc_dsc_t arc;
        lv_draw_arc_dsc_init(&arc);
        arc.center = {bounds.x1 + static_cast<int32_t>(lroundf(x)),
                      bounds.y1 + static_cast<int32_t>(lroundf(y))};
        arc.radius = static_cast<uint16_t>(lroundf(radius));
        arc.width = drawing_stroke(value, width, height);
        arc.color = color;
        arc.rounded = spec.rounded;
        float start = fmodf(value.start, 360.0f);
        if (start < 0) start += 360;
        arc.start_angle = static_cast<lv_value_precise_t>(start);
        arc.end_angle = static_cast<lv_value_precise_t>(start + value.sweep);
        lv_draw_arc(layer, &arc);
        return;
    }
    float x[TEMPLATE_DRAW_MAX_POINTS], y[TEMPLATE_DRAW_MAX_POINTS];
    for (unsigned i = 0; i < spec.point_count; ++i) {
        x[i] = draw_coordinate(value.points[i][0], value.point_percent & (1u << (i * 2)), width);
        y[i] = draw_coordinate(value.points[i][1], value.point_percent & (1u << (i * 2 + 1)), height);
    }
    const float px = draw_coordinate(value.pivot[0], value.other_percent & 1, width);
    const float py = draw_coordinate(value.pivot[1], value.other_percent & 2, height);
    for (unsigned repeat = 0; repeat < spec.repeat; ++repeat) {
        const float radians = (value.angle + repeat * value.step) * 0.017453292519943295f;
        const float c = cosf(radians), s = sinf(radians);
        lv_point_precise_t points[TEMPLATE_DRAW_MAX_POINTS];
        for (unsigned i = 0; i < spec.point_count; ++i) {
            const float dx = x[i] - px, dy = y[i] - py;
            points[i] = {static_cast<lv_value_precise_t>(lroundf(bounds.x1 + px + dx * c - dy * s)),
                         static_cast<lv_value_precise_t>(lroundf(bounds.y1 + py + dx * s + dy * c))};
        }
        if (node->spec->type == TemplateNodeType::Polygon) {
            lv_draw_triangle_dsc_t triangle;
            lv_draw_triangle_dsc_init(&triangle);
            triangle.color = color;
            triangle.p[0] = points[0];
            for (unsigned i = 1; i + 1 < spec.point_count; ++i) {
                triangle.p[1] = points[i]; triangle.p[2] = points[i + 1];
                lv_draw_triangle(layer, &triangle);
            }
        } else {
            lv_draw_line_dsc_t line;
            lv_draw_line_dsc_init(&line);
            line.color = color;
            line.width = drawing_stroke(value, width, height);
            line.round_start = line.round_end = spec.rounded;
            for (unsigned i = 1; i < spec.point_count; ++i) {
                line.p1 = points[i - 1]; line.p2 = points[i];
                lv_draw_line(layer, &line);
            }
        }
    }
}

Node* build(State* state, uint16_t index, lv_obj_t* parent, const char* inherited_name,
            uint16_t inherited_size,
            ItemFrame* inherited_scopes = nullptr, const ItemFrameInit* item = nullptr) {
    if (ota_activity_is_active() || ota_activity_epoch() != state->ota_epoch) {
        state->failure = "Loading";
        return nullptr;
    }
    const TemplateNode* node_spec = template_catalog_node(state->catalog, index);
    if (!node_spec) {
        state->failure = "Template definition error";
        return nullptr;
    }
    if (state->expanded_nodes >= renderer_max_nodes ||
        sizeof(Node) > renderer_max_storage - state->renderer_storage) {
        resource_failure(state, node_spec);
        return nullptr;
    }
    auto* memory = heap_caps_malloc(sizeof(Node), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) { state->failure = "Template allocation error"; return nullptr; }
    Node* node = new(memory) Node;
    node->owner = state;
    node->spec = node_spec;
    ++state->expanded_nodes;
    state->renderer_storage += sizeof(Node);
    if (item) {
        node->item_frame.snapshot_slot = item->snapshot_slot;
        node->item_frame.item_parent = item->item_parent;
        node->item_frame.previous = inherited_scopes;
        node->item_frame.collection_field = item->collection_field;
        node->item_frame.name = item->name;
        node->item_frame.index = item->index;
        JsonString item_id = node->item_frame.item()["id"].as<JsonString>();
        if (!item_id.c_str() || !item_id.size() || item_id.size() > LIST_SOURCE_MAX_ID_BYTES) {
            state->failure = "Template data error";
            return node;
        }
        memcpy(node->item_frame.id, item_id.c_str(), item_id.size());
        node->item_frame.id[item_id.size()] = '\0';
        node->item_scopes = &node->item_frame;
    } else {
        node->item_scopes = inherited_scopes;
    }
    const auto& spec = *node->spec;
    node->font_name = spec.style.font ? spec.style.font : inherited_name;
    node->font_size = resolved_font_size(state, spec.style, inherited_size);
    LabelStyle font_style{};
    if (node->font_name) strlcpy(font_style.font_name, node->font_name, sizeof(font_style.font_name));
    font_style.font_size = node->font_size;
    node->font = pad_resolve_font(font_style, state->font, state->font_owner);
    if (spec.type == TemplateNodeType::Repeat) {
        if (!spec.nested_field && !spec.external_collection) {
            node->handle = list_source_acquire(spec.source);
            if (!node->handle) state->failure = "Template allocation error";
        }
        return node;
    }
    if (state->expanded_objects >= renderer_max_objects) {
        resource_failure(state, &spec, node);
        return node;
    }
    node->object = object(parent, spec.type == TemplateNodeType::Label);
    if (!node->object) {
        state->failure = "Template allocation error";
        return node;
    }
    ++state->expanded_objects;
    if (spec.drawing) {
        const unsigned segments = spec.type == TemplateNodeType::Arc ? 1 :
            spec.type == TemplateNodeType::Polygon ? spec.drawing->point_count - 2 : spec.drawing->point_count - 1;
        const size_t operations = segments * spec.drawing->repeat;
        if (sizeof(DrawRuntime) > renderer_max_storage - state->renderer_storage ||
            operations > renderer_max_draw_operations - state->draw_operations) {
            resource_failure(state, &spec, node);
            return node;
        }
        void* memory = heap_caps_malloc(sizeof(DrawRuntime), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) { state->failure = "Template allocation error"; return node; }
        node->drawing = new(memory) DrawRuntime;
        state->renderer_storage += sizeof(DrawRuntime);
        state->draw_operations += operations;
        if (!lv_obj_add_event_cb(node->object, draw_primitive, LV_EVENT_DRAW_MAIN, node)) {
            state->failure = "Template allocation error";
            return node;
        }
    }
    lv_obj_set_style_text_font(node->object, node->font, 0);
    lv_obj_set_style_border_width(node->object, spec.style.border_width, 0);
    lv_obj_set_style_radius(node->object, spec.style.radius, 0);
    lv_obj_set_style_pad_all(node->object, spec.style.padding, 0);
    const bool button = spec.type == TemplateNodeType::Button;
    if (button && spec.text) {
        if (state->expanded_objects >= renderer_max_objects) {
            resource_failure(state, &spec, node);
            return node;
        }
        node->content_object = object(node->object, true);
        if (!node->content_object) { state->failure = "Template allocation error"; return node; }
        ++state->expanded_objects;
    }
    if (button) {
#if HAS_TOUCH
        lv_obj_set_clickable(node->object, true);
#endif
        lv_obj_set_event_bubble(node->object, false);
        lv_obj_set_gesture_bubble(node->object, false);
        for (auto* ancestor = parent; ancestor && ancestor != state->parent;
             ancestor = lv_obj_get_parent(ancestor)) {
            if (!state->viewport || ancestor != state->viewport->object) continue;
            for (auto* child = node->object; child != ancestor; child = lv_obj_get_parent(child))
                lv_obj_set_scroll_chain_ver(child, true);
            break;
        }
        if (state->input_guard)
            lv_obj_add_event_cb(node->object, state->input_guard,
                static_cast<lv_event_code_t>(LV_EVENT_ALL | LV_EVENT_PREPROCESS), state->input_guard_context);
        lv_obj_add_event_cb(node->object, button_event, LV_EVENT_ALL, node);
        lv_obj_set_style_bg_opa(node->object, LV_OPA_30, LV_STATE_PRESSED);
        lv_obj_set_style_bg_color(node->object, lv_color_white(), LV_STATE_PRESSED);
    }
    if (spec.type == TemplateNodeType::Label || (button && spec.text)) {
        lv_obj_t* label = button ? node->content_object : node->object;
        const lv_text_align_t aligns[] = {LV_TEXT_ALIGN_LEFT, LV_TEXT_ALIGN_CENTER, LV_TEXT_ALIGN_RIGHT};
        lv_obj_set_style_text_align(node->object, aligns[static_cast<unsigned>(spec.style.text_align)], 0);
        const lv_label_long_mode_t overflow[] = {
            LV_LABEL_LONG_WRAP, LV_LABEL_LONG_CLIP, LV_LABEL_LONG_DOT
        };
        lv_label_set_long_mode(label, overflow[static_cast<unsigned>(spec.style.text_overflow)]);
        lv_label_set_text_static(label, node->text);
    }
    if (spec.scroll) {
        state->viewport = node;
        lv_obj_set_scroll_dir(node->object, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(node->object, LV_SCROLLBAR_MODE_AUTO);
        lv_obj_set_style_width(node->object, spec.style.scrollbar_width, LV_PART_SCROLLBAR);
        lv_obj_set_style_radius(node->object, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_opa(node->object, scrollbar_opacity(spec.style.scrollbar_opacity), LV_PART_SCROLLBAR);
        lv_obj_set_style_border_opa(node->object, LV_OPA_TRANSP, LV_PART_SCROLLBAR);
        lv_obj_set_style_pad_right(node->object, 1, LV_PART_SCROLLBAR);
        lv_obj_set_style_pad_top(node->object, 2, LV_PART_SCROLLBAR);
        lv_obj_set_style_pad_bottom(node->object, 2, LV_PART_SCROLLBAR);
        for (lv_event_code_t code : {LV_EVENT_SCROLL_BEGIN, LV_EVENT_SCROLL})
            lv_obj_add_event_cb(node->object, [](lv_event_t* event) {
                cancel(static_cast<State*>(lv_event_get_user_data(event)));
            }, code, state);
    }
    if (spec.type == TemplateNodeType::Overlay) {
        if (state->expanded_objects >= renderer_max_objects) {
            resource_failure(state, &spec, node);
            return node;
        }
        node->content_object = object(node->object, false);
        if (!node->content_object) {
            state->failure = "Template allocation error";
            return node;
        }
        ++state->expanded_objects;
    }
    Node** tail = &node->children;
    for (uint8_t child = 0; child < spec.child_count && !state->failure; ++child) {
        *tail = build(state, spec.children[child],
                      node->content_object ? node->content_object : node->object,
                      node->font_name, node->font_size,
                      node->item_scopes);
        if (*tail) (*tail)->ancestor = node;
        if (*tail) tail = &(*tail)->next;
    }
    return node;
}

void set_node_font(State* state, Node* node, const char* name, uint16_t size) {
    if (node->font_name == name && node->font_size == size) return;
    node->font_name = name;
    node->font_size = size;
    LabelStyle style{};
    if (name) strlcpy(style.font_name, name, sizeof(style.font_name));
    style.font_size = size;
    node->font = pad_resolve_font(style, state->font, state->font_owner);
    if (node->object) lv_obj_set_style_text_font(node->object, node->font, 0);
}

void resize_fonts(State* state, Node* nodes, const char* inherited_name, uint16_t inherited_size) {
    for (Node* node = nodes; node; node = node->next) {
        const char* name = node->message ? inherited_name :
            node->spec->style.font ? node->spec->style.font : inherited_name;
        const uint16_t size = node->message ? inherited_size :
            resolved_font_size(state, node->spec->style, inherited_size);
        if (node->message || node->spec->style.font_reference != TemplateFontReference::Overlay)
            set_node_font(state, node, name, size);
        resize_fonts(state, node->children, name, size);
    }
}

Node* take_item(Node** head, const char* id) {
    for (Node** current = head; *current; current = &(*current)->next) {
        if (!(*current)->message && !strcmp((*current)->item_frame.id, id)) {
            Node* item = *current;
            *current = item->next;
            item->next = nullptr;
            return item;
        }
    }
    return nullptr;
}

void reconcile_repeat_children(State* state, Node* repeat, JsonArrayConst items,
                               ListSourceSnapshot** snapshot_slot, ItemFrame* owner,
                               lv_obj_t* parent, bool nested) {
    const size_t retained_item_count = state->expanded_items - repeat->expanded_item_count;
    if (items.size() > renderer_max_items - retained_item_count) {
        resource_failure(state, repeat->spec, repeat);
        return;
    }

    state->expanded_items = retained_item_count + items.size();
    repeat->expanded_item_count = items.size();
    Node* previous = repeat->children;
    repeat->children = nullptr;
    Node** tail = &repeat->children;
    bool structure_changed = false;
    for (size_t index = 0; index < items.size() && !state->failure; ++index) {
        JsonString item_id = items[index]["id"].as<JsonString>();
        Node* child = take_item(&previous, item_id.c_str());
        if (child) {
            structure_changed |= child->item_frame.index != index;
            child->item_frame.index = index;
        } else {
            ItemFrameInit item{
                nested ? nullptr : snapshot_slot,
                nested ? owner : nullptr,
                nested ? repeat->spec->nested_field : nullptr,
                index,
                repeat->spec->item_scope
            };
            child = build(state, repeat->spec->children[0], parent, repeat->font_name, repeat->font_size,
                          repeat->item_scopes, &item);
            structure_changed = true;
        }
        if (child) {
            child->ancestor = repeat;
            *tail = child;
            tail = &child->next;
        }
    }
    if (previous) {
        structure_changed = true;
        destroy_nodes(previous);
    }
    if (structure_changed) state->layout_dirty = true;
}

void repeat_message(State* state, Node* node, lv_obj_t* parent, const char* text) {
    if (state->expanded_nodes >= renderer_max_nodes ||
        sizeof(Node) > renderer_max_storage - state->renderer_storage ||
        state->expanded_objects >= renderer_max_objects) {
        resource_failure(state, node->spec, node);
        return;
    }
    auto* memory = heap_caps_malloc(sizeof(Node), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) { state->failure = "Template allocation error"; return; }
    auto* child = new(memory) Node;
    child->owner = state;
    ++state->expanded_nodes;
    state->renderer_storage += sizeof(Node);
    node->children = child;
    child->message = true;
    child->font = node->font;
    child->object = object(parent, true);
    if (!child->object) { state->failure = "Template allocation error"; return; }
    ++state->expanded_objects;
    strlcpy(child->text, text, sizeof(child->text));
    lv_obj_set_style_text_font(child->object, child->font, 0);
    lv_label_set_text_static(child->object, child->text);
}

void poll_sources(State* state, Node* node, lv_obj_t* parent) {
    for (; node && !state->failure; node = node->next) {
        if (node->message) continue;
        if (node->spec->type != TemplateNodeType::Repeat) {
            poll_sources(state, node->children,
                         node->content_object ? node->content_object : node->object);
            continue;
        }
        ListSourceSnapshot* next = nullptr;
        uint32_t revision = 0;
        const char* error = nullptr;
        JsonArrayConst items;
        const bool nested = node->spec->nested_field != nullptr;
        const bool external = node->spec->external_collection;
        ListSourceState status;
        ItemFrame* owner = nullptr;
        if (nested) {
            owner = find_item_frame(node->item_scopes, node->spec->nested_parent_scope);
            if (!owner) {
                status = ListSourceState::Error;
                error = "Nested collection item is unavailable";
            } else {
                JsonObjectConst item = owner->item();
                JsonVariantConst value = item[node->spec->nested_field];
                if (value.is<JsonArrayConst>()) {
                    items = value.as<JsonArrayConst>();
                    status = ListSourceState::Ready;
                } else if (value.isNull() && !item.containsKey(node->spec->nested_field) &&
                           node->spec->nested_field_optional) {
                    status = ListSourceState::Ready;
                } else {
                    status = ListSourceState::Error;
                    error = "Nested collection data is invalid";
                }
            }
        } else if (external) {
#if HAS_EXTERNAL_DATA
            if (ota_activity_is_active()) {
                poll_sources(state, node->children, parent);
                continue;
            }
            const auto external_state = external_data_collection_state(
                node->spec->external_name, &revision, &error);
            status = external_state == ExternalDataCollectionState::Ready ? ListSourceState::Ready :
                     external_state == ExternalDataCollectionState::Loading ? ListSourceState::Loading :
                     ListSourceState::Error;
            if (node->have_revision && revision == node->revision && node->status == status) {
                poll_sources(state, node->children, parent);
                continue;
            }
            if (node->have_revision && revision == node->revision &&
                node->status == ListSourceState::Error && status == ListSourceState::Ready) {
                status = ListSourceState::Error;
                error = node->text;
                poll_sources(state, node->children, parent);
                continue;
            }
            if (status == ListSourceState::Ready) {
                if (!external_data_collection_build(node->spec->external_name,
                        node->spec->external_path, node->spec->external_objects,
                        node->spec->external_window_path, node->spec->external_window_from,
                        node->spec->external_offset, node->spec->external_limit,
                        node->spec->source, revision, &next, &error,
                        node->spec->external_order_field)) {
                    status = ListSourceState::Error;
                    LOGW("Template", "%s: external collection %s failed: %s",
                         state->id, node->spec->external_name,
                         error ? error : "collection build failed");
                }
            }
#else
            status = ListSourceState::Error;
            error = "External data is unavailable";
#endif
        } else {
            status = list_source_read(node->handle, &next, &revision, &error);
            if (next) items = next->items();
            if (node->have_revision && revision == node->revision && status == node->status) {
                if (next) next->release();
                poll_sources(state, node->children, parent);
                continue;
            }
        }
        if (nested && status != ListSourceState::Ready && node->have_revision &&
            status == node->status && !strcmp(node->text, error ? error : "")) continue;
        const bool changed_error = node->status != status || strcmp(node->text, error ? error : "");
        if (!nested && within_pressed(state, node)) cancel(state);
        for (Node* ancestor = nested ? nullptr : state->pressed; ancestor; ancestor = ancestor->ancestor) {
            if (ancestor == node) { cancel(state); break; }
        }
        if (!nested) {
            ListSourceSnapshot* previous = node->snapshot;
            node->snapshot = next;
            if (previous) previous->release();
        }
        if (next) items = next->items();
        node->revision = revision;
        if (!nested && !external && node->spec->source->revision)
            node->source_revision = node->spec->source->revision();
        node->status = status;
        node->have_revision = true;
        if (status == ListSourceState::Ready && items.size()) {
            reconcile_repeat_children(state, node, items, &node->snapshot, owner, parent, nested);
        } else {
            state->layout_dirty = true;
            clear_repeat_children(state, node);
            const char* message = status == ListSourceState::Loading ? "Loading" :
                status == ListSourceState::Error ? "Source error" :
                node->spec->empty_text ? node->spec->empty_text : "No items";
            repeat_message(state, node, parent, message);
            if (status == ListSourceState::Error && changed_error) {
                capture_item_path(state, node);
                lock_metrics();
                ++metrics.error_count;
                strlcpy(metrics.error_template_id, state->id, sizeof(metrics.error_template_id));
                strlcpy(metrics.last_error, "Source error", sizeof(metrics.last_error));
                strlcpy(metrics.node_path, node->spec->path ? node->spec->path : "",
                        sizeof(metrics.node_path));
                metrics.property_path[0] = 0;
                metrics.binding[0] = 0;
                strlcpy(metrics.item_path, state->failure_item_path, sizeof(metrics.item_path));
                unlock_metrics();
                LOGW("Template", "%s %s: %s item=%s", state->id, node->spec->source->token,
                     error ? error : "", state->failure_item_path[0] ?
                         state->failure_item_path : "-");
            }
        }
        strlcpy(node->text, error ? error : "", sizeof(node->text));
        if (state->failure) continue;
        poll_sources(state, node->children, parent);
    }
}

void binding_error(State* state, const char* source, Node* node) {
    state->failure = "Binding error";
    state->failure_property_path[0] = 0;
    strlcpy(state->failure_binding, source ? source : "", sizeof(state->failure_binding));
    if (node && node->spec && node->spec->path)
        strlcpy(state->failure_detail, node->spec->path, sizeof(state->failure_detail));
    capture_item_path(state, node);
    struct Context { const char* source; State* state; } context{source, state};
    template_catalog_visit_bindings(state->catalog, template_catalog_find(state->catalog, state->id),
        [](const char* value, const ListSourceDescriptor*, const ItemBindingScopeSpec*,
           const char* path, void* opaque) {
            auto& context = *static_cast<Context*>(opaque);
            if (value == context.source)
                strlcpy(context.state->failure_property_path, path,
                        sizeof(context.state->failure_property_path));
        }, &context);
}

bool resolve(State* state, Node* node, const char* source, char* out, size_t capacity) {
    if (binding_template_resolve_display(source, out, capacity)) return true;
    binding_error(state, source, node);
    return false;
}

bool same_drawing(const DrawRuntime& a, const DrawRuntime& b) {
    if (a.valid != b.valid || a.point_percent != b.point_percent ||
        a.other_percent != b.other_percent || a.color != b.color ||
        a.radius != b.radius || a.start != b.start || a.sweep != b.sweep ||
        a.angle != b.angle || a.step != b.step || a.stroke != b.stroke)
        return false;
    for (unsigned i = 0; i < 2; ++i)
        if (a.pivot[i] != b.pivot[i] || a.center[i] != b.center[i]) return false;
    for (unsigned i = 0; i < TEMPLATE_DRAW_MAX_POINTS; ++i)
        for (unsigned j = 0; j < 2; ++j)
            if (a.points[i][j] != b.points[i][j]) return false;
    return true;
}

bool refresh_drawing(State* state, Node* node) {
    const auto& spec = *node->spec->drawing;
    DrawRuntime next{};
    const char* invalid = nullptr;
    auto read = [&](const TemplateDrawValue& input, float& output, bool allow_percent,
                    float minimum, float maximum, bool& percent) {
        output = input.value;
        percent = input.percent;
        if (input.binding) {
            char text[BINDING_TEMPLATE_MAX_LEN];
            if (!binding_template_resolve_display(input.binding, text, sizeof(text)) ||
                !template_geometry_decode(text, true, &output, &percent)) {
                invalid = input.binding;
                return false;
            }
        }
        if ((!allow_percent && percent) || output < minimum || output > maximum) {
            invalid = input.binding ? input.binding : node->spec->path;
            return false;
        }
        return true;
    };
    bool ok = true;
    for (unsigned i = 0; i < spec.point_count && ok; ++i)
        for (unsigned j = 0; j < 2 && ok; ++j) {
            bool percent = false;
            ok = read(spec.points[i][j], next.points[i][j], true, -4096, 4096, percent);
            if (percent) next.point_percent |= 1u << (i * 2 + j);
        }
    for (unsigned i = 0; i < 2 && ok; ++i) {
        bool percent = false;
        ok = read(spec.pivot[i], next.pivot[i], true, -4096, 4096, percent);
        if (percent) next.other_percent |= 1u << i;
        if (ok) ok = read(spec.center[i], next.center[i], true, -4096, 4096, percent);
        if (percent) next.other_percent |= 1u << (i + 2);
    }
    bool percent = false;
    if (ok) ok = read(spec.radius, next.radius, true, 0, 4096, percent);
    if (percent) next.other_percent |= 16;
    if (ok && node->spec->type == TemplateNodeType::Arc && next.radius <= 0) {
        ok = false; invalid = spec.radius.binding ? spec.radius.binding : node->spec->path;
    }
    if (ok) ok = read(spec.start, next.start, false, -3600, 3600, percent);
    if (ok) ok = read(spec.sweep, next.sweep, false, 0, 360, percent);
    if (ok) ok = read(spec.angle, next.angle, false, -3600, 3600, percent);
    if (ok) ok = read(spec.step, next.step, false, -3600, 3600, percent);
    if (ok) {
        ok = read(spec.stroke, next.stroke, true, 0.01f, 64, percent);
        if (ok && !percent && next.stroke < 1) {
            ok = false;
            invalid = spec.stroke.binding ? spec.stroke.binding : node->spec->path;
        }
        if (percent) next.other_percent |= 32;
    }
    char color[BINDING_TEMPLATE_MAX_LEN];
    if (ok && spec.color) {
        if (!binding_template_resolve_display(spec.color, color, sizeof(color)) ||
            !parse_hex_color(color, &next.color)) {
            ok = false; invalid = spec.color;
        }
    } else if (ok) {
        next.color = lv_color_to_u32(lv_obj_get_style_text_color(node->object, LV_PART_MAIN)) & 0xFFFFFFu;
    }
    if (!ok) {
        if (node->drawing->valid) {
            node->drawing->valid = false;
            lv_obj_invalidate(node->object);
        }
        binding_error(state, invalid, node);
        return false;
    }
    next.valid = true;
    if (!same_drawing(*node->drawing, next)) {
        *node->drawing = next;
        state->drawing_dirty = true;
        lv_obj_invalidate(node->object);
    }
    return true;
}

struct ItemScopeCallbackContext {
    ItemFrame* frame;
    void (*callback)(void*);
    void* context;
};

void with_item_scopes(ItemFrame* scopes, void (*callback)(void*), void* context) {
    if (!scopes) {
        callback(context);
        return;
    }
    ItemScopeCallbackContext nested{scopes, callback, context};
    with_item_scopes(scopes->previous, [](void* opaque) {
        auto& current = *static_cast<ItemScopeCallbackContext*>(opaque);
        ItemBindingScope scope(current.frame->item(), current.frame->name);
        current.callback(current.context);
    }, &nested);
}

bool refresh_node(State* state, Node* node) {
    const auto& spec = *node->spec;
    char text[BINDING_TEMPLATE_MAX_LEN];
    if (spec.visible_if) {
        bool visible = false;
        if (!resolve(state, node, spec.visible_if, text, sizeof(text))) return false;
        if (!strcmp(text, "true")) visible = true;
        else if (strcmp(text, "false")) {
            binding_error(state, spec.visible_if, node);
            const size_t used = strlen(state->failure_detail);
            if (used < sizeof(state->failure_detail))
                snprintf(state->failure_detail + used, sizeof(state->failure_detail) - used,
                         ": condition must resolve to true or false");
            return false;
        }
        if (node->condition_visible != visible) {
            node->condition_visible = visible;
            state->layout_dirty = true;
        }
        if (!visible && spec.visibility == TemplateVisibility::Collapsed) return false;
    }
    const char* geometry[] = {spec.x.geometry, spec.y.geometry,
                              spec.width.geometry, spec.height.geometry};
    bool geometry_valid = true;
    for (unsigned i = 0; i < 4; ++i) {
        if (!geometry[i]) continue;
        float value = 0;
        bool percent = false;
        if (!binding_template_resolve_display(geometry[i], text, sizeof(text)) ||
            !template_geometry_decode(text, i < 2, &value, &percent)) {
            geometry_valid = false;
            continue;
        }
        const uint8_t mask = static_cast<uint8_t>(1u << i);
        if (node->geometry[i] != value || !!(node->geometry_percent & mask) != percent)
            state->layout_dirty = true;
        node->geometry[i] = value;
        if (percent) node->geometry_percent |= mask;
        else node->geometry_percent &= ~mask;
    }
    if (node->geometry_valid != geometry_valid) {
        node->geometry_valid = geometry_valid;
        state->layout_dirty = true;
        if (!geometry_valid) LOGW("Template", "%s: overlay geometry unavailable or invalid", state->id);
    }
    if (!geometry_valid ||
        (spec.width.mode == TemplateSizeMode::Fixed &&
         (spec.width.geometry ? node->geometry[2] == 0 : spec.width.value == 0)) ||
        (spec.height.mode == TemplateSizeMode::Fixed &&
         (spec.height.geometry ? node->geometry[3] == 0 : spec.height.value == 0))) return false;
    if (spec.drawing && !refresh_drawing(state, node)) return false;
    if (spec.text &&
        resolve(state, node, spec.text, text, sizeof(text)) &&
        strcmp(text, node->text)) {
        if (within_pressed(state, node)) cancel(state);
        strlcpy(node->text, text, sizeof(node->text));
        lv_label_set_text_static(spec.type == TemplateNodeType::Button ? node->content_object : node->object, node->text);
        state->layout_dirty = true;
    }
    if (state->pressed == node) {
        const bool valid = spec.value && binding_template_resolve_checked(spec.value, text, sizeof(text));
        if (valid != state->press_value_valid || (valid &&
            (strcmp(text, state->press_value) ||
             binding_template_value_kind(spec.value) != state->press_value_kind))) cancel(state);
    }
    const char* sources[] = {spec.style.background, spec.style.border_color, spec.style.text_color,
                             spec.style.pressed_background, spec.style.pressed_text_color,
                             spec.style.scrollbar_color};
    for (unsigned i = 0; i < 6 && !state->failure; ++i) {
        if (!sources[i]) continue;
        if (!resolve(state, node, sources[i], text, sizeof(text))) break;
        uint32_t color = 0;
        const bool transparent = (i == 0 || i == 3) && !strcmp(text, "transparent");
        if (!transparent && !parse_hex_color(text, &color)) {
            binding_error(state, sources[i], node);
            break;
        }
        if (transparent) color = UINT32_MAX - 1;
        if (color == node->colors[i]) continue;
        if (within_pressed(state, node)) cancel(state);
        node->colors[i] = color;
        if (i == 0) {
            lv_obj_set_style_bg_color(node->object, lv_color_hex(color), 0);
            lv_obj_set_style_bg_opa(node->object, transparent ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
        } else if (i == 1) lv_obj_set_style_border_color(node->object, lv_color_hex(color), 0);
        else if (i == 2) lv_obj_set_style_text_color(node->object, lv_color_hex(color), 0);
        else if (i == 3) {
            lv_obj_set_style_bg_color(node->object, lv_color_hex(color), LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(node->object, transparent ? LV_OPA_TRANSP : LV_OPA_COVER, LV_STATE_PRESSED);
        } else if (i == 4) lv_obj_set_style_text_color(node->object, lv_color_hex(color), LV_STATE_PRESSED);
        else lv_obj_set_style_bg_color(node->object, lv_color_hex(color), LV_PART_SCROLLBAR);
    }
    return !state->failure;
}

void refresh(State* state, Node* node) {
    for (; node && !state->failure; node = node->next) {
        if (node->message) continue;
        if (node->spec->type == TemplateNodeType::Repeat) {
            refresh(state, node->children);
            continue;
        }
        struct RefreshContext { State* state; Node* node; bool descend; } context{state, node, false};
        with_item_scopes(node->item_scopes, [](void* opaque) {
            auto& current = *static_cast<RefreshContext*>(opaque);
            current.descend = refresh_node(current.state, current.node);
        }, &context);
        if (context.descend) refresh(state, node->children);
    }
}

bool source_current(Node* node) {
    if (node->message || node->spec->type != TemplateNodeType::Repeat || node->spec->nested_field)
        return true;
    if (node->spec->external_collection) {
#if HAS_EXTERNAL_DATA
        uint32_t revision = 0;
        return external_data_collection_state(node->spec->external_name, &revision, nullptr) ==
                   ExternalDataCollectionState::Ready && revision == node->revision;
#else
        return false;
#endif
    }
    ListSourceSnapshot* snapshot = nullptr;
    uint32_t revision = 0;
    const auto status = list_source_read(node->handle, &snapshot, &revision, nullptr);
    const bool current = status == ListSourceState::Ready &&
                         revision == node->revision && snapshot == node->snapshot &&
                         (!node->spec->source->revision ||
                          node->spec->source->revision() == node->source_revision);
    if (snapshot) snapshot->release();
    return current;
}

bool subtree_sources_current(Node* node) {
    for (; node; node = node->next)
        if (!source_current(node) || !subtree_sources_current(node->children)) return false;
    return true;
}

bool press_sources_current(Node* node) {
    for (Node* ancestor = node; ancestor; ancestor = ancestor->ancestor)
        if (!source_current(ancestor)) return false;
    return subtree_sources_current(node->children);
}

void button_event(lv_event_t* event) {
    lv_event_stop_bubbling(event);
#if HAS_TOUCH
    auto* node = static_cast<Node*>(lv_event_get_user_data(event));
    State* state = node->owner;
    const auto code = lv_event_get_code(event);
    if (code == LV_EVENT_DELETE) { if (state->pressed == node) cancel(state); return; }
    if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET || code == LV_EVENT_SCROLL_BEGIN) {
        cancel(state);
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
        code != LV_EVENT_LONG_PRESSED && code != LV_EVENT_RELEASED) return;
    auto* input = lv_event_get_indev(event);
    if (!input || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) return;
    if (code == LV_EVENT_PRESSED) {
        cancel(state);
        if (!state->visible || !state->layout_ok || state->failure ||
            !lv_obj_is_visible(node->object) || device_dialog_active() ||
            !press_sources_current(node)) return;
        lv_indev_get_point(input, &state->press_point);
        PadBindingScope pad(state->tile->pad_bindings, state->tile->pad_binding_count);
        struct Capture { State* state; Node* node; } capture{state, node};
        with_item_scopes(node->item_scopes, [](void* opaque) {
            auto& capture = *static_cast<Capture*>(opaque);
            auto* state = capture.state;
            const char* value = capture.node->spec->value;
            state->press_value_valid = value && binding_template_resolve_checked(
                value, state->press_value, sizeof(state->press_value));
            state->press_value_kind = state->press_value_valid ?
                binding_template_value_kind(value) : BINDING_VALUE_KIND_UNKNOWN;
        }, &capture);
        state->pressed = node;
        lv_obj_add_state(node->object, LV_STATE_PRESSED);
        return;
    }
    if (state->pressed != node) return;
    lv_point_t point{};
    lv_indev_get_point(input, &point);
    lv_area_t bounds{};
    lv_obj_get_coords(node->object, &bounds);
    if (abs(point.x - state->press_point.x) > 10 || abs(point.y - state->press_point.y) > 10 ||
        point.x < bounds.x1 || point.x > bounds.x2 || point.y < bounds.y1 || point.y > bounds.y2 ||
        lv_indev_get_scroll_obj(input) || device_dialog_active()) {
        cancel(state);
        return;
    }
    if (code == LV_EVENT_PRESSING) return;
    if (!state->visible || !state->layout_ok || state->failure || state->layout_dirty ||
        state->adopted != template_catalog_service_generation() ||
        !lv_obj_is_visible(node->object) || !press_sources_current(node)) {
        cancel(state);
        return;
    }
    {
        PadBindingScope pad(state->tile->pad_bindings, state->tile->pad_binding_count);
        refresh(state, state->root);
    }
    if (state->pressed != node || state->failure || state->layout_dirty) { cancel(state); return; }
    const bool hold = code == LV_EVENT_LONG_PRESSED;
    const auto group = hold ? node->spec->long_tap : node->spec->tap;
    char value[BINDING_TEMPLATE_MAX_LEN];
    memcpy(value, state->press_value, sizeof(value));
    const ActionEventData data{state->press_value_valid ? value : nullptr, nullptr, state->press_value_kind};
    ButtonTile* tile = state->tile;
    const ButtonAction* actions = group == TemplateActionGroup::Hold ? tile->lp_actions : tile->actions;
    const uint8_t count = group == TemplateActionGroup::None ? 0 :
        group == TemplateActionGroup::Hold ? tile->lp_action_count : tile->action_count;
    // Nothing below dispatch may borrow renderer state: navigation can destroy it.
    cancel(state);
    if (hold) {
        lv_indev_wait_release(input);
    }
    tile->touch_start_valid = false;
    if (!count) return;
    PadScreen::playActionAudioFeedback(actions, count, hold);
    EventBindingScope event_scope(&data);
    if (action_list_dispatch_result(actions, count, hold ? "TemplateLongTap" : "TemplateTap",
            ACTION_CONTINUATION_OWNER_LVGL, true, tile->pad_bindings, tile->pad_binding_count) == ACTION_FAILED)
        LOGW("Template", "Button action failed");
#endif
}

void attach_nodes(Node* node, lv_event_cb_t guard, void* context) {
    for (; node; node = node->next) {
        if (!node->message && node->spec->type == TemplateNodeType::Button && guard)
            lv_obj_add_event_cb(node->object, guard,
                static_cast<lv_event_code_t>(LV_EVENT_ALL | LV_EVENT_PREPROCESS), context);
        attach_nodes(node->children, guard, context);
    }
}

void attach_input(WidgetState* runtime, lv_event_cb_t guard, void* context) {
    auto* state = get(runtime);
    if (!state) return;
    state->input_guard = guard;
    state->input_guard_context = context;
    attach_nodes(state->root, guard, context);
}

bool owns_touch(WidgetState* runtime) {
#if HAS_TOUCH
    const auto* state = get(runtime);
    return state && state->has_buttons;
#else
    (void)runtime;
    return false;
#endif
}

// Repeat nodes have no LVGL wrapper and contribute their rows directly.
struct Children {
    Node* next;
    Node* resume[LIST_SOURCE_MAX_NESTING + 1] = {};
    uint8_t depth = 0;
    Node* take() {
        while (next || depth) {
            if (!next) {
                next = resume[--depth];
                continue;
            }
            Node* result = next;
            next = next->next;
            if (!result->message && result->spec->type == TemplateNodeType::Repeat) {
                if (result->children) {
                    if (depth >= LIST_SOURCE_MAX_NESTING + 1) return nullptr;
                    resume[depth++] = next;
                    next = result->children;
                }
                continue;
            }
            if (!result->message && !result->condition_visible &&
                result->spec->visibility == TemplateVisibility::Collapsed) continue;
            return result;
        }
        return nullptr;
    }
};

TemplateSize width_spec(Node* n) { return n->message ? TemplateSize{} : n->spec->width; }
TemplateSize height_spec(Node* n) {
    return n->message ? TemplateSize{TemplateSizeMode::Auto, 0} : n->spec->height;
}
int32_t min_width(Node* n) { return n->message ? 0 : n->spec->min_width; }
int32_t min_height(Node* n) { return n->message ? 0 : n->spec->min_height; }
int32_t max_width(Node* n) { return n->message || !n->spec->max_width ? LV_COORD_MAX : n->spec->max_width; }
unsigned weight(Node* n) { return n->message ? 1 : n->spec->weight; }
int32_t cross_position(TemplateAlign align, int32_t space) {
    return align == TemplateAlign::Center ? space / 2 : align == TemplateAlign::End ? space : 0;
}

bool layout(Node* node, int32_t width, int32_t supplied_height, Node** failure,
            bool scrollbar_gutter = false) {
    const auto* spec = node->spec;
    const auto fail = [&]() {
        if (failure) *failure = node;
        return false;
    };
    const bool label = node->message || spec->type == TemplateNodeType::Label ||
                       (spec->type == TemplateNodeType::Button && spec->text);
    const int32_t inset = node->message ? 0 : spec->style.padding + spec->style.border_width;
    if (width < min_width(node) || width <= 0 || width > LV_COORD_MAX) return fail();
    node->width = width;
    const int32_t clearance = node->message ? 0 : spec->style.scrollbar_width + scrollbar_margin;
    const int32_t gutter = scrollbar_gutter ? std::max<int32_t>(0, clearance - inset) : 0;
    const int32_t inner = width - 2 * inset - gutter;
    if (inner <= 0) return fail();
    const auto size = height_spec(node);
    int32_t height = supplied_height >= 0 ? supplied_height :
        size.mode == TemplateSizeMode::Fixed ? size.value : -1;
    int32_t content = 0;
    if (label) {
        lv_point_t measured;
        lv_text_get_size(&measured, node->text, node->font, 0, 0, inner, LV_TEXT_FLAG_NONE);
        content = measured.y;
        if (!node->message && measured.x > inner &&
            spec->style.text_overflow == TemplateTextOverflow::Wrap) return fail();
    } else if (spec->type == TemplateNodeType::Box || spec->drawing) {
        content = 0;
    } else if (spec->type == TemplateNodeType::Row) {
        Children remaining_children{node->children};
        while (true) {
            Children scan = remaining_children;
            unsigned line_count = 0, weights = 0;
            int32_t used = 0;
            while (true) {
                Children before = scan;
                Node* child = scan.take();
                if (!child) break;
                const auto child_width = width_spec(child);
                const int32_t base = child_width.mode == TemplateSizeMode::Fixed ?
                    child_width.value : min_width(child);
                if (base > inner) return fail();
                const int32_t added = base + (line_count ? spec->style.gap : 0);
                if (used + added > inner) {
                    if (!spec->wrap || !line_count) return fail();
                    scan = before;
                    break;
                }
                used += added;
                if (child_width.mode != TemplateSizeMode::Fixed) weights += weight(child);
                ++line_count;
            }
            if (!line_count) break;
            int32_t line_height = 0;
            int32_t remaining_space = inner - used;
            Children line{remaining_children};
            for (unsigned i = 0; i < line_count; ++i) {
                auto* child = line.take();
                if (width_spec(child).mode != TemplateSizeMode::Fixed)
                    child->width = min_width(child);
            }
            while (remaining_space && weights) {
                unsigned eligible = 0;
                int32_t extra = remaining_space;
                line = remaining_children;
                for (unsigned i = 0; i < line_count; ++i) {
                    Node* child = line.take();
                    if (width_spec(child).mode != TemplateSizeMode::Fixed && child->width < max_width(child))
                        eligible += weight(child);
                }
                if (!eligible) break;
                line = remaining_children;
                for (unsigned i = 0; i < line_count; ++i) {
                    Node* child = line.take();
                    if (width_spec(child).mode != TemplateSizeMode::Fixed && child->width < max_width(child))
                        extra -= remaining_space * weight(child) / eligible;
                }
                const int32_t available = remaining_space;
                line = remaining_children;
                for (unsigned i = 0; i < line_count; ++i) {
                    Node* child = line.take();
                    if (width_spec(child).mode == TemplateSizeMode::Fixed || child->width >= max_width(child)) continue;
                    const int32_t share = available * weight(child) / eligible + (extra ? (--extra, 1) : 0);
                    const int32_t added = std::min(share, max_width(child) - child->width);
                    child->width += added;
                    remaining_space -= added;
                }
            }
            int32_t x = spec->style.justify == TemplateJustify::Center ? remaining_space / 2 :
                spec->style.justify == TemplateJustify::End ? remaining_space : 0;
            const int32_t spread = spec->style.justify == TemplateJustify::SpaceBetween && line_count > 1 ?
                remaining_space / (line_count - 1) : 0;
            int32_t spread_extra = spec->style.justify == TemplateJustify::SpaceBetween && line_count > 1 ?
                remaining_space % (line_count - 1) : 0;
            line = remaining_children;
            for (unsigned i = 0; i < line_count; ++i) {
                auto* child = line.take();
                const auto child_width = width_spec(child);
                const int32_t allocated = child_width.mode == TemplateSizeMode::Fixed ?
                    child_width.value : child->width;
                if (!layout(child, allocated, -1, failure)) return false;
                child->x = x;
                line_height = std::max(line_height, child->height);
                x += allocated + spec->style.gap + spread + (spread_extra ? (--spread_extra, 1) : 0);
            }
            if (content) content += spec->style.gap;
            if (!spec->wrap && height >= 0)
                line_height = std::max(line_height, height - 2 * inset);
            line = remaining_children;
            for (unsigned i = 0; i < line_count; ++i) {
                Node* child = line.take();
                child->y = content + cross_position(spec->style.align, line_height - child->height);
            }
            content += line_height;
            remaining_children = scan;
        }
    } else if (spec->type == TemplateNodeType::Overlay) {
        if (height < 0 || height - 2 * inset <= 0) return fail();
        const int32_t inner_height = height - 2 * inset;
        Children children{node->children};
        while (auto* child = children.take()) {
            const auto* child_spec = child->spec;
            int32_t values[] = {
                child_spec ? child_spec->x.value : 0,
                child_spec ? child_spec->y.value : 0,
                child_spec && child_spec->width.mode == TemplateSizeMode::Fixed ?
                    child_spec->width.value : inner,
                child_spec && child_spec->height.mode == TemplateSizeMode::Fixed ?
                    child_spec->height.value :
                    child_spec && child_spec->height.mode == TemplateSizeMode::Fill ? inner_height : -1
            };
            const char* sources[] = {
                child_spec ? child_spec->x.geometry : nullptr,
                child_spec ? child_spec->y.geometry : nullptr,
                child_spec ? child_spec->width.geometry : nullptr,
                child_spec ? child_spec->height.geometry : nullptr
            };
            child->layout_visible = child->geometry_valid;
            for (unsigned i = 0; i < 4 && child->layout_visible; ++i) {
                if (sources[i] && !template_geometry_pixels(child->geometry[i],
                    child->geometry_percent & (1u << i), i % 2 ? inner_height : inner,
                    i < 2, &values[i])) child->layout_visible = false;
            }
            if (!child->layout_visible || values[2] == 0 || values[3] == 0 ||
                values[2] < min_width(child) || (values[3] >= 0 && values[3] < min_height(child))) {
                child->layout_visible = false;
                continue;
            }
            if (child_spec && child_spec->style.font_reference == TemplateFontReference::Overlay) {
                const uint16_t size = resolved_font_size(child->owner, child_spec->style,
                    node->font_size, std::min(inner, inner_height));
                set_node_font(child->owner, child, child->font_name, size);
            }
            if (!layout(child, values[2], values[3], failure)) return false;
            child->x = values[0];
            child->y = values[1];
        }
        content = inner_height;
    } else {
        unsigned count = 0, weights = 0;
        int32_t reserved = 0;
        Children children{node->children};
        while (auto* child = children.take()) {
            const auto cw = width_spec(child);
            const int32_t allocated = cw.mode == TemplateSizeMode::Fixed ? cw.value :
                std::min(inner, max_width(child));
            if (allocated > inner) return fail();
            if (height_spec(child).mode == TemplateSizeMode::Fill) {
                weights += weight(child);
                reserved += min_height(child);
                child->width = allocated;
            } else {
                if (!layout(child, allocated, -1, failure)) return false;
                reserved += child->height;
            }
            ++count;
        }
        if (count) reserved += (count - 1) * spec->style.gap;
        if (reserved > LV_COORD_MAX || (weights && (height < 0 || height - 2 * inset < reserved))) return fail();
        const int32_t remaining = weights ? height - 2 * inset - reserved : 0;
        int32_t extra = remaining;
        children = {node->children};
        while (auto* child = children.take())
            if (height_spec(child).mode == TemplateSizeMode::Fill)
                extra -= remaining * weight(child) / weights;
        const int32_t slack = height >= 0 && !weights ? std::max<int32_t>(0, height - 2 * inset - reserved) : 0;
        content = spec->style.justify == TemplateJustify::Center ? slack / 2 :
            spec->style.justify == TemplateJustify::End ? slack : 0;
        const int32_t spread = spec->style.justify == TemplateJustify::SpaceBetween && count > 1 ?
            slack / (count - 1) : 0;
        int32_t spread_extra = spec->style.justify == TemplateJustify::SpaceBetween && count > 1 ?
            slack % (count - 1) : 0;
        unsigned positioned = 0;
        children = {node->children};
        while (auto* child = children.take()) {
            if (positioned++) content += spec->style.gap + spread + (spread_extra ? (--spread_extra, 1) : 0);
            if (height_spec(child).mode == TemplateSizeMode::Fill) {
                const int32_t allocated = min_height(child) + remaining * weight(child) / weights +
                    (extra ? (--extra, 1) : 0);
                int32_t fitted_width = child->width, fitted_height = allocated;
                if (!child->message && child->spec->aspect_ratio) {
                    const float ratio = child->spec->aspect_ratio;
                    if (fitted_width > fitted_height * ratio)
                        fitted_width = std::max<int32_t>(1, floorf(fitted_height * ratio));
                    else
                        fitted_height = std::max<int32_t>(1, floorf(fitted_width / ratio));
                }
                if (!layout(child, fitted_width, fitted_height, failure)) return false;
                child->x = cross_position(spec->style.align, inner - child->width);
                const int32_t unused = allocated - child->height;
                child->y = content + (spec->style.justify == TemplateJustify::Center ? unused / 2 :
                    spec->style.justify == TemplateJustify::End ? unused : 0);
                content += allocated;
                continue;
            }
            child->x = cross_position(spec->style.align, inner - child->width);
            child->y = content;
            content += child->height;
        }
    }
    if (content > LV_COORD_MAX - 2 * inset) return fail();
    node->extent = content;
    if (height < 0) height = std::max(min_height(node), content + 2 * inset);
    if (height < min_height(node) || height < 0 || height > LV_COORD_MAX) return fail();
    if (!node->message && spec->scroll) {
        if (height - 2 * inset < lv_font_get_line_height(node->font)) return fail();
#if HAS_TOUCH
        // Measure at full width first so fitting content never reserves a gutter.
        if (!scrollbar_gutter && spec->style.scrollbar_opacity &&
            inset < clearance && content > height - 2 * inset)
            return layout(node, width, supplied_height, failure, true);
#endif
    } else if (content + 2 * inset > height &&
               !(label && !node->message &&
                 spec->style.text_overflow != TemplateTextOverflow::Wrap))
        return fail();
    node->height = height;
    return true;
}

void publish(Node* node) {
    for (; node; node = node->next) {
        if (!node->message && node->spec->type == TemplateNodeType::Repeat) {
            publish(node->children);
            continue;
        }
        auto* object = node->object;
        const bool collapsed = !node->message && !node->condition_visible &&
            node->spec->visibility == TemplateVisibility::Collapsed;
        const bool hidden = !node->layout_visible || collapsed ||
            (!node->message && !node->condition_visible &&
             node->spec->visibility == TemplateVisibility::Hidden);
        lv_obj_set_hidden(object, hidden);
        if (!node->layout_visible) continue;
        // LVGL positions are relative to the parent's content origin.
        if (lv_obj_get_style_x(object, LV_PART_MAIN) != node->x ||
            lv_obj_get_style_y(object, LV_PART_MAIN) != node->y)
            lv_obj_set_pos(object, node->x, node->y);
        if (lv_obj_get_style_width(object, LV_PART_MAIN) != node->width ||
            lv_obj_get_style_height(object, LV_PART_MAIN) != node->height)
            lv_obj_set_size(object, node->width, node->height);
        if (node->content_object) {
            const int32_t inset = node->spec->style.padding + node->spec->style.border_width;
            lv_obj_set_pos(node->content_object, 0, 0);
            lv_obj_set_size(node->content_object, node->width - 2 * inset, node->height - 2 * inset);
            if (node->spec->type == TemplateNodeType::Button) {
                lv_obj_set_height(node->content_object, LV_SIZE_CONTENT);
                lv_obj_align(node->content_object, LV_ALIGN_LEFT_MID, 0, 0);
            }
        }
        lv_obj_move_to_index(object, -1);
        if (!node->message && node->spec->scroll) {
            const int32_t inset = node->spec->style.padding + node->spec->style.border_width;
            const bool overflow = node->extent > node->height - 2 * inset;
            lv_obj_set_scrollable(object, overflow);
            lv_obj_set_clickable(object, overflow);
        }
        publish(node->children);
    }
}

bool loading(Node* node) {
    for (; node; node = node->next) {
        if (node->message) continue;
        if (node->spec->type == TemplateNodeType::Repeat && node->status == ListSourceState::Loading) return true;
        if (loading(node->children)) return true;
    }
    return false;
}

void identity(const TemplateCatalog* catalog, uint16_t index, char* output, size_t capacity,
              char* path, size_t path_capacity) {
    const auto* node = template_catalog_node(catalog, index);
    if (node->scroll) snprintf(output + strlen(output), capacity - strlen(output), "v%s;", path);
    if (node->type == TemplateNodeType::Repeat)
        snprintf(output + strlen(output), capacity - strlen(output), "s%s;", node->source->token);
    const size_t length = strlen(path);
    for (uint8_t i = 0; i < node->child_count; ++i) {
        snprintf(path + length, path_capacity - length, "/%u", i);
        identity(catalog, node->children[i], output, capacity, path, path_capacity);
    }
    path[length] = 0;
}

bool view_has_buttons(const TemplateCatalog* catalog, uint16_t index) {
    const auto* node = template_catalog_node(catalog, index);
    if (node->type == TemplateNodeType::Button) return true;
    for (uint8_t i = 0; i < node->child_count; ++i)
        if (view_has_buttons(catalog, node->children[i])) return true;
    return false;
}

void adopt(State* state) {
    if (state->resource_failure_blocked &&
        state->resource_failure_revision != source_revision_signature()) {
        state->resource_failure_blocked = false;
        state->failure = nullptr;
        state->failure_detail[0] = 0;
        state->failure_item_path[0] = 0;
        state->adopted = UINT32_MAX;
    }
    const auto current = template_catalog_service_generation();
    const auto service_state = template_catalog_service_state();
    if (state->adopted == current && state->service_state == service_state) return;
    clear(state);
    state->failure = nullptr;
    state->failure_detail[0] = 0;
    state->failure_item_path[0] = 0;
    state->resource_failure_blocked = false;
    state->adopted = current;
    state->service_state = service_state;
    state->generation = template_catalog_service_acquire();
    if (!state->generation) {
        state->failure = template_catalog_service_state() == TemplateCatalogState::Initializing ?
            "Loading" : "Catalog unavailable";
        return;
    }
    state->catalog = template_catalog_service_catalog(state->generation);
    const auto* definition = template_catalog_find(state->catalog, state->id);
    if (!definition) { state->failure = "Template not found"; return; }
    const int32_t width = lv_obj_get_content_width(state->parent);
    const int32_t height = lv_obj_get_content_height(state->parent);
    const uint16_t selected = template_catalog_select_view(definition, width, height);
    state->has_buttons = view_has_buttons(state->catalog, selected);
    TemplateCatalogError error;
    if (!template_catalog_validate_consumer_bindings(state->catalog, definition,
        state->tile->pad_bindings, state->tile->pad_binding_count, &error)) {
        state->failure = "Binding error";
        strlcpy(state->failure_detail, error.path, sizeof(state->failure_detail));
        return;
    }
    char next_identity[sizeof(state->scroll_identity)] = {};
    char path[40] = {};
    identity(state->catalog, selected, next_identity, sizeof(next_identity), path, sizeof(path));
    if (strcmp(next_identity, state->scroll_identity)) state->scroll = 0;
    strlcpy(state->scroll_identity, next_identity, sizeof(state->scroll_identity));
    state->active_view = selected;
    state->root = build(state, selected, state->parent, nullptr, 0);
    state->layout_dirty = true;
    state->restore_scroll = true;
    if (state->failure) {
        if (!strcmp(state->failure, "Template resource limit")) {
            state->resource_failure_blocked = true;
            state->resource_failure_revision = source_revision_signature();
        }
        clear(state);
    }
}

void tick(lv_obj_t*, const WidgetConfig* config, WidgetState* runtime) {
    State* state = get(runtime);
    if (!state || !state->visible || ota_activity_is_active()) return;
    const uint32_t now = millis();
    const char* id = reinterpret_cast<const char*>(config->data);
    const int32_t width = lv_obj_get_content_width(state->parent);
    const int32_t height = lv_obj_get_content_height(state->parent);
    const bool needs_rebuild = strcmp(id, state->id) ||
        state->adopted != template_catalog_service_generation() ||
        state->service_state != template_catalog_service_state() ||
        state->resource_failure_blocked;
    const bool needs_layout = state->layout_dirty || state->width != width || state->height != height;
    const bool refresh_due = state->refresh_pending ||
        static_cast<uint32_t>(now - state->last_refresh_ms) >= refresh_interval_ms;
    if (!refresh_due && !needs_rebuild && !needs_layout && !state->pressed) return;
    state->refresh_pending = false;
    state->last_refresh_ms = now;
    const uint32_t ota_epoch = ota_activity_epoch();
    state->ota_epoch = ota_epoch;
    MetricsScope metrics_scope(state);
    if (strcmp(id, state->id)) {
        clear(state);
        strlcpy(state->id, id, sizeof(state->id));
        state->scroll_identity[0] = 0;
        state->scroll = 0;
        state->adopted = UINT32_MAX;
        state->failure_item_path[0] = 0;
    }
    adopt(state);
    if (ota_activity_is_active() || ota_activity_epoch() != ota_epoch) {
        clear(state);
        state->adopted = UINT32_MAX;
        return;
    }
    if (state->root && state->failure && !strcmp(state->failure, "Binding error")) {
        state->failure = nullptr;
        state->failure_detail[0] = 0;
        state->failure_item_path[0] = 0;
        state->layout_dirty = true;
    }
    if (state->failure) { diagnostic(state, state->failure, state->failure_detail); return; }
    if (!state->root) return;
    const auto* definition = template_catalog_find(state->catalog, state->id);
    const uint16_t selected = template_catalog_select_view(definition, width, height);
    if (selected != state->active_view) {
        state->tile->touch_start_valid = false;
        state->has_buttons = view_has_buttons(state->catalog, selected);
        remember_scroll(state);
        destroy_nodes(state->root);
        state->root = state->viewport = nullptr;
        state->failure = nullptr;
        state->failure_detail[0] = 0;
        state->active_view = selected;
        char next_identity[sizeof(state->scroll_identity)] = {};
        char path[40] = {};
        identity(state->catalog, selected, next_identity, sizeof(next_identity), path, sizeof(path));
        if (strcmp(next_identity, state->scroll_identity)) state->scroll = 0;
        strlcpy(state->scroll_identity, next_identity, sizeof(state->scroll_identity));
        state->root = build(state, selected, state->parent, nullptr, 0);
        state->layout_dirty = true;
        state->restore_scroll = true;
        if (ota_activity_is_active() || ota_activity_epoch() != ota_epoch) {
            clear(state);
            state->adopted = UINT32_MAX;
            return;
        }
        if (state->failure) {
            clear(state);
            diagnostic(state, "Template allocation error");
            return;
        }
    }
    if (state->width != width || state->height != height)
        resize_fonts(state, state->root, nullptr, 0);
    if (ota_activity_is_active() || ota_activity_epoch() != ota_epoch) {
        clear(state);
        state->adopted = UINT32_MAX;
        return;
    }
    if (!state->restore_scroll) remember_scroll(state);
    poll_sources(state, state->root, state->parent);
    if (ota_activity_is_active() || ota_activity_epoch() != ota_epoch) {
        clear(state);
        state->adopted = UINT32_MAX;
        return;
    }
    if (state->pressed && !press_sources_current(state->pressed)) cancel(state);
    const PadBinding* previous = nullptr;
    uint8_t previous_count = 0;
    pad_binding_get_bindings(&previous, &previous_count);
    pad_binding_set_bindings(state->tile->pad_bindings, state->tile->pad_binding_count);
    refresh(state, state->root);
    pad_binding_set_bindings(previous, previous_count);
    if (state->layout_dirty || state->failure) cancel(state);
    if (state->failure) {
        if (strcmp(state->failure, "Binding error")) {
            if (!strcmp(state->failure, "Template resource limit")) {
                state->resource_failure_blocked = true;
                state->resource_failure_revision = source_revision_signature();
            }
            clear(state);
        }
        diagnostic(state, state->failure, state->failure_detail);
        return;
    }
    if (state->viewport && !state->viewport->spec->style.scrollbar_color) {
        lv_obj_t* viewport = state->viewport->object;
        const lv_color_t color = lv_obj_get_style_text_color(viewport, LV_PART_MAIN);
        if (!lv_color_eq(color, lv_obj_get_style_bg_color(viewport, LV_PART_SCROLLBAR)))
            lv_obj_set_style_bg_color(viewport, color, LV_PART_SCROLLBAR);
    }
    if (state->width != width || state->height != height) state->layout_dirty = true;
    if (state->layout_dirty) cancel(state);
    state->width = width;
    state->height = height;
    if (!state->layout_dirty) {
        if (state->drawing_dirty && (state->layout_ok || state->drawing_geometry_error)) {
            if (!validate_drawings(state)) return;
            state->layout_ok = true;
            state->failure_detail[0] = 0;
            state->failure_item_path[0] = 0;
        }
        if (state->layout_ok) diagnostic(state, nullptr);
        return;
    }
    state->layout_dirty = false;
    Node* failed_node = nullptr;
    const uint32_t layout_started = micros();
    state->layout_ok = layout(state->root, width, height, &failed_node);
    state->layout_us = micros() - layout_started;
    state->drawing_geometry_error = false;
    if (!state->layout_ok) {
        const char* path = failed_node && failed_node->spec ? failed_node->spec->path : "view";
        if (failed_node && failed_node->spec && failed_node->spec->path)
            strlcpy(state->failure_detail, failed_node->spec->path, sizeof(state->failure_detail));
        capture_item_path(state, failed_node);
        diagnostic(state, "Layout does not fit", path);
        return;
    }
#if !HAS_TOUCH
    if (state->viewport) {
        const auto* viewport = state->viewport;
        const int32_t inset = viewport->spec->style.padding + viewport->spec->style.border_width;
        if (viewport->extent > viewport->height - 2 * inset) {
            state->layout_ok = false;
            diagnostic(state, "Layout does not fit", "view: scroll_input_unavailable");
            return;
        }
    }
#endif
    publish(state->root);
    if (!validate_drawings(state)) return;
    state->failure_detail[0] = 0;
    state->failure_item_path[0] = 0;
    diagnostic(state, nullptr);
    if (state->viewport) {
        lv_obj_update_layout(state->parent);
        auto* viewport = state->viewport;
        const int32_t inset = viewport->spec->style.padding + viewport->spec->style.border_width;
        const int32_t maximum = std::max<int32_t>(0, viewport->extent - viewport->height + 2 * inset);
        const int32_t offset = clamp_val<int32_t>(state->scroll, 0, maximum);
        if (lv_obj_get_scroll_y(viewport->object) != offset)
            lv_obj_scroll_to_y(viewport->object, offset, LV_ANIM_OFF);
        if (!loading(state->root)) state->scroll = offset;
    }
    state->restore_scroll = loading(state->root);
}

void create(lv_obj_t* parent, const WidgetConfig* config, const ScreenButtonConfig*,
            const PadRect*, const UIScaleInfo* scale, WidgetState* runtime) {
    set(runtime, nullptr);
    // Allocate the diagnostic before the larger PSRAM state.
    auto* message = object(parent, true);
    if (!message) {
        LOGE("Template", "Cannot allocate diagnostic surface");
        auto* tile = reinterpret_cast<ButtonTile*>(reinterpret_cast<uint8_t*>(runtime) - offsetof(ButtonTile, widget_state));
        if (tile->label_center) {
            lv_label_set_text_static(tile->label_center, "Template allocation error");
            lv_obj_set_hidden(tile->label_center, false);
        }
        return;
    }
    lv_label_set_text_static(message, "Template allocation error");
    lv_obj_set_width(message, lv_pct(100));
    auto* memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        LOGE("Template", "Cannot allocate renderer state");
        return;
    }
    auto* state = new(memory) State;
    set(runtime, state);
    state->parent = parent;
    state->diagnostic = message;
    state->font = scale->font_small;
    state->font_owner = runtime->font_owner;
    state->tile = reinterpret_cast<ButtonTile*>(reinterpret_cast<uint8_t*>(runtime) - offsetof(ButtonTile, widget_state));
    lv_obj_set_event_bubble(parent, true);
    lv_obj_set_gesture_bubble(parent, true);
    lv_obj_update_layout(parent);
    tick(parent, config, runtime);
}

void hide(WidgetState* runtime) {
    auto* state = get(runtime);
    if (!state) return;
    state->visible = false;
    clear(state);
    state->adopted = UINT32_MAX;
}

void show(WidgetState* runtime) {
    if (auto* state = get(runtime)) {
        state->visible = true;
        state->refresh_pending = true;
    }
}

void destroy(WidgetState* runtime) {
    auto* state = get(runtime);
    if (!state) return;
    hide(runtime);
    if (state->diagnostic) lv_obj_delete(state->diagnostic);
    state->~State();
    heap_caps_free(state);
    set(runtime, nullptr);
}

static const WidgetPreview preview{"Template", "widgets"};

static const WidgetType template_widget_type = [] {
    WidgetType value{};
    value.name = "template";
    value.createUI = create;
    value.destroyUI = destroy;
    value.tick = tick;
    value.resolveInTick = true;
#if HAS_MCP
    value.describeSchema = describe;
#endif
    value.onShow = show;
    value.onHide = hide;
    value.validateConfig = validate;
    value.preview = &preview;
    value.parseOwnedConfig = parse;
    value.visitResources = visit_resources;
    value.validatePadContext = validate_context;
    value.cancelInput = [](WidgetState* runtime) { cancel(get(runtime)); };
    value.preservesParentInput = true;
    return value;
}();

static struct Registration {
    Registration() { widget_register(&template_widget_type); }
} registration;

}
bool template_widget_metrics_snapshot(TemplateWidgetMetrics* output) {
    if (!output) return false;
    template_widget_impl::lock_metrics();
    *output = template_widget_impl::metrics;
    template_widget_impl::unlock_metrics();
    return output->template_id[0] != '\0';
}
using template_widget_impl::template_widget_type;
#endif
