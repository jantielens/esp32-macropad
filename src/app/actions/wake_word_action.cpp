#include "action_registry.h"
#include "log_manager.h"
#include "wake_word.h"
#include "wake_word_config.h"

#if HAS_WAKE_WORD
namespace {
constexpr const char* kWakeWordActionTag = "Action";

const ActionArgumentDef kWakeWordArguments[] = {
    {"save", "Save as default", ACTION_ARGUMENT_BOOLEAN, 0, 0, 0, true, "[var:save]", "toggle",
     nullptr, 0, false, nullptr, nullptr, 0, nullptr, 0, true, nullptr,
     "Off applies only until the next restart; on also saves the choice as the wake word setting.", true},
};
constexpr uint8_t kWakeWordArgumentCount = sizeof(kWakeWordArguments) / sizeof(kWakeWordArguments[0]);

ActionResult apply_wake_word(bool enabled, const ActionResolvedArgument* arguments, const char* label) {
#if defined(ARDUINO)
    wake_word_set_enabled(enabled);
    if (arguments[0].integer && !wake_word_config_set_enabled(enabled)) {
        LOGW(kWakeWordActionTag, "%s wake_word: could not save the setting", label);
        return ACTION_FAILED;
    }
    return ACTION_COMPLETE;
#else
    (void)enabled;
    (void)arguments;
    (void)label;
    return ACTION_FAILED;
#endif
}

ActionResult dispatch_wake_enable(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
    return apply_wake_word(true, arguments, label);
}

ActionResult dispatch_wake_disable(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
    return apply_wake_word(false, arguments, label);
}

ActionResult dispatch_wake_toggle(const ActionResolvedArgument* arguments, const char* label, uint32_t) {
#if defined(ARDUINO)
    return apply_wake_word(!wake_word_enabled(), arguments, label);
#else
    return apply_wake_word(false, arguments, label);
#endif
}

const ActionOperationDef kWakeWordOps[] = {
    {"wake_word.enable", "Enable wake word", kWakeWordArguments, kWakeWordArgumentCount, dispatch_wake_enable},
    {"wake_word.disable", "Disable wake word", kWakeWordArguments, kWakeWordArgumentCount, dispatch_wake_disable},
    {"wake_word.toggle", "Toggle wake word", kWakeWordArguments, kWakeWordArgumentCount, dispatch_wake_toggle},
};

bool wake_word_action_available() { return true; }
void describe_wake_word(JsonObject& action) {
    action["group"] = "Home Assistant Voice Assistant";
    action["label"] = "Wake word";
    action["note"] = "Turn wake word listening on or off. Off releases the microphone for other uses.";
}
DEFINE_AND_REGISTER_ACTION_TYPE(kWakeWordActionType, ACTION_TYPE_WAKE_WORD, describe_wake_word,
    wake_word_action_available, ACTION_EXECUTION_SYNC, true, false, kWakeWordOps,
    sizeof(kWakeWordOps) / sizeof(kWakeWordOps[0]));
} // namespace
#endif // HAS_WAKE_WORD
