#include "scale_hal.h"

#if HAS_SCALE

#include "coffee_scale_config.h"
#include "config_manager.h"
#include "log_manager.h"
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <Arduino.h>
#include <math.h>
#include <atomic>
#if HAS_SENSOR_HX711
#include "sensors/hx711_sensor.h"
#elif HAS_SENSOR_NAU7802
#include "sensors/nau7802_sensor.h"
#endif

namespace {
portMUX_TYPE s_scale_config_mux = portMUX_INITIALIZER_UNLOCKED;
float s_reference_weight = 500.0f;
std::atomic<bool> s_persist_requested{false};
std::atomic<bool> s_persist_failed{false};
uint32_t s_persist_failure_ms = 0;
}

extern DeviceConfig device_config;

void scale_apply_queued_config() {
    const CoffeeScalePendingConfig config = coffee_scale_config_take_pending();
    if (config.has_factor) scale_set_calibration(config.factor);
    if (config.has_offset) scale_set_offset(config.offset);
    if (config.has_preset) scale_apply_preset(config.preset);
}

// ============================================================================
// Compile-time dispatch to the active scale sensor backend.
// Only one may be enabled per build (they share physical pins).
// ============================================================================

#if HAS_SENSOR_HX711

float scale_get_weight()                { return hx711_get_weight(); }
float scale_get_flow_rate()             { return hx711_get_flow_rate(); }
bool  scale_is_available()              { return hx711_is_available(); }
void  scale_set_calibration(float f)    { hx711_set_calibration(f); }
void  scale_set_offset(long ofs)        { hx711_set_offset(ofs); }
float scale_get_calibration_factor()    { return hx711_get_calibration_factor(); }
long  scale_get_offset()                { return hx711_get_offset(); }
void  scale_apply_preset(uint8_t idx)   { hx711_apply_preset(idx); }
float scale_get_weight_ema()            { return hx711_get_weight_ema(); }
static bool scale_read_raw(int32_t& raw) { return hx711_read_raw(raw); }
static void scale_reset_smoothing() { hx711_reset_smoothing(); }

#elif HAS_SENSOR_NAU7802

float scale_get_weight()                { return nau7802_get_weight(); }
float scale_get_flow_rate()             { return nau7802_get_flow_rate(); }
bool  scale_is_available()              { return nau7802_is_available(); }
void  scale_set_calibration(float f)    { nau7802_set_calibration(f); }
void  scale_set_offset(long ofs)        { nau7802_set_offset(ofs); }
float scale_get_calibration_factor()    { return nau7802_get_calibration_factor(); }
long  scale_get_offset()                { return nau7802_get_offset(); }
void  scale_apply_preset(uint8_t idx)   { nau7802_apply_preset(idx); }
float scale_get_weight_ema()            { return nau7802_get_weight_ema(); }
static bool scale_read_raw(int32_t& raw) { return nau7802_read_raw(raw); }
static void scale_reset_smoothing() { nau7802_reset_smoothing(); }

#else
#error "HAS_SCALE is true but no scale sensor backend is enabled"
#endif

float scale_get_cal_weight() {
    portENTER_CRITICAL(&s_scale_config_mux);
    const float weight = s_reference_weight;
    portEXIT_CRITICAL(&s_scale_config_mux);
    return weight;
}

bool scale_queue_cal_weight(float value, bool adjust) {
    if (!isfinite(value)) return false;
    portENTER_CRITICAL(&s_scale_config_mux);
    float next = adjust ? s_reference_weight + value : value;
    const bool valid = isfinite(next);
    if (valid) {
        if (next < 1.0f) next = 1.0f;
        s_reference_weight = next;
    }
    portEXIT_CRITICAL(&s_scale_config_mux);
    return valid;
}

namespace {
void persist_scale_config() {
    if (!scale_is_available() ||
        (s_persist_failed.load() && uint32_t(millis() - s_persist_failure_ms) < 5000) ||
        !s_persist_requested.exchange(false)) return;
    if (config_manager_save(&device_config)) {
        s_persist_failed.store(false);
        LOGI("Scale", "Calibration persisted to NVS");
    } else {
        s_persist_failure_ms = millis();
        s_persist_failed.store(true);
        s_persist_requested.store(true);
        LOGE("Scale", "Calibration persistence failed; retry pending");
    }
}

enum class ScaleOperationKind : uint8_t { Tare, Calibrate };
struct ScaleOperation {
    uint32_t id;
    ScaleOperationKind kind;
    bool persist;
    float mass;
};
constexpr unsigned SCALE_OPERATION_HISTORY = 8;
constexpr uint32_t SCALE_OPERATION_TIMEOUT_MS = 5000;
constexpr unsigned SCALE_OPERATION_SAMPLES = 20;
portMUX_TYPE s_operation_mux = portMUX_INITIALIZER_UNLOCKED;
ScaleOperation s_operation = {};
ScaleOperationStatus s_operation_history[SCALE_OPERATION_HISTORY] = {};
uint32_t s_next_operation_id = 0;
bool s_operation_active = false;
bool s_initial_tare_pending = false;
uint32_t s_operation_started = 0;
int64_t s_operation_sum = 0;
unsigned s_operation_samples = 0;
uint32_t s_operation_config_revision = 0;

void set_operation_state(uint32_t id, ScaleOperationState state, const char* error = nullptr) {
    portENTER_CRITICAL(&s_operation_mux);
    ScaleOperationStatus& status = s_operation_history[id % SCALE_OPERATION_HISTORY];
    if (status.id == id) {
        status.state = state;
        status.error = error;
        if (state == ScaleOperationState::Succeeded || state == ScaleOperationState::Failed)
            s_operation_active = false;
    }
    portEXIT_CRITICAL(&s_operation_mux);
}

bool submit_scale_operation(ScaleOperationKind kind, bool persist, float mass, uint32_t* id) {
    if (!scale_is_available() ||
        s_persist_requested.load() ||
        (kind == ScaleOperationKind::Calibrate && (!isfinite(mass) || mass <= 0.0f))) return false;
    portENTER_CRITICAL(&s_operation_mux);
    const bool admitted = !s_operation_active;
    if (admitted) {
        if (++s_next_operation_id == 0) ++s_next_operation_id;
        s_operation = {s_next_operation_id, kind, persist, mass};
        s_operation_history[s_next_operation_id % SCALE_OPERATION_HISTORY] =
            {s_next_operation_id, ScaleOperationState::Pending, nullptr};
        s_operation_active = true;
        if (id) *id = s_next_operation_id;
    }
    portEXIT_CRITICAL(&s_operation_mux);
    return admitted;
}
}

void scale_request_persist() { s_persist_requested.store(true); }

bool scale_request_tare(uint32_t* id) {
    return submit_scale_operation(ScaleOperationKind::Tare, true, 0, id);
}
bool scale_request_tare_no_persist(uint32_t* id) {
    return submit_scale_operation(ScaleOperationKind::Tare, false, 0, id);
}
bool scale_request_calibrate(uint32_t* id) {
    return scale_request_calibration(scale_get_cal_weight(), id);
}
bool scale_request_calibration(float mass, uint32_t* id) {
    return submit_scale_operation(ScaleOperationKind::Calibrate, true, mass, id);
}
bool scale_operation_status(uint32_t id, ScaleOperationStatus& status) {
    if (!id) return false;
    portENTER_CRITICAL(&s_operation_mux);
    status = s_operation_history[id % SCALE_OPERATION_HISTORY];
    portEXIT_CRITICAL(&s_operation_mux);
    return status.id == id;
}
bool scale_operation_sampling() {
    portENTER_CRITICAL(&s_operation_mux);
    const ScaleOperationState state = s_operation_history[s_operation.id % SCALE_OPERATION_HISTORY].state;
    const bool sampling = s_operation_active &&
        (state == ScaleOperationState::Pending || state == ScaleOperationState::Sampling);
    portEXIT_CRITICAL(&s_operation_mux);
    return sampling;
}
void scale_request_initial_tare() { s_initial_tare_pending = true; }

const char* scale_get_status() {
    portENTER_CRITICAL(&s_operation_mux);
    const ScaleOperation operation = s_operation;
    const bool active = s_operation_active;
    const ScaleOperationStatus status = s_operation_history[operation.id % SCALE_OPERATION_HISTORY];
    portEXIT_CRITICAL(&s_operation_mux);
    if (active && status.state == ScaleOperationState::Persisting) return "persisting";
    if (active) return operation.kind == ScaleOperationKind::Tare ? "taring" : "calibrating";
    return s_persist_failed.load() ? "persist_failed" : "idle";
}

void scale_operation_loop() {
    persist_scale_config();
    if (s_initial_tare_pending && scale_is_available() && scale_request_tare_no_persist())
        s_initial_tare_pending = false;

    portENTER_CRITICAL(&s_operation_mux);
    const bool active = s_operation_active;
    const ScaleOperation operation = s_operation;
    const ScaleOperationStatus status = s_operation_history[operation.id % SCALE_OPERATION_HISTORY];
    portEXIT_CRITICAL(&s_operation_mux);
    if (!active) return;

    if (status.state == ScaleOperationState::Pending) {
        s_operation_started = millis();
        s_operation_sum = 0;
        s_operation_samples = 0;
        set_operation_state(operation.id, ScaleOperationState::Sampling);
    } else if (status.state == ScaleOperationState::Persisting) {
        if (coffee_scale_config_field_revision(operation.kind == ScaleOperationKind::Calibrate) !=
            s_operation_config_revision)
            set_operation_state(operation.id, ScaleOperationState::Failed, "configuration superseded operation");
        else if (s_persist_failed.load())
            set_operation_state(operation.id, ScaleOperationState::Failed, "persistence failed");
        else if (!s_persist_requested.load())
            set_operation_state(operation.id, ScaleOperationState::Succeeded);
        return;
    }

    if (!scale_is_available() || uint32_t(millis() - s_operation_started) >= SCALE_OPERATION_TIMEOUT_MS) {
        set_operation_state(operation.id, ScaleOperationState::Failed, "sensor timeout or unavailable");
        return;
    }
    int32_t sample;
    if (!scale_read_raw(sample)) return;
    s_operation_sum += sample;
    if (++s_operation_samples < SCALE_OPERATION_SAMPLES) return;

    const int32_t average = static_cast<int32_t>(s_operation_sum / SCALE_OPERATION_SAMPLES);
    if (operation.kind == ScaleOperationKind::Tare) {
        scale_set_offset(average);
        scale_reset_smoothing();
        if (operation.persist) s_operation_config_revision = coffee_scale_config_commit_sensor(nullptr, &average);
    } else {
        const double factor = (static_cast<double>(average) - scale_get_offset()) / operation.mass;
        const float converted = static_cast<float>(factor);
        if (!isfinite(factor) || !isfinite(converted) || converted == 0.0f) {
            set_operation_state(operation.id, ScaleOperationState::Failed, "invalid calibration factor");
            return;
        }
        scale_set_calibration(converted);
        if (operation.persist) s_operation_config_revision = coffee_scale_config_commit_sensor(&converted, nullptr);
    }
    if (operation.persist) {
        scale_request_persist();
        set_operation_state(operation.id, ScaleOperationState::Persisting);
    } else {
        set_operation_state(operation.id, ScaleOperationState::Succeeded);
    }
}

#endif // HAS_SCALE
