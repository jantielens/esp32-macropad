#include <ArduinoJson.h>
#include <cassert>
#include <string>

#include "config_manager.h"
#include "device_classes/coffee_scale/coffee_scale_config_validation.h"
#include "device_classes/coffee_scale/coffee_scale_config.h"
#include "device_classes/coffee_scale/scale_hal.h"

static float applied_factor;
static long applied_offset;
static uint8_t applied_preset;
DeviceConfig device_config;
bool config_manager_save(const DeviceConfig*) { return true; }
#if HAS_SENSOR_HX711
#define TEST_SENSOR(name) hx711_##name
#else
#define TEST_SENSOR(name) nau7802_##name
#endif
void TEST_SENSOR(set_calibration)(float value) { applied_factor = value; }
void TEST_SENSOR(set_offset)(long value) { applied_offset = value; }
void TEST_SENSOR(apply_preset)(uint8_t value) { applied_preset = value; }
float TEST_SENSOR(get_weight)() { return 0; }
float TEST_SENSOR(get_weight_ema)() { return 0; }
float TEST_SENSOR(get_flow_rate)() { return 0; }
bool TEST_SENSOR(is_available)() { return true; }
float TEST_SENSOR(get_calibration_factor)() { return applied_factor; }
long TEST_SENSOR(get_offset)() { return applied_offset; }
bool TEST_SENSOR(read_raw)(int32_t&) { return false; }
void TEST_SENSOR(reset_smoothing)() {}
#undef TEST_SENSOR
const char* scale_smoothing_preset_name(uint8_t) { return "test"; }

static bool valid(const char* json) {
    JsonDocument doc;
    assert(!deserializeJson(doc, json));
    JsonObject body = doc.as<JsonObject>();
    return coffee_scale_config_validate(body) == nullptr;
}

int main() {
    float factor = 0.0f;
    int32_t offset = 0;
    assert(coffee_scale_parse_factor("-1e-40", factor) && factor < 0.0f);
    assert(!coffee_scale_parse_factor("nan", factor));
    assert(!coffee_scale_parse_factor("1x", factor));
    assert(coffee_scale_parse_offset("-2147483648", offset) && offset == INT32_MIN);
    assert(!coffee_scale_parse_offset("2147483648", offset));
    assert(valid("{}"));
    assert(valid(R"({"scale_cal_factor":"-123.25","scale_offset":"-2147483648","scale_smoothing":2})"));
    assert(valid(R"({"scale_cal_factor":"0.001","scale_offset":"2147483647"})"));
    assert(valid(R"({"scale_cal_factor":"-1e-40"})"));
    assert(valid(R"({"scale_offset":"0"})"));
    assert(valid(R"({"scale_smoothing":"1"})"));
    for (const char* value : {"0", "-0", "nan", "inf", "1e99", "1x", " 1", ""}) {
        std::string input = std::string("{\"scale_cal_factor\":\"") + value + "\"}";
        assert(!valid(input.c_str()));
    }
    assert(!valid(R"({"scale_cal_factor":1})"));
    assert(!valid(R"({"scale_cal_factor":"1\u00002"})"));
    assert(!valid(R"({"scale_cal_factor":"12345678901234567890123456789012"})"));
    for (const char* value : {"2147483648", "-2147483649", "1.0", "1x", ""}) {
        std::string input = std::string("{\"scale_offset\":\"") + value + "\"}";
        assert(!valid(input.c_str()));
    }
    assert(!valid(R"({"scale_smoothing":3})"));
    assert(!valid(R"({"scale_smoothing":-1})"));
    assert(!valid(R"({"scale_smoothing":1.5})"));
    assert(!valid(R"({"scale_smoothing":"1.0"})"));
    assert(!valid(R"({"scale_smoothing":null})"));

    Preferences prefs;
    Preferences::strings["scale_cal"] = "-0.001";
    Preferences::strings["scale_ofs"] = "-2147483648";
    coffee_scale_config_defaults();
    coffee_scale_config_load(prefs);
    assert(applied_factor < 0 && applied_offset == INT32_MIN);

    Preferences::strings["scale_cal"] = "nan";
    Preferences::strings["scale_ofs"] = "2147483648";
    coffee_scale_config_load(prefs);
    assert(applied_factor == 1.0f && applied_offset == 0);
    CoffeeScaleConfig config;
    coffee_scale_config_snapshot(config);
    assert(std::string(config.scale_cal_factor) == "1.0");
    assert(std::string(config.scale_offset) == "0");

    Preferences::strings["scale_cal"] = std::string(COFFEE_SCALE_CAL_MAX_LEN, '1');
    Preferences::strings["scale_ofs"] = std::string(COFFEE_SCALE_CAL_MAX_LEN, '2');
    coffee_scale_config_load(prefs);
    assert(applied_factor == 1.0f && applied_offset == 0);

    float updated_factor = -0.00001f;
    JsonDocument queued;
    queued["scale_cal_factor"] = "-0.00001";
    queued["scale_offset"] = "-2147483648";
    JsonObject queued_body = queued.as<JsonObject>();
    assert(!coffee_scale_config_apply(queued_body));
    queued.clear();
    queued["scale_smoothing"] = 2;
    queued_body = queued.as<JsonObject>();
    assert(!coffee_scale_config_apply(queued_body));
    assert(applied_factor == 1.0f && applied_offset == 0 && applied_preset == 1);
    scale_apply_queued_config();
    assert(applied_factor == updated_factor && applied_offset == INT32_MIN && applied_preset == 2);
    queued.clear();
    queued["scale_offset"] = "42";
    queued_body = queued.as<JsonObject>();
    assert(!coffee_scale_config_apply(queued_body));
    scale_apply_queued_config();
    assert(applied_factor == updated_factor && applied_offset == 42 && applied_preset == 2);

    JsonDocument partial;
    assert(!deserializeJson(partial, R"({"scale_offset":"-123","scale_smoothing":"0"})"));
    JsonObject partial_body = partial.as<JsonObject>();
    assert(coffee_scale_config_apply(partial_body) == nullptr);
    coffee_scale_config_snapshot(config);
    assert(std::string(config.scale_offset) == "-123");
    assert(std::string(config.scale_cal_factor) == "-0.00001");
    assert(applied_offset == 42);
    scale_apply_queued_config();
    assert(applied_offset == -123 && applied_preset == 0 && applied_factor == updated_factor);
    assert(coffee_scale_config_save(prefs));
    assert(Preferences::strings["scale_ofs"] == "-123");

    JsonDocument invalid_update;
    assert(!deserializeJson(invalid_update, R"({"scale_offset":"4","scale_cal_factor":"0"})"));
    JsonObject invalid_body = invalid_update.as<JsonObject>();
    assert(coffee_scale_config_apply(invalid_body) != nullptr);
    coffee_scale_config_snapshot(config);
    assert(std::string(config.scale_offset) == "-123");
    scale_apply_queued_config();
    assert(applied_offset == -123);

    JsonDocument concurrent;
    concurrent["scale_cal_factor"] = "-12.5";
    concurrent["scale_offset"] = "200";
    concurrent["scale_smoothing"] = 2;
    JsonObject concurrent_body = concurrent.as<JsonObject>();
    assert(!coffee_scale_config_apply(concurrent_body));
    const int32_t measured_offset = 300;
    coffee_scale_config_commit_sensor(nullptr, &measured_offset);
    coffee_scale_config_snapshot(config);
    assert(std::string(config.scale_cal_factor) == "-12.5");
    assert(std::string(config.scale_offset) == "300");
    assert(config.scale_smoothing == 2);
    scale_apply_queued_config();
    assert(applied_factor == -12.5f && applied_offset == -123 && applied_preset == 2);
    JsonDocument newer;
    newer["scale_offset"] = "400";
    JsonObject newer_body = newer.as<JsonObject>();
    assert(!coffee_scale_config_apply(newer_body));
    scale_apply_queued_config();
    assert(applied_offset == 400);

    coffee_scale_config_defaults();
    coffee_scale_config_load(prefs);
    assert(applied_offset == -123 && applied_factor == updated_factor);
    return 0;
}
