#include "item_binding.h"

#if HAS_DISPLAY && HAS_PSRAM

#include "binding_template.h"
#include "item_binding_scheme.h"
#include "binding_value_json.h"
#include "execution_context.h"
#include "log_manager.h"
#include "pad_binding.h"
#include <string.h>

namespace {
struct ItemValidation {
    const ListSourceDescriptor* source;
    const PadBinding* bindings;
    uint8_t binding_count;
    const char* item_scope;
    const ItemBindingScopeSpec* item_scopes;
    const char* error;
    const char* pending[PAD_MAX_BINDINGS] = {};
    uint8_t pending_count = 0;
};

void validate_token(const char* scheme, size_t scheme_len, const char* params, void* context);

void validate_template(const char* templ, ItemValidation& validation) {
    if (!binding_template_visit_tokens_checked(templ, validate_token, &validation) && !validation.error)
        validation.error = "binding exceeds token scan limits";
}

void validate_token(const char* scheme, size_t scheme_len, const char* params, void* context) {
    auto& validation = *static_cast<ItemValidation*>(context);
    if (validation.error) return;
    if (scheme_len == 4 && !strncmp(scheme, "item", 4)) {
        const size_t length = strcspn(params, ";");
        const char* dot = static_cast<const char*>(memchr(params, '.', length));
        if (!validation.source) {
            validation.error = "item binding is unavailable in this context";
        } else if (validation.item_scopes && dot) {
            const size_t scope_length = dot ? static_cast<size_t>(dot - params) : 0;
            const ItemBindingScopeSpec* scope = validation.item_scopes;
            while (scope && (strlen(scope->name) != scope_length ||
                             strncmp(params, scope->name, scope_length)))
                scope = scope->previous;
            const size_t field_length = length - scope_length - 1;
            char field[LIST_SOURCE_MAX_FIELD_BYTES + 1];
            if (field_length > LIST_SOURCE_MAX_FIELD_BYTES) {
                validation.error = "item binding has an invalid field path";
                return;
            }
            memcpy(field, dot + 1, field_length);
            field[field_length] = '\0';
            if (!scope || !item_binding_field_valid(dot + 1, field_length) ||
                !list_source_field(scope->source, field))
                validation.error = "item binding must use its named scope";
        } else if (validation.item_scope) {
            const size_t scope_length = dot ? static_cast<size_t>(dot - params) : 0;
            const size_t field_length = dot ? length - scope_length - 1 : 0;
            char field[LIST_SOURCE_MAX_FIELD_BYTES + 1];
            if (field_length > LIST_SOURCE_MAX_FIELD_BYTES) {
                validation.error = "item binding has an invalid field path";
                return;
            }
            if (field_length) {
                memcpy(field, dot + 1, field_length);
                field[field_length] = '\0';
            }
            if (!dot || strlen(validation.item_scope) != scope_length ||
                strncmp(params, validation.item_scope, scope_length) ||
                !item_binding_field_valid(dot + 1, field_length) ||
                !list_source_field(validation.source, field))
                validation.error = "item binding must use its named scope";
        } else if (dot || !item_binding_field_valid(params, length)) {
            validation.error = "item binding has an invalid field path";
        } else if (!list_source_field(validation.source, params)) {
            validation.error = "item binding references an unknown field";
        }
    } else if (scheme_len == 4 && !strncmp(scheme, "list", 4)) {
        validation.error = "legacy list binding is not supported";
    } else if (scheme_len == 3 && !strncmp(scheme, "pad", 3)) {
        const size_t name_len = strcspn(params, ";");
        const char* alias = pad_binding_find_template(validation.bindings, validation.binding_count,
                                                      params, name_len);
        if (!alias) return;
        for (uint8_t i = 0; i < validation.pending_count; ++i)
            if (validation.pending[i] == alias) return;
        if (validation.pending_count >= PAD_MAX_BINDINGS) {
            validation.error = "pad binding context scan exceeds definition limit";
            return;
        }
        validation.pending[validation.pending_count++] = alias;
    }
}

}

BindingResolverStatus item_binding_resolve(const char* params, char* out, size_t out_len) {
    if (!params || !out || !out_len)
        return BINDING_RESOLVER_UNKNOWN;
    const size_t length = strcspn(params, ";");
    if (!item_binding_field_valid(params, length)) return BINDING_RESOLVER_UNKNOWN;
    const char* dot = static_cast<const char*>(memchr(params, '.', length));
    const char* field = dot ? dot + 1 : params;
    ItemBindingScope* scope = thread_execution_context.item_scope;
    if (dot) {
        const size_t scope_length = static_cast<size_t>(dot - params);
        while (scope && (!scope->name() || strlen(scope->name()) != scope_length ||
                         strncmp(scope->name(), params, scope_length)))
            scope = scope->previous();
    } else if (scope && scope->name()) {
        return BINDING_RESOLVER_UNAVAILABLE;
    }
    if (!scope) return BINDING_RESOLVER_UNAVAILABLE;
    JsonObjectConst item = scope->item();
    if (item.isNull() || item[field].isNull()) return BINDING_RESOLVER_UNAVAILABLE;
    return binding_value_scalar_json(item[field], out, out_len)
        ? BINDING_RESOLVER_RESOLVED : BINDING_RESOLVER_UNAVAILABLE;
}

BindingResolvedValueKind item_binding_value_kind(const char* params) {
    if (!params) return BINDING_VALUE_KIND_UNKNOWN;
    const size_t length = strcspn(params, ";");
    if (!item_binding_field_valid(params, length)) return BINDING_VALUE_KIND_UNKNOWN;
    const char* dot = static_cast<const char*>(memchr(params, '.', length));
    const char* field = dot ? dot + 1 : params;
    ItemBindingScope* scope = thread_execution_context.item_scope;
    if (dot) {
        const size_t scope_length = static_cast<size_t>(dot - params);
        while (scope && (!scope->name() || strlen(scope->name()) != scope_length ||
                         strncmp(scope->name(), params, scope_length)))
            scope = scope->previous();
    } else if (scope && scope->name()) {
        return BINDING_VALUE_KIND_UNKNOWN;
    }
    if (!scope) return BINDING_VALUE_KIND_UNKNOWN;
    JsonVariantConst value = scope->item()[field];
    if (value.is<const char*>()) return BINDING_VALUE_KIND_TEXT;
    if (!value.isNull() && !value.is<bool>() &&
        (value.is<int64_t>() || value.is<uint64_t>() || value.is<double>()))
        return BINDING_VALUE_KIND_NUMBER;
    return BINDING_VALUE_KIND_UNKNOWN;
}

const char* item_binding_validate(const char* templ, const ListSourceDescriptor* source,
                                  const PadBinding* bindings, uint8_t binding_count,
                                  const char* item_scope,
                                  const ItemBindingScopeSpec* item_scopes) {
    if (!templ) return "binding template is required";
    ItemValidation validation = {source, bindings, binding_count, item_scope, item_scopes, nullptr};
    validate_template(templ, validation);
    // Visit each reachable definition once without recursing across aliases.
    for (uint8_t i = 0; i < validation.pending_count && !validation.error; ++i)
        validate_template(validation.pending[i], validation);
    return validation.error;
}

const char* item_binding_validate_actions(JsonArrayConst actions, const ListSourceDescriptor* source,
                                          const PadBinding* bindings, uint8_t binding_count) {
    for (JsonObjectConst action : actions) {
        if (action.containsKey("type") || !action["op"].is<const char*>())
            return "legacy actions are not supported";
        for (JsonPairConst argument : action["args"].as<JsonObjectConst>()) {
            JsonObjectConst dynamic = argument.value().as<JsonObjectConst>();
            if (dynamic.isNull()) continue;
            const char* error = item_binding_validate(dynamic["$template"] | "",
                                                      source, bindings, binding_count);
            if (error) return error;
        }
    }
    return nullptr;
}

ItemBindingScope::ItemBindingScope(ListSourceSnapshot* snapshot, size_t index, const char* name)
    : snapshot_(snapshot), item_(snapshot ? snapshot->items()[index].as<JsonObjectConst>() : JsonObjectConst()),
      name_(name),
      previous_(thread_execution_context.item_scope) {
    if (snapshot_) snapshot_->retain();
    thread_execution_context.item_scope = this;
}

ItemBindingScope::ItemBindingScope(JsonObjectConst item, const char* name)
    : snapshot_(nullptr), item_(item), name_(name),
      previous_(thread_execution_context.item_scope) {
    thread_execution_context.item_scope = this;
}

ItemBindingScope::~ItemBindingScope() {
    thread_execution_context.item_scope = previous_;
    if (snapshot_) snapshot_->release();
}

JsonObjectConst ItemBindingScope::item() const {
    return item_;
}

void ItemBindingScope::end_current() {
    while (thread_execution_context.item_scope) {
        ItemBindingScope* scope = thread_execution_context.item_scope;
        thread_execution_context.item_scope = scope->previous_;
        scope->previous_ = nullptr;
    }
}

#endif
