#include "ha_assist_binding.h"

#include "board_config.h"

#if HAS_HA_ASSIST

#include "binding_template.h"
#include "ha_assist.h"
#include "log_manager.h"
#include "utf8_fit.h"

#include <stdlib.h>
#include <string.h>

namespace {

const char* const kKeys[] = {"phase", "source", "active", "speaking", "transcript", "reply", "message"};
constexpr uint8_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

uint8_t key_count() { return kKeyCount; }
const char* key_at(uint8_t index) { return index < kKeyCount ? kKeys[index] : nullptr; }

const char* phase_name(HaAssistPhase phase) {
    switch (phase) {
        case HaAssistPhase::Idle: return "idle";
        case HaAssistPhase::Preparing: return "connecting";
        case HaAssistPhase::Listening: return "listening";
        case HaAssistPhase::Thinking: return "thinking";
        case HaAssistPhase::Answering: return "answering";
        case HaAssistPhase::Complete: return "reply";
        case HaAssistPhase::Error: return "error";
    }
    return "idle";
}

// Returns the text for a text key and whether the service shortened it.
const char* text_for(const HaAssistSnapshot& state, const char* key, bool* truncated) {
    *truncated = false;
    if (!strcmp(key, "transcript")) { *truncated = state.transcript_truncated; return state.transcript; }
    if (!strcmp(key, "reply")) { *truncated = state.response_truncated; return state.response; }
    if (!strcmp(key, "message")) return state.message;
    return nullptr;
}

BindingResolverStatus write_text(const char* text, bool truncated, char* out, size_t out_len) {
    const char* suffix = truncated ? "..." : "";
    const size_t length = strlen(text), suffix_len = strlen(suffix);
    // Checked resolution flags a value that fills the buffer, so keep one byte spare.
    const size_t capacity = out_len - 1 - (binding_template_checked_resolution_active() ? 1 : 0);
    if (length + suffix_len <= capacity) {
        memcpy(out, text, length);
        memcpy(out + length, suffix, suffix_len + 1);
        return BINDING_RESOLVER_RESOLVED;
    }
    // Actions must not run with silently shortened text; displays get a preview.
    if (binding_template_checked_resolution_active() && !binding_template_display_resolution_active())
        return BINDING_RESOLVER_OVERFLOW;
    if (capacity < 3) return BINDING_RESOLVER_OVERFLOW;
    const size_t copy = utf8_fit(text, length, capacity - 3);
    memcpy(out, text, copy);
    memcpy(out + copy, "...", 4);
    return BINDING_RESOLVER_RESOLVED;
}

BindingResolverStatus resolve(const char* params, char* out, size_t out_len) {
    if (!params) return BINDING_RESOLVER_UNKNOWN;
    if (!out || !out_len) return BINDING_RESOLVER_UNAVAILABLE;
    const HaAssistSnapshot& state = ha_assist_display_state();
    if (!strcmp(params, "phase")) {
        strlcpy(out, phase_name(state.phase), out_len);
    } else if (!strcmp(params, "source")) {
        if (state.source == HaAssistSource::None) return BINDING_RESOLVER_UNAVAILABLE;
        strlcpy(out, state.source == HaAssistSource::Announcement ? "announcement" : "conversation", out_len);
    } else if (!strcmp(params, "active")) {
        strlcpy(out, ha_assist_active(state.phase) ? "true" : "false", out_len);
    } else if (!strcmp(params, "speaking")) {
        strlcpy(out, state.playing ? "true" : "false", out_len);
    } else {
        bool truncated;
        const char* text = text_for(state, params, &truncated);
        if (!text) return BINDING_RESOLVER_UNKNOWN;
        return write_text(text, truncated, out, out_len);
    }
    return BINDING_RESOLVER_RESOLVED;
}

void collect(const char*, void*) {}

BindingResolverStatus acquire_text(const char* params, BindingTextView* out) {
    bool truncated;
    const char* text = params ? text_for(ha_assist_display_state(), params, &truncated) : nullptr;
    if (!text) return BINDING_RESOLVER_UNKNOWN;
    const size_t length = strlen(text);
    auto* copy = static_cast<char*>(malloc(length + (truncated ? 4 : 1)));
    if (!copy) return BINDING_RESOLVER_UNAVAILABLE;
    memcpy(copy, text, length);
    strcpy(copy + length, truncated ? "..." : "");
    out->text = copy;
    out->owner = copy;
    out->release = free;
    return BINDING_RESOLVER_RESOLVED;
}

const BindingParamDoc kParams[] = {{"key", "Assist state key, see below."}};

const BindingKeyDoc kKeyDocs[] = {
    {"phase", "idle, connecting, listening, thinking, answering, reply, or error", "State"},
    {"source", "conversation or announcement; unavailable when idle", "State"},
    {"active", "true while a conversation runs, from connecting through answering", "State"},
    {"speaking", "true while the spoken reply plays", "State"},
    {"transcript", "What Assist heard; empty when idle", "Text"},
    {"reply", "Assist's full reply; empty until it answers", "Text"},
    {"message", "Error or busy message; empty when there is none", "Text"},
};

const BindingExampleDoc kExamples[] = {
    {"[assist:phase]", "Current conversation phase."},
    {"[assist:reply]", "Reply text; use a Text reader to show long replies in full."},
    {"[expr:[assist:active]==\"true\"?\"#176ddd\":\"#64748b\"]", "Blue while a conversation runs."},
};

const BindingSchemeDoc kAssistDoc = {
    "Device", "Live state and text of the current Home Assistant Assist conversation.",
    BINDING_DOC_LIST(kParams), BINDING_DOC_LIST(kKeyDocs), BINDING_DOC_LIST(kExamples),
    nullptr, false, BINDING_DOC_NONE, nullptr, nullptr,
};

const BindingAuthoringKey kAuthoringKeys[] = {
    binding_authoring_text("phase", "listening"),
    binding_authoring_text("source", "conversation"),
    binding_authoring_text("active", "true"),
    binding_authoring_text("speaking", "false"),
    binding_authoring_text("transcript", "Turn on the kitchen lights"),
    binding_authoring_text("reply", "Turned on the kitchen lights."),
    binding_authoring_text("message", "Assist is busy."),
};
const BindingAuthoringSpec kAuthoring = {BINDING_DOC_LIST(kAuthoringKeys)};

} // namespace

void ha_assist_binding_init() {
    if (!binding_template_register("assist", resolve, collect,
                                   {1, 1, 1, -1, BINDING_VALIDATION_STANDARD, false, key_count, key_at,
                                    &kAssistDoc, &kAuthoring, nullptr, acquire_text}))
        LOGE("AssistBind", "Failed to register assist binding scheme");
}

#else

void ha_assist_binding_init() {}

#endif
