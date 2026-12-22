#include "ld2410_out_sensor.h"

#if HAS_SENSOR_LD2410_OUT

#include "log_manager.h"
#include "sensor_manager.h"

static Ld2410OutSensor g_ld2410_out;

static void IRAM_ATTR ld2410_out_isr() {
		// ISR should be minimal; just flag state changes.
		g_ld2410_out.handleChangeFromISR();
}

bool Ld2410OutSensor::begin() {
		if (_initialized) return _available;
		_initialized = true;

		if (LD2410_OUT_PIN < 0) {
				_available = false;
				LOGW("Sensor", "LD2410 OUT pin not configured");
				return false;
		}

		// OUT pin is a digital presence signal.
		pinMode(LD2410_OUT_PIN, INPUT_PULLDOWN);
		_presence = digitalRead(LD2410_OUT_PIN) == HIGH;
		_available = true;

		attachInterrupt(digitalPinToInterrupt(LD2410_OUT_PIN), ld2410_out_isr, CHANGE);
		LOGI("Sensor", "LD2410 OUT ready on GPIO%d", LD2410_OUT_PIN);
		return true;
}

void Ld2410OutSensor::handleChangeFromISR() {
		const unsigned long now = millis();
		if (_last_isr_ms != 0 && (now - _last_isr_ms) < (unsigned long)LD2410_OUT_DEBOUNCE_MS) {
				return;
		}
		_last_isr_ms = now;

		// ISR only updates volatile state; sensor work runs in normal context.
		_presence = (digitalRead(LD2410_OUT_PIN) == HIGH);
		_changed = true;
}

void Ld2410OutSensor::consumeChangeLog(bool presence) {
		LOGI("Sensor", "LD2410 presence: %s", presence ? "true" : "false");
}

bool Ld2410OutSensor::loop() {
		if (!_available) return false;

		bool changed = false;
		bool presence = false;

		// Snapshot ISR-updated state atomically.
		noInterrupts();
		if (_changed) {
				changed = true;
				presence = _presence;
				_changed = false;
		}
		interrupts();

		if (changed) {
				consumeChangeLog(presence);
		}

		return changed;
}

void Ld2410OutSensor::appendJson(JsonObject &doc) {
		// Expose presence in /api/health.sensors (null if unavailable).
		sensor_manager_set_bool(doc, "presence", _presence, _available);
}

static void ld2410_out_init() {
		g_ld2410_out.begin();
}

static void ld2410_out_sample(JsonObject &doc) {
		g_ld2410_out.appendJson(doc);
}

static bool ld2410_out_loop() {
		return g_ld2410_out.loop();
}

void register_ld2410_out_sensor(SensorRegistry &registry) {
		static const SensorField fields[] = {{"presence", "Presence detected: 1 or 0.", "", "1"}};
		SensorCallbacks callbacks = {};
		callbacks.name = "LD2410_OUT";
		callbacks.init = ld2410_out_init;
		callbacks.loop = ld2410_out_loop;
		callbacks.sample = ld2410_out_sample;
		callbacks.event_driven = true;
		callbacks.fields = fields;
		callbacks.field_count = sizeof(fields) / sizeof(fields[0]);
		registry.add(callbacks);
}

#endif // HAS_SENSOR_LD2410_OUT
