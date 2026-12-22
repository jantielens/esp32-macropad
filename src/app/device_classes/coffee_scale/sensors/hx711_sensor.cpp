#include "hx711_sensor.h"

#if HAS_SENSOR_HX711

#include "log_manager.h"
#include "sensors/sensor_manager.h"
#include "../coffee_scale_config.h"
#include "../scale_hal.h"
#include <HX711.h>
#include <atomic>

#define TAG "HX711"

#include "scale_smoothing.h"

// ============================================================================
// State
// ============================================================================
static HX711 s_scale;
static bool  s_initialized = false;
static std::atomic<bool> s_available{false};
static std::atomic<bool> s_has_sample{false};
static ScaleSmoothingState s_smooth_state = {};
static std::atomic<float> s_weight{0}, s_weight_ema{0}, s_flow_rate{0};
static std::atomic<float> s_factor{1};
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

// Read one sample from HX711, apply EMA, update flow rate.
static bool poll_once() {
    if (!s_available) return false;
    if (!s_scale.is_ready()) return false;

    float raw = s_scale.get_units(1);  // single sample, calibrated
    scale_smoothing_process(s_smooth_state, raw, millis());
    s_weight.store(s_smooth_state.weight_display);
    s_weight_ema.store(s_smooth_state.weight_ema);
    s_flow_rate.store(s_smooth_state.flow_rate);
    s_has_sample.store(true);
    return true;
}

// ============================================================================
// Public API
// ============================================================================

float hx711_get_weight()        { return s_weight.load(); }
float hx711_get_weight_ema()    { return s_weight_ema.load(); }
float hx711_get_flow_rate()     { return s_flow_rate.load(); }
bool  hx711_is_available()      { return s_available; }
bool hx711_read_raw(int32_t& raw) {
    if (!s_available || !s_scale.is_ready()) return false;
    raw = static_cast<int32_t>(s_scale.read());
    return true;
}
void hx711_reset_smoothing() {
    scale_smoothing_reset(s_smooth_state);
    s_weight.store(s_smooth_state.weight_display);
    s_weight_ema.store(s_smooth_state.weight_ema);
    s_flow_rate.store(s_smooth_state.flow_rate);
}

void hx711_set_calibration(float factor) {
    if (!s_available) return;
    s_scale.set_scale(factor);
    s_factor.store(factor);
    LOGI(TAG, "Calibration factor set: %.4f", factor);
}

void hx711_set_offset(long offset) {
    if (!s_available) return;
    s_scale.set_offset(offset);
    s_offset.store(offset);
    LOGI(TAG, "Offset set: %ld", offset);
}

float hx711_get_calibration_factor() {
    if (!s_available) return 1.0f;
    return s_factor.load();
}

long hx711_get_offset() {
    if (!s_available) return 0;
    return s_offset.load();
}

void hx711_apply_preset(uint8_t idx) { scale_smoothing_apply(idx); }

// ============================================================================
// Sensor callback wiring
// ============================================================================

static void hx711_init_cb() {
    if (s_initialized) return;
    s_initialized = true;

    if (HX711_DOUT_PIN < 0 || HX711_SCK_PIN < 0) {
        LOGW(TAG, "HX711 pins not configured (DOUT=%d SCK=%d)", HX711_DOUT_PIN, HX711_SCK_PIN);
        return;
    }

    s_scale.begin(HX711_DOUT_PIN, HX711_SCK_PIN);

    if (!s_scale.wait_ready_timeout(1000)) {
        LOGE(TAG, "HX711 not detected (timeout)");
        return;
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
    s_scale.set_scale(cal);
    s_scale.set_offset(ofs);
    s_factor.store(cal);
    s_offset.store(ofs);

    s_available = true;
    LOGI(TAG, "HX711 ready (DOUT=%d SCK=%d cal=%.4f ofs=%ld)",
         HX711_DOUT_PIN, HX711_SCK_PIN, cal, ofs);

    // Apply persisted smoothing preset.
    scale_smoothing_apply(config.scale_smoothing);
}

static bool hx711_loop_cb() {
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

static void hx711_sample(JsonObject &doc) {
    if (!s_available || !s_has_sample) return;
    sensor_manager_set_number(doc, "weight_g", hx711_get_weight(), true);
    sensor_manager_set_number(doc, "flow_rate", hx711_get_flow_rate(), true);
}

void register_hx711_sensor(SensorRegistry &registry) {
    static const SensorField fields[] = {
        {"weight_g", "Weight in grams.", "g", "250.5"},
        {"flow_rate", "Flow rate in grams per second.", "g/s", "4.2"},
    };
    SensorCallbacks callbacks = {};
    callbacks.name        = "HX711";
    callbacks.report_min_interval_ms = 1000;
    callbacks.init        = hx711_init_cb;
    callbacks.loop        = hx711_loop_cb;
    callbacks.sample      = hx711_sample;
    callbacks.event_driven = true;
    callbacks.fields      = fields;
    callbacks.field_count = sizeof(fields) / sizeof(fields[0]);
    registry.add(callbacks);
}

#endif // HAS_SENSOR_HX711
