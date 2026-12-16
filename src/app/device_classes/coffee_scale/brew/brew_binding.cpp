#include "brew_binding.h"
#include "board_config.h"

#if HAS_DISPLAY && HAS_SCALE

#include "binding_template.h"
#include "binding_value.h"
#include "../coffee_binding_format.h"
#include "../scale_hal.h"
#include "brew_manager.h"
#include "log_manager.h"

#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#define TAG "BrewBind"

// ============================================================================
// Bounded JSON accumulation helper
// ============================================================================
// A position equal to len marks an output that did not fit.
static inline void append_snprintf(char* buf, size_t len, size_t& pos,
                                   const char* fmt, ...) {
    if (pos >= len) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + pos, len - pos, fmt, ap);
    va_end(ap);
    if (n < 0) { pos = len; return; }
    size_t avail = len - pos;
    pos += ((size_t)n < avail) ? (size_t)n : avail;
}

static void append_json_string(char* buf, size_t len, size_t& pos, const char* text) {
    append_snprintf(buf, len, pos, "\"");
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p && pos < len; ++p) {
        if (*p == '"' || *p == '\\')
            append_snprintf(buf, len, pos, "\\%c", *p);
        else if (*p < 0x20)
            append_snprintf(buf, len, pos, "\\u%04x", static_cast<unsigned>(*p));
        else
            append_snprintf(buf, len, pos, "%c", *p);
    }
    append_snprintf(buf, len, pos, "\"");
}

// ============================================================================
// Parse params: "key" or "key;format"
// ============================================================================

static void parse_brew_params(const char* params,
                              char* key, size_t key_len,
                              char* fmt, size_t fmt_len) {
    key[0] = '\0';
    fmt[0] = '\0';
    if (!params || !params[0]) return;

    const char* sep = strchr(params, ';');
    if (!sep) {
        strlcpy(key, params, key_len);
        return;
    }
    size_t klen = (size_t)(sep - params);
    if (klen >= key_len) klen = key_len - 1;
    memcpy(key, params, klen);
    key[klen] = '\0';
    strlcpy(fmt, sep + 1, fmt_len);
}

// ============================================================================
// Format helpers — reduce repetition in lookup_value()
// ============================================================================

static bool format_float(const char* fmt, const char* default_fmt,
                         float value, char* out, size_t out_len) {
    if (fmt[0]) coffee_binding_format_float(value, fmt, out, out_len);
    else snprintf(out, out_len, default_fmt, value);
    return true;
}

static bool format_uint(const char* fmt, const char* default_fmt,
                        unsigned value, char* out, size_t out_len) {
    char raw[32];
    snprintf(raw, sizeof(raw), default_fmt, value);
    binding_value_format(raw, fmt, out, out_len);
    return true;
}

// ============================================================================
// Key→value lookup
// ============================================================================

static bool lookup_value(const char* key, const char* fmt,
                         char* out, size_t out_len) {
    BrewStatusSnapshot state;
    brew_status_snapshot(state);
    if (strcmp(key, "timer_ms") == 0)
        return format_uint(fmt, "%u", (unsigned)state.timer_ms, out, out_len);
    if (strcmp(key, "stage") == 0) {
        binding_value_format(state.stage_name, fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "active") == 0) {
        binding_value_format(state.phase == BREW_ACTIVE ? "1" : "0", fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "save_status") == 0) {
        binding_value_format(brew_save_status(), fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "error") == 0) {
        binding_value_format(state.error, fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "template") == 0) {
        const char* name = state.template_name;
        binding_value_format(name[0] ? name : "Idle", fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "dose") == 0)
        return format_float(fmt, "%.1f", state.dose_weight, out, out_len);
    if (strcmp(key, "water") == 0)
        return format_float(fmt, "%.1f", state.water_weight, out, out_len);
    if (strcmp(key, "ratio") == 0) {
        float dose = state.dose_weight;
        if (dose <= 0.0f) return false;
        return format_float(fmt, "%.1f", state.water_weight / dose, out, out_len);
    }
    if (strcmp(key, "instruction") == 0) {
        const char* instr = state.instruction;
        if (!instr[0]) return false;  // empty → binding returns fallback via pipe
        // Instruction text may contain inner bindings like [brew:stage_weight_target],
        // so resolve them before returning.
        return binding_template_resolve_status(instr, out, out_len) == BINDING_RESOLVER_RESOLVED;
    }
    if (strcmp(key, "next_label") == 0) {
        binding_value_format(state.next_label, fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "advance_state") == 0) {
        binding_value_format(state.automatic ? "automatic" : "action", fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "stage_status") == 0) {
        strlcpy(out, state.stage_status, out_len);
        return out[0] != '\0';
    }
    // ---- stage_weight_* ----
    if (strcmp(key, "stage_weight_target") == 0)
        return format_float(fmt, "%.0f", state.stage_weight_target, out, out_len);
    if (strcmp(key, "stage_weight_remaining") == 0)
        return format_float(fmt, "%.0f", state.stage_weight_remaining, out, out_len);
    if (strcmp(key, "stage_weight_start") == 0)
        return format_float(fmt, "%.1f", state.stage_weight_start, out, out_len);
    if (strcmp(key, "stage_weight_added") == 0)
        return format_float(fmt, "%.1f", state.stage_weight_added, out, out_len);
    if (strcmp(key, "stage_weight_amount") == 0)
        return format_float(fmt, "%.1f", state.stage_weight_amount, out, out_len);
    if (strcmp(key, "stage_flow_guidance_active") == 0) {
        binding_value_format(state.stage_flow_guidance_active ? "1" : "0", fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "stage_transition") == 0) {
        if (state.phase != BREW_ACTIVE) return false;
        const char* transition = state.stage_transition == STAGE_AUTO_TIME ? "time" :
                                 state.stage_transition == STAGE_AUTO_WEIGHT ? "weight" : "manual";
        binding_value_format(transition, fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "stage_weight_pct") == 0) {
        float target = state.stage_weight_target;
        float pct = (target > 0.0f) ? (scale_get_weight() / target * 100.0f) : 0.0f;
        return format_float(fmt, "%.0f", pct, out, out_len);
    }
    // ---- stage_time_* ----
    if (strcmp(key, "stage_time_target") == 0)
        return format_uint(fmt, "%u", (unsigned)(state.stage_time_target_ms / 1000), out, out_len);
    if (strcmp(key, "stage_time_current") == 0)
        return format_uint(fmt, "%u", (unsigned)(state.stage_time_current_ms / 1000), out, out_len);
    if (strcmp(key, "stage_time_remaining") == 0)
        return format_uint(fmt, "%u", (unsigned)(state.stage_time_remaining_ms / 1000), out, out_len);
    if (strcmp(key, "stage_time_pct") == 0) {
        uint32_t target_ms = state.stage_time_target_ms;
        float pct = (target_ms > 0) ? ((float)state.stage_time_current_ms / (float)target_ms * 100.0f) : 0.0f;
        return format_float(fmt, "%.0f", pct, out, out_len);
    }
    // ---- stage_flow_* ----
    if (strcmp(key, "stage_flow_target") == 0)
        return format_float(fmt, "%.1f", state.stage_flow_target, out, out_len);
    if (strcmp(key, "stage_flow_pct") == 0) {
        float target = state.stage_flow_target;
        float pct = (target > 0.0f) ? (scale_get_flow_rate() / target * 100.0f) : 0.0f;
        return format_float(fmt, "%.0f", pct, out, out_len);
    }
    if (strcmp(key, "display_name") == 0) {
        const char* dn = state.display_name;
        if (!dn[0]) return false;
        binding_value_format(dn, fmt, out, out_len);
        return true;
    }
    // ---- stages_json — JSON array for indicators widget ----
    if (strcmp(key, "stages_json") == 0) {
        uint8_t count = state.stage_count;
        if (count == 0) return false;  // no template → fallback via pipe
        BrewPhase phase = state.phase;
        uint8_t cur = state.stage_index;
        // Build wrapped JSON for table widget with per-cell text colors and no header.
        // Active stage prefixed with "> ", others plain. Colors: green done, amber active, dim pending.
        size_t pos = 0;
        append_snprintf(out, out_len, pos, "{\"show_header\":false,\"columns\":[{\"key\":\"s\",\"header\":\" \"}],\"rows\":[");
        bool first = true;
        for (uint8_t i = 0; i < count && pos < out_len; i++) {
            char stage_name[24];
            if (!brew_stage_name_snapshot(state.generation, i, stage_name, sizeof(stage_name))) return false;
            if (!first) append_snprintf(out, out_len, pos, ",");
            first = false;
            const char* color;
            bool is_active = false;
            if (phase == BREW_DONE) {
                color = "#4CAF50";
            } else if (phase == BREW_ACTIVE) {
                if (i < cur) {
                    color = "#4CAF50";
                } else if (i == cur) {
                    color = "#FFB300";
                    is_active = true;
                } else {
                    color = "#555555";
                }
            } else {
                color = "#555555";
            }
            append_snprintf(out, out_len, pos, "{\"s\":{\"text\":");
            char text[sizeof(stage_name) + 2];
            snprintf(text, sizeof(text), "%s%s", is_active ? "> " : "", stage_name);
            append_json_string(out, out_len, pos, text);
            append_snprintf(out, out_len, pos, ",\"color\":\"%s\"}}", color);
        }
        append_snprintf(out, out_len, pos, "]}");
        return pos < out_len;
    }
    // ---- summary_json — JSON array for table widget ----
    if (strcmp(key, "summary_json") == 0) {
        BrewPhase phase = state.phase;
        float dose  = state.dose_weight;
        float water = state.water_weight;
        char timer_buf[16];
        snprintf(timer_buf, sizeof(timer_buf), "%u:%02u",
                 (unsigned)(state.timer_ms / 60000), (unsigned)((state.timer_ms / 1000) % 60));
        size_t pos = 0;
        append_snprintf(out, out_len, pos, "[");
        // Dose
        {
            char val[16];
            if (dose > 0.0f) snprintf(val, sizeof(val), "%.1f", dose);
            else strlcpy(val, "---", sizeof(val));
            append_snprintf(out, out_len, pos,
                "{\"label\":\"Dose\",\"value\":\"%s\",\"unit\":\"g\"}", val);
        }
        // Water
        {
            char val[16];
            if (phase == BREW_ACTIVE || phase == BREW_DONE)
                snprintf(val, sizeof(val), "%.1f", water);
            else strlcpy(val, "---", sizeof(val));
            append_snprintf(out, out_len, pos,
                ",{\"label\":\"Water\",\"value\":\"%s\",\"unit\":\"g\"}", val);
        }
        // Ratio
        {
            char val[16];
            if (dose > 0.0f && (phase == BREW_ACTIVE || phase == BREW_DONE))
                snprintf(val, sizeof(val), "1:%.1f", water / dose);
            else strlcpy(val, "---", sizeof(val));
            append_snprintf(out, out_len, pos,
                ",{\"label\":\"Ratio\",\"value\":\"%s\",\"unit\":\"\"}", val);
        }
        // Time
        {
            const char* val = (phase == BREW_ACTIVE || phase == BREW_DONE)
                              ? timer_buf : "---";
            append_snprintf(out, out_len, pos,
                ",{\"label\":\"Time\",\"value\":\"%s\",\"unit\":\"\"}", val);
        }
        // Named captures
        uint8_t cap_count = state.capture_count;
        for (uint8_t i = 0; i < cap_count; i++) {
            const BrewCapture* c = &state.captures[i];
            char val[16];
            snprintf(val, sizeof(val), "%.1f", c->value);
            append_snprintf(out, out_len, pos, ",{\"label\":");
            append_json_string(out, out_len, pos, c->label);
            append_snprintf(out, out_len, pos, ",\"value\":\"%s\",\"unit\":", val);
            append_json_string(out, out_len, pos, c->unit);
            append_snprintf(out, out_len, pos, "}");
        }
        append_snprintf(out, out_len, pos, "]");
        return pos < out_len;
    }
    return false;
}

// ============================================================================
// Scheme resolver
// ============================================================================

static BindingResolverStatus brew_binding_resolve(const char* params, char* out, size_t out_len) {
    char key[32];
    char fmt[32];
    parse_brew_params(params, key, sizeof(key), fmt, sizeof(fmt));

    if (!key[0]) {
        strlcpy(out, "ERR:no key", out_len);
        return BINDING_RESOLVER_UNAVAILABLE;
    }

    if (!lookup_value(key, fmt, out, out_len)) {
        strlcpy(out, "ERR:bad key", out_len);
        return BINDING_RESOLVER_UNAVAILABLE;
    }
    return BINDING_RESOLVER_RESOLVED;
}

static const char* const kBrewBindingKeys[] = {
    "timer_ms", "stage", "active", "save_status", "error", "template", "dose", "water", "ratio",
    "instruction", "next_label", "advance_state", "stage_status", "stage_weight_target",
    "stage_weight_remaining", "stage_weight_pct", "stage_time_target",
    "stage_time_current", "stage_time_remaining", "stage_time_pct", "stage_flow_target",
    "stage_flow_pct", "display_name", "stages_json", "summary_json",
    "stage_weight_start", "stage_weight_added", "stage_weight_amount",
    "stage_flow_guidance_active", "stage_transition",
};

static uint8_t brew_binding_key_count() {
    return sizeof(kBrewBindingKeys) / sizeof(kBrewBindingKeys[0]);
}

static const char* brew_binding_key_at(uint8_t index) {
    return index < brew_binding_key_count() ? kBrewBindingKeys[index] : nullptr;
}

static const BindingParamDoc kBrewParams[] = {
    {"key", "Brew key, see below."},
    {"format", "printf format such as %.1f."},
};

static const BindingKeyDoc kBrewKeyDocs[] = {
    {"timer_ms", "Elapsed brew time in milliseconds", "Live"},
    {"active", "1 while a brew runs, else 0", "Live"},
    {"save_status", "Report save status: none, pending, or failed", "Summary"},
    {"error", "Last brew error, or empty when no error is reported", "Live"},
    {"stage", "Current stage name", "Stage"},
    {"stage_status", "Active-stage progress; unavailable when there is no progress to report", "Stage"},
    {"instruction", "Template guidance; unavailable when empty, Brew complete. by default when done", "Stage"},
    {"next_label", "Advance button label; Stop when a tap stops an automatic stage", "Stage"},
    {"advance_state", "action when the advance button acts; automatic when a tap has no effect", "Stage"},
    {"stage_weight_target", "Stage weight target, grams", "Stage"},
    {"stage_weight_remaining", "Grams left in this stage", "Stage"},
    {"stage_weight_pct", "Stage weight progress %", "Stage"},
    {"stage_weight_start", "Planned cumulative weight interval start, grams; 0 without an active stage", "Stage"},
    {"stage_weight_added", "Nonnegative grams above the planned interval start; 0 without a weight target", "Stage"},
    {"stage_weight_amount", "Target minus planned interval start, grams; 0 without a weight target", "Stage"},
    {"stage_flow_guidance_active", "1 while the current stage recommends its flow target, else 0", "Stage"},
    {"stage_transition", "manual, weight, or time; unavailable without an active stage", "Stage"},
    {"stage_time_target", "Stage time target, seconds", "Stage"},
    {"stage_time_current", "Time spent in this stage, seconds", "Stage"},
    {"stage_time_remaining", "Seconds left in this stage", "Stage"},
    {"stage_time_pct", "Stage time progress %", "Stage"},
    {"stage_flow_target", "Stage flow target, g/s", "Stage"},
    {"stage_flow_pct", "Flow relative to target %", "Stage"},
    {"dose", "Dose weight, grams", "Summary"},
    {"water", "Water weight, grams", "Summary"},
    {"ratio", "Water-to-dose ratio; unavailable without a dose", "Summary"},
    {"stages_json", "Stage table for the Table widget", "Summary"},
    {"summary_json", "Brew summary for the Table widget", "Summary"},
    {"template", "Active template name, or Idle", "Templates"},
    {"display_name", "Screen title of the active template", "Templates"},
};

static const BindingExampleDoc kBrewExamples[] = {
    {"[brew:stage_weight_remaining;%.0f]", "Grams remaining to the stage target."},
    {"[expr:duration([brew:timer_ms],\"ms\")]", "Brew time as minutes and seconds."},
    {"[brew:stages_json]", "Exact single token for a Table widget."},
    {"[brew:error]", "Brew error text; empty when no error is reported."},
    {"[brew:instruction|]", "Template guidance; leave the label blank when no instruction is available."},
    {"[brew:stage_status|]", "Stage progress; leave the label blank when there is nothing to report."},
};

static const BindingSchemeDoc kBrewDoc = {
    "Coffee scale", "Guided brew state: weight, flow, timer, and stage progress.",
    BINDING_DOC_LIST(kBrewParams), BINDING_DOC_LIST(kBrewKeyDocs), BINDING_DOC_LIST(kBrewExamples),
    nullptr, false, BINDING_DOC_NONE, nullptr, nullptr,
};
static const BindingAuthoringKey kBrewAuthoringKeys[] = {
    binding_authoring_integer("timer_ms", "ms", "135000"),
    binding_authoring_text("stage", "Pour"),
    binding_authoring_integer("active", "", "1"),
    binding_authoring_text("save_status", "none"),
    binding_authoring_text("error", "Tare request rejected"),
    binding_authoring_text("template", "v60"),
    binding_authoring_number("dose", "g", "18.0"),
    binding_authoring_number("water", "g", "250.5"),
    binding_authoring_number("ratio", "", "13.9"),
    binding_authoring_text("instruction", "Pour to 300 g"),
    binding_authoring_text("next_label", "Next stage"),
    binding_authoring_text("advance_state", "action"),
    binding_authoring_text("stage_status", "50 g to pour"),
    binding_authoring_number("stage_weight_target", "g", "300"),
    binding_authoring_number("stage_weight_remaining", "g", "50"),
    binding_authoring_number("stage_weight_pct", "%", "84"),
    binding_authoring_number("stage_weight_start", "g", "50"),
    binding_authoring_number("stage_weight_added", "g", "20"),
    binding_authoring_number("stage_weight_amount", "g", "100"),
    binding_authoring_integer("stage_flow_guidance_active", "", "1"),
    binding_authoring_text("stage_transition", "time"),
    binding_authoring_integer("stage_time_target", "s", "60", "%u"),
    binding_authoring_integer("stage_time_current", "s", "45", "%u"),
    binding_authoring_integer("stage_time_remaining", "s", "15", "%u"),
    binding_authoring_number("stage_time_pct", "%", "75"),
    binding_authoring_number("stage_flow_target", "g/s", "5.0"),
    binding_authoring_number("stage_flow_pct", "%", "84"),
    binding_authoring_text("display_name", "Morning pour over"),
    binding_authoring_text("stages_json", "{\"show_header\":false,\"columns\":[{\"key\":\"s\"}],\"rows\":[{\"s\":\"Pour\"}]}"),
    binding_authoring_text("summary_json", "[{\"label\":\"Dose\",\"value\":\"18.0\",\"unit\":\"g\"}]"),
};
static const BindingAuthoringSpec kBrewAuthoring = {BINDING_DOC_LIST(kBrewAuthoringKeys)};

// ============================================================================
// Init
// ============================================================================

void brew_binding_init() {
    if (!binding_template_register("brew", brew_binding_resolve, nullptr,
                                   {1, 2, 1, 1, BINDING_VALIDATION_STANDARD, false,
                                    brew_binding_key_count, brew_binding_key_at, &kBrewDoc,
                                    &kBrewAuthoring})) {
        LOGE(TAG, "Failed to register brew binding scheme");
    }
}

#else // !HAS_DISPLAY || !HAS_SCALE

void brew_binding_init() {}

#endif
