#pragma once
#include "widget_registry.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM
typedef struct _lv_event_t lv_event_t;
namespace template_widget_impl {
const char* validate(JsonObjectConst button);
bool parse(const JsonObject& button, uint8_t* data);
const char* validate_context(JsonObjectConst pad, const PadComposedContext& context);
void visit_resources(const uint8_t* data, WidgetResourceVisitor visitor, void* context);
void attach_input(WidgetState* runtime, void (*guard)(lv_event_t*), void* context);
bool owns_touch(WidgetState* runtime);
#if HAS_MCP
void describe(JsonObject& out);
#endif
}
#endif
