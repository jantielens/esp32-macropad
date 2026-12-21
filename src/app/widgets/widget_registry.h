#ifndef WIDGETS_WIDGET_REGISTRY_H
#define WIDGETS_WIDGET_REGISTRY_H

#include "../board_config.h"

#if HAS_DISPLAY

#include "../pad_config.h"
#include <ArduinoJson.h>
#include <stdint.h>
#include <string.h>

typedef struct _lv_obj_t lv_obj_t;
struct PadRect;
struct UIScaleInfo;
class PadFontCache;
struct PadComposedContext;

#ifndef WIDGET_STATE_MAX_BYTES
#define WIDGET_STATE_MAX_BYTES 256
#endif

struct WidgetState {
    uint8_t data[WIDGET_STATE_MAX_BYTES];
    PadFontCache* font_owner = nullptr;
};

struct WidgetPreview {
    const char* name;
    const char* icon;
    const char* second_icon;
    const char* axis_field;
    const char* horizontal_icon;
    const char* vertical_icon;
    const char* default_axis;

    constexpr WidgetPreview(const char* preview_name = nullptr,
                            const char* preview_icon = nullptr,
                            const char* preview_second_icon = nullptr,
                            const char* preview_axis_field = nullptr,
                            const char* preview_horizontal_icon = nullptr,
                            const char* preview_vertical_icon = nullptr,
                            const char* preview_default_axis = nullptr)
        : name(preview_name), icon(preview_icon), second_icon(preview_second_icon),
         axis_field(preview_axis_field), horizontal_icon(preview_horizontal_icon),
         vertical_icon(preview_vertical_icon), default_axis(preview_default_axis) {}
};

enum class WidgetResourceKind : uint8_t { Binding, MonoIcon, ColorIcon };
using WidgetResourceVisitor = void (*)(WidgetResourceKind kind, const char* field,
                                       uint8_t slot, const char* value, void* context);
using WidgetIconMetadataVisitor = void (*)(uint8_t slot, JsonObjectConst icon, void* context);

struct WidgetType {
    const char* name;
    void (*parseConfig)(const JsonObject& btn, uint8_t* data);
    void (*createUI)(lv_obj_t* tile, const WidgetConfig* cfg,
                     const struct ScreenButtonConfig* btn,
                     const PadRect* rect, const UIScaleInfo* scale,
                     WidgetState* state);
    void (*update)(lv_obj_t* tile, const WidgetConfig* cfg,
                   WidgetState* state, const char* raw_value);
    void (*destroyUI)(WidgetState* state);
    void (*tick)(lv_obj_t* tile, const WidgetConfig* cfg, WidgetState* state);
    // Describe stream `stream_index` (false = widget has no further streams).
    // `out_ha_entity` names the optional Home Assistant history source.
    // `out_raw_hours` caps raw history age; zero uses the full chart window.
    bool (*getStreamParams)(const WidgetConfig* cfg, uint8_t stream_index,
                            uint32_t* window_secs, uint16_t* slot_count,
                            const char** out_binding, const char** out_ha_entity,
                            uint16_t* out_raw_hours);
    bool resolveInTick;
    void (*describeSchema)(JsonObject& out);
    void (*onShow)(WidgetState* state);
    void (*onHide)(WidgetState* state);
    const char* (*validateConfig)(JsonObjectConst button);
    const WidgetPreview* preview;
    void (*cancelInput)(WidgetState* state);
    bool (*parseOwnedConfig)(const JsonObject& btn, uint8_t* data);
    void (*retainConfig)(uint8_t* data);
    void (*releaseConfig)(uint8_t* data);
    void (*visitResources)(const uint8_t* data, WidgetResourceVisitor visitor,
                           void* context);
    const char* (*validateActions)(JsonObjectConst button, JsonArrayConst actions);
    // Pad-owned composition supplies the same inherited buttons and bindings
    // used by runtime loading. The callback must not perform storage I/O.
    const char* (*validatePadContext)(JsonObjectConst pad, const PadComposedContext& context);
    bool collectionBinding;
    bool collectionRequired;
    void (*visitIconMetadata)(JsonObjectConst button, WidgetIconMetadataVisitor visitor,
                              void* context);
    uint32_t (*iconRenderKey)(JsonObjectConst pad, JsonObjectConst button, uint8_t slot);
    void (*attachIcons)(WidgetState* state, uint8_t page, bool overlay,
                        uint8_t col, uint8_t row);
    bool preservesParentInput;
    // Replaces the button's tap actions; the widget must not own input.
    void (*tap)(const WidgetConfig* cfg);
};

inline bool widget_owns_input(const WidgetType* type) {
    return type && type->cancelInput && !type->preservesParentInput;
}

inline void widget_cancel_input(const WidgetType* type, WidgetState* state) {
    if (type && type->cancelInput) type->cancelInput(state);
}

const WidgetType* widget_find(const char* type_name);
void widget_register(const WidgetType* type);
uint8_t widget_count();
const WidgetType* widget_at(uint8_t index);
void widget_preview_catalog_emit(JsonArray catalog);
#if HAS_MCP
bool widget_schema_emit(JsonArray widgets, const char* widget_filter = nullptr);
#endif

inline bool widget_supports_pad_swipe_control(const char* type) {
    return strcmp(type, "mousepad") == 0 || strcmp(type, "scrollpad") == 0 ||
           strcmp(type, "gamepad_button") == 0 || strcmp(type, "gamepad_stick") == 0;
}

inline bool widget_disables_pad_swipes(const WidgetConfig& config) {
    return config.disable_pad_swipes && widget_supports_pad_swipe_control(config.type);
}

inline bool pad_disables_swipes(const PadConfig& config) {
    for (uint8_t index = 0; index < config.button_count; ++index) {
        if (widget_disables_pad_swipes(config.buttons[index].widget)) return true;
    }
    return false;
}

#endif // HAS_DISPLAY

#endif // WIDGETS_WIDGET_REGISTRY_H