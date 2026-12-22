#ifndef POWER_CONFIG_H
#define POWER_CONFIG_H

#include "config_manager.h"

enum class PowerMode {
		AlwaysOn,
		Offline,         // interactive runtime, Wi-Fi enabled only by explicit command
		DutyCycle,        // duty_cycle_ha (wake -> WiFi -> Home Assistant state -> sleep)
		DutyCycleBle,     // duty_cycle_ble  (wake -> BLE BTHome adv burst -> sleep, no WiFi)
		DutyCycleEpaperFrame,  // duty_cycle_epaper_frame (wake -> WiFi -> fetch image -> render -> sleep)
		Config,
		Ap
};

PowerMode power_config_parse_power_mode(const DeviceConfig *config);

const char *power_config_power_mode_to_string(PowerMode mode);

#endif // POWER_CONFIG_H
