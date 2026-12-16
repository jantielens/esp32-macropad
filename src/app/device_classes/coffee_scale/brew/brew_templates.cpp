#include "brew_templates.h"

#if HAS_SCALE

#include "log_manager.h"
#include "brew_template_loader.h"
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <atomic>
#include <string.h>

#define TAG "BrewTpl"

// ============================================================================
// Registry
// ============================================================================

static BrewTemplateRegistry s_registry = {};
static portMUX_TYPE s_template_registry_mux = portMUX_INITIALIZER_UNLOCKED;
static std::atomic<uint32_t> s_template_revision{0};

bool brew_template_registry_register(BrewTemplateRegistry& registry, const BrewTemplate* t) {
    if (!t) return false;
    // Replace existing entry with same name (dynamic→new, built-in→override)
    for (uint8_t i = 0; i < registry.count; i++) {
        if (strcmp(registry.entries[i]->name, t->name) == 0) {
            if (registry.entries[i] == t) return true;
            if (registry.entries[i]->is_dynamic) {
                delete[] registry.entries[i]->stages;
                delete registry.entries[i];
            }
            registry.entries[i] = t;
            LOGD(TAG, "Replaced template '%s' (%u stages)", t->name, (unsigned)t->stage_count);
            return true;
        }
    }
    if (registry.count >= BREW_TEMPLATE_REGISTRY_MAX) {
        LOGW(TAG, "Registry full, cannot register '%s'", t->name);
        return false;
    }
    registry.entries[registry.count++] = t;
    LOGD(TAG, "Registered template '%s' (%u stages)", t->name, (unsigned)t->stage_count);
    return true;
}

uint8_t brew_template_count() {
    portENTER_CRITICAL(&s_template_registry_mux);
    uint8_t count = s_registry.count;
    portEXIT_CRITICAL(&s_template_registry_mux);
    return count;
}

static void brew_template_summary_assign(const BrewTemplate* t, BrewTemplateSummary& summary) {
    if (t) {
        memcpy(summary.name, t->name, sizeof(summary.name));
        memcpy(summary.display_name, t->display_name, sizeof(summary.display_name));
        memcpy(summary.description, t->description, sizeof(summary.description));
        summary.stage_count = t->stage_count;
        summary.is_dynamic = t->is_dynamic;
    }
}

bool brew_template_summary_copy(uint8_t index, BrewTemplateSummary& summary) {
    portENTER_CRITICAL(&s_template_registry_mux);
    const BrewTemplate* t = index < s_registry.count ? s_registry.entries[index] : nullptr;
    brew_template_summary_assign(t, summary);
    portEXIT_CRITICAL(&s_template_registry_mux);
    return t != nullptr;
}

bool brew_template_summary_find(const char* name, BrewTemplateSummary& summary) {
    if (!name || !name[0]) return false;
    portENTER_CRITICAL(&s_template_registry_mux);
    const BrewTemplate* found = nullptr;
    for (uint8_t i = 0; i < s_registry.count; ++i) {
        if (strcmp(s_registry.entries[i]->name, name) == 0) {
            found = s_registry.entries[i];
            break;
        }
    }
    brew_template_summary_assign(found, summary);
    portEXIT_CRITICAL(&s_template_registry_mux);
    return found != nullptr;
}

BrewTemplateCopyResult brew_template_copy(const char* name, BrewTemplate& out,
                                          BrewStage* stages, uint8_t capacity) {
    if (!name || !name[0]) return BrewTemplateCopyResult::NotFound;
    portENTER_CRITICAL(&s_template_registry_mux);
    const BrewTemplate* found = nullptr;
    for (uint8_t i = 0; i < s_registry.count; ++i) {
        if (strcmp(s_registry.entries[i]->name, name) == 0) {
            found = s_registry.entries[i];
            break;
        }
    }
    if (!found) {
        portEXIT_CRITICAL(&s_template_registry_mux);
        return BrewTemplateCopyResult::NotFound;
    }
    if (found->stage_count > capacity || (found->stage_count && !stages)) {
        portEXIT_CRITICAL(&s_template_registry_mux);
        return BrewTemplateCopyResult::InsufficientCapacity;
    }
    uint32_t revision = s_template_revision.load(std::memory_order_relaxed);
    out = *found;
    portEXIT_CRITICAL(&s_template_registry_mux);

    for (uint8_t i = 0; i < out.stage_count; ++i) {
        portENTER_CRITICAL(&s_template_registry_mux);
        if (s_template_revision.load(std::memory_order_relaxed) != revision) {
            portEXIT_CRITICAL(&s_template_registry_mux);
            return BrewTemplateCopyResult::Changed;
        }
        stages[i] = found->stages[i];
        portEXIT_CRITICAL(&s_template_registry_mux);
    }
    out.stages = stages;
    out.is_dynamic = false;
    return BrewTemplateCopyResult::Ok;
}

uint32_t brew_template_revision() {
    return s_template_revision.load(std::memory_order_relaxed);
}

void brew_template_registry_clear(BrewTemplateRegistry& registry) {
    for (uint8_t i = 0; i < registry.count; i++) {
        if (registry.entries[i]->is_dynamic) {
            delete[] registry.entries[i]->stages;
            delete registry.entries[i];
        }
    }
    registry = {};
}

void brew_template_registry_publish(BrewTemplateRegistry& registry) {
    portENTER_CRITICAL(&s_template_registry_mux);
    BrewTemplateRegistry old = s_registry;
    s_registry = registry;
    registry = {};
    s_template_revision.fetch_add(1, std::memory_order_relaxed);
    portEXIT_CRITICAL(&s_template_registry_mux);
    brew_template_registry_clear(old);
}

// ============================================================================
// Built-in: free_pour
// ============================================================================
// Three stages: prepare brewer → Ready (auto-start on weight) → Brewing.
// Tare fires after the full brewing setup is placed on the scale. Recording starts
// automatically when pour is detected and continues until the user taps Finish.

static const BrewStage s_free_pour_stages[] = {
    {
        "Prepare brewer",                                              // name
        "Put the brewer with its filter and ground coffee on the scale, then tap Tare.", // instruction
        "Tare",                                                        // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        2.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Ready to pour",                                               // name
        "Start pouring to begin.",                                    // instruction
        "Waiting",                                                     // next_label
        STAGE_AUTO_WEIGHT,                                              // type
        EFFECT_TARE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        2.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "", "", "", 0.0f, 1, "", "", "", "", ""              // optional fields
    },
    {
        "Brewing",                                                      // name
        "When the brew is complete, tap Finish.",                      // instruction
        "Finish",                                                       // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
};

static const BrewTemplate s_free_pour_template = {
    "free_pour",
    "Free Pour",         // display_name
    "Pour freely with automatic timing and weight tracking", // description
    "Start",             // start_label (Idle)
    "Start",             // done_label  (Done)
    "",
    "",
    s_free_pour_stages,
    3,
    false,
};

// ============================================================================
// Built-in: v60
// ============================================================================
// Five stages: place cup, weigh coffee, prepare brewer, auto-start, and brew.

static const BrewStage s_v60_stages[] = {
    {
        "Place cup",                                                    // name
        "Put the empty dosing cup on the scale, then tap Tare.",       // instruction
        "Tare",                                                         // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Weigh coffee",                                                 // name
        "Add coffee, then tap Save dose.",                              // instruction
        "Save dose",                                                    // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_TARE,                                                    // on_enter
        EFFECT_CAPTURE_DOSE,                                            // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Prepare brewer",                                               // name
        "Put the prepared V60 and cup on the scale, then tap Ready.",  // instruction
        "Ready",                                                        // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Ready to pour",                                                // name
        "Start pouring when ready",                                     // instruction
        "Waiting",                                                      // next_label
        STAGE_AUTO_WEIGHT,                                              // type
        EFFECT_TARE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        2.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Brewing",                                                      // name
        "When the brew is complete, tap Finish.",                      // instruction
        "Finish",                                                       // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
};

static const BrewTemplate s_v60_template = {
    "v60",
    "V60 Pour-Over",     // display_name
    "Capture your coffee dose, then brew at your own pace", // description
    "Start",             // start_label (Idle)
    "Start",             // done_label  (Done)
    "",
    "",
    s_v60_stages,
    5,
    false,
};

// ============================================================================
// Built-in: rao_v60
// ============================================================================
// Seven stages demonstrate dose capture, cumulative water targets, timed stages,
// and flow-rate guidance.

static const BrewStage s_rao_v60_stages[] = {
    {
        "Place cup",                                                    // name
        "Put the empty dosing cup on the scale, then tap Tare.",       // instruction
        "Tare",                                                         // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Weigh coffee",                                                 // name
        "Add coffee to 16 g, then tap Save dose.",                      // instruction
        "Save dose",                                                    // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_TARE,                                                    // on_enter
        EFFECT_CAPTURE_DOSE,                                            // on_exit
        0.0f,                                                           // auto_threshold
        16.0f,                                                          // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Prepare brewer",                                               // name
        "Put the prepared V60 and cup on the scale, then tap Ready.",  // instruction
        "Ready",                                                        // next_label
        STAGE_MANUAL,                                                   // type
        EFFECT_NONE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Ready to pour",                                                // name
        "Start pouring to begin.",                                     // instruction
        "Waiting",                                                      // next_label
        STAGE_AUTO_WEIGHT,                                              // type
        EFFECT_TARE,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        2.0f,                                                           // auto_threshold
        0.0f,                                                           // target_weight (no target; Bloom owns the pour target)
        0.0f,                                                           // target_flow_rate
        0,                                                              // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        ""                                                              // capture_unit
    },
    {
        "Bloom",                                                        // name
        "Pour to 50 g at 3 g/s, then let it bloom.",                   // instruction
        "Blooming",                                                     // next_label
        STAGE_AUTO_TIME,                                                // type
        EFFECT_BEEP,                                                    // on_enter
        EFFECT_CAPTURE_WEIGHT,                                          // on_exit
        0.0f,                                                           // auto_threshold
        50.0f,                                                          // target_weight
        3.0f,                                                           // target_flow_rate
        60000,                                                          // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "bloom_water",                                                  // capture_key
        "Bloom Water",                                                  // capture_label
        "g",                                                            // capture_unit
        0.0f, FLOW_GUIDANCE_UNTIL_WEIGHT_TARGET
    },
    {
        "Second pour",                                                  // name
        "Pour to 150 g at 4 g/s, then wait.",                          // instruction
        "Pouring",                                                      // next_label
        STAGE_AUTO_TIME,                                                // type
        EFFECT_BEEP,                                                    // on_enter
        EFFECT_NONE,                                                    // on_exit
        0.0f,                                                           // auto_threshold
        150.0f,                                                         // target_weight
        4.0f,                                                           // target_flow_rate
        45000,                                                          // target_time_ms
        "",                                                             // beep_pattern
        "",                                                             // countdown_beep
        "",                                                             // countdown_done_beep
        0.0f,                                                           // weight_cue_g
        1,                                                              // weight_cue_times
        "",                                                             // weight_cue_beep
        "",                                                             // weight_done_beep
        "",                                                             // capture_key
        "",                                                             // capture_label
        "",                                                             // capture_unit
        50.0f, FLOW_GUIDANCE_UNTIL_WEIGHT_TARGET
    },
    {
        "Final pour", "Pour to 250 g at 4 g/s. When the brew is complete, tap Finish.", "Finish",
        STAGE_MANUAL, EFFECT_BEEP, EFFECT_NONE,
        0.0f, 250.0f, 4.0f, 75000,
        "", "", "", 0.0f, 1, "", "", "", "", "",
        150.0f, FLOW_GUIDANCE_UNTIL_WEIGHT_TARGET
    },
};

static const BrewTemplate s_rao_v60_template = {
    "rao_v60",
    "Advanced V60",                                  // display_name
    "Guided 16 g V60 with bloom, timed pours, and flow targets", // description
    "Start",             // start_label (Idle)
    "Start",             // done_label  (Done)
    "",
    "",
    s_rao_v60_stages,
    7,
    false,
};

// ============================================================================
// Init — register all built-ins
// ============================================================================

void brew_template_registry_init(BrewTemplateRegistry& registry) {
    registry = {};
    brew_template_registry_register(registry, &s_free_pour_template);
    brew_template_registry_register(registry, &s_v60_template);
    brew_template_registry_register(registry, &s_rao_v60_template);
}

void brew_templates_init() {
    BrewTemplateRegistry registry;
    brew_template_registry_init(registry);
    if (!brew_template_loader_load(registry)) {
        LOGE(TAG, "Cannot load templates; using built-ins");
        brew_template_registry_clear(registry);
        brew_template_registry_init(registry);
    }
    brew_template_registry_publish(registry);
}

#endif // HAS_SCALE
