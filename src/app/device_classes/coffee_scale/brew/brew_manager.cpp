#include "brew_manager.h"

#if HAS_SCALE

#include "brew_log.h"
#include "brew_templates.h"
#include "brew_template_dsl.h"
#include "../scale_hal.h"
#include "log_manager.h"
#include "ota_activity.h"

#if HAS_AUDIO
#include "audio.h"
#endif

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define TAG "Brew"

// ============================================================================
// State
// ============================================================================

static BrewPhase            s_phase         = BREW_IDLE;
static const BrewTemplate*  s_template      = nullptr;
// Survives brew_reset() so [brew:next_label] shows the correct start_label
// while Idle (before the first or next brew starts).
static const BrewTemplate*  s_last_template = nullptr;
struct BrewOwnedTemplate {
    BrewTemplate tmpl;
    BrewStage stages[BREW_DSL_MAX_STAGES];
};
static BrewOwnedTemplate* s_owned_templates[2] = {};
static uint8_t s_owned_template_index = 0;
static uint8_t              s_stage_index   = 0;   // index into s_template->stages
static bool                 s_timer_running = false;
// brew_start() requests an asynchronous tare.  Do not interpret the previous
// weight as a first pour until the scale sensor reports that tare is complete.
static bool                 s_waiting_for_tare = false;
static uint32_t             s_brew_tare_operation = 0;
static uint32_t             s_start_ms      = 0;   // millis() when timer started
static uint32_t             s_elapsed_ms    = 0;   // frozen elapsed when stopped
static float                s_dose_weight   = 0.0f;

// Per-stage entry time for STAGE_AUTO_TIME
static uint32_t             s_stage_enter_ms = 0;

// Countdown beep: precomputed trigger time and one-shot guard
static uint32_t             s_countdown_trigger_ms = 0;  // elapsed-in-stage trigger point
static bool                 s_countdown_fired      = false;
static bool                 s_countdown_done_fired = false;  // fire-once for countdown_done_beep

// Weight proximity cue: counts how many cues have fired this stage
static uint8_t              s_weight_cue_count     = 0;
static bool                 s_weight_done_fired    = false;  // fire-once for weight_done_beep

// Series recording (PSRAM)
static BrewSample* s_series         = nullptr;
static uint16_t    s_series_count   = 0;
static uint32_t    s_last_sample_ms = 0;

// Guards the series buffer pointer/count against the only cross-task reader
// (the MCP web task via brew_series_copy/brew_markers_copy). record_sample()
// and the deferred free both run on the main loop, so they never race each
// other; the spinlock only serializes those mutations against an off-loop copy.
static portMUX_TYPE s_series_mux = portMUX_INITIALIZER_UNLOCKED;

// Markers
static BrewMarker  s_markers[BREW_MARKER_MAX];
static uint8_t     s_marker_count  = 0;

// Named captures
static BrewCapture s_captures[BREW_CAPTURE_MAX];
static uint8_t     s_capture_count = 0;

// Save on the main Arduino task's internal-RAM stack, after storage admission.
static bool  s_save_pending = false;
static float s_save_weight  = 0.0f;

enum class BrewCommandType : uint8_t {
    None, Start, Next, Advance, Stop, Reset, Select, RetrySave, DiscardSave
};

struct BrewCommand {
    BrewCommandType type;
    char name[24];
};

struct BrewPendingReport {
    BrewTemplate tmpl;
    BrewStage stages[BREW_DSL_MAX_STAGES];
    BrewSample* series;
    uint16_t sample_count;
    BrewMarker markers[BREW_MARKER_MAX];
    uint8_t marker_count;
    BrewCapture captures[BREW_CAPTURE_MAX];
    uint8_t capture_count;
    uint32_t elapsed_ms;
    float weight;
    float dose;
};

enum class BrewSaveState : uint8_t { None, Pending, Failed };
static portMUX_TYPE s_brew_command_mux = portMUX_INITIALIZER_UNLOCKED;
static BrewCommand s_brew_command = {};
static bool s_brew_command_active = false;
static BrewSaveState s_brew_save_state = BrewSaveState::None;
static BrewPendingReport* s_brew_report = nullptr;
static portMUX_TYPE s_brew_status_mux = portMUX_INITIALIZER_UNLOCKED;
static BrewStatusSnapshot s_brew_status = {};
static char s_brew_stage_names[BREW_DSL_MAX_STAGES][24] = {};
static char s_brew_error[80] = {};
static void publish_brew_status();

void brew_status_snapshot(BrewStatusSnapshot& out) {
    portENTER_CRITICAL(&s_brew_status_mux);
    out = s_brew_status;
    portEXIT_CRITICAL(&s_brew_status_mux);
}

bool brew_stage_name_snapshot(uint32_t generation, uint8_t index, char* out, size_t out_len) {
    if (!out || !out_len) return false;
    portENTER_CRITICAL(&s_brew_status_mux);
    const bool valid = generation == s_brew_status.generation && index < s_brew_status.stage_count;
    if (valid) strlcpy(out, s_brew_stage_names[index], out_len);
    portEXIT_CRITICAL(&s_brew_status_mux);
    return valid;
}

static bool submit_brew_command(BrewCommandType type, const char* name = nullptr) {
    if (name && strlen(name) >= sizeof(s_brew_command.name)) return false;
    BrewCommand command = {};
    command.type = type;
    if (name) strlcpy(command.name, name, sizeof(command.name));
    portENTER_CRITICAL(&s_brew_command_mux);
    const bool save_command = type == BrewCommandType::RetrySave || type == BrewCommandType::DiscardSave;
    const bool admitted = !s_brew_command_active && s_brew_command.type == BrewCommandType::None &&
        (save_command ? s_brew_save_state == BrewSaveState::Failed
                      : s_brew_save_state != BrewSaveState::Failed);
    if (admitted) s_brew_command = command;
    portEXIT_CRITICAL(&s_brew_command_mux);
    return admitted;
}

static void set_brew_save_state(BrewSaveState state) {
    portENTER_CRITICAL(&s_brew_command_mux);
    s_brew_save_state = state;
    portEXIT_CRITICAL(&s_brew_command_mux);
}

const char* brew_save_status() {
    portENTER_CRITICAL(&s_brew_command_mux);
    const BrewSaveState state = s_brew_save_state;
    portEXIT_CRITICAL(&s_brew_command_mux);
    return state == BrewSaveState::Pending ? "pending" :
           state == BrewSaveState::Failed ? "failed" : "none";
}

static void brew_start_owner(const char* template_name);
static void brew_next_owner();
static void brew_advance_owner(const char* template_name);
static void brew_stop_owner(bool exit_stage = false);
static void brew_reset_owner();
static void brew_hint_template_owner(const char* template_name);
static void brew_free_series();

static const BrewTemplate* copy_template_for_brew(const char* name) {
    const uint8_t next = s_owned_template_index ^ 1;
    BrewOwnedTemplate* owned = s_owned_templates[next];
    if (!owned) {
        LOGE(TAG, "Cannot select template: snapshot memory unavailable");
        strlcpy(s_brew_error, "Template snapshot memory unavailable", sizeof(s_brew_error));
        return nullptr;
    }
    BrewTemplateCopyResult result = brew_template_copy(name, owned->tmpl, owned->stages,
                                                        BREW_DSL_MAX_STAGES);
    if (result != BrewTemplateCopyResult::Ok) {
        LOGE(TAG, "Cannot select template '%s' (copy error %u)", name,
             static_cast<unsigned>(result));
        strlcpy(s_brew_error, "Template snapshot unavailable", sizeof(s_brew_error));
        return nullptr;
    }
    s_owned_template_index = next;
    return &owned->tmpl;
}

bool brew_start(const char* name) { return submit_brew_command(BrewCommandType::Start, name); }
bool brew_next() { return submit_brew_command(BrewCommandType::Next); }
bool brew_advance(const char* name) { return submit_brew_command(BrewCommandType::Advance, name); }
bool brew_stop() { return submit_brew_command(BrewCommandType::Stop); }
bool brew_reset() { return submit_brew_command(BrewCommandType::Reset); }
bool brew_hint_template(const char* name) {
    return name && name[0] && submit_brew_command(BrewCommandType::Select, name);
}
bool brew_retry_save() { return submit_brew_command(BrewCommandType::RetrySave); }
bool brew_discard_save() { return submit_brew_command(BrewCommandType::DiscardSave); }

// ============================================================================
// Side effect dispatcher (bitmask)
// ============================================================================

static void emit_marker(const char* label, uint16_t sample_idx) {
    if (s_marker_count >= BREW_MARKER_MAX) return;
    // Write the marker fields BEFORE advancing the count, all under the series
    // spinlock, so an off-loop reader (brew_markers_copy) never sees an
    // incremented count pointing at a half-written entry.
    portENTER_CRITICAL(&s_series_mux);
    BrewMarker& m = s_markers[s_marker_count];
    m.sample_index = sample_idx;
    strlcpy(m.label, label, sizeof(m.label));
    s_marker_count++;
    portEXIT_CRITICAL(&s_series_mux);
    LOGD(TAG, "Marker[%u]: t=%u '%s'", (unsigned)(s_marker_count - 1),
         (unsigned)sample_idx, label);
}

static void emit_capture(const BrewStage* stage) {
    if (s_capture_count >= BREW_CAPTURE_MAX) return;
    if (!stage->capture_key[0]) return;  // no key configured
    BrewCapture& c = s_captures[s_capture_count++];
    strlcpy(c.key, stage->capture_key, sizeof(c.key));
    strlcpy(c.label, stage->capture_label, sizeof(c.label));
    strlcpy(c.unit, stage->capture_unit, sizeof(c.unit));
    c.value = scale_get_weight();
    LOGI(TAG, "Capture[%u]: %s=%.1f %s", (unsigned)(s_capture_count - 1),
         c.key, c.value, c.unit);
}

static void dispatch_effects(BrewEffects effects, const BrewStage* stage) {
    if (effects == EFFECT_NONE) return;
    if (effects & EFFECT_TARE) {
        if (!s_waiting_for_tare) {
            if (!scale_request_tare_no_persist(&s_brew_tare_operation)) {
                s_brew_tare_operation = 0;
                strlcpy(s_brew_error, "Tare request rejected", sizeof(s_brew_error));
                LOGE(TAG, "Effect tare rejected");
            }
            s_waiting_for_tare = true;
        }
    }
    if (effects & EFFECT_CAPTURE_DOSE) {
        s_dose_weight = scale_get_weight();
        LOGI(TAG, "Effect: capture_dose=%.1f g", s_dose_weight);
    }
    if (effects & EFFECT_CAPTURE_WEIGHT) {
        emit_capture(stage);
    }
    if (effects & EFFECT_MARKER) {
        if (s_timer_running) {
            emit_marker(stage->name, s_series_count);
        }
    }
#if HAS_AUDIO
    if (effects & EFFECT_BEEP) {
        const char* pattern = (stage && stage->beep_pattern[0]) ? stage->beep_pattern : nullptr;
        audio_beep(pattern, 0);
        LOGD(TAG, "Effect: beep%s%s", pattern ? " pattern=" : "", pattern ? pattern : "");
    }
#endif
}

// ============================================================================
// Internal helpers
// ============================================================================

static const BrewStage* current_stage() {
    if (!s_template || s_stage_index >= s_template->stage_count) return nullptr;
    return &s_template->stages[s_stage_index];
}

static bool ensure_series_buffer() {
    if (!s_series) {
        BrewSample* series = (BrewSample*)heap_caps_malloc(
            BREW_SERIES_MAX_SAMPLES * sizeof(BrewSample),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!series) {
            LOGE(TAG, "PSRAM alloc failed for series buffer");
            strlcpy(s_brew_error, "Brew series allocation failed", sizeof(s_brew_error));
            return false;
        } else {
            portENTER_CRITICAL(&s_series_mux);
            s_series = series;
            portEXIT_CRITICAL(&s_series_mux);
        }
    }
    return true;
}

static void enter_stage(uint8_t index) {
    s_stage_index = index;
    const BrewStage* stage = current_stage();
    if (!stage) return;
    s_stage_enter_ms = millis();
    LOGI(TAG, "Enter stage[%u] '%s'", (unsigned)index, stage->name);

    // Precompute countdown beep trigger for auto_time stages
    s_countdown_fired = false;
    s_countdown_done_fired = false;
    s_countdown_trigger_ms = 0;
    s_weight_cue_count = 0;
    s_weight_done_fired = false;
#if HAS_AUDIO
    if (stage->type == STAGE_AUTO_TIME && stage->target_time_ms > 0
        && stage->countdown_beep[0]) {
        uint32_t pattern_dur = brew_dsl_beep_duration_ms(stage->countdown_beep);
        if (pattern_dur > 0 && pattern_dur < stage->target_time_ms) {
            s_countdown_trigger_ms = stage->target_time_ms - pattern_dur;
            LOGD(TAG, "Countdown beep at %lu ms (pattern %lu ms)",
                 (unsigned long)s_countdown_trigger_ms, (unsigned long)pattern_dur);
        }
    }
#endif

    // Auto-emit marker on stage transitions while timer is running,
    // unless the stage already has an explicit MARKER effect in on_enter
    // (which would create a duplicate).
    if (s_timer_running && !(stage->on_enter & EFFECT_MARKER)) {
        emit_marker(stage->name, s_series_count);
    }

    // A stage can request a new tare after brew_start(), such as when the
    // brewer is assembled before an auto-weight pour stage. Suppress first-
    // pour detection until this tare completes, not only the initial tare.
    dispatch_effects(stage->on_enter, stage);
}

static void record_sample() {
    if (!s_series || s_series_count >= BREW_SERIES_MAX_SAMPLES) return;
    // Read the sensor values OUTSIDE the lock (cached getters), then write the
    // sample fields BEFORE advancing the count, all under the series spinlock,
    // so an off-loop reader (brew_series_copy) never sees an incremented count
    // pointing at a half-written sample.
    const float w = scale_get_weight_ema();  // smooth weight for brew data (no dead-band staircase)
    const float f = scale_get_flow_rate();
    portENTER_CRITICAL(&s_series_mux);
    s_series[s_series_count].weight = w;
    s_series[s_series_count].flow   = f;
    s_series_count++;
    portEXIT_CRITICAL(&s_series_mux);
}

// ============================================================================
// Control API
// ============================================================================

static void brew_start_owner(const char* template_name) {
    char name[24];
    strlcpy(name, template_name && template_name[0] ? template_name :
            s_last_template ? s_last_template->name : "free_pour", sizeof(name));
    BrewTemplateSummary summary;
    if (strcmp(name, "free_pour") && !brew_template_summary_find(name, summary))
        strlcpy(name, "free_pour", sizeof(name));
    const BrewTemplate* tpl = copy_template_for_brew(name);
    if (!tpl) {
        LOGE(TAG, "brew_start: no templates registered");
        return;
    }
    s_brew_error[0] = '\0';
    uint32_t tare_id = 0;
    if (!scale_request_tare_no_persist(&tare_id)) {
        s_owned_template_index ^= 1;
        strlcpy(s_brew_error, "Tare request rejected", sizeof(s_brew_error));
        LOGE(TAG, "Cannot start: tare request rejected");
        return;
    }

    // Reset any previous brew
    brew_free_series();
    s_elapsed_ms     = 0;
    s_start_ms       = 0;
    s_timer_running  = false;
    s_waiting_for_tare = true;
    s_brew_tare_operation = tare_id;
    s_dose_weight    = 0.0f;
    s_last_sample_ms = 0;
    s_stage_enter_ms = 0;
    portENTER_CRITICAL(&s_series_mux);
    s_marker_count = 0;
    portEXIT_CRITICAL(&s_series_mux);
    s_capture_count  = 0;

    s_template      = tpl;
    s_last_template = tpl;  // remember for [brew:next_label] while idle
    s_stage_index   = 0;
    s_phase         = BREW_ACTIVE;

    LOGI(TAG, "Start: template='%s', taring scale", tpl->name);
    enter_stage(0);
}

static void brew_next_owner() {
    if (s_phase != BREW_ACTIVE) return;
    const BrewStage* stage = current_stage();
    if (!stage || stage->type != STAGE_MANUAL) return;

    LOGT(TAG, "Next: leaving stage[%u] '%s'", (unsigned)s_stage_index, stage->name);
    uint8_t next_index = s_stage_index + 1;
    if (next_index >= s_template->stage_count) {
        // No more stages — treat as stop
        brew_stop_owner(true);
        return;
    }
    dispatch_effects(stage->on_exit, stage);
    enter_stage(next_index);
}

static void brew_stop_owner(bool exit_stage) {
    if (s_phase != BREW_ACTIVE) return;

    if (s_timer_running) {
        if (s_brew_report) {
            LOGE(TAG, "Cannot stop: previous brew report is pending");
            strlcpy(s_brew_error, "Previous brew report is pending", sizeof(s_brew_error));
            return;
        }
        auto* report = static_cast<BrewPendingReport*>(heap_caps_malloc(
            sizeof(BrewPendingReport), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!report) {
            LOGE(TAG, "Cannot stop: report allocation failed");
            strlcpy(s_brew_error, "Brew report allocation failed", sizeof(s_brew_error));
            return;
        }
        if (!s_template || s_template->stage_count > BREW_DSL_MAX_STAGES) {
            heap_caps_free(report);
            LOGE(TAG, "Cannot stop: invalid template");
            strlcpy(s_brew_error, "Invalid brew template", sizeof(s_brew_error));
            return;
        }
        if (exit_stage) dispatch_effects(current_stage()->on_exit, current_stage());
        s_elapsed_ms = millis() - s_start_ms;
        LOGI(TAG, "Stop: elapsed=%lu ms, weight=%.1f g",
             (unsigned long)s_elapsed_ms, scale_get_weight());
        s_save_weight  = scale_get_weight();
        report->tmpl = *s_template;
        memcpy(report->stages, s_template->stages,
               s_template->stage_count * sizeof(BrewStage));
        report->tmpl.stages = report->stages;
        report->tmpl.is_dynamic = false;
        report->series = s_series;
        report->sample_count = s_series_count;
        memcpy(report->markers, s_markers, s_marker_count * sizeof(BrewMarker));
        report->marker_count = s_marker_count;
        memcpy(report->captures, s_captures, s_capture_count * sizeof(BrewCapture));
        report->capture_count = s_capture_count;
        report->elapsed_ms = s_elapsed_ms;
        report->weight = s_save_weight;
        report->dose = s_dose_weight;
        portENTER_CRITICAL(&s_series_mux);
        s_series = nullptr;
        s_series_count = 0;
        portEXIT_CRITICAL(&s_series_mux);
        s_brew_report = report;
        s_save_pending = true;
        set_brew_save_state(BrewSaveState::Pending);
    } else {
        if (exit_stage) dispatch_effects(current_stage()->on_exit, current_stage());
        LOGI(TAG, "Stop: no timer running (cancelled before pour)");
        brew_free_series();
    }

    s_timer_running = false;
    s_phase         = BREW_DONE;
}

static void brew_reset_owner() {
    s_phase          = BREW_IDLE;
    s_template       = nullptr;
    s_stage_index    = 0;
    s_elapsed_ms     = 0;
    s_start_ms       = 0;
    s_timer_running  = false;
    s_waiting_for_tare = false;
    s_brew_tare_operation = 0;
    s_dose_weight    = 0.0f;
    s_stage_enter_ms = 0;
    portENTER_CRITICAL(&s_series_mux);
    s_marker_count = 0;
    portEXIT_CRITICAL(&s_series_mux);
    s_capture_count  = 0;
    brew_free_series();
    LOGI(TAG, "Reset");
}

static void brew_advance_owner(const char* template_name) {
    if (s_phase == BREW_IDLE) {
        brew_start_owner(template_name);
        return;
    }
    if (s_phase == BREW_DONE) {
        // Restart the same template seamlessly
        const char* tpl = s_template ? s_template->name : template_name;
        brew_reset_owner();
        brew_start_owner(tpl);
        return;
    }
    if (s_phase == BREW_ACTIVE) {
        const BrewStage* stage = current_stage();
        if (!stage) return;
        if (stage->type == STAGE_MANUAL) {
            brew_next_owner();
        } else if (s_timer_running) {
            // Timer running — treat tap as stop
            brew_stop_owner();
        }
        // AUTO_WEIGHT / AUTO_TIME: no-op on tap; auto-advances
    }
}

// ============================================================================
// Tick — called every sensor poll cycle
// ============================================================================

void brew_tick() {
    struct ActiveBrewTick {
        ~ActiveBrewTick() {
            publish_brew_status();
            portENTER_CRITICAL(&s_brew_command_mux);
            s_brew_command_active = false;
            portEXIT_CRITICAL(&s_brew_command_mux);
        }
    } active_tick;
    BrewCommand command;
    portENTER_CRITICAL(&s_brew_command_mux);
    s_brew_command_active = true;
    command = s_brew_command;
    s_brew_command = {};
    portEXIT_CRITICAL(&s_brew_command_mux);

    if (command.type != BrewCommandType::None) s_brew_error[0] = '\0';
    switch (command.type) {
        case BrewCommandType::Start: brew_start_owner(command.name); break;
        case BrewCommandType::Next: brew_next_owner(); break;
        case BrewCommandType::Advance: brew_advance_owner(command.name); break;
        case BrewCommandType::Stop: brew_stop_owner(); break;
        case BrewCommandType::Reset: brew_reset_owner(); break;
        case BrewCommandType::Select: brew_hint_template_owner(command.name); break;
        case BrewCommandType::RetrySave:
            if (s_brew_report) {
                s_save_pending = true;
                set_brew_save_state(BrewSaveState::Pending);
            }
            break;
        case BrewCommandType::DiscardSave:
            if (s_brew_report) {
                heap_caps_free(s_brew_report->series);
                heap_caps_free(s_brew_report);
                s_brew_report = nullptr;
            }
            s_save_pending = false;
            set_brew_save_state(BrewSaveState::None);
            break;
        case BrewCommandType::None: break;
    }

    // Deferred save — runs on main task (internal RAM stack, flash-safe).
    if (s_save_pending && s_brew_report && !ota_activity_is_active()) {
        s_save_pending = false;
        BrewPendingReport* report = s_brew_report;
        bool deferred = false;
        const uint16_t saved_id = brew_log_save(report->elapsed_ms, report->weight,
                                                &report->tmpl, report->dose,
                                                report->series, report->sample_count,
                                                report->markers, report->marker_count,
                                                report->captures, report->capture_count, &deferred);
        if (saved_id) {
            heap_caps_free(report->series);
            heap_caps_free(s_brew_report);
            s_brew_report = nullptr;
            set_brew_save_state(BrewSaveState::None);
            LOGT(TAG, "Brew saved to storage: %u", (unsigned)saved_id);
        } else if (deferred) {
            s_save_pending = true;
        } else {
            set_brew_save_state(BrewSaveState::Failed);
            strlcpy(s_brew_error, "Brew save failed; retry or discard", sizeof(s_brew_error));
            LOGE(TAG, "Failed to save brew; report retained for retry or discard");
        }
    }

    if (s_phase != BREW_ACTIVE) return;

    if (s_waiting_for_tare) {
        ScaleOperationStatus tare_status;
        if (!scale_operation_status(s_brew_tare_operation, tare_status)) {
            strlcpy(s_brew_error, "Tare operation unavailable", sizeof(s_brew_error));
            return;
        }
        if (tare_status.state == ScaleOperationState::Failed) {
            strlcpy(s_brew_error, tare_status.error ? tare_status.error : "Tare failed", sizeof(s_brew_error));
            return;
        }
        if (tare_status.state != ScaleOperationState::Succeeded) return;
        s_waiting_for_tare = false;
        s_brew_tare_operation = 0;
        s_brew_error[0] = '\0';
        LOGI(TAG, "Tare complete; waiting for first pour");
    }

    const BrewStage* stage = current_stage();
    if (!stage) return;

    // --- AUTO_WEIGHT: detect first pour and start timer ---
    if (stage->type == STAGE_AUTO_WEIGHT) {
        float w = scale_get_weight();
        if (!s_timer_running && w >= stage->auto_threshold) {
            if (!ensure_series_buffer()) return;
            if (!strcmp(s_brew_error, "Brew series allocation failed")) s_brew_error[0] = '\0';
            // First pour detected — start timer and recording
            s_start_ms       = millis();
            s_last_sample_ms = s_start_ms;
            s_timer_running  = true;
            portENTER_CRITICAL(&s_series_mux);
            s_series_count = 0;
            portEXIT_CRITICAL(&s_series_mux);

            LOGI(TAG, "Auto-start: weight=%.1f g", w);

            // Advance to next stage (before first sample so markers
            // from on_enter effects land at index 0)
            uint8_t next_index = s_stage_index + 1;
            if (next_index < s_template->stage_count) {
                enter_stage(next_index);
                stage = current_stage();  // refresh after advance
            }

            record_sample();  // first sample at t=0
        }
    }

    // --- AUTO_TIME: advance after duration elapsed ---
    if (stage && stage->type == STAGE_AUTO_TIME && stage->target_time_ms > 0) {
        uint32_t elapsed_in_stage = millis() - s_stage_enter_ms;

#if HAS_AUDIO
        // Fire countdown beep pattern aligned to end at stage expiry
        if (!s_countdown_fired && s_countdown_trigger_ms > 0
            && elapsed_in_stage >= s_countdown_trigger_ms) {
            s_countdown_fired = true;
            audio_beep(stage->countdown_beep, 0);
            LOGD(TAG, "Countdown beep fired at %lu ms", (unsigned long)elapsed_in_stage);
        }
#endif

        if (elapsed_in_stage >= stage->target_time_ms) {
            LOGI(TAG, "Auto-time: %lu ms elapsed in '%s'",
                 (unsigned long)elapsed_in_stage, stage->name);
#if HAS_AUDIO
            if (!s_countdown_done_fired && stage->countdown_done_beep[0]) {
                s_countdown_done_fired = true;
                audio_beep(stage->countdown_done_beep, 0);
                LOGD(TAG, "Countdown done beep fired");
            }
#endif
            uint8_t next_index = s_stage_index + 1;
            if (next_index < s_template->stage_count) {
                dispatch_effects(stage->on_exit, stage);
                enter_stage(next_index);
            } else {
                brew_stop_owner(true);
            }
            // Return immediately — the local `stage` pointer is now stale.
            // Without this, weight cue/done checks below would run against
            // the OLD stage's target_weight, spuriously firing and poisoning
            // s_weight_done_fired for the new stage.
            return;
        }
    }

    // --- 1 Hz sampling: record on ALL stages once timer is running ---
    if (s_timer_running) {
        uint32_t now = millis();
        if (now - s_last_sample_ms >= 1000) {
            s_last_sample_ms += 1000;
            record_sample();
        }
    }

#if HAS_AUDIO
    // --- Weight proximity cue ---
    if (stage && stage->weight_cue_g > 0.0f && stage->target_weight > 0.0f
        && s_weight_cue_count < stage->weight_cue_times) {
        float next_threshold_g = stage->weight_cue_g * (stage->weight_cue_times - s_weight_cue_count);
        float remaining = stage->target_weight - scale_get_weight();
        if (remaining <= next_threshold_g && remaining > 0.0f) {
            s_weight_cue_count++;
            const char* pattern = stage->weight_cue_beep[0] ? stage->weight_cue_beep : nullptr;
            audio_beep(pattern, 0);
            LOGD(TAG, "Weight cue %u/%u at %.1f g remaining",
                 (unsigned)s_weight_cue_count, (unsigned)stage->weight_cue_times, remaining);
        }
    }
    // --- Weight done beep: fire once when weight reaches target ---
    if (stage && stage->weight_done_beep[0] && stage->target_weight > 0.0f
        && !s_weight_done_fired) {
        float w = scale_get_weight();
        if (w >= stage->target_weight) {
            s_weight_done_fired = true;
            audio_beep(stage->weight_done_beep, 0);
            LOGD(TAG, "Weight done beep at %.1f g (target %.1f)", w, stage->target_weight);
        }
    }
#endif
}

// ============================================================================
// Query API
// ============================================================================

static BrewPhase brew_get_phase() {
    return s_phase;
}

static const char* brew_get_stage_name() {
    if (s_phase == BREW_IDLE) return "Idle";
    if (s_phase == BREW_DONE) return "Done";
    const BrewStage* stage = current_stage();
    return stage ? stage->name : "?";
}

static uint32_t brew_get_timer_ms() {
    if (s_timer_running)       return millis() - s_start_ms;
    if (s_phase == BREW_DONE)  return s_elapsed_ms;
    return 0;
}

static const char* brew_get_template_name() {
    if (s_template) return s_template->name;
    if (s_last_template) return s_last_template->name;
    return "";
}

static float brew_get_dose_weight() {
    return s_dose_weight;
}

static float brew_get_water_weight() {
    if (s_phase == BREW_DONE)   return s_save_weight;
    if (s_timer_running)        return scale_get_weight();
    return 0.0f;
}

static float brew_get_stage_weight_target() {
    if (s_phase != BREW_ACTIVE) return 0.0f;
    const BrewStage* stage = current_stage();
    return stage ? stage->target_weight : 0.0f;
}

static float brew_get_stage_weight_remaining() {
    float t = brew_get_stage_weight_target();
    if (t <= 0.0f) return 0.0f;
    float diff = t - scale_get_weight();
    return diff > 0.0f ? diff : 0.0f;
}

static float brew_get_stage_flow_target() {
    if (s_phase != BREW_ACTIVE) return 0.0f;
    const BrewStage* stage = current_stage();
    return stage ? stage->target_flow_rate : 0.0f;
}

static uint32_t brew_get_stage_time_target_ms() {
    if (s_phase != BREW_ACTIVE) return 0;
    const BrewStage* stage = current_stage();
    if (!stage || stage->target_time_ms == 0) return 0;
    return stage->target_time_ms;
}

static uint32_t brew_get_stage_time_remaining_ms() {
    if (s_phase != BREW_ACTIVE) return 0;
    const BrewStage* stage = current_stage();
    if (!stage || stage->target_time_ms == 0) return 0;
    uint32_t elapsed = millis() - s_stage_enter_ms;
    if (elapsed >= stage->target_time_ms) return 0;
    return stage->target_time_ms - elapsed;
}

static uint32_t brew_get_stage_time_current_ms() {
    if (s_phase != BREW_ACTIVE || s_stage_enter_ms == 0) return 0;
    const BrewStage* stage = current_stage();
    if (!stage || stage->target_time_ms == 0) return 0;
    return millis() - s_stage_enter_ms;
}

static const char* brew_get_display_name() {
    const BrewTemplate* t = s_template ? s_template : s_last_template;
    if (!t) return "";
    if (t->display_name[0]) return t->display_name;
    return t->name;  // fallback to machine name
}

static uint8_t brew_get_stage_count() {
    const BrewTemplate* t = s_template ? s_template : s_last_template;
    return t ? t->stage_count : 0;
}

static uint8_t brew_get_stage_index() {
    return (s_phase == BREW_ACTIVE) ? s_stage_index : 0;
}

static const BrewStage* brew_get_stage(uint8_t index) {
    const BrewTemplate* t = s_template ? s_template : s_last_template;
    if (!t || index >= t->stage_count) return nullptr;
    return &t->stages[index];
}

static const char* brew_get_instruction() {
    const BrewTemplate* t = s_template ? s_template : s_last_template;
    if (s_phase == BREW_IDLE) {
        return (t && t->idle_instruction[0]) ? t->idle_instruction : "";
    }
    if (s_phase == BREW_DONE) {
        return (t && t->done_instruction[0]) ? t->done_instruction : "Brew complete.";
    }
    const BrewStage* stage = current_stage();
    return (stage && stage->instruction[0]) ? stage->instruction : "";
}

static const char* brew_get_next_label() {
    // In IDLE/DONE use the last known template for the label so the button
    // retains the selected template's shared Start label between brews.
    const BrewTemplate* t = s_template ? s_template : s_last_template;
    if (!t) return "Start";
    if (s_phase == BREW_IDLE) return t->start_label[0] ? t->start_label : "Start";
    if (s_phase == BREW_DONE) return t->done_label[0]  ? t->done_label  : "Start";
    const BrewStage* stage = current_stage();
    if (stage && stage->type != STAGE_MANUAL && s_timer_running) return "Stop";
    return (stage && stage->next_label[0]) ? stage->next_label : "Next";
}

static const char* brew_get_advance_state() {
    if (s_phase != BREW_ACTIVE) return "action";
    const BrewStage* stage = current_stage();
    return (stage && stage->type != STAGE_MANUAL && !s_timer_running) ? "automatic" : "action";
}

static void brew_format_stage_status(char* out, size_t out_len) {
    if (!out || out_len == 0) return;
    out[0] = '\0';

    if (s_phase != BREW_ACTIVE) return;

    const BrewStage* stage = current_stage();
    if (!stage) return;
    if (stage->type == STAGE_AUTO_WEIGHT) {
        strlcpy(out, "Waiting for pour", out_len);
        return;
    }

    const float target = stage->target_weight;
    const float remaining = brew_get_stage_weight_remaining();
    const uint32_t remaining_ms = brew_get_stage_time_remaining_ms();
    const unsigned remaining_s = (unsigned)((remaining_ms + 999) / 1000);
    if (stage->type == STAGE_AUTO_TIME) {
        if (target > 0.0f && remaining > 0.0f) {
            snprintf(out, out_len, "%.0f g to pour - %u s", remaining, remaining_s);
        } else if (target > 0.0f) {
            snprintf(out, out_len, "Waiting - %u s", remaining_s);
        } else {
            snprintf(out, out_len, "%u s remaining", remaining_s);
        }
        return;
    }
    if (target > 0.0f && remaining > 0.0f) {
        snprintf(out, out_len, "%.0f g to pour", remaining);
    }
}

static void brew_hint_template_owner(const char* template_name) {
    if (!template_name || !template_name[0]) return;
    const BrewTemplate* tpl = copy_template_for_brew(template_name);
    if (!tpl) return;
    if (s_phase != BREW_IDLE) brew_reset_owner();  // reset any active/done brew
    s_last_template = tpl;
}

// ============================================================================
// Series access
// ============================================================================

static void brew_free_series() {
    portENTER_CRITICAL(&s_series_mux);
    BrewSample* to_free = s_series;
    s_series = nullptr;
    s_series_count = 0;
    portEXIT_CRITICAL(&s_series_mux);
    if (to_free) heap_caps_free(to_free);
}

#if HAS_MCP
uint16_t brew_series_copy(BrewSample* dst, uint16_t dst_max) {
    if (!dst || dst_max == 0) return 0;
    uint16_t n = 0;
    // The memcpy below is O(samples): up to BREW_SERIES_MAX_SAMPLES *
    // sizeof(BrewSample) (~4.8 KB) is copied with interrupts disabled
    // (portENTER_CRITICAL). Acceptable for the rare on-demand MCP read, but keep
    // this in mind before widening the buffer — a chunked/pinned copy would be
    // needed to bound the interrupts-off duration if samples grow much larger.
    portENTER_CRITICAL(&s_series_mux);
    if (s_series && s_series_count) {
        n = (s_series_count < dst_max) ? s_series_count : dst_max;
        memcpy(dst, s_series, (size_t)n * sizeof(BrewSample));
    }
    portEXIT_CRITICAL(&s_series_mux);
    return n;
}

uint8_t brew_markers_copy(BrewMarker* dst, uint8_t dst_max) {
    if (!dst || dst_max == 0) return 0;
    uint8_t n = 0;
    portENTER_CRITICAL(&s_series_mux);
    n = (s_marker_count < dst_max) ? s_marker_count : dst_max;
    if (n) memcpy(dst, s_markers, (size_t)n * sizeof(BrewMarker));
    portEXIT_CRITICAL(&s_series_mux);
    return n;
}
#endif // HAS_MCP

static void publish_brew_status() {
    static BrewStatusSnapshot next;
    static char names[BREW_DSL_MAX_STAGES][24];
    next = {};
    next.phase = brew_get_phase();
    strlcpy(next.template_name, brew_get_template_name(), sizeof(next.template_name));
    strlcpy(next.display_name, brew_get_display_name(), sizeof(next.display_name));
    strlcpy(next.stage_name, brew_get_stage_name(), sizeof(next.stage_name));
    strlcpy(next.error, s_brew_error, sizeof(next.error));
    strlcpy(next.instruction, brew_get_instruction(), sizeof(next.instruction));
    strlcpy(next.next_label, brew_get_next_label(), sizeof(next.next_label));
    brew_format_stage_status(next.stage_status, sizeof(next.stage_status));
    next.automatic = strcmp(brew_get_advance_state(), "automatic") == 0;
    next.stage_index = brew_get_stage_index();
    next.stage_count = brew_get_stage_count();
    next.capture_count = s_capture_count;
    memcpy(next.captures, s_captures, s_capture_count * sizeof(BrewCapture));
    next.timer_ms = brew_get_timer_ms();
    next.stage_time_target_ms = brew_get_stage_time_target_ms();
    next.stage_time_remaining_ms = brew_get_stage_time_remaining_ms();
    next.stage_time_current_ms = brew_get_stage_time_current_ms();
    next.dose_weight = brew_get_dose_weight();
    next.water_weight = brew_get_water_weight();
    next.stage_weight_target = brew_get_stage_weight_target();
    next.stage_weight_remaining = brew_get_stage_weight_remaining();
    next.stage_flow_target = brew_get_stage_flow_target();
    if (next.phase == BREW_ACTIVE) {
        const BrewStage* stage = current_stage();
        if (stage) {
            next.stage_transition = stage->type;
            next.stage_weight_start = stage->weight_progress_start;
            if (next.stage_weight_target > next.stage_weight_start) {
                next.stage_weight_added = fmaxf(0.0f, scale_get_weight() - next.stage_weight_start);
                next.stage_weight_amount = next.stage_weight_target - next.stage_weight_start;
            }
            next.stage_flow_guidance_active = !s_waiting_for_tare && next.stage_flow_target > 0.0f &&
                (stage->flow_guidance == FLOW_GUIDANCE_STAGE || next.stage_weight_remaining > 0.0f);
        }
    }
    for (uint8_t i = 0; i < next.stage_count && i < BREW_DSL_MAX_STAGES; ++i) {
        const BrewStage* stage = brew_get_stage(i);
        strlcpy(names[i], stage ? stage->name : "", sizeof(names[i]));
    }
    portENTER_CRITICAL(&s_brew_status_mux);
    next.generation = s_brew_status.generation;
    if (next.stage_count != s_brew_status.stage_count ||
        memcmp(s_brew_stage_names, names, sizeof(s_brew_stage_names)) != 0)
        ++next.generation;
    s_brew_status = next;
    memcpy(s_brew_stage_names, names, sizeof(s_brew_stage_names));
    portEXIT_CRITICAL(&s_brew_status_mux);
}

// ============================================================================
// Init
// ============================================================================

void brew_manager_init() {
    s_phase         = BREW_IDLE;
    s_template      = nullptr;
    s_stage_index   = 0;
    s_elapsed_ms    = 0;
    s_start_ms      = 0;
    s_timer_running = false;
    s_waiting_for_tare = false;
    s_brew_tare_operation = 0;
    s_dose_weight   = 0.0f;
    s_series        = nullptr;
    s_series_count  = 0;
    s_stage_enter_ms = 0;
    s_marker_count  = 0;
    s_capture_count = 0;
    s_brew_command = {};
    s_brew_command_active = false;
    s_brew_save_state = BrewSaveState::None;
    s_brew_report = nullptr;
    s_save_pending = false;
    for (auto& owned : s_owned_templates) {
        if (!owned) {
            owned = static_cast<BrewOwnedTemplate*>(heap_caps_malloc(
                sizeof(BrewOwnedTemplate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!owned) LOGE(TAG, "Cannot allocate brew template snapshot");
        }
        publish_brew_status();
    }
    LOGI(TAG, "Init");
}

#endif // HAS_SCALE

