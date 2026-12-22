#include "nau7802_sensor.h"

#if HAS_SENSOR_NAU7802

#include "log_manager.h"
#include "sensors/sensor_manager.h"
#include "../coffee_scale_config.h"
#include "../scale_hal.h"
#include <SparkFun_Qwiic_Scale_NAU7802_Arduino_Library.h>
#include <Wire.h>
#include <atomic>

#define TAG "NAU7802"

#include "scale_smoothing.h"

// ============================================================================
// State
// ============================================================================
static NAU7802 s_nau;
static bool  s_initialized = false;
static std::atomic<bool> s_available{false};
static std::atomic<bool> s_has_sample{false};
static ScaleSmoothingState s_smooth_state = {};
static std::atomic<float> s_weight{0}, s_weight_ema{0}, s_flow_rate{0};

// Calibration
static std::atomic<float> s_cal_factor{1.0f};
static std::atomic<long> s_offset{0};

// Periodic weight log rate (Hz) for diagnostics. Default 0 (silent); set to a
// positive value at build time to stream live weight/flow over the serial log.
#ifndef SCALE_DEBUG_LOG_HZ
#define SCALE_DEBUG_LOG_HZ 0
#endif
#if SCALE_DEBUG_LOG_HZ > 0
static uint32_t s_debug_last_log_ms = 0;
#endif

// ============================================================================
// Internal helpers
// ============================================================================

static bool poll_once() {
    if (!s_available) return false;
    if (!s_nau.available()) return false;

    long raw = s_nau.getReading();
    const float factor = s_cal_factor.load();
    float calibrated = factor != 0.0f
        ? static_cast<float>((static_cast<double>(raw) - s_offset.load()) / factor) : 0.0f;
    scale_smoothing_process(s_smooth_state, calibrated, millis());
    s_weight.store(s_smooth_state.weight_display);
    s_weight_ema.store(s_smooth_state.weight_ema);
    s_flow_rate.store(s_smooth_state.flow_rate);
    s_has_sample.store(true);
    return true;
}

// ============================================================================
// Public API
// ============================================================================

float nau7802_get_weight()     { return s_weight.load(); }
float nau7802_get_weight_ema() { return s_weight_ema.load(); }
float nau7802_get_flow_rate()  { return s_flow_rate.load(); }
bool  nau7802_is_available()   { return s_available; }
bool nau7802_read_raw(int32_t& raw) {
    if (!s_available || !s_nau.available()) return false;
    raw = s_nau.getReading();
    return true;
}
void nau7802_reset_smoothing() {
    scale_smoothing_reset(s_smooth_state);
    s_weight.store(s_smooth_state.weight_display);
    s_weight_ema.store(s_smooth_state.weight_ema);
    s_flow_rate.store(s_smooth_state.flow_rate);
}

void nau7802_set_calibration(float factor) {
    s_cal_factor = factor;
    LOGI(TAG, "Calibration factor set: %.4f", factor);
}

void nau7802_set_offset(long offset) {
    s_offset = offset;
    LOGI(TAG, "Offset set: %ld", offset);
}

float nau7802_get_calibration_factor() { return s_cal_factor.load(); }
long  nau7802_get_offset() { return s_offset.load(); }

void nau7802_apply_preset(uint8_t idx) { scale_smoothing_apply(idx); }

// ============================================================================
// Sensor callback wiring
// ============================================================================

static void nau7802_init_cb() {
    if (s_initialized) return;
    s_initialized = true;

    // Initialize I2C on the sensor pins (Wire1 to avoid conflict with touch / audio on Wire0).
    Wire1.begin(SENSOR_I2C_SDA, SENSOR_I2C_SCL, SENSOR_I2C_FREQUENCY);

    if (!s_nau.begin(Wire1, true)) {
        LOGE(TAG, "NAU7802 not detected on I2C (SDA=%d SCL=%d)", SENSOR_I2C_SDA, SENSOR_I2C_SCL);
        return;
    }

    // Configure for load cell use: gain 128, 40 SPS (lower SPS = longer sinc filter window = less noise).
    s_nau.setGain(NAU7802_GAIN_128);
    s_nau.setSampleRate(NAU7802_SPS_40);

    // Internal calibration
    if (!s_nau.calibrateAFE()) {
        LOGW(TAG, "NAU7802 internal AFE calibration failed (continuing anyway)");
    }

    // Load calibration + offset from the coffee_scale_config singleton
    // (populated earlier in setup() by coffee_scale_config_load from NVS).
    // Mirrors the legacy feature/coffee-scale init pattern: persisted
    // calibration survives reboots; first-boot (no NVS) yields cal=1.0/ofs=0
    // and config_load already requested a tare in that case.
    CoffeeScaleConfig config;
    coffee_scale_config_snapshot(config);
    float cal = strtof(config.scale_cal_factor, nullptr);
    long  ofs = strtol(config.scale_offset, nullptr, 10);
    if (cal == 0.0f) cal = 1.0f;
    s_cal_factor = cal;
    s_offset     = ofs;

    s_available = true;
    LOGI(TAG, "NAU7802 ready (SDA=%d SCL=%d cal=%.4f ofs=%ld)",
         SENSOR_I2C_SDA, SENSOR_I2C_SCL, cal, ofs);

    // Apply persisted smoothing preset.
    scale_smoothing_apply(config.scale_smoothing);
}

static bool nau7802_loop_cb() {
    bool changed = false;
    if (!scale_operation_sampling()) changed = poll_once() || changed;

#if SCALE_DEBUG_LOG_HZ > 0
    if (s_available) {
        const uint32_t now = millis();
        const uint32_t period_ms = 1000u / SCALE_DEBUG_LOG_HZ;
        if ((now - s_debug_last_log_ms) >= period_ms) {
            s_debug_last_log_ms = now;
            LOGI(TAG, "weight=%.2fg flow=%.2fg/s", s_smooth_state.weight_display, s_smooth_state.flow_rate);
        }
    }
#endif
    return changed;
}

static void nau7802_sample(JsonObject &doc) {
    if (!s_available || !s_has_sample) return;
    sensor_manager_set_number(doc, "weight_g", nau7802_get_weight(), true);
    sensor_manager_set_number(doc, "flow_rate", nau7802_get_flow_rate(), true);
}

void register_nau7802_sensor(SensorRegistry &registry) {
    static const SensorField fields[] = {
        {"weight_g", "Weight in grams.", "g", "250.5"},
        {"flow_rate", "Flow rate in grams per second.", "g/s", "4.2"},
    };
    SensorCallbacks callbacks = {};
    callbacks.name        = "NAU7802";
    callbacks.report_min_interval_ms = 1000;
    callbacks.init        = nau7802_init_cb;
    callbacks.loop        = nau7802_loop_cb;
    callbacks.sample      = nau7802_sample;
    callbacks.event_driven = true;
    callbacks.fields      = fields;
    callbacks.field_count = sizeof(fields) / sizeof(fields[0]);
    registry.add(callbacks);
}

#endif // HAS_SENSOR_NAU7802
