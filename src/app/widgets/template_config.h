#pragma once
#include "widget_registry.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM
namespace template_widget_impl {
const char* validate(JsonObjectConst button);
bool parse(const JsonObject& button, uint8_t* data);
const char* validate_context(JsonObjectConst pad, const PadComposedContext& context);
void visit_resources(const uint8_t* data, WidgetResourceVisitor visitor, void* context);
#if HAS_MCP
void describe(JsonObject& out);
#endif
}
#endif
