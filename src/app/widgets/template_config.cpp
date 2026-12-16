#include "../board_config.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "template_config.h"
#include "list_config.h"
#include "widget_registry.h"
#include "../pad_composition.h"
#include "../template_catalog_service.h"
#include <stdio.h>
#include <string.h>

namespace template_widget_impl {

constexpr size_t id_capacity = 33;
static_assert(id_capacity <= WIDGET_CONFIG_MAX_BYTES, "Template ID exceeds widget storage");

const char* validate(JsonObjectConst button) {
    JsonVariantConst value = button["widget_template_id"];
    if (!value.is<const char*>()) return "Template ID must be a string";
    JsonString id = value.as<JsonString>();
    if (!id.c_str() || strlen(id.c_str()) != id.size() || !list_identifier_valid(id.c_str()))
        return "Template ID must contain 1-32 ASCII letters, digits, _ or -";
    return nullptr;
}

bool parse(const JsonObject& button, uint8_t* data) {
    if (!data || validate(button)) return false;
    strlcpy(reinterpret_cast<char*>(data), button["widget_template_id"].as<const char*>(), id_capacity);
    return true;
}

const char* validate_context(JsonObjectConst, const PadComposedContext& context) {
    TemplateCatalogGeneration* generation = template_catalog_service_acquire();
    if (!generation) return nullptr;
    const TemplateCatalog* catalog = template_catalog_service_catalog(generation);
    static thread_local char message[448];
    const char* result = nullptr;
    for (uint8_t index = 0; index < context.button_count; ++index) {
        JsonObjectConst button = context.buttons[index];
        if (strcmp(button["widget_type"] | "", "template")) continue;
        const char* error = validate(button);
        if (error) {
            result = error;
            break;
        }
        const char* id = button["widget_template_id"];
        const TemplateDefinition* definition = template_catalog_find(catalog, id);
        if (!definition) continue;
        TemplateCatalogError detail;
        if (!template_catalog_validate_consumer(catalog, definition, context, &detail)) {
            snprintf(message, sizeof(message), "Template '%s', %s: %s",
                     detail.template_id, detail.path, detail.message);
            result = message;
            break;
        }
    }
    template_catalog_service_release(generation);
    return result;
}

struct ResourceVisit {
    WidgetResourceVisitor visitor;
    void* context;
};

void visit_resources(const uint8_t* data, WidgetResourceVisitor visitor, void* context) {
    if (!data || !visitor) return;
    TemplateCatalogGeneration* generation = template_catalog_service_acquire();
    if (!generation) return;
    const TemplateCatalog* catalog = template_catalog_service_catalog(generation);
    const auto* id = reinterpret_cast<const char*>(data);
    const TemplateDefinition* definition = template_catalog_find(catalog, id);
    if (definition) {
        ResourceVisit visit{visitor, context};
        template_catalog_visit_bindings(catalog, definition,
            [](const char* value, const ListSourceDescriptor*, const ItemBindingScopeSpec*,
               const char* path, void* opaque) {
                auto& visit = *static_cast<ResourceVisit*>(opaque);
                visit.visitor(WidgetResourceKind::Binding, path, 0, value, visit.context);
            }, &visit);
    }
    template_catalog_service_release(generation);
}

#if HAS_MCP
void describe(JsonObject& out) {
    JsonObject field = out["config_fields"].to<JsonArray>().add<JsonObject>();
    field["name"] = "widget_template_id";
    field["type"] = "string";
    field["required"] = true;
    field["max_length"] = 32;
    field["pattern"] = "^[A-Za-z0-9_-]{1,32}$";
    field["description"] = "ID of a template in the shared catalog; missing IDs are preserved.";
}
#endif

}

#endif
