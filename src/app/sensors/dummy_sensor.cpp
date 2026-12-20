#include "dummy_sensor.h"

#if HAS_SENSOR_DUMMY

#include "log_manager.h"
#include "sensor_manager.h"
#include "../ble_telemetry.h"
#include <esp_system.h>

static DummySensor g_dummy_sensor;

bool DummySensor::begin() {
		if (_initialized) return _available;
		_initialized = true;

		// Seed Arduino RNG with hardware entropy for repeatable test variance.
		randomSeed((unsigned long)esp_random());

		_available = true;
		LOGI("Sensor", "Dummy sensor enabled");
		return true;
}

void DummySensor::update() {
		// Generate a synthetic value in a stable range for dashboards.
		const long r = random(0, 10000); // 0..9999
		_value = (float)r / 100.0f;      // 0.00..99.99

		#if HAS_BLE
		// Publish as BTHome v2 temperature (object id 0x02, sint16 in 0.01 C units).
		ble_telemetry_set_s16(0x02, (int16_t)(_value * 100.0f));
		#endif
}

void DummySensor::appendJson(JsonObject &doc) {
		if (!_available) return;

		update();
		sensor_manager_set_number(doc, "dummy_value", _value, true);
}

static void dummy_init() {
		g_dummy_sensor.begin();
}

static void dummy_sample(JsonObject &doc) {
		g_dummy_sensor.appendJson(doc);
}

void register_dummy_sensor(SensorRegistry &registry) {
		static const SensorField fields[] = {{"dummy_value", "Synthetic value from 0 to 99.99.", "", "42.5"}};
		SensorCallbacks callbacks = {};
		callbacks.name = "DUMMY";
		callbacks.init = dummy_init;
		callbacks.sample = dummy_sample;
		callbacks.fields = fields;
		callbacks.field_count = sizeof(fields) / sizeof(fields[0]);
		registry.add(callbacks);
}

#endif // HAS_SENSOR_DUMMY
