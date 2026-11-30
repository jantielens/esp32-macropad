#include <Arduino.h>
#include <cassert>
#include <cmath>
#include <cstring>

#include "config_manager.h"
#include "device_classes/coffee_scale/coffee_scale_config.h"
#include "device_classes/coffee_scale/scale_hal.h"
#include "sensors/sensor_manager.h"

#if HAS_SENSOR_HX711
#include "device_classes/coffee_scale/sensors/hx711_sensor.h"
#include <HX711.h>
#else
#include "device_classes/coffee_scale/sensors/nau7802_sensor.h"
#include <SparkFun_Qwiic_Scale_NAU7802_Arduino_Library.h>
#endif

DeviceConfig device_config;
static SensorCallbacks callbacks{};
static bool save_ok = false;
static bool request_during_save = false;
static unsigned save_attempts = 0;
static CoffeeScaleConfig saved_config;

bool SensorRegistry::add(const SensorCallbacks& value) {
    callbacks = value;
    return true;
}
void sensor_manager_set_number(JsonObject&, const char*, float, bool) {}
bool config_manager_save(DeviceConfig*) {
    ++save_attempts;
    coffee_scale_config_snapshot(saved_config);
    if (request_during_save) {
        request_during_save = false;
        scale_request_persist();
    }
    return save_ok;
}

int main() {
    coffee_scale_config_defaults();
    SensorRegistry registry;
#if HAS_SENSOR_HX711
    register_hx711_sensor(registry);
#else
    register_nau7802_sensor(registry);
#endif
    assert(callbacks.init && callbacks.loop);
    uint32_t id = 0;
    assert(!scale_request_tare(&id));
    callbacks.init();
    assert(scale_is_available());
    scale_set_calibration(-0.00001f);
    scale_set_offset(42);
    const float calibration = -0.00001f;
    const int32_t offset = 42;
    coffee_scale_config_commit_sensor(&calibration, &offset);
    scale_request_persist();
    scale_operation_loop();
    assert(save_attempts == 1);
    assert(!strcmp(scale_get_status(), "persist_failed"));
    CoffeeScaleConfig config;
    coffee_scale_config_snapshot(config);
    assert(std::fabs(strtof(config.scale_cal_factor, nullptr) - (-0.00001f)) < 1e-12f);
    assert(!strcmp(config.scale_offset, "42"));

    save_ok = true;
    for (unsigned i = 0; i < 100; ++i) scale_operation_loop();
    assert(save_attempts == 1);
    for (unsigned i = 0; i < 6000 && save_attempts == 1; ++i) scale_operation_loop();
    assert(save_attempts == 2);
    assert(!strcmp(scale_get_status(), "idle"));
    for (unsigned i = 0; i < 10; ++i) scale_operation_loop();
    assert(save_attempts == 2);
    request_during_save = true;
    scale_request_persist();
    scale_operation_loop();
    scale_operation_loop();
    assert(save_attempts == 4);

    assert(scale_request_tare_no_persist(&id));
    assert(!scale_request_tare());
    ScaleOperationStatus status;
    for (unsigned i = 0; i < 6000; ++i) scale_operation_loop();
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Failed);

    fake_scale_ready = true;
    fake_scale_raw = 1000;
    assert(scale_request_tare_no_persist(&id));
    const unsigned reads_before = fake_scale_reads;
    for (unsigned i = 0; i < 20; ++i) {
        callbacks.loop();
        scale_operation_loop();
    }
    assert(fake_scale_reads - reads_before == 20);
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Succeeded);
    assert(scale_get_offset() == 1000);
    assert(!scale_request_calibration(NAN));
    assert(!scale_request_calibration(0));
    fake_scale_raw = 500;
    assert(scale_request_calibration(100, &id));
    for (unsigned i = 0; i < 20; ++i) scale_operation_loop();
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Persisting);
    JsonDocument update;
    update["scale_offset"] = "77";
    JsonObject body = update.as<JsonObject>();
    assert(!coffee_scale_config_apply(body));
    callbacks.loop();
    scale_operation_loop();
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Succeeded);
    assert(scale_get_calibration_factor() == -5);
    assert(!strcmp(saved_config.scale_cal_factor, "-5"));
    assert(!strcmp(saved_config.scale_offset, "77"));
    scale_apply_queued_config();
    assert(scale_get_offset() == 77);

    assert(scale_request_calibration(100, &id));
    for (unsigned i = 0; i < 20; ++i) scale_operation_loop();
    JsonDocument newer_factor;
    newer_factor["scale_cal_factor"] = "-3";
    JsonObject factor_body = newer_factor.as<JsonObject>();
    assert(!coffee_scale_config_apply(factor_body));
    callbacks.loop();
    scale_operation_loop();
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Failed);
    assert(!strcmp(status.error, "configuration superseded operation"));
    assert(!strcmp(saved_config.scale_cal_factor, "-3"));
    scale_apply_queued_config();

    assert(scale_request_tare(&id));
    for (unsigned i = 0; i < 20; ++i) scale_operation_loop();
    JsonDocument newer_offset;
    newer_offset["scale_offset"] = "33";
    JsonObject offset_body = newer_offset.as<JsonObject>();
    assert(!coffee_scale_config_apply(offset_body));
    callbacks.loop();
    scale_operation_loop();
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Failed);
    assert(!strcmp(status.error, "configuration superseded operation"));
    assert(!strcmp(saved_config.scale_offset, "33"));
    scale_apply_queued_config();

    save_ok = false;
    assert(scale_request_tare(&id));
    for (unsigned i = 0; i < 20; ++i) scale_operation_loop();
    callbacks.loop();
    scale_operation_loop();
    assert(scale_operation_status(id, status) && status.state == ScaleOperationState::Failed);
    assert(!scale_request_tare_no_persist());
    assert(!scale_request_calibration(100));
}
