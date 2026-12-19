#include "action_registry.h"
#include "log_manager.h"
#include "ha_assist.h"

#if HAS_HA_ASSIST
namespace {
constexpr const char* kHaAssistActionTag = "Action";

const ActionArgumentDef kHaAssistArguments[] = {
    {"listen_volume", "Listening cue volume (%)", ACTION_ARGUMENT_INTEGER, 0, HA_ASSIST_MAX_VOLUME, 0, false, nullptr, "number",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, HA_ASSIST_DEFAULT_VOLUME, true, "Off",
     "Percentage of master volume; 0 disables the listening cue. Output capped at 100%.", true},
    {"thinking_volume", "Thinking cue volume (%)", ACTION_ARGUMENT_INTEGER, 0, HA_ASSIST_MAX_VOLUME, 0, false, nullptr, "number",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, HA_ASSIST_DEFAULT_VOLUME, true, "Off",
     "Percentage of master volume; 0 disables the thinking cue. Output capped at 100%.", true},
    {"reply_volume", "Replies volume (%)", ACTION_ARGUMENT_INTEGER, 0, HA_ASSIST_MAX_VOLUME, 0, false, nullptr, "number",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, HA_ASSIST_DEFAULT_VOLUME, true, "Off",
     "Percentage of master volume; output capped at 100%. 0 disables speech. Requires MP3 playback; text replies always appear.", true},
    {"pipeline_id", "Pipeline ID", ACTION_ARGUMENT_STRING, 0, 0, HA_ASSIST_PIPELINE_ID_MAX, false, nullptr, "text",
     nullptr, 0, true, nullptr, nullptr, 0, "", 0, false, nullptr,
     "Home Assistant Assist pipeline ID, not its name. Leave empty to use the preferred pipeline. Satellite mode ignores it and uses the pipeline selected in Home Assistant.", true},
};
constexpr uint8_t kHaAssistArgumentCount = sizeof(kHaAssistArguments) / sizeof(kHaAssistArguments[0]);

#if defined(ARDUINO)
HaAssistOptions options_from(const ActionResolvedArgument* arguments) {
    HaAssistOptions options;
    options.listen_volume = static_cast<uint16_t>(arguments[0].integer);
    options.thinking_volume = static_cast<uint16_t>(arguments[1].integer);
    options.reply_volume = static_cast<uint16_t>(arguments[2].integer);
    strlcpy(options.pipeline_id, arguments[3].text, sizeof(options.pipeline_id));
    return options;
}
#endif

ActionResult dispatch_start(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
#if defined(ARDUINO)
    if (ha_assist_is_active() || ha_assist_start(options_from(arguments))) return ACTION_COMPLETE;
    LOGW(kHaAssistActionTag, "%s ha_assist: start refused", label);
#else
    (void)arguments;
    (void)label;
#endif
    return ACTION_FAILED;
}

ActionResult dispatch_cancel(const ActionResolvedArgument*, const char*, uint32_t) {
#if defined(ARDUINO)
    ha_assist_cancel();
    return ACTION_COMPLETE;
#else
    return ACTION_FAILED;
#endif
}

ActionResult dispatch_toggle(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
#if defined(ARDUINO)
    if (ha_assist_toggle(options_from(arguments))) return ACTION_COMPLETE;
    LOGW(kHaAssistActionTag, "%s ha_assist: start refused", label);
#else
    (void)arguments;
    (void)label;
#endif
    return ACTION_FAILED;
}

const ActionOperationDef kHaAssistOperations[] = {
    {"ha_assist.start", "Start conversation", kHaAssistArguments, kHaAssistArgumentCount, dispatch_start},
    {"ha_assist.cancel", "Cancel conversation", nullptr, 0, dispatch_cancel},
    {"ha_assist.toggle", "Start or cancel conversation", kHaAssistArguments, kHaAssistArgumentCount, dispatch_toggle},
};

bool ha_assist_action_available() { return true; }
void describe_ha_assist(JsonObject& action) {
    action["group"] = "Home Assistant Voice Assistant";
    action["label"] = "Home Assistant Voice Assistant";
    action["note"] = "Talk to your Home Assistant Assist pipeline. Starting while a conversation runs does nothing.";
}
DEFINE_AND_REGISTER_ACTION_TYPE(kHaAssistActionType, ACTION_TYPE_HA_ASSIST, describe_ha_assist,
    ha_assist_action_available, ACTION_EXECUTION_SYNC, true, false, kHaAssistOperations,
    sizeof(kHaAssistOperations) / sizeof(kHaAssistOperations[0]));
} // namespace
#endif // HAS_HA_ASSIST
