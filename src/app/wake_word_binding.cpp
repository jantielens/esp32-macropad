#include "wake_word_binding.h"

#include "board_config.h"

#if HAS_WAKE_WORD

#include "binding_template.h"
#include "log_manager.h"
#include "wake_word.h"

#include <stdio.h>
#include <string.h>

namespace {

const char* const kKeys[] = {"state", "enabled", "detections", "last_detection", "load"};
constexpr uint8_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

uint8_t key_count() { return kKeyCount; }
const char* key_at(uint8_t index) { return index < kKeyCount ? kKeys[index] : nullptr; }

BindingResolverStatus resolve(const char* params, char* out, size_t out_len) {
    if (!params) return BINDING_RESOLVER_UNKNOWN;
    if (!out || !out_len) return BINDING_RESOLVER_UNAVAILABLE;
    const WakeWordStatus status = wake_word_status();
    if (!strcmp(params, "state")) {
        strlcpy(out, status.state, out_len);
    } else if (!strcmp(params, "enabled")) {
        strlcpy(out, status.enabled ? "true" : "false", out_len);
    } else if (!strcmp(params, "detections")) {
        snprintf(out, out_len, "%u", (unsigned)status.detections);
    } else if (!strcmp(params, "last_detection")) {
        if (status.detections) snprintf(out, out_len, "%u", (unsigned)(status.last_detection_age_ms / 1000));
        else out[0] = '\0';
    } else if (!strcmp(params, "load")) {
        snprintf(out, out_len, "%u", (unsigned)status.load_percent);
    } else {
        return BINDING_RESOLVER_UNKNOWN;
    }
    return BINDING_RESOLVER_RESOLVED;
}

void collect(const char*, void*) {}

const BindingParamDoc kParams[] = {{"key", "Wake word state key, see below."}};

const BindingKeyDoc kKeyDocs[] = {
    {"state", "disabled, listening, paused (Assist or an update is running), microphone busy, or error", "State"},
    {"enabled", "true while wake word is switched on, false when off", "State"},
    {"detections", "Wake words heard since boot", "Count"},
    {"last_detection", "Seconds since the last detection; empty before the first", "Seconds"},
    {"load", "Detector CPU use as a percentage of real time", "Percent"},
};

const BindingExampleDoc kExamples[] = {
    {"[wakeword:state]", "Current wake word state."},
    {"[expr:[wakeword:enabled]==\"true\"?\"#176ddd\":\"#64748b\"]", "Blue while wake word is on."},
};

const BindingSchemeDoc kWakeWordDoc = {
    "Device", "Live state of on-device wake word detection.",
    BINDING_DOC_LIST(kParams), BINDING_DOC_LIST(kKeyDocs), BINDING_DOC_LIST(kExamples),
    nullptr, false, BINDING_DOC_NONE, nullptr, nullptr,
};

const BindingAuthoringKey kAuthoringKeys[] = {
    binding_authoring_text("state", "listening"),
    binding_authoring_text("enabled", "true"),
    binding_authoring_integer("detections", "", "3"),
    binding_authoring_integer("last_detection", "s", "42"),
    binding_authoring_integer("load", "%", "15"),
};
const BindingAuthoringSpec kAuthoring = {BINDING_DOC_LIST(kAuthoringKeys)};

} // namespace

void wake_word_binding_init() {
    if (!binding_template_register("wakeword", resolve, collect,
                                   {1, 1, 1, -1, BINDING_VALIDATION_STANDARD, false, key_count, key_at,
                                    &kWakeWordDoc, &kAuthoring, nullptr, nullptr}))
        LOGE("WakeWordBind", "Failed to register wakeword binding scheme");
}

#else

void wake_word_binding_init() {}

#endif
