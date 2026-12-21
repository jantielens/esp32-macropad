#pragma once

// ==========================================================================
// Board Overrides: esp32c3-withsensors
// ==========================================================================


// Headless board: no display, touch, audio, or BLE HID keyboard.
#define HAS_DISPLAY false
#define HAS_TOUCH false
#define HAS_AUDIO false
#define HAS_BLE_HID false
#define HAS_MCP false

// Keep unattended recovery boots brief on battery power.
#define CONFIG_DEFAULT_PORTAL_IDLE_SECONDS 30

// The OTA-only partition table has no filesystem partition, so omit the
// unusable portal/MCP storage browser and preserve firmware space.
#define HAS_STORAGE_BROWSER false
#define HAS_FILESYSTEM false

// ESP32-C3 only has ~320 KB internal SRAM, most of it consumed by WiFi softAP
// + lwIP + AsyncTCP. Shrink the HTTP streaming chunk size so each TX pbuf
// allocation fits comfortably in the small fragmented DMA-internal heap that
// remains after softAP brings up its DHCP/DNS pools. Without this the
// portal assets stall mid-stream with `transport_drv_sta_tx` pbuf alloc
// failures (size ~2.3 KB requested vs ~1.6 KB largest free).
#define HTTP_STREAM_CHUNK_SIZE 1024

// Limit softAP to a single concurrent client. The default (4) reserves
// per-station buffers in DMA-internal RAM that we cannot spare on the C3.
// One client is sufficient for first-time provisioning.
#define AP_MAX_CONNECTIONS 1

// Enable BTHome v2 BLE telemetry (duty_cycle_ble mode).
#define HAS_BLE true
// Telemetry uses BTHome; this node has no Home Assistant Wi-Fi connection.
#define HAS_HOME_ASSISTANT false

// GPIO9 remains available as the boot-hold configuration-mode input, but this
// headless target does not compile runtime hardware-button actions.
#define HAS_BUTTON false
#define HAS_CONFIG_MODE_BUTTON true

// Boot-hold configuration-mode GPIO.
#define BUTTON_PIN 9
// Button polarity (active-low)
#define BUTTON_ACTIVE_LOW true

// Enable BME280 sensor sample
#define HAS_SENSOR_BME280 false

// Enable LD2410 OUT pin presence sample
#define HAS_SENSOR_LD2410_OUT false

// Enable dummy sensor sample (synthetic value)
#define HAS_SENSOR_DUMMY true

// Enable power-on burst config trigger (no reliable user button)
#define POWERON_CONFIG_BURST_ENABLED true

// Sensor I2C pins (ESP32-C3 Super Mini defaults)
// Set to -1 to use Wire defaults if needed.
#define SENSOR_I2C_SDA 8
// SCL moved to GPIO10 to keep GPIO9 free for boot-hold configuration mode.
#define SENSOR_I2C_SCL 10

// LD2410 OUT pin (presence)
#define LD2410_OUT_PIN 4

// Optional: BME280 address (0x76 or 0x77)
// #define BME280_I2C_ADDR 0x76
