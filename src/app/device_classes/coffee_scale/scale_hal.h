#pragma once

#include "board_config.h"
#include <stdint.h>

#if HAS_SCALE

// ============================================================================
// Scale HAL — Unified scale API that dispatches to the active sensor
// ============================================================================
// Consumers call scale_*() functions. At compile time, these resolve to the
// active sensor backend (HX711 or NAU7802). Only one scale sensor may be
// enabled per build.

// Get the latest EMA-smoothed weight in grams.
float scale_get_weight();

// Get the current flow rate in g/s (computed from weight derivative).
float scale_get_flow_rate();

// Returns true if the scale hardware was detected and is ready.
bool scale_is_available();

enum class ScaleOperationState : uint8_t { Pending, Sampling, Persisting, Succeeded, Failed };
struct ScaleOperationStatus {
    uint32_t id;
    ScaleOperationState state;
    const char* error;
};

// Accepted requests complete asynchronously; IDs identify their terminal result.
bool scale_request_tare(uint32_t* id = nullptr);
bool scale_request_tare_no_persist(uint32_t* id = nullptr);
bool scale_request_calibrate(uint32_t* id = nullptr);
bool scale_request_calibration(float mass, uint32_t* id = nullptr);
bool scale_operation_status(uint32_t id, ScaleOperationStatus& status);
bool scale_operation_sampling();
void scale_operation_loop();
void scale_request_initial_tare();

// Request persistence of the current sensor calibration and offset.
void scale_request_persist();

// Apply a new calibration factor on the sensor owner task.
void scale_set_calibration(float factor);

// Apply a previously-persisted zero offset (raw counts). Used by
// coffee_scale_config_load to restore the offset across reboots so the
// scale doesn't need to be re-tared on every power cycle.
void scale_set_offset(long offset);

// Apply pending validated configuration changes on the sensor owner task.
void scale_apply_queued_config();

// Get current calibration factor.
float scale_get_calibration_factor();

// Get current raw offset (set by tare).
long scale_get_offset();

// Get the current calibration reference weight (grams, runtime only).
float scale_get_cal_weight();

// Set or adjust the synchronized runtime reference weight.
bool scale_queue_cal_weight(float value, bool adjust);

// Get status ("idle", "taring", "calibrating", or "persist_failed").
const char* scale_get_status();

// Apply a smoothing preset (0=Stable, 1=Balanced, 2=Responsive). Hot-switch.
void scale_apply_preset(uint8_t preset_index);

// Get the EMA-smoothed weight (pre-dead-band). For brew series recording.
float scale_get_weight_ema();

#endif // HAS_SCALE
