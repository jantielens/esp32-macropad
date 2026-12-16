#include "action_registry.h"
#include "log_manager.h"
#if defined(ARDUINO)
#include "ha_assist.h"
#endif

#if HAS_HA_ASSIST
namespace {
constexpr const char* kHaAssistActionTag = "Action";

const ActionArgumentDef kHaAssistArguments[] = {
    {"speak", "Speak reply", ACTION_ARGUMENT_BOOLEAN, 0, 1, 0, false, nullptr, "checkbox",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, 0, true, nullptr,
     "Play Home Assistant's spoken MP3 reply.", true},
    {"listen_sound", "Listening sound", ACTION_ARGUMENT_BOOLEAN, 0, 1, 0, false, nullptr, "checkbox",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, 1, true, nullptr,
     "Play a cue when the microphone opens.", true},
    {"thinking_sound", "Thinking sound", ACTION_ARGUMENT_BOOLEAN, 0, 1, 0, false, nullptr, "checkbox",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, 1, true, nullptr,
     "Play a cue when listening ends.", true},
};
constexpr uint8_t kHaAssistArgumentCount = sizeof(kHaAssistArguments) / sizeof(kHaAssistArguments[0]);

#if defined(ARDUINO)
HaAssistOptions options_from(const ActionResolvedArgument* arguments) {
    HaAssistOptions options;
    options.speak = arguments[0].integer != 0;
    options.listen_sound = arguments[1].integer != 0;
    options.thinking_sound = arguments[2].integer != 0;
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
