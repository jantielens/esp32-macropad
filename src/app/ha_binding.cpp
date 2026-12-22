#include "board_config.h"
#include "ha_binding.h"

#if HAS_HOME_ASSISTANT && HAS_DISPLAY
#include "ha_live.h"
#include "binding_template.h"
#include "binding_value.h"
#include "pad_binding.h"
#include "expr_binding.h"
#include "log_manager.h"
#include <string.h>

struct HaEntityVisitor {
    void (*visitor)(const char*, void*);
    void* context;
};

static void collect_source(const char* source, void* context);

bool ha_live_valid_entity(const char* entity) {
    if (!entity || !entity[0] || strlen(entity) >= HA_LIVE_ENTITY_BYTES) return false;
    const char* dot = strchr(entity, '.');
    if (!dot || dot == entity || !dot[1] || strchr(dot + 1, '.')) return false;
    for (const char* p = entity; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.'))
            return false;
    return true;
}

static void collect_token(const char* scheme, size_t length, const char* params, void* context) {
    auto& collector = *static_cast<HaEntityVisitor*>(context);
    if (length == 2 && !strncmp(scheme, "ha", length)) {
        const size_t size = strcspn(params, ";");
        if (size >= HA_LIVE_ENTITY_BYTES) {
            LOGW("HABind", "HA entity ID exceeds limit");
            return;
        }
        char entity[HA_LIVE_ENTITY_BYTES];
        memcpy(entity, params, size);
        entity[size] = '\0';
        collector.visitor(entity, collector.context);
    } else if (length == 3 && !strncmp(scheme, "pad", length)) {
        pad_binding_visit_dependencies(params, collect_source, context);
    } else if (length == 4 && !strncmp(scheme, "expr", length)) {
        expr_binding_visit_dependencies(params, collect_source, context);
    }
}

static void collect_source(const char* source, void* context) {
    if (!binding_template_visit_top_level_tokens(source, collect_token, context))
        LOGW("HABind", "Dependency collection stopped at token scan limit");
}

void ha_binding_collect_entities(const char* templ,
                                 void (*visitor)(const char*, void*), void* context) {
    if (!templ || !visitor) return;
    HaEntityVisitor collector{visitor, context};
    collect_source(templ, &collector);
}

static BindingResolverStatus ha_resolve(const char* params, char* out, size_t size) {
    char entity[HA_LIVE_ENTITY_BYTES], path[128], format[64];
    if (!binding_value_parse_params(params, entity, sizeof(entity), path, sizeof(path),
                                    format, sizeof(format)))
        return BINDING_RESOLVER_UNKNOWN;
    char value[BINDING_TEMPLATE_MAX_LEN];
    switch (ha_live_read(entity, path, value, sizeof(value))) {
    case HaLiveRead::Invalid: return BINDING_RESOLVER_UNKNOWN;
    case HaLiveRead::Overflow:
        return binding_template_display_resolution_active() ? BINDING_RESOLVER_OVERFLOW
                                                            : BINDING_RESOLVER_UNAVAILABLE;
    case HaLiveRead::Unavailable: return BINDING_RESOLVER_UNAVAILABLE;
    case HaLiveRead::Ok: break;
    }
    binding_value_format(value, format, out, size);
    return BINDING_RESOLVER_RESOLVED;
}

static const char* ha_binding_status() {
    HaLiveStatus status{};
    ha_live_status(status);
    return status.connected ? nullptr : status.last_error[0] ? status.last_error : status.state;
}

#define HA_PATH_DOC "Empty, . or state for the state; attributes.<name> for one top-level attribute."
#define HA_SUMMARY "Live Home Assistant states and attributes through the ESPHome connection."
#define HA_NOTES "Values arrive as text; boolean attributes read on/off and lists are not addressable. " \
                 "Unknown, unavailable, or missing values use the fallback."
static const BindingParamDoc params[] = {
    {"entity", "Home Assistant entity ID, such as sensor.solar_power."},
    {"path", HA_PATH_DOC},
    {"format", "printf format such as %.1f, %d, or %s; units may be included."},
};
static const BindingExampleDoc examples[] = {
    {"[ha:sensor.solar_power]", "Live entity state from Home Assistant."},
    {"[ha:sensor.solar_power;;%.2f kW]", "Format a numeric state."},
    {"[ha:light.kitchen;attributes.brightness;%d]", "Read an entity attribute."},
    {"[ha:sensor.solar_power|Offline]", "Fallback while disconnected or unavailable."},
};
static const BindingSchemeDoc kHaDoc = {
    "Data", HA_SUMMARY,
    BINDING_DOC_LIST(params), BINDING_DOC_NONE, BINDING_DOC_LIST(examples),
    nullptr, false, BINDING_DOC_NONE,
    HA_NOTES,
    ha_binding_status,
};

void ha_binding_init() {
    if (!binding_template_register("ha", ha_resolve,
            {1, 3, 2, 2, BINDING_VALIDATION_STANDARD, true, nullptr, nullptr, &kHaDoc}))
        LOGE("HABind", "HA scheme registration failed");
}
#else
void ha_binding_init() {}
void ha_binding_collect_entities(const char*, void (*)(const char*, void*), void*) {}

#endif
