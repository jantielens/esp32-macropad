#include "item_binding_scheme.h"

#if HAS_DISPLAY && HAS_PSRAM
#include "log_manager.h"
#include <string.h>

bool item_binding_field_valid(const char* value, size_t length) {
    if (!value || !length || length > 65) return false;
    const char* dot = static_cast<const char*>(memchr(value, '.', length));
    if (dot && (dot == value || dot == value + length - 1 ||
                memchr(dot + 1, '.', value + length - dot - 1))) return false;
    const char* segments[] = {value, dot ? dot + 1 : nullptr};
    const size_t lengths[] = {dot ? static_cast<size_t>(dot - value) : length,
                              dot ? static_cast<size_t>(value + length - dot - 1) : 0};
    for (unsigned segment = 0; segment < (dot ? 2u : 1u); ++segment) {
        if (lengths[segment] > 32) return false;
        for (size_t i = 0; i < lengths[segment]; ++i) {
            const char c = segments[segment][i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_')) return false;
        }
    }
    return true;
}

namespace {
const BindingParamDoc kParams[] = {
    {"field", "Field defined by the collection source; use scope.field in nested templates.", nullptr, "^[A-Za-z0-9_]{1,32}(\\.[A-Za-z0-9_]{1,32})?$"},
};
const BindingKeyDoc kKeys[] = {{"*", "A field of the current collection item, optionally qualified by its named repeat scope.", nullptr}};
const BindingExampleDoc kExamples[] = {
    {"[item:id]", "The activated or rendered item's stable ID outside named template scopes."},
    {"[item:event.title]", "The title field in the explicitly named event repeat scope."},
};
const BindingSchemeDoc kItemDoc = {
    "Data", "Read a field of the current collection item.",
    BINDING_DOC_LIST(kParams), BINDING_DOC_LIST(kKeys), BINDING_DOC_LIST(kExamples),
    nullptr, false, BINDING_DOC_NONE,
    "Template bindings use scope.field to address the current item or an explicit ancestor.", nullptr,
};
const BindingAuthoringKey kAuthoringKeys[] = {binding_authoring_text("*", "item")};
const BindingAuthoringSpec kAuthoring = {BINDING_DOC_LIST(kAuthoringKeys)};
}

void item_binding_init() {
    if (!binding_template_register("item", item_binding_resolve, nullptr,
        {1, 1, 1, -1, BINDING_VALIDATION_STANDARD, true, nullptr, nullptr,
         &kItemDoc, &kAuthoring, item_binding_field_valid, nullptr, item_binding_value_kind})) {
        LOGE("ItemBind", "Failed to register item binding scheme");
    }
}
#endif
