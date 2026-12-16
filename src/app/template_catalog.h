#pragma once

#include "board_config.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include <stddef.h>
#include <stdint.h>

constexpr size_t TEMPLATE_CATALOG_MAX_BYTES = 128 * 1024;
constexpr unsigned TEMPLATE_CATALOG_JSON_NESTING = 24;
constexpr size_t TEMPLATE_CATALOG_MAX_TEMPLATES = 16;
constexpr size_t TEMPLATE_CATALOG_MAX_NODES = 512;
constexpr size_t TEMPLATE_CATALOG_MAX_CHILDREN = 16;
constexpr size_t TEMPLATE_CATALOG_MAX_VARIANTS = 8;

struct ListSourceDescriptor;
struct ListSourceField;
struct PadBinding;
struct ItemBindingScopeSpec;

enum class TemplateNodeType : uint8_t { Row, Column, Label, Box, Repeat, Overlay, Button, Line, Arc, Polygon, Polyline };
enum class TemplateActionGroup : uint8_t { None, Tap, Hold };
enum class TemplateSizeMode : uint8_t { Auto, Fill, Fixed };
enum class TemplateAlign : uint8_t { Start, Center, End };
enum class TemplateJustify : uint8_t { Start, Center, End, SpaceBetween };
enum class TemplateFontReference : uint8_t { None, Width, Height, Overlay };
enum class TemplateTextAlign : uint8_t { Left, Center, Right };
enum class TemplateTextOverflow : uint8_t { Wrap, Clip, Ellipsis };
enum class TemplateVisibility : uint8_t { Hidden, Collapsed };

constexpr unsigned TEMPLATE_DRAW_MAX_POINTS = 16;
struct TemplateDrawValue {
    float value = 0;
    const char* binding = nullptr;
    bool percent = false;
};
struct TemplateDrawing {
    TemplateDrawValue points[TEMPLATE_DRAW_MAX_POINTS][2];
    TemplateDrawValue pivot[2];
    TemplateDrawValue center[2];
    TemplateDrawValue radius, start, sweep, angle, step, stroke;
    const char* color = nullptr;
    uint8_t point_count = 0;
    uint8_t repeat = 1;
    bool rounded = false;
};

struct TemplateSize {
    TemplateSizeMode mode = TemplateSizeMode::Fill;
    uint16_t value = 0;
    const char* geometry = nullptr;
};

struct TemplatePosition {
    int16_t value = 0;
    const char* geometry = nullptr;
};

struct TemplateStyle {
    uint8_t padding = 0;
    uint8_t gap = 0;
    uint8_t border_width = 0;
    uint8_t radius = 0;
    uint8_t scrollbar_width = 3;
    uint8_t scrollbar_opacity = 70;
    uint16_t font_size = 0;
    uint16_t font_min = 0;
    uint16_t font_max = 0;
    float font_scale = 0;
    TemplateFontReference font_reference = TemplateFontReference::None;
    TemplateAlign align = TemplateAlign::Start;
    TemplateJustify justify = TemplateJustify::Start;
    TemplateTextAlign text_align = TemplateTextAlign::Left;
    TemplateTextOverflow text_overflow = TemplateTextOverflow::Wrap;
    const char* background = nullptr;
    const char* border_color = nullptr;
    const char* text_color = nullptr;
    const char* scrollbar_color = nullptr;
    const char* font = nullptr;
    const char* pressed_background = nullptr;
    const char* pressed_text_color = nullptr;
};

struct TemplateNode {
    TemplateNodeType type = TemplateNodeType::Label;
    TemplateSize width;
    TemplateSize height = {TemplateSizeMode::Auto, 0};
    uint16_t min_width = 0;
    uint16_t min_height = 0;
    uint16_t max_width = 0;
    float aspect_ratio = 0;
    TemplatePosition x;
    TemplatePosition y;
    uint8_t weight = 1;
    TemplateStyle style;
    const char* text = nullptr;
    const char* value = nullptr;
    TemplateActionGroup tap = TemplateActionGroup::Tap;
    TemplateActionGroup long_tap = TemplateActionGroup::Hold;
    const char* empty_text = nullptr;
    const char* visible_if = nullptr;
    const char* item_scope = nullptr;
    TemplateDrawing* drawing = nullptr;
    const char* nested_field = nullptr;
    const char* nested_parent_scope = nullptr;
    bool nested_field_optional = false;
    const char* external_name = nullptr;
    const char* external_path = nullptr;
    const char* external_window_path = nullptr;
    const ListSourceField* external_order_field = nullptr;
    size_t external_offset = 0;
    uint8_t external_limit = 0;
    bool external_objects = false;
    bool external_window_from = false;
    bool external_collection = false;
    ListSourceField* external_fields = nullptr;
    uint8_t external_field_count = 0;
    const char* path = nullptr;
    const ListSourceDescriptor* source = nullptr;
    const ListSourceDescriptor* binding_source = nullptr;
    const ItemBindingScopeSpec* item_scopes = nullptr;
    uint16_t children[TEMPLATE_CATALOG_MAX_CHILDREN] = {};
    uint8_t child_count = 0;
    TemplateVisibility visibility = TemplateVisibility::Hidden;
    bool wrap = false;
    bool scroll = false;
};

bool template_geometry_decode(const char* text, bool position, float* value, bool* percent);
bool template_geometry_pixels(float value, bool percent, int32_t axis, bool position, int32_t* output);

struct TemplateResponsiveVariant {
    uint16_t min_width = 0;
    uint16_t min_height = 0;
    uint16_t root = 0;
};

struct TemplateDefinition {
    const char* id = nullptr;
    const char* name = nullptr;
    uint16_t root = 0;
    TemplateResponsiveVariant variants[TEMPLATE_CATALOG_MAX_VARIANTS] = {};
    uint8_t variant_count = 0;
};

struct TemplateCatalog;
struct PadComposedContext;

struct TemplateCatalogError {
    char code[48] = {};
    char message[160] = {};
    char template_id[33] = {};
    char path[192] = {};
};

// Checks the complete input before deserialization. Does not inspect schema.
bool template_catalog_validate_json(const char* data, size_t length, TemplateCatalogError* error);

// On success the result owns all definitions and the original document.
TemplateCatalog* template_catalog_prepare(const char* data, size_t length,
                                          TemplateCatalogError* error);
void template_catalog_destroy(TemplateCatalog* catalog);
size_t template_catalog_count(const TemplateCatalog* catalog);
const TemplateDefinition* template_catalog_at(const TemplateCatalog* catalog, size_t index);
const TemplateDefinition* template_catalog_find(const TemplateCatalog* catalog, const char* id);
const TemplateNode* template_catalog_node(const TemplateCatalog* catalog, uint16_t index);
uint16_t template_catalog_select_view(const TemplateDefinition* definition,
                                      int32_t width, int32_t height);
const char* template_catalog_text(const TemplateCatalog* catalog, size_t* length);

using TemplateCatalogBindingVisitor = void (*)(const char* value,
                                               const ListSourceDescriptor* source,
                                               const ItemBindingScopeSpec* item_scopes,
                                               const char* path, void* context);
// The callback borrows all arguments only for the duration of the visit.
bool template_catalog_visit_bindings(const TemplateCatalog* catalog, const TemplateDefinition* definition,
                                     TemplateCatalogBindingVisitor visitor, void* context);
bool template_catalog_validate_consumer(const TemplateCatalog* catalog, const TemplateDefinition* definition,
                                       const PadComposedContext& context, TemplateCatalogError* error);
bool template_catalog_validate_consumer_bindings(const TemplateCatalog* catalog,
                                                const TemplateDefinition* definition,
                                                const PadBinding* bindings, uint8_t binding_count,
                                                TemplateCatalogError* error);

#endif
