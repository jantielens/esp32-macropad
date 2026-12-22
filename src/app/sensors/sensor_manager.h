#ifndef SENSOR_MANAGER_H
#define SENSOR_MANAGER_H

#include "board_config.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#if HAS_BATTERY_INFO
#include "../battery_info.h"
#endif

struct SensorField {
	const char *key;
	const char *summary;
	const char *unit = nullptr;
	const char *example_value = nullptr;
	float report_min_change = 0;
};

struct SensorReportPolicy {
	uint32_t min_interval_ms;
	uint32_t max_interval_ms;
};

constexpr size_t SENSOR_MANAGER_MAX_FIELDS = 32;
constexpr size_t SENSOR_MANAGER_MAX_FIELDS_PER_PROVIDER = 8;
constexpr size_t SENSOR_INSTANCE_ID_MAX_LEN = 24;
constexpr size_t SENSOR_MEASUREMENT_KEY_MAX_LEN = 32;
constexpr size_t SENSOR_LOCAL_KEY_MAX_LEN =
	SENSOR_INSTANCE_ID_MAX_LEN + 1 + SENSOR_MEASUREMENT_KEY_MAX_LEN;

struct SensorCallbacks {
	const char *name;
	void (*init)();
	// Optional per-loop handler for ISR-deferred work.
	bool (*loop)();
	void (*sample)(JsonObject &doc);
	uint32_t sample_interval_ms = 2000;
	bool event_driven = false;
	const SensorField *fields;
	size_t field_count;
#if HAS_BATTERY_INFO
	const BatteryProvider *battery = nullptr;
#endif
	const char *instance_id = nullptr;
	uint32_t report_min_interval_ms = 0;
	uint32_t report_max_interval_ms = 0;
};


class SensorRegistry {
public:
	bool add(const SensorCallbacks &callbacks);
};

// Implemented in sensors.cpp to register all enabled sensors.
void sensor_manager_register_all(SensorRegistry &registry);

// Sensor manager lifecycle
void sensor_manager_init();

// Optional: per-loop handler for event-driven sensors (safe, non-ISR context).
void sensor_manager_loop();

void sensor_manager_sample_once();
bool sensor_manager_get_number(const char *key, double *value, bool *is_bool = nullptr);
bool sensor_manager_get_uint32(const char *key, uint32_t *value);
#if HAS_BATTERY_INFO
void sensor_manager_get_battery(BatterySnapshot &snapshot);
// For event-driven battery providers whose owning driver already samples.
void sensor_manager_record_battery(const BatterySample &sample);
#endif
size_t sensor_manager_field_count();
const SensorField *sensor_manager_field_at(size_t index);
const char *sensor_manager_key_at(size_t index);
bool sensor_manager_field_report_policy_at(size_t index, SensorReportPolicy &policy);
#if HAS_BATTERY_INFO
bool sensor_manager_battery_report_policy(SensorReportPolicy &policy);
#endif

// Append cached sensor readings into the API payload.
void sensor_manager_append_api(JsonObject &doc);

// Small JSON helpers to reduce per-sensor boilerplate.
// These write either a value or null based on a `valid` flag.
void sensor_manager_set_number(JsonObject &doc, const char *key, float value, bool valid);
void sensor_manager_set_bool(JsonObject &doc, const char *key, bool value, bool valid);

#endif // SENSOR_MANAGER_H
