#ifndef NAU7802_SENSOR_H
#define NAU7802_SENSOR_H

#include "board_config.h"

#if HAS_SENSOR_NAU7802

#include "sensors/sensor_manager.h"

void register_nau7802_sensor(SensorRegistry &registry);

// ---- Scale public API (mirrors HX711 interface for scale HAL) ----

float nau7802_get_weight();
float nau7802_get_weight_ema();
float nau7802_get_flow_rate();
void  nau7802_set_calibration(float factor);
void  nau7802_set_offset(long offset);
float nau7802_get_calibration_factor();
long  nau7802_get_offset();
bool  nau7802_is_available();
bool  nau7802_read_raw(int32_t& raw);
void  nau7802_reset_smoothing();
void  nau7802_apply_preset(uint8_t preset_index);

#endif // HAS_SENSOR_NAU7802

#endif // NAU7802_SENSOR_H
