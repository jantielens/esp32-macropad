#pragma once

#include "board_config.h"

#if HAS_SCALE

#include <stdint.h>
#include <stddef.h>

// ============================================================================
// Brew Manager — template-driven state machine with auto-start timer
// ============================================================================
// The main loop owns the state machine and copies its selected template.
//
// Meta-phases:
//   BREW_IDLE   — no template loaded
//   BREW_ACTIVE — template running; the status snapshot contains the current
//                 stage name (e.g. "Dosing", "Ready", "Brewing")
//   BREW_DONE   — brew finished and timer frozen; saving may still fail
//
// Stage types control how a stage advances:
//   STAGE_MANUAL      — user calls brew_next() to advance
//   STAGE_AUTO_WEIGHT — auto-advances when weight ≥ auto_threshold
//   STAGE_AUTO_TIME   — auto-advances when target_time_ms is reached
//
// Side effects (on_enter / on_exit) are bitmasks — multiple effects can fire
// on a single transition.  Effects are serializable as strings for future
// config-driven templates.
//
// Recording: the series buffer is allocated when the brew timer starts
// (first pour detected on any AUTO_WEIGHT stage).  From that point onward,
// 1 Hz weight+flow samples are captured regardless of stage type.  A marker
// is emitted automatically whenever a stage transition occurs while the timer
// is running.

// ---- Stage behaviour ----

enum BrewStageType : uint8_t {
    STAGE_MANUAL      = 0,
    STAGE_AUTO_WEIGHT = 1,
    STAGE_AUTO_TIME   = 2,  // auto-advance when target_time_ms is reached
};

enum BrewFlowGuidance : uint8_t {
    FLOW_GUIDANCE_STAGE = 0,
    FLOW_GUIDANCE_UNTIL_WEIGHT_TARGET = 1,
};

// Side-effect bitmask flags — combine with bitwise OR.
// Example: EFFECT_TARE | EFFECT_BEEP
#define EFFECT_NONE            0x00
#define EFFECT_TARE            0x01  // tare the scale
#define EFFECT_CAPTURE_DOSE    0x02  // capture weight → built-in "dose" slot (legacy)
#define EFFECT_BEEP            0x04  // play a short audio cue
#define EFFECT_CAPTURE_WEIGHT  0x08  // capture weight → named capture slot (uses capture_key/label/unit)
#define EFFECT_MARKER          0x10  // emit a named marker into the series timeline

typedef uint8_t BrewEffects;  // bitmask of EFFECT_* flags

// Maximum named capture slots per brew
#define BREW_CAPTURE_MAX   8
// Maximum markers per brew
#define BREW_MARKER_MAX    16

struct BrewCapture {
    char  key[16];    // field key in brew log, e.g. "bloom_water"
    char  label[24];  // display label, e.g. "Bloom Water"
    char  unit[8];    // unit string, e.g. "g"
    float value;
};

struct BrewMarker {
    uint16_t sample_index;  // index into series (seconds since timer start)
    char     label[24];     // marker label, e.g. "Bloom wait"
};

struct BrewStage {
    char           name[24];         // display name shown via [brew:stage]
    char           instruction[128]; // user-facing guidance shown via [brew:instruction]
    char           next_label[48];   // label for the advance button on this stage
    BrewStageType  type;
    BrewEffects    on_enter;         // bitmask fired when entering stage
    BrewEffects    on_exit;          // bitmask fired when leaving stage
    float          auto_threshold;   // g above tare; used by AUTO_WEIGHT
    float          target_weight;    // guidance target weight for this stage (0 = none)
    float          target_flow_rate; // guidance flow rate target g/s (0 = none)
    // Intended duration for any stage. STAGE_AUTO_TIME advances at this target;
    // other stage types expose it as advisory progress only.
    uint32_t       target_time_ms;
    // Custom beep pattern (audio DSL, e.g. "600:40 40 600:40"); empty = default beep
    char           beep_pattern[48];
    // Countdown beep pattern (audio DSL) played before auto_time stage ends;
    // pattern duration is calculated and aligned to end exactly at stage expiry.
    char           countdown_beep[48];
    // Countdown done beep — played once when auto_time countdown reaches zero.
    char           countdown_done_beep[48];
    // Weight proximity cue: beep when within weight_cue_g of target_weight.
    // weight_cue_times > 1 fires evenly-spaced cues at N×g, (N-1)×g, … 1×g.
    float          weight_cue_g;     // gram interval (0 = disabled)
    uint8_t        weight_cue_times; // number of cues (default 1)
    char           weight_cue_beep[48]; // beep pattern DSL (empty = default beep)
    // Weight done beep — played once when weight >= target_weight.
    char           weight_done_beep[48];
    // Fields used when EFFECT_CAPTURE_WEIGHT is set (in on_enter or on_exit):
    char           capture_key[16];  // key for named capture, e.g. "bloom_water"
    char           capture_label[24];// display label, e.g. "Bloom Water"
    char           capture_unit[8];  // unit string, e.g. "g"
    float          weight_progress_start = 0.0f; // planned cumulative interval start, not entry weight
    BrewFlowGuidance flow_guidance = FLOW_GUIDANCE_STAGE;
};

struct BrewTemplate {
    char             name[24];        // machine name: "v60", "rao_v60"
    char             display_name[48];// human-friendly name for UI
    char             description[128];// template description / help text
    char             start_label[48]; // advance button label when Idle (before starting)
    char             done_label[48];  // advance button label when Done (restart prompt)
    char             idle_instruction[128]; // guidance shown through [brew:instruction] in Idle
    char             done_instruction[128]; // guidance shown through [brew:instruction] in Done
    const BrewStage* stages;
    uint8_t          stage_count;
    bool             is_dynamic;      // true = heap-allocated; freed on brew_reset/unregister
};

// ---- Meta-phase ----

enum BrewPhase : uint8_t {
    BREW_IDLE   = 0,
    BREW_ACTIVE = 1,   // template running; stage index tracks position
    BREW_DONE   = 2,   // brew finished (timer frozen)
};

// Maximum series samples (1 Hz recording, 600 = 10 minutes)
#define BREW_SERIES_MAX_SAMPLES  600

// One time-series sample (weight + flow at a given second)
struct BrewSample {
    float weight;
    float flow;
};

struct BrewStatusSnapshot {
    BrewPhase phase;
    uint32_t generation;
    char template_name[24];
    char display_name[48];
    char stage_name[24];
    char instruction[128];
    char next_label[48];
    char stage_status[64];
    char error[80];
    bool automatic;
    uint8_t stage_index;
    uint8_t stage_count;
    uint8_t capture_count;
    BrewCapture captures[BREW_CAPTURE_MAX];
    uint32_t timer_ms;
    uint32_t stage_time_target_ms;
    uint32_t stage_time_remaining_ms;
    uint32_t stage_time_current_ms;
    float dose_weight;
    float water_weight;
    float stage_weight_target;
    float stage_weight_remaining;
    float stage_flow_target;
    float stage_weight_start;
    float stage_weight_added;
    float stage_weight_amount;
    bool stage_flow_guidance_active;
    BrewStageType stage_transition;
};

// Copies the published owner-task state; no returned value borrows domain storage.
void brew_status_snapshot(BrewStatusSnapshot& out);
bool brew_stage_name_snapshot(uint32_t generation, uint8_t index, char* out, size_t out_len);

// ---- Control API (called from action_dispatch) ----

// Commands return true when admitted, not when executed. Only one command can
// be queued at a time; failed reports must be retried or discarded first.
// Start with the named or last selected template (default "free_pour").
bool brew_start(const char* template_name = nullptr);

// Advance the current MANUAL stage: fires on_exit, moves to next stage,
// fires on_enter. No-op if the current stage is not MANUAL or brew is not
// ACTIVE.
bool brew_next();

// Smart single-button advance — does the right thing at every state:
//   Idle   → brew_start(template_name)
//   Manual → brew_next()
//   Timer running → brew_stop()
//   Auto-weight / Auto-time → no-op (auto-advances)
//   Done   → brew_reset() + brew_start(same template)
bool brew_advance(const char* template_name = nullptr);

// Freeze timer, enter DONE. No-op if not ACTIVE.
bool brew_stop();

// Clear all state, enter IDLE. Safe to call from any state.
bool brew_reset();

// ---- Tick (called from sensor loop or main loop) ----

// Advance state machine. Must be called periodically (each sensor poll).
void brew_tick();

// Pre-prime the idle label so [brew:next_label] shows the template's
// start_label before the first tap. Call from action_dispatch when handling
// advance:<name> — even before the brew starts.
bool brew_hint_template(const char* template_name);

// Failed report writes retain their data until one of these commands is accepted.
bool brew_retry_save();
bool brew_discard_save();
const char* brew_save_status();

// ---- Series access ----

#if HAS_MCP
// Thread-safe snapshot of the in-progress brew series for off-main-loop readers
// (the MCP web task). Copies up to dst_max samples into dst under the series
// spinlock so a concurrent deferred free in brew_tick() cannot use-after-free.
// Returns the number of samples copied (0 when no series buffer is allocated).
// dst must hold at least dst_max BrewSample entries.
uint16_t brew_series_copy(BrewSample* dst, uint16_t dst_max);

// Copy the current stage-transition markers into dst (up to dst_max). Guarded
// by the same spinlock for count consistency. Returns the number copied.
uint8_t brew_markers_copy(BrewMarker* dst, uint8_t dst_max);
#endif // HAS_MCP

// ---- Init ----

void brew_manager_init();

#endif // HAS_SCALE
