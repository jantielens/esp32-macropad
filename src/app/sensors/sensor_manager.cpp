#include "sensor_manager.h"

#include "board_config.h"
#include "config_psram.h"
#include "log_manager.h"
#include "ota_activity.h"
#include <atomic>
#include <math.h>

#ifdef ARDUINO_ARCH_ESP32
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
static StaticSemaphore_t g_cache_mutex_storage;
static SemaphoreHandle_t g_cache_mutex = xSemaphoreCreateMutexStatic(&g_cache_mutex_storage);
static StaticSemaphore_t g_registry_mutex_storage;
static SemaphoreHandle_t g_registry_mutex = xSemaphoreCreateMutexStatic(&g_registry_mutex_storage);
class SensorCacheLock {
public:
	explicit SensorCacheLock(SemaphoreHandle_t mutex = g_cache_mutex) : mutex_(mutex) {
		xSemaphoreTake(mutex_, portMAX_DELAY);
	}
	~SensorCacheLock() { xSemaphoreGive(mutex_); }
private:
	SemaphoreHandle_t mutex_;
};
#else
#include <mutex>
static std::mutex g_cache_mutex;
static std::mutex g_registry_mutex;
using SensorCacheLock = std::lock_guard<std::mutex>;
#endif

static std::atomic<bool> g_sensor_manager_initialized{false};
static std::atomic<bool> g_sensor_registry_built{false};

static constexpr size_t kMaxSensors = 8;
using GeneratedSensorKey = char[SENSOR_LOCAL_KEY_MAX_LEN + 1];
struct SensorEntry {
	SensorCallbacks callbacks = {};
	GeneratedSensorKey *generated_keys = nullptr;
	const char *local_key(size_t field) const {
		return generated_keys ? generated_keys[field] : callbacks.fields[field].key;
	}
	JsonDocument readings;
	uint32_t last_sample_ms = 0;
	bool sampled = false;
	bool pending_sample = false;
#if HAS_BATTERY_INFO
	bool battery_failed = false;
#endif
};
static SensorEntry g_sensors[kMaxSensors];
static size_t g_sensor_count = 0;
static bool g_sampled_once = false;
#if HAS_BATTERY_INFO
static BatteryCache g_battery_cache;
static bool g_battery_registered = false;
static bool g_battery_external_samples = false;
#endif

static void build_registry_locked() {
		if (g_sensor_registry_built.load(std::memory_order_relaxed)) return;

		SensorRegistry registry;
		// Sensor adapters self-register here (see sensors.cpp).
		sensor_manager_register_all(registry);

		g_sensor_registry_built.store(true, std::memory_order_release);

		if (g_sensor_count == 0) {
				LOGI("Sensor", "No sensors enabled");
		}
}

static void ensure_registry_built() {
		if (g_sensor_registry_built.load(std::memory_order_acquire)) return;
		SensorCacheLock lock(g_registry_mutex);
		build_registry_locked();
}

static bool valid_identifier(const char *identifier, size_t max_length) {
	if (!identifier || !identifier[0]) return false;
	const size_t length = strlen(identifier);
	if (length > max_length || identifier[length - 1] == '_' ||
			(identifier[0] < 'a' || identifier[0] > 'z')) return false;
	for (size_t index = 0; index < length; ++index) {
		const char character = identifier[index];
		if (!((character >= 'a' && character <= 'z') ||
				(character >= '0' && character <= '9') || character == '_')) return false;
	}
	return true;
}

static bool reserved_local_key(const char *key) {
	static const char *const reserved[] = {
		"wifi_signal", "internal_heap_free", "screen_on", "active_screen", "restart",
		"automation_event", "speaker", "epaper_refresh_result", "save_snapshot",
	};
	for (const char *reserved_key : reserved) {
		if (strcmp(key, reserved_key) == 0) return true;
	}
#if HAS_BATTERY_INFO
	for (size_t index = 0; index < BATTERY_FIELD_COUNT; ++index) {
		if (strcmp(key, battery_field_info(static_cast<BatteryField>(index)).json_key) == 0) return true;
	}
#endif
	return false;
}

bool SensorRegistry::add(const SensorCallbacks &callbacks) {
#if HAS_BATTERY_INFO
		const bool battery = callbacks.battery != nullptr;
#else
		const bool battery = false;
#endif
		if (!callbacks.name || (!battery && (!callbacks.sample || !callbacks.fields || !callbacks.field_count)) ||
				(!callbacks.event_driven && !callbacks.sample_interval_ms)) {
			LOGE("Sensor", "Rejected provider with incomplete registration");
			return false;
		}
		if (callbacks.report_max_interval_ms &&
				callbacks.report_max_interval_ms < callbacks.report_min_interval_ms) {
			LOGE("Sensor", "%s has a maximum report interval below its minimum", callbacks.name);
			return false;
		}
#if HAS_BATTERY_INFO
		if (battery && ((!callbacks.battery->sample && !callbacks.event_driven) || !callbacks.battery->description ||
				!callbacks.battery->fields || !callbacks.sample_interval_ms || g_battery_registered ||
				callbacks.instance_id)) {
			LOGE("Sensor", "Invalid or duplicate battery provider");
			return false;
		}
#endif
		if (callbacks.instance_id && !valid_identifier(callbacks.instance_id, SENSOR_INSTANCE_ID_MAX_LEN)) {
			LOGE("Sensor", "%s has an invalid instance ID", callbacks.name);
			return false;
		}
		if (!battery && callbacks.field_count > SENSOR_MANAGER_MAX_FIELDS_PER_PROVIDER) {
			LOGE("Sensor", "%s exceeds the per-provider field limit", callbacks.name);
			return false;
		}
		size_t registered_fields = 0;
		for (size_t index = 0; index < g_sensor_count; ++index) {
			const SensorCallbacks &registered = g_sensors[index].callbacks;
			registered_fields += registered.field_count;
			if (!battery && callbacks.instance_id && registered.instance_id &&
					strcmp(callbacks.instance_id, registered.instance_id) == 0) {
				LOGE("Sensor", "Duplicate sensor instance ID: %s", callbacks.instance_id);
				return false;
			}
		}
		if (!battery && registered_fields + callbacks.field_count > SENSOR_MANAGER_MAX_FIELDS) {
			LOGE("Sensor", "Sensor registry exceeds the field limit");
			return false;
		}

		GeneratedSensorKey generated_keys[SENSOR_MANAGER_MAX_FIELDS_PER_PROVIDER];
		const char *candidate_keys[SENSOR_MANAGER_MAX_FIELDS_PER_PROVIDER];
		const size_t instance_len = callbacks.instance_id ? strlen(callbacks.instance_id) : 0;
		for (size_t field = 0; field < callbacks.field_count; ++field) {
			const SensorField &definition = callbacks.fields[field];
			if (!valid_identifier(definition.key, SENSOR_MEASUREMENT_KEY_MAX_LEN) ||
					!definition.summary || !definition.summary[0] ||
					!isfinite(definition.report_min_change) || definition.report_min_change < 0) {
				LOGE("Sensor", "%s has invalid field metadata", callbacks.name);
				return false;
			}
			candidate_keys[field] = definition.key;
			if (instance_len) {
				char *key = generated_keys[field];
				memcpy(key, callbacks.instance_id, instance_len);
				key[instance_len] = '_';
				strcpy(key + instance_len + 1, definition.key);
				candidate_keys[field] = key;
			}
			if (reserved_local_key(candidate_keys[field])) {
				LOGE("Sensor", "%s uses reserved local key: %s", callbacks.name, candidate_keys[field]);
				return false;
			}
			for (size_t previous = 0; previous < field; ++previous) {
				if (strcmp(candidate_keys[field], candidate_keys[previous]) == 0) {
					LOGE("Sensor", "%s repeats local key: %s", callbacks.name, candidate_keys[field]);
					return false;
				}
			}
			for (size_t index = 0; index < g_sensor_count; ++index) {
				const SensorEntry &registered = g_sensors[index];
				for (size_t registered_field = 0; registered_field < registered.callbacks.field_count;
						++registered_field) {
					if (strcmp(candidate_keys[field], registered.local_key(registered_field)) == 0) {
						LOGE("Sensor", "Duplicate local sensor key: %s", candidate_keys[field]);
						return false;
					}
				}
			}
		}
		if (g_sensor_count >= kMaxSensors) {
				LOGW("Sensor", "Sensor registry full (max %u)", (unsigned)kMaxSensors);
				return false;
		}

		GeneratedSensorKey *keys = nullptr;
		if (instance_len) {
			keys = static_cast<GeneratedSensorKey *>(config_psram_alloc(
				callbacks.field_count * sizeof(GeneratedSensorKey), callbacks.name));
			if (!keys) return false;
		}
		SensorEntry &entry = g_sensors[g_sensor_count++];
		entry.callbacks = callbacks;
		entry.generated_keys = keys;
		for (size_t field = 0; field < callbacks.field_count; ++field) {
			if (keys) strcpy(keys[field], candidate_keys[field]);
			entry.readings[callbacks.fields[field].key] = nullptr;
		}
#if HAS_BATTERY_INFO
		if (battery) {
			g_battery_cache.configure(*callbacks.battery, callbacks.sample_interval_ms);
			g_battery_registered = true;
			g_battery_external_samples = callbacks.battery->sample == nullptr;
		}
#endif
		LOGI("Sensor", "Registered: %s", callbacks.name ? callbacks.name : "(unnamed)");
		return true;
}

void sensor_manager_init() {
		if (g_sensor_manager_initialized.load(std::memory_order_acquire)) return;
		SensorCacheLock lock(g_registry_mutex);
		build_registry_locked();
		if (g_sensor_manager_initialized.load(std::memory_order_relaxed)) return;

		for (size_t i = 0; i < g_sensor_count; i++) {
				if (g_sensors[i].callbacks.init) {
						g_sensors[i].callbacks.init();
				}
		}
		g_sensor_manager_initialized.store(true, std::memory_order_release);
}

static void sample_sensor(SensorEntry &sensor, uint32_t now) {
#if HAS_BATTERY_INFO
	if (sensor.callbacks.battery && !sensor.callbacks.battery->sample) {
		sensor.last_sample_ms = now;
		sensor.sampled = true;
		return;
	}
#endif
	JsonDocument sample;
	JsonObject object = sample.to<JsonObject>();
#if HAS_BATTERY_INFO
	BatterySample battery;
	if (sensor.callbacks.battery) {
		sensor.callbacks.battery->sample(battery);
		bool failed = true;
		for (float value : battery.values) failed = failed && !isfinite(value);
		if (failed && !sensor.battery_failed) LOGW("Sensor", "%s battery read failed", sensor.callbacks.name);
		if (!failed && sensor.battery_failed) LOGI("Sensor", "%s battery readings recovered", sensor.callbacks.name);
		sensor.battery_failed = failed;
	}
	else
#endif
		sensor.callbacks.sample(object);
#ifdef ARDUINO_ARCH_ESP32
	SensorCacheLock lock;
#else
	SensorCacheLock lock(g_cache_mutex);
#endif
#if HAS_BATTERY_INFO
	g_battery_cache.tick(millis(), ota_activity_is_active());
	if (sensor.callbacks.battery) g_battery_cache.update(battery);
#endif
	for (size_t field = 0; field < sensor.callbacks.field_count; ++field) {
		const char *key = sensor.callbacks.fields[field].key;
		const JsonVariantConst value = sample[key];
		if (value.isUnbound()) continue;
		if (value.is<bool>() || (value.is<double>() && isfinite(value.as<double>()))) {
			sensor.readings[key] = value;
		} else {
			sensor.readings[key] = nullptr;
		}
	}
	sensor.last_sample_ms = now;
	sensor.sampled = true;
	sensor.pending_sample = false;
}

void sensor_manager_sample_once() {
	sensor_manager_init();
	if (g_sampled_once || ota_activity_is_active()) return;
	g_sampled_once = true;
	for (size_t index = 0; index < g_sensor_count; ++index) {
		sample_sensor(g_sensors[index], millis());
	}
}

void sensor_manager_loop() {
		sensor_manager_init();
#if HAS_BATTERY_INFO
		{
#ifdef ARDUINO_ARCH_ESP32
			SensorCacheLock lock;
#else
			SensorCacheLock lock(g_cache_mutex);
#endif
			g_battery_cache.tick(millis(), ota_activity_is_active());
		}
#endif

		// Per-sensor loop lets event sensors flush ISR-deferred work.
		for (size_t i = 0; i < g_sensor_count; i++) {
				bool changed = false;
				if (g_sensors[i].callbacks.loop) {
						changed = g_sensors[i].callbacks.loop();
				}
				const uint32_t now = millis();
				SensorEntry &sensor = g_sensors[i];
				sensor.pending_sample = sensor.pending_sample || changed;
				if (!ota_activity_is_active() && (!sensor.sampled ||
						(sensor.callbacks.event_driven ? sensor.pending_sample :
						(uint32_t)(now - sensor.last_sample_ms) >= sensor.callbacks.sample_interval_ms))) {
						sample_sensor(sensor, now);
				}
		}
}

#if HAS_BATTERY_INFO
static void append_battery_locked(JsonObject &doc) {
	g_battery_cache.tick(millis(), ota_activity_is_active());
	const BatterySnapshot battery = g_battery_cache.snapshot();
	for (size_t index = 0; index < BATTERY_FIELD_COUNT; ++index) {
		const BatteryField field = static_cast<BatteryField>(index);
		if (!(battery.supported & battery_field_mask(field))) continue;
		const char *key = battery_field_info(field).json_key;
		const float value = battery.readings.get(field);
		if (!isfinite(value)) doc[key] = nullptr;
		else if (field == BatteryField::Status) doc[key] = battery_status_text(value);
		else if (field == BatteryField::ExternalPowerPresent) doc[key] = value != 0;
		else doc[key] = value;
	}
}

#endif

static void append_cached(JsonObject &doc) {
	ensure_registry_built();
#ifdef ARDUINO_ARCH_ESP32
	SensorCacheLock lock;
#else
	SensorCacheLock lock(g_cache_mutex);
#endif
#if HAS_BATTERY_INFO
	append_battery_locked(doc);
#endif
	for (size_t index = 0; index < g_sensor_count; ++index) {
		const SensorEntry &sensor = g_sensors[index];
		for (size_t field = 0; field < sensor.callbacks.field_count; ++field) {
			doc[sensor.local_key(field)] = sensor.readings[sensor.callbacks.fields[field].key];
		}
	}
}

void sensor_manager_append_api(JsonObject &doc) { append_cached(doc); }

#if HAS_BATTERY_INFO
void sensor_manager_get_battery(BatterySnapshot &snapshot) {
	ensure_registry_built();
#ifdef ARDUINO_ARCH_ESP32
	SensorCacheLock lock;
#else
	SensorCacheLock lock(g_cache_mutex);
#endif
	g_battery_cache.tick(millis(), ota_activity_is_active());
	snapshot = g_battery_cache.snapshot();
}

void sensor_manager_record_battery(const BatterySample &sample) {
	ensure_registry_built();
#ifdef ARDUINO_ARCH_ESP32
	SensorCacheLock lock;
#else
	SensorCacheLock lock(g_cache_mutex);
#endif
	if (!g_battery_external_samples) {
		LOGE("Sensor", "Battery sample received without an externally sampled provider");
		return;
	}
	g_battery_cache.tick(millis(), ota_activity_is_active());
	g_battery_cache.update(sample);
}
#endif

bool sensor_manager_get_number(const char *key, double *value, bool *is_bool) {
	if (!key || !value) return false;
	ensure_registry_built();
#ifdef ARDUINO_ARCH_ESP32
	SensorCacheLock lock;
#else
	SensorCacheLock lock(g_cache_mutex);
#endif
	for (size_t index = g_sensor_count; index > 0; --index) {
		const SensorEntry &sensor = g_sensors[index - 1];
		for (size_t field = 0; field < sensor.callbacks.field_count; ++field) {
			if (strcmp(sensor.local_key(field), key) != 0) continue;
			const JsonVariantConst reading = sensor.readings[sensor.callbacks.fields[field].key];
			if (reading.isNull()) return false;
			const bool boolean = reading.is<bool>();
			if (is_bool) *is_bool = boolean;
			*value = boolean ? (reading.as<bool>() ? 1.0 : 0.0) : reading.as<double>();
			return true;
		}
	}
	return false;
}

bool sensor_manager_get_uint32(const char *key, uint32_t *value) {
	if (!key || !value) return false;
	double number = 0;
	bool is_bool = false;
	if (!sensor_manager_get_number(key, &number, &is_bool) || is_bool ||
			number < 0 || number > UINT32_MAX || floor(number) != number) return false;
	*value = static_cast<uint32_t>(number);
	return true;
}

size_t sensor_manager_field_count() {
	ensure_registry_built();
	size_t count = 0;
	for (size_t index = 0; index < g_sensor_count; ++index) count += g_sensors[index].callbacks.field_count;
	return count;
}

const SensorField *sensor_manager_field_at(size_t index) {
	ensure_registry_built();
	for (size_t sensor = 0; sensor < g_sensor_count; ++sensor) {
		const SensorCallbacks &callbacks = g_sensors[sensor].callbacks;
		if (index < callbacks.field_count) return &callbacks.fields[index];
		index -= callbacks.field_count;
	}
	return nullptr;
}

const char *sensor_manager_key_at(size_t index) {
	ensure_registry_built();
	for (size_t sensor = 0; sensor < g_sensor_count; ++sensor) {
		const SensorEntry &entry = g_sensors[sensor];
		if (index < entry.callbacks.field_count) return entry.local_key(index);
		index -= entry.callbacks.field_count;
	}
	return nullptr;
}

bool sensor_manager_field_report_policy_at(size_t index, SensorReportPolicy &policy) {
	ensure_registry_built();
	for (size_t sensor = 0; sensor < g_sensor_count; ++sensor) {
		const SensorCallbacks &callbacks = g_sensors[sensor].callbacks;
		if (index < callbacks.field_count) {
			policy.min_interval_ms = callbacks.report_min_interval_ms;
			policy.max_interval_ms = callbacks.report_max_interval_ms;
			return true;
		}
		index -= callbacks.field_count;
	}
	return false;
}

#if HAS_BATTERY_INFO
bool sensor_manager_battery_report_policy(SensorReportPolicy &policy) {
	ensure_registry_built();
	for (size_t index = 0; index < g_sensor_count; ++index) {
		const SensorCallbacks &callbacks = g_sensors[index].callbacks;
		if (!callbacks.battery) continue;
		policy.min_interval_ms = callbacks.report_min_interval_ms;
		policy.max_interval_ms = callbacks.report_max_interval_ms;
		return true;
	}
	return false;
}
#endif

void sensor_manager_set_number(JsonObject &doc, const char *key, float value, bool valid) {
		if (!key || strlen(key) == 0) return;
		if (valid) {
				doc[key] = value;
		} else {
				doc[key] = nullptr;
		}
}

void sensor_manager_set_bool(JsonObject &doc, const char *key, bool value, bool valid) {
		if (!key || strlen(key) == 0) return;
		if (valid) {
				doc[key] = value;
		} else {
				doc[key] = nullptr;
		}
}
