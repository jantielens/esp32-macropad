#include "action_registry.h"
#include "action_validate.h"
#include "ha_events.h"
#include "log_manager.h"
#if defined(ARDUINO)
#include "ha_native.h"
#if HAS_PSRAM
#include "bounded_psram_json_allocator.h"
#endif
#endif
#include <math.h>

#if HAS_HOME_ASSISTANT && (HAS_DISPLAY || HAS_BUTTON)
namespace {
const char* validate_ha_event_name(const char* name) {
    return name && name[0] && strlen(name) <= HA_EVENT_NAME_MAX ? nullptr
        : "event name must contain 1 to 63 bytes";
}

const char* validate_ha_event_data(const char* data) {
    if (!data || !data[0]) return nullptr;
    if (strlen(data) > HA_EVENT_DATA_MAX || !action_json_object_valid(data))
        return "event data must be a JSON object of at most 127 bytes";
#if defined(ARDUINO) && HAS_PSRAM
    BoundedPsramJsonAllocator allocator(HA_EVENT_JSON_BUDGET);
    JsonDocument document(&allocator);
#else
    JsonDocument document;
#endif
    if (deserializeJson(document, data)) return "could not parse event data";
    for (JsonPairConst pair : document.as<JsonObjectConst>()) {
        const char* key = pair.key().c_str();
        if (!key || !key[0] || strlen(key) != pair.key().size())
            return "event data keys must be nonempty and contain no NUL bytes";
        if (!strcmp(key, "event_name") || !strcmp(key, "source_id") || !strcmp(key, "device_id"))
            return "event data contains a reserved key";
        const JsonVariantConst value = pair.value();
        if (value.isNull() || value.is<JsonArrayConst>() || value.is<JsonObjectConst>())
            return "event data values must be strings, numbers, or booleans";
        if (value.is<const char*>() && strlen(value.as<const char*>()) != value.as<JsonString>().size())
            return "event data strings must not contain NUL bytes";
        if (!value.is<const char*>() && !value.is<bool>() && !isfinite(value.as<double>()))
            return "event data numbers must be finite";
    }
    return nullptr;
}

const char* const kHaEventLabels[] = {
    "Event 01", "Event 02", "Event 03", "Event 04", "Event 05",
    "Event 06", "Event 07", "Event 08", "Event 09", "Event 10",
    "Event 11", "Event 12", "Event 13", "Event 14", "Event 15",
    "Event 16", "Event 17", "Event 18", "Event 19", "Event 20"
};
const ActionArgumentDef kHaEventArguments[] = {
    {"event_name", "Event name", ACTION_ARGUMENT_STRING, 0, 0, HA_EVENT_NAME_MAX, true,
     "door_opened", "text", nullptr, 0, false, validate_ha_event_name},
    {"data_json", "Event data (JSON object)", ACTION_ARGUMENT_STRING, 0, 0, HA_EVENT_DATA_MAX, true,
     "{}", "json_object", nullptr, 0, true, validate_ha_event_data, nullptr, 0, "", 0, false,
     nullptr, "Optional flat JSON object. Dynamic values are substituted as text.", true},
};
const ActionArgumentDef kHaEntityEventArguments[] = {
    {"event", "Event", ACTION_ARGUMENT_ENUM, 0, 0, 8, true,
     "event_01", "select", ha_event_types(), HA_EVENT_TYPE_COUNT, false, nullptr, kHaEventLabels},
};

ActionResult dispatch_ha_event(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
#if defined(ARDUINO)
    if (ha_native_enqueue_event(false, arguments[0].text, arguments[1].text)) return ACTION_COMPLETE;
#else
    (void)arguments;
#endif
    LOGW("Action", "%s Home Assistant event could not be queued", label);
    return ACTION_FAILED;
}

ActionResult dispatch_ha_entity_event(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
    bool valid = false;
    for (size_t i = 0; i < HA_EVENT_TYPE_COUNT; ++i)
        if (!strcmp(arguments[0].text, ha_event_types()[i])) valid = true;
    if (!valid) {
        LOGW("Action", "%s Home Assistant event entity: unknown event", label);
        return ACTION_FAILED;
    }
#if defined(ARDUINO)
    if (ha_native_enqueue_event(true, arguments[0].text, "")) return ACTION_COMPLETE;
#endif
    LOGW("Action", "%s Home Assistant event entity could not be queued", label);
    return ACTION_FAILED;
}

const ActionOperationDef kHaEventOperations[] = {
    {"ha.event.send", "Send Home Assistant event", kHaEventArguments, 2, dispatch_ha_event},
    {"ha.event_entity.trigger", "Trigger Home Assistant event entity", kHaEntityEventArguments, 1,
     dispatch_ha_entity_event},
};
void describe_ha_event(JsonObject& action) {
    action["group"] = "Connectivity";
    action["label"] = "Home Assistant event";
    action["note"] = "Events are best-effort and are not replayed after disconnection or OTA.";
}
DEFINE_AND_REGISTER_ACTION_TYPE(kHaEventActionType, ACTION_TYPE_HA_EVENT, describe_ha_event, nullptr,
    ACTION_EXECUTION_SYNC, false, false, kHaEventOperations,
    sizeof(kHaEventOperations) / sizeof(kHaEventOperations[0]));
} // namespace
#endif
