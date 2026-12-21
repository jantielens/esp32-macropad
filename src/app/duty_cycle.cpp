#include "duty_cycle.h"

#include "ble_telemetry.h"
#include "config_manager.h"
#include "device_class.h"
#include "ha_native.h"
#include "log_manager.h"
#include "power_config.h"
#include "power_manager.h"
#include "sensors/sensor_manager.h"
#include "wifi_manager.h"

bool duty_cycle_run(DeviceConfig *config) {
		if (!config) return false;

		const PowerMode mode = power_manager_get_current_mode();
		LOGI("Duty", "Start (mode=%s)", power_config_power_mode_to_string(mode));

		// Route to a registered device class if one owns this mode. No-op
		// until a class registers (Phase 2 wires the e-paper class here).
		if (const DeviceClass *dc = device_class_find_by_mode(mode)) {
				if (dc->run_duty_cycle) {
						return dc->run_duty_cycle(config);
				}
		}

		sensor_manager_sample_once();

#if HAS_BLE
		if (mode == PowerMode::DutyCycleBle) {
				const uint8_t burst = config->ble_burst_count > 0
						? config->ble_burst_count
						: BLE_TELEMETRY_DEFAULT_BURST_COUNT;
				const uint16_t interval = config->ble_adv_interval_ms > 0
						? config->ble_adv_interval_ms
						: BLE_TELEMETRY_DEFAULT_ADV_INTERVAL_MS;
				if (!ble_telemetry_advertise_burst(burst, interval)) {
						LOGW("Duty", "BLE telemetry burst returned false (no data?)");
				}
				power_manager_sleep_for(config->duty_cycle_wake_seconds);
				return true;
		}
#endif

#if HAS_HOME_ASSISTANT
		if (ha_native_state() == HaNativeState::NotConfigured) {
				LOGI("Duty", "Skipping ESPHome API while unpaired; use Config or Always-On mode to pair");
				power_manager_sleep_for(config->duty_cycle_wake_seconds);
				return false;
		}

		const bool connected = wifi_manager_connect(config, true);
		if (!connected) {
				const uint32_t backoff = power_manager_note_wifi_failure(
						config->duty_cycle_wake_seconds, config->wifi_backoff_max_seconds);
				power_manager_sleep_for(backoff);
				return false;
		}

		power_manager_note_wifi_success();
		wifi_manager_start_mdns(config);
		ha_native_add_mdns();
		const bool delivered = ha_native_start_duty_cycle(5000);
		if (!delivered) LOGW("Duty", "Home Assistant state delivery did not complete before timeout");
		power_manager_sleep_for(config->duty_cycle_wake_seconds);
		return delivered;
#else
		LOGE("Duty", "ESPHome API is unavailable on this board");
		power_manager_sleep_for(config->duty_cycle_wake_seconds);
		return false;
#endif
}
