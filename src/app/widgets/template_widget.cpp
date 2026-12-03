#include "../board_config.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "template_config.h"
#include "widget.h"
#include "../item_binding.h"
#include "../log_manager.h"
#include "../pad_binding.h"
#include "../screens/pad_screen.h"
#include "../template_catalog_service.h"
#include <esp_heap_caps.h>
#include <algorithm>
#include <new>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace template_widget_impl {

struct Node {
    const TemplateNode* spec = nullptr;
    Node* next = nullptr;
    Node* children = nullptr;
    lv_obj_t* object = nullptr;
    lv_obj_t* content_object = nullptr;
    const lv_font_t* font = nullptr;
    ListSourceHandle* handle = nullptr;
    ListSourceSnapshot* snapshot = nullptr;
    uint32_t revision = 0;
    ListSourceState status = ListSourceState::Loading;
    bool have_revision = false;
    bool message = false;
    int item = -1;
    char text[BINDING_TEMPLATE_MAX_LEN] = {};
    uint32_t colors[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
    float geometry[4] = {};
    uint8_t geometry_percent = 0;
    bool geometry_valid = true;
    bool layout_visible = true;
    int32_t x = 0, y = 0, width = 0, height = 0, extent = 0;
};

struct State {
    ButtonTile* tile = nullptr;
    lv_obj_t* parent = nullptr;
    lv_obj_t* diagnostic = nullptr;
    const lv_font_t* font = nullptr;
    TemplateCatalogGeneration* generation = nullptr;
    const TemplateCatalog* catalog = nullptr;
    Node* root = nullptr;
    Node* viewport = nullptr;
    char id[33] = {};
    // Structural indices and source tokens, copied before releasing a generation.
    char scroll_identity[640] = {};
    int32_t scroll = 0;
    uint32_t adopted = UINT32_MAX;
    TemplateCatalogState service_state = TemplateCatalogState::Initializing;
    bool visible = true;
    bool restore_scroll = false;
    bool layout_dirty = true;
    bool layout_ok = false;
    int32_t width = -1, height = -1;
    const char* failure = nullptr;
    char failure_detail[192] = {};
    char transition[256] = {};
};

State* get(WidgetState* runtime) {
    State* state = nullptr;
    if (runtime) memcpy(&state, runtime->data, sizeof(state));
    return state;
}

void set(WidgetState* runtime, State* state) { memcpy(runtime->data, &state, sizeof(state)); }

void diagnostic(State* state, const char* message, const char* detail = "") {
    char transition[sizeof(state->transition)];
    snprintf(transition, sizeof(transition), "%s:%.190s", message ? message : "", detail);
    if (strcmp(transition, state->transition)) {
        strlcpy(state->transition, transition, sizeof(state->transition));
        if (message) LOGW("Template", "%s (%s): %s", state->id, message, detail);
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
        destroy_nodes(node->children);
        if (node->object) lv_obj_delete(node->object);
        if (node->snapshot) node->snapshot->release();
        if (node->handle) list_source_release(node->handle);
        node->~Node();
        heap_caps_free(node);
        node = next;
    }
}

void remember_scroll(State* state) {
    if (state->viewport && state->viewport->object)
        state->scroll = lv_obj_get_scroll_y(state->viewport->object);
}

void clear(State* state) {
    remember_scroll(state);
    destroy_nodes(state->root);
    state->root = state->viewport = nullptr;
    if (state->generation) template_catalog_service_release(state->generation);
    state->generation = nullptr;
    state->catalog = nullptr;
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

Node* build(State* state, uint16_t index, lv_obj_t* parent, const lv_font_t* inherited, int item = -1) {
    auto* memory = heap_caps_malloc(sizeof(Node), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) { state->failure = "Template allocation error"; return nullptr; }
    Node* node = new(memory) Node;
    node->spec = template_catalog_node(state->catalog, index);
    node->item = item;
    const auto& spec = *node->spec;
    node->font = spec.style.font_size ? pad_font_by_size(spec.style.font_size) : inherited;
    if (!node->font) node->font = inherited;
    if (spec.type == TemplateNodeType::Repeat) {
        node->handle = list_source_acquire(spec.source);
        if (!node->handle) state->failure = "Template allocation error";
        return node;
    }
    node->object = object(parent, spec.type == TemplateNodeType::Label);
    if (!node->object) {
        state->failure = "Template allocation error";
        return node;
    }
    lv_obj_set_style_text_font(node->object, node->font, 0);
    lv_obj_set_style_border_width(node->object, spec.style.border_width, 0);
    lv_obj_set_style_radius(node->object, spec.style.radius, 0);
    lv_obj_set_style_pad_all(node->object, spec.style.padding, 0);
    if (spec.type == TemplateNodeType::Label) {
        const lv_text_align_t aligns[] = {LV_TEXT_ALIGN_LEFT, LV_TEXT_ALIGN_CENTER, LV_TEXT_ALIGN_RIGHT};
        lv_obj_set_style_text_align(node->object, aligns[static_cast<unsigned>(spec.style.text_align)], 0);
        lv_label_set_text_static(node->object, node->text);
    }
    if (spec.scroll) {
        state->viewport = node;
        lv_obj_set_scroll_dir(node->object, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(node->object, LV_SCROLLBAR_MODE_AUTO);
    }
    if (spec.type == TemplateNodeType::Overlay) {
        node->content_object = object(node->object, false);
        if (!node->content_object) {
            state->failure = "Template allocation error";
            return node;
        }
    }
    Node** tail = &node->children;
    for (uint8_t child = 0; child < spec.child_count && !state->failure; ++child) {
        *tail = build(state, spec.children[child],
                      node->content_object ? node->content_object : node->object, node->font, item);
        if (*tail) tail = &(*tail)->next;
    }
    return node;
}

bool same_ids(ListSourceSnapshot* old, ListSourceSnapshot* next) {
    if (!old || !next || old->items().size() != next->items().size()) return false;
    for (size_t i = 0; i < old->items().size(); ++i)
        if (strcmp(old->items()[i]["id"] | "", next->items()[i]["id"] | "")) return false;
    return true;
}

void repeat_message(State* state, Node* node, lv_obj_t* parent, const char* text) {
    auto* memory = heap_caps_malloc(sizeof(Node), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) { state->failure = "Template allocation error"; return; }
    auto* child = new(memory) Node;
    node->children = child;
    child->message = true;
    child->font = node->font;
    child->object = object(parent, true);
    if (!child->object) { state->failure = "Template allocation error"; return; }
    strlcpy(child->text, text, sizeof(child->text));
    lv_obj_set_style_text_font(child->object, child->font, 0);
    lv_label_set_text_static(child->object, child->text);
}

void poll_sources(State* state, Node* node, lv_obj_t* parent) {
    for (; node && !state->failure; node = node->next) {
        if (node->spec->type != TemplateNodeType::Repeat) {
            poll_sources(state, node->children, node->object);
            continue;
        }
        ListSourceSnapshot* next = nullptr;
        uint32_t revision = 0;
        const char* error = nullptr;
        const auto status = list_source_read(node->handle, &next, &revision, &error);
        if (node->have_revision && revision == node->revision && status == node->status) {
            if (next) next->release();
            continue;
        }
        const bool reuse = status == ListSourceState::Ready && same_ids(node->snapshot, next);
        if (!reuse) {
            state->layout_dirty = true;
            destroy_nodes(node->children);
            node->children = nullptr;
        }
        if (node->snapshot) node->snapshot->release();
        node->snapshot = next;
        const bool changed_error = node->status != status || strcmp(node->text, error ? error : "");
        node->revision = revision;
        node->status = status;
        node->have_revision = true;
        if (reuse) continue;
        if (status == ListSourceState::Ready && next && next->items().size()) {
            Node** tail = &node->children;
            for (size_t i = 0; i < next->items().size() && !state->failure; ++i) {
                *tail = build(state, node->spec->children[0], parent, node->font, static_cast<int>(i));
                if (*tail) tail = &(*tail)->next;
            }
        } else {
            const char* message = status == ListSourceState::Loading ? "Loading" :
                status == ListSourceState::Error ? "Source error" :
                node->spec->empty_text ? node->spec->empty_text : "No items";
            repeat_message(state, node, parent, message);
            if (status == ListSourceState::Error && changed_error)
                LOGW("Template", "%s %s: %s", state->id, node->spec->source->token, error ? error : "");
        }
        strlcpy(node->text, error ? error : "", sizeof(node->text));
    }
}

void binding_error(State* state, const char* source) {
    state->failure = "Binding error";
    struct Context { const char* source; State* state; } context{source, state};
    template_catalog_visit_bindings(state->catalog, template_catalog_find(state->catalog, state->id),
        [](const char* value, const ListSourceDescriptor*, const char* path, void* opaque) {
            auto& context = *static_cast<Context*>(opaque);
            if (value == context.source)
                strlcpy(context.state->failure_detail, path, sizeof(context.state->failure_detail));
        }, &context);
}

bool resolve(State* state, const char* source, char* out, size_t capacity) {
    if (binding_template_resolve_display(source, out, capacity)) return true;
    binding_error(state, source);
    return false;
}

void refresh(State* state, Node* node, ListSourceSnapshot* snapshot = nullptr) {
    for (; node && !state->failure; node = node->next) {
        if (node->message) continue;
        const auto& spec = *node->spec;
        if (spec.type == TemplateNodeType::Repeat) {
            refresh(state, node->children, node->snapshot);
            continue;
        }
        ItemBindingScope scope(snapshot, node->item < 0 ? 0 : node->item);
        char text[BINDING_TEMPLATE_MAX_LEN];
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
             (spec.height.geometry ? node->geometry[3] == 0 : spec.height.value == 0))) continue;
        if (spec.type == TemplateNodeType::Label && resolve(state, spec.text, text, sizeof(text)) &&
            strcmp(text, node->text)) {
            strlcpy(node->text, text, sizeof(node->text));
            lv_label_set_text_static(node->object, node->text);
            state->layout_dirty = true;
        }
        const char* sources[] = {spec.style.background, spec.style.border_color, spec.style.text_color};
        for (unsigned i = 0; i < 3 && !state->failure; ++i) {
            if (!sources[i]) continue;
            if (!resolve(state, sources[i], text, sizeof(text))) break;
            uint32_t color = 0;
            const bool transparent = i == 0 && !strcmp(text, "transparent");
            if (!transparent && !parse_hex_color(text, &color)) {
                binding_error(state, sources[i]);
                break;
            }
            if (transparent) color = UINT32_MAX - 1;
            if (color == node->colors[i]) continue;
            node->colors[i] = color;
            if (i == 0) {
                lv_obj_set_style_bg_color(node->object, lv_color_hex(color), 0);
                lv_obj_set_style_bg_opa(node->object, transparent ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
            } else if (i == 1) lv_obj_set_style_border_color(node->object, lv_color_hex(color), 0);
            else lv_obj_set_style_text_color(node->object, lv_color_hex(color), 0);
        }
        refresh(state, node->children, snapshot);
    }
}

// Repeat nodes have no LVGL wrapper and contribute their rows directly.
struct Children {
    Node* next;
    Node* after = nullptr;
    Node* take() {
        while (next) {
            Node* result = next;
            next = next->next;
            if (!result->message && result->spec->type == TemplateNodeType::Repeat) {
                after = next;
                next = result->children;
                if (!next) { next = after; after = nullptr; }
                continue;
            }
            if (!next && after) { next = after; after = nullptr; }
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
unsigned weight(Node* n) { return n->message ? 1 : n->spec->weight; }
int32_t cross_position(TemplateAlign align, int32_t space) {
    return align == TemplateAlign::Center ? space / 2 : align == TemplateAlign::End ? space : 0;
}

bool layout(Node* node, int32_t width, int32_t supplied_height = -1) {
    const auto* spec = node->spec;
    const bool label = node->message || spec->type == TemplateNodeType::Label;
    const int32_t inset = node->message ? 0 : spec->style.padding + spec->style.border_width;
    if (width < min_width(node) || width <= 0 || width > LV_COORD_MAX) return false;
    node->width = width;
    const int32_t inner = width - 2 * inset;
    if (inner <= 0) return false;
    const auto size = height_spec(node);
    int32_t height = supplied_height >= 0 ? supplied_height :
        size.mode == TemplateSizeMode::Fixed ? size.value : -1;
    int32_t content = 0;
    if (label) {
        lv_point_t measured;
        lv_text_get_size(&measured, node->text, node->font, 0, 0, inner, LV_TEXT_FLAG_NONE);
        content = measured.y;
        // LVGL wraps only at glyph boundaries; even a single glyph must fit.
        if (measured.x > inner) return false;
    } else if (spec->type == TemplateNodeType::Box) {
        content = 0;
    } else if (spec->type == TemplateNodeType::Row) {
        Node* line[TEMPLATE_CATALOG_MAX_CHILDREN];
        unsigned begin = 0;
        unsigned count = 0;
        for (Node* child = node->children; child; child = child->next) line[count++] = child;
        while (begin < count) {
            unsigned end = begin, weights = 0;
            int32_t used = 0;
            while (end < count) {
                const auto child_width = width_spec(line[end]);
                const int32_t base = child_width.mode == TemplateSizeMode::Fixed ?
                    child_width.value : min_width(line[end]);
                if (base > inner) return false;
                const int32_t added = base + (end > begin ? spec->style.gap : 0);
                if (used + added > inner) {
                    if (!spec->wrap || end == begin) return false;
                    break;
                }
                used += added;
                if (child_width.mode != TemplateSizeMode::Fixed) weights += weight(line[end]);
                ++end;
            }
            int32_t x = 0, line_height = 0;
            const int32_t remaining = inner - used;
            int32_t extra = remaining;
            for (unsigned i = begin; i < end; ++i)
                if (width_spec(line[i]).mode != TemplateSizeMode::Fixed)
                    extra -= remaining * weight(line[i]) / weights;
            for (unsigned i = begin; i < end; ++i) {
                auto* child = line[i];
                const auto child_width = width_spec(child);
                const int32_t allocated = child_width.mode == TemplateSizeMode::Fixed ?
                    child_width.value : min_width(child) + remaining * weight(child) / weights +
                    (extra ? (--extra, 1) : 0);
                if (!layout(child, allocated)) return false;
                child->x = x;
                line_height = std::max(line_height, child->height);
                x += allocated + spec->style.gap;
            }
            if (begin) content += spec->style.gap;
            if (!spec->wrap && height >= 0)
                line_height = std::max(line_height, height - 2 * inset);
            for (unsigned i = begin; i < end; ++i)
                line[i]->y = content + cross_position(spec->style.align, line_height - line[i]->height);
            content += line_height;
            begin = end;
        }
    } else if (spec->type == TemplateNodeType::Overlay) {
        if (height < 0 || height - 2 * inset <= 0) return false;
        const int32_t inner_height = height - 2 * inset;
        for (Node* child = node->children; child; child = child->next) {
            const auto& child_spec = *child->spec;
            int32_t values[] = {child_spec.x.value, child_spec.y.value,
                child_spec.width.mode == TemplateSizeMode::Fixed ? child_spec.width.value : inner,
                child_spec.height.mode == TemplateSizeMode::Fixed ? child_spec.height.value :
                    child_spec.height.mode == TemplateSizeMode::Fill ? inner_height : -1};
            const char* sources[] = {child_spec.x.geometry, child_spec.y.geometry,
                                     child_spec.width.geometry, child_spec.height.geometry};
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
            if (!layout(child, values[2], values[3])) return false;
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
            const int32_t allocated = cw.mode == TemplateSizeMode::Fixed ? cw.value : inner;
            if (allocated > inner) return false;
            if (height_spec(child).mode == TemplateSizeMode::Fill) {
                weights += weight(child);
                reserved += min_height(child);
                child->width = allocated;
            } else {
                if (!layout(child, allocated)) return false;
                reserved += child->height;
            }
            ++count;
        }
        if (count) reserved += (count - 1) * spec->style.gap;
        if (reserved > LV_COORD_MAX || (weights && (height < 0 || height - 2 * inset < reserved))) return false;
        const int32_t remaining = weights ? height - 2 * inset - reserved : 0;
        int32_t extra = remaining;
        children = {node->children};
        while (auto* child = children.take())
            if (height_spec(child).mode == TemplateSizeMode::Fill)
                extra -= remaining * weight(child) / weights;
        children = {node->children};
        while (auto* child = children.take()) {
            if (height_spec(child).mode == TemplateSizeMode::Fill) {
                const int32_t allocated = min_height(child) + remaining * weight(child) / weights +
                    (extra ? (--extra, 1) : 0);
                if (!layout(child, child->width, allocated)) return false;
            }
            child->x = cross_position(spec->style.align, inner - child->width);
            child->y = content;
            content += child->height + spec->style.gap;
        }
        if (count) content -= spec->style.gap;
    }
    if (content > LV_COORD_MAX - 2 * inset) return false;
    node->extent = content;
    if (height < 0) height = std::max(min_height(node), content + 2 * inset);
    if (height < min_height(node) || height <= 0 || height > LV_COORD_MAX) return false;
    if (!node->message && spec->scroll) {
        if (height - 2 * inset < lv_font_get_line_height(node->font)) return false;
    } else if (content + 2 * inset > height) return false;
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
        lv_obj_set_hidden(object, !node->layout_visible);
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
        }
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

void adopt(State* state) {
    const auto current = template_catalog_service_generation();
    const auto service_state = template_catalog_service_state();
    if (state->adopted == current && state->service_state == service_state) return;
    clear(state);
    state->failure = nullptr;
    state->failure_detail[0] = 0;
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
    TemplateCatalogError error;
    if (!template_catalog_validate_consumer_bindings(state->catalog, definition,
        state->tile->pad_bindings, state->tile->pad_binding_count, &error)) {
        state->failure = "Binding error";
        strlcpy(state->failure_detail, error.path, sizeof(state->failure_detail));
        return;
    }
    char next_identity[sizeof(state->scroll_identity)] = {};
    char path[40] = {};
    identity(state->catalog, definition->root, next_identity, sizeof(next_identity), path, sizeof(path));
    if (strcmp(next_identity, state->scroll_identity)) state->scroll = 0;
    strlcpy(state->scroll_identity, next_identity, sizeof(state->scroll_identity));
    state->root = build(state, definition->root, state->parent, state->font);
    state->layout_dirty = true;
    state->restore_scroll = true;
    if (state->failure) clear(state);
}

void tick(lv_obj_t*, const WidgetConfig* config, WidgetState* runtime) {
    State* state = get(runtime);
    if (!state || !state->visible) return;
    const char* id = reinterpret_cast<const char*>(config->data);
    if (strcmp(id, state->id)) {
        clear(state);
        strlcpy(state->id, id, sizeof(state->id));
        state->scroll_identity[0] = 0;
        state->scroll = 0;
        state->adopted = UINT32_MAX;
    }
    adopt(state);
    if (state->root && state->failure && !strcmp(state->failure, "Binding error")) {
        state->failure = nullptr;
        state->failure_detail[0] = 0;
        state->layout_dirty = true;
    }
    if (state->failure) { diagnostic(state, state->failure, state->failure_detail); return; }
    if (!state->root) return;
    if (!state->restore_scroll) remember_scroll(state);
    poll_sources(state, state->root, state->parent);
    const PadBinding* previous = nullptr;
    uint8_t previous_count = 0;
    pad_binding_get_bindings(&previous, &previous_count);
    pad_binding_set_bindings(state->tile->pad_bindings, state->tile->pad_binding_count);
    refresh(state, state->root);
    pad_binding_set_bindings(previous, previous_count);
    if (state->failure) {
        if (strcmp(state->failure, "Binding error")) clear(state);
        diagnostic(state, state->failure, state->failure_detail);
        return;
    }
    const int32_t width = lv_obj_get_content_width(state->parent);
    const int32_t height = lv_obj_get_content_height(state->parent);
    if (state->width != width || state->height != height) state->layout_dirty = true;
    state->width = width;
    state->height = height;
    if (!state->layout_dirty) {
        if (state->layout_ok) diagnostic(state, nullptr);
        return;
    }
    state->layout_dirty = false;
    state->layout_ok = layout(state->root, width, height);
    if (!state->layout_ok) {
        diagnostic(state, "Layout does not fit", "view: geometry overflow");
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
    state->font = pad_typography_font(scale->font_small);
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
    if (auto* state = get(runtime)) state->visible = true;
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
    return value;
}();

static struct Registration {
    Registration() { widget_register(&template_widget_type); }
} registration;

}
using template_widget_impl::template_widget_type;
#endif
