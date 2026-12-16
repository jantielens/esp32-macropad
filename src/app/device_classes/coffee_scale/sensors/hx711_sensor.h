#ifndef HX711_SENSOR_H
#define HX711_SENSOR_H

#include "board_config.h"

#if HAS_SENSOR_HX711

#include "sensors/sensor_manager.h"

void register_hx711_sensor(SensorRegistry &registry);

// ---- Scale public API (called from scale_hal / future scale_binding) ----

// Get the latest EMA-smoothed weight in grams.
float hx711_get_weight();

// Get the EMA-smoothed weight (pre-dead-band). For brew series recording.
float hx711_get_weight_ema();

// Get the current flow rate in g/s (computed from weight derivative).
float hx711_get_flow_rate();

// Apply a new calibration factor on the sensor owner task.
void hx711_set_calibration(float factor);

// Apply a previously-persisted zero offset (raw counts).
void hx711_set_offset(long offset);

// Get current calibration factor.
float hx711_get_calibration_factor();

// Get current raw offset (set by tare).
long hx711_get_offset();

// Returns true if the HX711 hardware was detected and is ready.
bool hx711_is_available();
bool hx711_read_raw(int32_t& raw);
void hx711_reset_smoothing();
// Apply a smoothing preset (0=Stable, 1=Balanced, 2=Responsive). Hot-switch.
void hx711_apply_preset(uint8_t preset_index);

#endif // HAS_SENSOR_HX711

#endif // HX711_SENSOR_H
