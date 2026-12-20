#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <stdint.h>
#include "ble_backend_selection.h"


// Per-button definition supplied by boards via HW_BUTTON_DEFS (see the
// "Hardware Button Actions" section below). Defined before the Phase 1
// override include so board_overrides.h can declare a typed HW_BUTTON_DEFS
// array using this struct. C++ only — board_config.h is also included from
// vendored C driver units, which neither use nor understand this type.
#ifdef __cplusplus
struct HwButtonDef {
    uint8_t pin;          // GPIO pin
    bool active_low;      // true when pressed reads LOW
    char label[12];       // human-readable label shown in the portal
};
#endif

// ============================================================================
// Board Configuration - Two-Phase Include Pattern
// ============================================================================
// This file provides default configuration for all boards using a two-phase
// include pattern:
//
// Phase 1: Load board-specific overrides first (if they exist)
// Phase 2: Define defaults using #ifndef guards (only if not already defined)
//
// To customize for a specific board, create: src/boards/[board-name]/board_overrides.h
// The build system will automatically detect and include board-specific overrides.
//
// Example board-specific override:
//   src/boards/jc3248w535/board_overrides.h

// ============================================================================
// Phase 1: Load Board-Specific Overrides
// ============================================================================
// build.sh defines BOARD_HAS_OVERRIDE when a board override directory exists
// and adds that directory to the include path. Board-specific settings are
// loaded first so they can override the defaults below.

#ifdef BOARD_HAS_OVERRIDE
#include "board_overrides.h"
#endif

// Select the LCD appearance unless the board chooses another profile.
#ifndef APPEARANCE_PROFILE
#define APPEARANCE_PROFILE APPEARANCE_PROFILE_LCD
#endif
#include "appearance_profile.h"

// BLE implementation; existing boards retain the bundled Arduino core backend.
#ifndef BLE_BACKEND
#define BLE_BACKEND BLE_BACKEND_ARDUINO_CORE
#endif
#if BLE_BACKEND != BLE_BACKEND_ARDUINO_CORE && BLE_BACKEND != BLE_BACKEND_NIMBLE_ARDUINO
#error "Invalid BLE_BACKEND: select BLE_BACKEND_ARDUINO_CORE or BLE_BACKEND_NIMBLE_ARDUINO"
#endif

// Keep LVGL fast paths in IRAM on S3 by default; boards may trade speed for SRAM.
#ifndef LVGL_FAST_MEM_IN_IRAM
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define LVGL_FAST_MEM_IN_IRAM true
#else
#define LVGL_FAST_MEM_IN_IRAM false
#endif
#endif

// Repo-owned PSRAM capability alias, derived from the Arduino core's
// BOARD_HAS_PSRAM (defined by PSRAM-enabled board menus / FQBN options). Safe
// default of 0 so a board that does not advertise PSRAM is treated as
// PSRAM-less. A board may force it on in board_overrides.h with
// `#define HAS_PSRAM 1` (evaluated before this block via the #ifndef guard).
#ifndef HAS_PSRAM
#  ifdef BOARD_HAS_PSRAM
#    define HAS_PSRAM 1
#  else
#    define HAS_PSRAM 0
#  endif
#endif

#if BLE_BACKEND == BLE_BACKEND_NIMBLE_ARDUINO && !HAS_PSRAM
#error "NimBLE-Arduino broadcast profile requires HAS_PSRAM; use the core backend otherwise"
#endif

// Ordinary malloc PSRAM preference threshold in bytes; 0 preserves SDK policy.
#ifndef MALLOC_PSRAM_THRESHOLD_BYTES
#define MALLOC_PSRAM_THRESHOLD_BYTES 512
#endif

// ============================================================================
// Remote Diagnostics
// Include remote log capture, portal assets, and retained-crash retrieval.
#ifndef HAS_REMOTE_LOG
#define HAS_REMOTE_LOG false
#endif

// Enable board-connected USB Serial/JTAG logs; reuse an existing primary CDC.
#ifndef HAS_USB_SERIAL_JTAG_LOG
#define HAS_USB_SERIAL_JTAG_LOG false
#endif

// Rolling record capacity when remote diagnostics are enabled.
#ifndef REMOTE_LOG_BUFFER_RECORDS
#define REMOTE_LOG_BUFFER_RECORDS 256
#endif

// Startup snapshot capacity; defaults to 128 records when remote capture is enabled.
#ifndef REMOTE_LOG_BOOT_RECORDS
#define REMOTE_LOG_BOOT_RECORDS 128
#endif

// Dev/test-only crash API; defaults off on every board and must stay off in production.
#ifndef DEBUG_CRASH_API_ENABLED
#define DEBUG_CRASH_API_ENABLED 0
#endif

// Direct Home Assistant live bindings; independent of MQTT and requires PSRAM.
#ifndef HAS_HA_LIVE
#define HAS_HA_LIVE (HAS_DISPLAY && HAS_PSRAM)
#endif

// External HTTP JSON sources and bindings require a display and PSRAM.
#ifndef HAS_EXTERNAL_DATA
#define HAS_EXTERNAL_DATA (HAS_DISPLAY && HAS_PSRAM)
#endif

#if HAS_EXTERNAL_DATA && (!HAS_DISPLAY || !HAS_PSRAM)
#error "HAS_EXTERNAL_DATA requires HAS_DISPLAY and HAS_PSRAM."
#endif

// Developer-only display profiling; compile out detailed collection and health fields by default.
#ifndef HAS_DISPLAY_DIAGNOSTICS
#define HAS_DISPLAY_DIAGNOSTICS false
#endif

// ============================================================================
// Project Branding
// Human-friendly project name used in the web UI and device name (can be set by build system).
#ifndef PROJECT_DISPLAY_NAME
#define PROJECT_DISPLAY_NAME "ESP32 Device"
#endif

// ============================================================================
// Phase 2: Default Hardware Capabilities
// ============================================================================
// These defaults are only applied if not already defined by board overrides.

// Enable built-in status LED support.
#ifndef HAS_BUILTIN_LED
#define HAS_BUILTIN_LED false
#endif

// Enable MQTT and Home Assistant integration.
#ifndef HAS_MQTT
#define HAS_MQTT true
#endif

// Restore and retain UTC using a board-selected hardware real-time clock.
#ifndef HAS_RTC
#define HAS_RTC false
#endif

#define RTC_DRIVER_NONE 0
#define RTC_DRIVER_PCF8563 1

// Hardware real-time clock implementation; boards must select one when enabled.
#ifndef RTC_DRIVER
#define RTC_DRIVER RTC_DRIVER_NONE
#endif

// PCF8563 address on the board-initialized, mutex-protected Wire0 bus.
#ifndef RTC_I2C_ADDR
#define RTC_I2C_ADDR 0x51
#endif

#if HAS_RTC && RTC_DRIVER == RTC_DRIVER_NONE
#error "HAS_RTC requires a selected RTC_DRIVER."
#endif
#if !HAS_RTC && RTC_DRIVER != RTC_DRIVER_NONE
#error "RTC_DRIVER requires HAS_RTC."
#endif

// Include the persistent weekly or one-shot alarm on pad-capable display builds.
#ifndef ALARM_ENABLED
#define ALARM_ENABLED HAS_DISPLAY
#endif

// Enable the built-in MCP (Model Context Protocol) server (POST /mcp).
// Lets local AI assistants inspect and control the device. Independent of
// HAS_DISPLAY: headless boards still expose read tools and system_command,
// while display-specific tools self-gate on HAS_DISPLAY. Set false to compile
// the feature out entirely (saves flash on constrained or locked-down builds).
#ifndef HAS_MCP
#define HAS_MCP true
#endif

// Enable native extension packages on supported boards. Packages are compiled
// ELF modules loaded from persistent storage at startup.
#ifndef HAS_NATIVE_EXTENSIONS
#  define HAS_NATIVE_EXTENSIONS false
#endif

#if HAS_NATIVE_EXTENSIONS && !HAS_DISPLAY
#  error "HAS_NATIVE_EXTENSIONS requires HAS_DISPLAY."
#endif

#if HAS_NATIVE_EXTENSIONS && defined(CONFIG_IDF_TARGET_ESP32S3)
#  undef NATIVE_EXTENSION_TARGET_ABI
#  define NATIVE_EXTENSION_TARGET_ABI "xtensa-esp32s3"
#endif
#if HAS_NATIVE_EXTENSIONS && defined(CONFIG_IDF_TARGET_ESP32)
#  undef NATIVE_EXTENSION_TARGET_ABI
#  define NATIVE_EXTENSION_TARGET_ABI "xtensa-esp32"
#endif

// Enable a persistent filesystem partition or SD card backend.
#ifndef HAS_FILESYSTEM
#define HAS_FILESYSTEM true
#endif

// Enable the portal and MCP browser for a filesystem partition or SD card.
#ifndef HAS_STORAGE_BROWSER
#define HAS_STORAGE_BROWSER HAS_FILESYSTEM
#endif

// Enable BLE HID keyboard support.
#ifndef HAS_BLE_HID
#define HAS_BLE_HID false
#endif

// Enable native USB HID keyboard, consumer-control, mouse, and gamepad output.
#ifndef HAS_USB_HID
#define HAS_USB_HID false
#endif

// Board has a physical e-paper panel.
#ifndef HAS_EPAPER_PANEL
#define HAS_EPAPER_PANEL false
#endif

// Enable the interactive LVGL e-paper refresh pipeline and portal controls.
#ifndef HAS_LVGL_EPAPER
#define HAS_LVGL_EPAPER false
#endif
// Panel supports the grayscale presentation mode.
#ifndef HAS_EPAPER_GRAYSCALE
#define HAS_EPAPER_GRAYSCALE HAS_LVGL_EPAPER
#endif
// Select the sleep-first E-Paper Frame product class.
#ifndef IS_EPAPER_FRAME
#define IS_EPAPER_FRAME false
#endif

#if HAS_RTC && IS_EPAPER_FRAME
#error "HAS_RTC is not supported by IS_EPAPER_FRAME; RTC updates must be flushed before deep sleep."
#endif

// Interactive LVGL e-paper requires both an e-paper panel and the display stack.
#if HAS_LVGL_EPAPER && (!HAS_EPAPER_PANEL || !HAS_DISPLAY)
#error "HAS_LVGL_EPAPER requires HAS_EPAPER_PANEL and HAS_DISPLAY."
#endif

// The E-Paper Frame runtime owns the sleep-first image-refresh lifecycle.
#if IS_EPAPER_FRAME && (!HAS_EPAPER_PANEL || HAS_DISPLAY)
#error "IS_EPAPER_FRAME requires HAS_EPAPER_PANEL and no LVGL display."
#endif

// Shutter-tester product variant. When true the firmware compiles the
// 3-or-4 sensor photodiode capture engine, shutter binding schemes, session
// storage, and portal pages — and the device identifies as the
// "Shutter Tester" device class (see device_class_registry). Off by default;
// enabled per-board via src/boards/<name>/board_overrides.h.
#ifndef IS_SHUTTER_TESTER
#define IS_SHUTTER_TESTER false
#endif

// Coffee-scale product variant. When true the firmware compiles the load-cell
// sensor drivers (HX711 / NAU7802), scale HAL + brew engine, and the
// brew/scale portal pages — and the device identifies as the
// "Coffee Scale" device class (see device_class_registry). Off by default;
// enabled per-board via src/boards/<name>/board_overrides.h.
#ifndef IS_COFFEE_SCALE
#define IS_COFFEE_SCALE false
#endif

// Darkroom-timer product variant. When true the firmware compiles the
// enlarger/safelight relay controller, the TSL2591 metering sensor, and the
// darkroom timer engines + portal pages — and the device identifies as the
// "Darkroom Timer" device class (see device_class_registry). Off by default;
// enabled per-board via src/boards/<name>/board_overrides.h.
#ifndef IS_DARKROOM_TIMER
#define IS_DARKROOM_TIMER false
#endif

// Voice-assistant product variant. When true the firmware compiles cloud
// transcription, voice actions, transcript bindings, and portal controls.
#ifndef IS_VOICE_ASSISTANT
#define IS_VOICE_ASSISTANT false
#endif

// Feature-rich device classes (shutter tester, coffee scale, darkroom timer,
// Voice Assistant) allocate large scratch/history buffers directly in PSRAM
// with no internal-RAM fallback — a deliberate policy, since these classes are always shipped on
// PSRAM-equipped boards. Enforce it at compile time so a mis-configured board
// fails fast here instead of OOM'ing at runtime.
#if (IS_SHUTTER_TESTER || IS_COFFEE_SCALE || IS_DARKROOM_TIMER || IS_VOICE_ASSISTANT) && !HAS_PSRAM
#  error "Feature-rich device classes require PSRAM."
#endif

#if IS_VOICE_ASSISTANT && (!HAS_AUDIO_INPUT || !HAS_MQTT || !HAS_DISPLAY)
#  error "Voice Assistant requires display, MQTT, and audio input."
#endif

// Enable e-paper wake-button handling (ext1 wake plus short/long press).
#ifndef HAS_EPAPER_FRAME_WAKE_BUTTON
#define HAS_EPAPER_FRAME_WAKE_BUTTON false
#endif

// GPIO used for the e-paper wake button. Must be an RTC-capable input pin
// (typical Inkplate wiring uses GPIO36 with an external pullup).
#ifndef EPAPER_FRAME_BUTTON_PIN
#define EPAPER_FRAME_BUTTON_PIN 36
#endif

// Enable e-paper frontlight control on boards with frontlight hardware.
#ifndef HAS_EPAPER_FRONTLIGHT
#define HAS_EPAPER_FRONTLIGHT false
#endif

// Only TPS65186-backed panels (Inkplate) expose a user-programmable VCOM;
// panels that manage VCOM internally (e.g. IT8951) leave this false.
// Enable the portal VCOM calibration page (TPS65186/Inkplate panels only).
#ifndef HAS_EPAPER_VCOM
#define HAS_EPAPER_VCOM false
#endif

// E-paper full-refresh speed classification. When true, the boot path shows
// a short "Refreshing" splash on button wakes (OG inkplate-dashboard pattern).
// When false (default — most e-paper panels need 6-10 s per full refresh),
// button wakes skip straight to the image fetch to avoid the second waveform.
#ifndef EPAPER_FRAME_FAST_REFRESH
#define EPAPER_FRAME_FAST_REFRESH false
#endif

// Recovery / config portal first-boot auto-sleep default (seconds). Boards
// where the recovery portal is the primary user-facing surface (e.g. headless
// e-paper dashboards) can raise this so the user has more time to configure
// the device on a fresh flash.
#ifndef CONFIG_DEFAULT_PORTAL_IDLE_SECONDS
#define CONFIG_DEFAULT_PORTAL_IDLE_SECONDS 120
#endif

// Board supports battery-aware automatic hardware shutdown.
#ifndef HAS_AUTO_SHUTDOWN
#define HAS_AUTO_SHUTDOWN false
#endif

// Battery inactivity timeout in seconds; 0 disables automatic shutdown.
#ifndef AUTO_SHUTDOWN_DEFAULT_SECONDS
#define AUTO_SHUTDOWN_DEFAULT_SECONDS 300
#endif

#if HAS_AUTO_SHUTDOWN && IS_EPAPER_FRAME
#error "Automatic hardware shutdown is unavailable on E-Paper Frame devices"
#endif
#if HAS_AUTO_SHUTDOWN && !defined(BOARD_AUTO_SHUTDOWN_REQUEST)
#error "Automatic shutdown requires a board shutdown implementation"
#endif

// Enable BTHome v2 BLE telemetry advertising (transport for headless/battery boards).
// Independent of HAS_BLE_HID; both can be enabled on the same board but mainly intended
// for boards without a display (e.g. ESP32-C3 sensor nodes).
#ifndef HAS_BLE
#define HAS_BLE false
#endif

#if BLE_BACKEND == BLE_BACKEND_NIMBLE_ARDUINO && HAS_BLE_HID
#error "NimBLE-Arduino HID is not supported yet; disable HAS_BLE_HID or select the core backend"
#endif

// BLE telemetry advertising burst count (packets per wake in duty_cycle_ble mode).
#ifndef BLE_TELEMETRY_DEFAULT_BURST_COUNT
#define BLE_TELEMETRY_DEFAULT_BURST_COUNT 3
#endif

// BLE telemetry advertising interval (ms between adv packets within a burst).
#ifndef BLE_TELEMETRY_DEFAULT_ADV_INTERVAL_MS
#define BLE_TELEMETRY_DEFAULT_ADV_INTERVAL_MS 100
#endif

// GPIO for the built-in LED (only used when HAS_BUILTIN_LED is true).
#ifndef LED_PIN
#define LED_PIN 2  // Common GPIO for ESP32 boards
#endif

// LED polarity: true if HIGH turns the LED on.
#ifndef LED_ACTIVE_HIGH
#define LED_ACTIVE_HIGH true  // true = HIGH turns LED on, false = LOW turns LED on
#endif

// ============================================================================
// Default WiFi Configuration
// ============================================================================

// Maximum WiFi connection attempts at boot before falling back.
#ifndef WIFI_MAX_ATTEMPTS
#define WIFI_MAX_ATTEMPTS 3
#endif

// WiFi reconnect tier thresholds (event-driven state machine).
// Tier 1: SDK auto-reconnect window — device takes no active reconnect action.
#ifndef WIFI_TIER1_DURATION_MS
#define WIFI_TIER1_DURATION_MS 5000
#endif

// Tier 2: active reconnect with exponential backoff.
#ifndef WIFI_TIER2_DURATION_MS
#define WIFI_TIER2_DURATION_MS 120000
#endif

// Total outage before controlled device reboot.
#ifndef WIFI_REBOOT_AFTER_MS
#define WIFI_REBOOT_AFTER_MS 300000
#endif

// Tier 2 exponential backoff: initial retry interval.
#ifndef WIFI_TIER2_BACKOFF_BASE_MS
#define WIFI_TIER2_BACKOFF_BASE_MS 5000
#endif

// Tier 2 exponential backoff: maximum retry interval cap.
#ifndef WIFI_TIER2_BACKOFF_MAX_MS
#define WIFI_TIER2_BACKOFF_MAX_MS 30000
#endif

// Minimum acceptable RSSI (dBm) for a cached-AP fast connect on a warm wake.
// Above this floor the cached BSSID connect is accepted and the scan skipped;
// at or below it the cached AP is treated as too weak and a full scan runs to
// find a stronger AP. Conservative default so a stationary device with a decent
// link never pays the scan cost. A board may lower it (e.g. -82) for a fixed
// installation that always sits at the edge of one AP.
#ifndef WIFI_CACHED_RSSI_FLOOR_DBM
#define WIFI_CACHED_RSSI_FLOOR_DBM -78
#endif

// ============================================================================
// Additional Default Configuration Settings
// ============================================================================
// Add new hardware features here using #ifndef guards to allow board-specific
// overrides.
//
// Usage Pattern in Application Code:
//   1. Define capabilities in board_overrides.h: #define HAS_BUTTON true
//   2. Use conditional compilation in app.ino:
//
//      #if HAS_BUTTON
//        pinMode(BUTTON_PIN, INPUT_PULLUP);
//        // Button-specific code only compiled when HAS_BUTTON is true
//      #endif
//
// Examples:
//
// Button:
// #ifndef HAS_BUTTON
// #define HAS_BUTTON false
// #endif
//
// #ifndef BUTTON_PIN
// #define BUTTON_PIN 0
// #endif
//
// Battery Monitor:
// #ifndef HAS_BATTERY_MONITOR
// #define HAS_BATTERY_MONITOR false
// #endif
//
// #ifndef BATTERY_ADC_PIN
// #define BATTERY_ADC_PIN 34
// #endif
//
// Display:
// #ifndef HAS_DISPLAY
// #define HAS_DISPLAY false
// #endif

// ============================================================================
// Audio (ES8311 codec + I2S, optional)
// ============================================================================
#ifndef HAS_AUDIO
#define HAS_AUDIO false
#endif

// Enable board-selected PCM microphone input support.
#ifndef HAS_AUDIO_INPUT
#define HAS_AUDIO_INPUT false
#endif

// Enable live microphone listening in the web portal.
#ifndef HAS_MICROPHONE_STREAMING
#define HAS_MICROPHONE_STREAMING HAS_AUDIO_INPUT
#endif

#if HAS_MICROPHONE_STREAMING && !HAS_AUDIO_INPUT
#error "HAS_MICROPHONE_STREAMING requires HAS_AUDIO_INPUT."
#endif

// Enable local Voice Notes recording and management with SD-primary storage.
#ifndef HAS_VOICE_NOTES
#define HAS_VOICE_NOTES false
#endif

// Enable ES7210 microphone ADC initialization on the shared I2S transport.
#ifndef HAS_ES7210_MIC
#define HAS_ES7210_MIC false
#endif

// NS4150B power amplifier enable pin.
#ifndef AUDIO_PA_PIN
#define AUDIO_PA_PIN -1
#endif

// PA enable polarity: false = active-HIGH (default), true = active-LOW.
// Some boards route the PA enable through an inverting transistor.
#ifndef AUDIO_PA_ACTIVE_LOW
#define AUDIO_PA_ACTIVE_LOW false
#endif

// I2C address of the audio codec (e.g. ES8311 = 0x18).
#ifndef AUDIO_CODEC_ADDR
#define AUDIO_CODEC_ADDR 0x18
#endif

// I2C address of the microphone ADC (e.g. ES7210 = 0x40).
#ifndef AUDIO_MIC_ADC_ADDR
#define AUDIO_MIC_ADC_ADDR 0x40
#endif

// I2S master clock pin.
#ifndef AUDIO_I2S_MCLK
#define AUDIO_I2S_MCLK -1
#endif

// I2S output slot width for direct digital audio devices.
#ifndef AUDIO_I2S_SLOT_BITS
#define AUDIO_I2S_SLOT_BITS 32
#endif

// I2S bit clock pin.
#ifndef AUDIO_I2S_BCLK
#define AUDIO_I2S_BCLK -1
#endif

// I2S data out pin (ESP32 TX → codec data input).
#ifndef AUDIO_I2S_DOUT
#define AUDIO_I2S_DOUT -1
#endif

// I2S word select / left-right clock pin.
#ifndef AUDIO_I2S_LRCK
#define AUDIO_I2S_LRCK -1
#endif

// I2S data in pin (ESP32 RX ← codec data output).
#ifndef AUDIO_I2S_DIN
#define AUDIO_I2S_DIN -1
#endif

// Stereo input channel sent to Home Assistant Assist (0 = left, 1 = right).
#ifndef HA_ASSIST_STEREO_CHANNEL
#define HA_ASSIST_STEREO_CHANNEL 1
#endif

#if HA_ASSIST_STEREO_CHANNEL != 0 && HA_ASSIST_STEREO_CHANNEL != 1
#error "HA_ASSIST_STEREO_CHANNEL must be 0 or 1."
#endif

// Sound file player (MP3 playback from LittleFS).
// Defaults to HAS_AUDIO — enable audio to get sound player support.
#ifndef HAS_SOUND_PLAYER
#define HAS_SOUND_PLAYER HAS_AUDIO
#endif

// Demand-driven Music MP3 RMS, peak, and spectrum bindings.
#ifndef HAS_MUSIC_ANALYSIS
#define HAS_MUSIC_ANALYSIS false
#endif

// Use PSRAM for minimp3's per-frame workspace; requires reliable PSRAM.
#ifndef AUDIO_MP3_SCRATCH_PSRAM
#define AUDIO_MP3_SCRATCH_PSRAM false
#endif

// Audio worker stack bytes: 8 KB on ESP32/S3 with tones or PSRAM MP3 scratch; otherwise 24 KB.
#ifndef AUDIO_TASK_STACK_SIZE
#if (defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S3)) && \
    (!HAS_SOUND_PLAYER || AUDIO_MP3_SCRATCH_PSRAM)
#define AUDIO_TASK_STACK_SIZE 8192
#else
#define AUDIO_TASK_STACK_SIZE 24576
#endif
#endif

// Audio output sample rate in Hz.
#ifndef AUDIO_SAMPLE_RATE
#define AUDIO_SAMPLE_RATE 48000
#endif

// I2S DMA descriptor count, pinned so starvation timing stays in sync with I2S.
#ifndef AUDIO_DMA_DESC_NUM
#define AUDIO_DMA_DESC_NUM 6
#endif

// I2S DMA frames per descriptor. The current ESP-IDF default is 240.
#ifndef AUDIO_DMA_FRAME_NUM
#define AUDIO_DMA_FRAME_NUM 240
#endif

// Default volume used when no NVS value has been stored.
#ifndef AUDIO_DEFAULT_VOLUME
#define AUDIO_DEFAULT_VOLUME 50
#endif

// Audio output driver selection.
#define AUDIO_OUTPUT_DRIVER_ES8311   0
#define AUDIO_OUTPUT_DRIVER_PCM510XA 1
#define AUDIO_OUTPUT_DRIVER_ES8388   2
#define AUDIO_OUTPUT_DRIVER_STICKY_PWM 3

// Select the audio output HAL backend (one of the AUDIO_OUTPUT_DRIVER_* constants).
#ifndef AUDIO_OUTPUT_DRIVER
#define AUDIO_OUTPUT_DRIVER AUDIO_OUTPUT_DRIVER_ES8311
#endif

// Audio input selection is independent of the output driver.
#define AUDIO_INPUT_DRIVER_ES8311 0
#define AUDIO_INPUT_DRIVER_STICKY_PDM 1
#define AUDIO_INPUT_DRIVER_I2S_SHARED 2

// Select the audio input HAL backend.
#ifndef AUDIO_INPUT_DRIVER
#define AUDIO_INPUT_DRIVER AUDIO_INPUT_DRIVER_ES8311
#endif

#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_ES8311 && \
    (!HAS_AUDIO || AUDIO_OUTPUT_DRIVER != AUDIO_OUTPUT_DRIVER_ES8311)
#error "ES8311 audio input requires the ES8311 audio output driver."
#endif

#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER != AUDIO_INPUT_DRIVER_ES8311 && \
    AUDIO_INPUT_DRIVER != AUDIO_INPUT_DRIVER_STICKY_PDM && \
    AUDIO_INPUT_DRIVER != AUDIO_INPUT_DRIVER_I2S_SHARED
#error "Unknown audio input driver."
#endif

#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_I2S_SHARED && \
    (!HAS_AUDIO || AUDIO_OUTPUT_DRIVER != AUDIO_OUTPUT_DRIVER_ES8388 || !HAS_ES7210_MIC)
#error "Shared I2S input requires the ES8388 output and ES7210 microphone."
#endif

#if HAS_AUDIO_INPUT && AUDIO_INPUT_DRIVER == AUDIO_INPUT_DRIVER_STICKY_PDM && \
    !defined(CONFIG_IDF_TARGET_ESP32S3)
#error "Sticky PDM audio input requires ESP32-S3."
#endif

// ============================================================================
// SD Card Storage (optional)
// ============================================================================
// Board has a physical MicroSD card slot.
#ifndef HAS_SD_CARD
#define HAS_SD_CARD false
#endif

// Route all persistent file I/O through the SD card instead of internal
// LittleFS. Implies HAS_SD_CARD. When true, the device halts at boot if
// the SD card is missing or unreadable — there is no runtime fallback.
// Eliminates display flicker on MIPI-DSI / RGB panels caused by internal
// flash cache-disable starving the framebuffer DMA.
#ifndef USE_SD_STORAGE
#define USE_SD_STORAGE false
#endif

// Use SPI instead of SDMMC for SD-primary storage.
#ifndef SD_STORAGE_SPI
#define SD_STORAGE_SPI false
#endif
// SPI SD card chip-select pin.
#ifndef SD_SPI_CS_PIN
#define SD_SPI_CS_PIN -1
#endif
// SPI SD card clock pin.
#ifndef SD_SPI_SCK_PIN
#define SD_SPI_SCK_PIN -1
#endif
// SPI SD card MOSI pin.
#ifndef SD_SPI_MOSI_PIN
#define SD_SPI_MOSI_PIN -1
#endif
// SPI SD card MISO pin.
#ifndef SD_SPI_MISO_PIN
#define SD_SPI_MISO_PIN -1
#endif
// SPI SD card bus frequency in Hz.
#ifndef SD_SPI_FREQUENCY_HZ
#define SD_SPI_FREQUENCY_HZ 25000000
#endif

// SDMMC bus width: 1 or 4 bits. Slot and IOMUX pins are owned by the FQBN.
#ifndef SDMMC_BUS_WIDTH
#define SDMMC_BUS_WIDTH 4
#endif

// SDMMC maximum bus frequency in kHz.
#ifndef SDMMC_MAX_FREQUENCY_KHZ
#define SDMMC_MAX_FREQUENCY_KHZ 20000
#endif

// Optional application-managed SD card power-enable GPIO; -1 leaves it alone.
#ifndef SDMMC_POWER_PIN
#define SDMMC_POWER_PIN -1
#endif

// Whether SDMMC_POWER_PIN enables card power when driven low.
#ifndef SDMMC_POWER_ACTIVE_LOW
#define SDMMC_POWER_ACTIVE_LOW false
#endif

// Delay after application-managed SD power is enabled.
#ifndef SDMMC_POWER_SETTLE_MS
#define SDMMC_POWER_SETTLE_MS 0
#endif

// Optional ESP32 SDMMC LDO channel; -1 leaves the channel unchanged.
#ifndef SDMMC_LDO_CHANNEL
#define SDMMC_LDO_CHANNEL -1
#endif

// Optional board-specific SDMMC clock pin; -1 uses the FQBN's default slot routing.
#ifndef SDMMC_CLK_PIN
#define SDMMC_CLK_PIN -1
#endif

// Optional board-specific SDMMC command pin; -1 uses the FQBN's default slot routing.
#ifndef SDMMC_CMD_PIN
#define SDMMC_CMD_PIN -1
#endif

// Optional board-specific SDMMC data-0 pin; -1 uses the FQBN's default slot routing.
#ifndef SDMMC_D0_PIN
#define SDMMC_D0_PIN -1
#endif

#if USE_SD_STORAGE && !HAS_SD_CARD
#error "USE_SD_STORAGE requires HAS_SD_CARD=true"
#endif

#if USE_SD_STORAGE && SD_STORAGE_SPI && (SD_SPI_CS_PIN < 0 || SD_SPI_SCK_PIN < 0 || SD_SPI_MOSI_PIN < 0 || SD_SPI_MISO_PIN < 0)
#error "SPI SD storage requires CS, SCK, MOSI, and MISO pins"
#endif

#if SDMMC_BUS_WIDTH != 1 && SDMMC_BUS_WIDTH != 4
#error "SDMMC_BUS_WIDTH must be 1 or 4"
#endif

#if (SDMMC_CLK_PIN >= 0 || SDMMC_CMD_PIN >= 0 || SDMMC_D0_PIN >= 0) && \
    (SDMMC_CLK_PIN < 0 || SDMMC_CMD_PIN < 0 || SDMMC_D0_PIN < 0)
#error "SDMMC_CLK_PIN, SDMMC_CMD_PIN, and SDMMC_D0_PIN must be set together"
#endif

// Run a diagnostic SD probe early in setup() (mount, card info, directory
// listing, write/read round-trip). Intended for new-board bring-up only.
#ifndef SD_PROBE_ON_BOOT
#define SD_PROBE_ON_BOOT false
#endif

// ============================================================================
// User Button (optional)
// ============================================================================
#ifndef HAS_BUTTON
#define HAS_BUTTON false
#endif

#if HAS_VOICE_NOTES && IS_VOICE_ASSISTANT
#error "HAS_VOICE_NOTES and IS_VOICE_ASSISTANT cannot be enabled together."
#endif

#if HAS_VOICE_NOTES && !USE_SD_STORAGE
#error "HAS_VOICE_NOTES requires SD-primary storage."
#endif

#if HAS_VOICE_NOTES && (!HAS_AUDIO_INPUT || !HAS_FILESYSTEM || !(HAS_DISPLAY || HAS_BUTTON))
#error "HAS_VOICE_NOTES requires audio input, persistent storage, and an action host."
#endif

// GPIO pin for the optional user button (active level defined below).
#ifndef BUTTON_PIN
#define BUTTON_PIN 0
#endif

// Button polarity: true when pressed = LOW.
#ifndef BUTTON_ACTIVE_LOW
#define BUTTON_ACTIVE_LOW true
#endif

// Enables a boot-hold button to enter configuration mode without runtime actions.
#ifndef HAS_CONFIG_MODE_BUTTON
#define HAS_CONFIG_MODE_BUTTON HAS_BUTTON
#endif

// ----------------------------------------------------------------------------
// Hardware Button Actions (optional, GPIO-direct buttons)
// ----------------------------------------------------------------------------
// Boards with physical buttons expose them in the web portal where users can
// assign tap/hold action lists — identical to on-screen button actions. The
// driver is interrupt-driven with software debounce and works independently of
// HAS_DISPLAY (headless boards can use buttons too).
//
// To declare buttons, a board override sets HAS_BUTTON, NUM_HW_BUTTONS, and an
// HW_BUTTON_DEFS array, e.g.:
//
//   #define HAS_BUTTON true
//   #define NUM_HW_BUTTONS 1
//   static constexpr HwButtonDef HW_BUTTON_DEFS[NUM_HW_BUTTONS] = {
//       { .pin = 9, .active_low = true, .label = "BTN" }
//   };
//
// NOTE: The board author is responsible for choosing button pins that do not
// conflict with I2C/SPI/display/touch peripherals on that board.

// Compile-time cap on the number of declarable hardware buttons.
#ifndef MAX_HW_BUTTONS
#define MAX_HW_BUTTONS 5
#endif

// Number of buttons actually declared by the board (0 = none).
#ifndef NUM_HW_BUTTONS
#define NUM_HW_BUTTONS 0
#endif

// Hold detection threshold in milliseconds (press held longer than this fires
// the "hold" action; a shorter press fires the "tap" action on release).
#ifndef HW_BUTTON_HOLD_MS
#define HW_BUTTON_HOLD_MS 500
#endif

// Default: no buttons declared. Boards override HW_BUTTON_DEFS in
// board_overrides.h. The hw_buttons module is fully #if HAS_BUTTON gated so
// this empty default is only referenced when no buttons exist.
#if !defined(HW_BUTTON_DEFS) && NUM_HW_BUTTONS == 0
#ifdef __cplusplus
static constexpr HwButtonDef HW_BUTTON_DEFS[1] = { { 0, true, "" } };
#endif
#endif

// Enable the two-power-on recovery gesture to force setup AP.
#ifndef POWERON_CONFIG_BURST_ENABLED
#define POWERON_CONFIG_BURST_ENABLED true
#endif

// ----------------------------------------------------------------------------
// MQTT-Triggered Actions (optional)
// ----------------------------------------------------------------------------
// Compile-time cap on the number of configurable MQTT triggers. Each trigger
// consumes ~1.4 KB. Default 8 = 11.2 KB (allocated to PSRAM on supported boards
// via config_psram_alloc(), with automatic SRAM fallback on boards without
// PSRAM). Non-PSRAM boards (ESP32-C3 headless) MUST override this lower
// (recommended: 2-4) in their board_overrides.h to limit SRAM fallback cost.
// Example override: #define MAX_MQTT_TRIGGERS 3
#ifndef MAX_MQTT_TRIGGERS
#define MAX_MQTT_TRIGGERS 8
#endif

// Maximum independent pending action lists; each consumes about 884 bytes of internal RAM; constrained boards should override this to 1.
#ifndef ACTION_CONTINUATION_SLOTS
#define ACTION_CONTINUATION_SLOTS 3
#endif

// Maximum simultaneous MJPEG clients; boards with constrained WiFi or PSRAM can keep the default.
#ifndef CAMERA_MJPEG_MAX_CLIENTS
#define CAMERA_MJPEG_MAX_CLIENTS 1
#endif

// ============================================================================
// Sensors (Optional)
// ============================================================================
// Enable BME280 (I2C) environmental sensor adapter.
#ifndef HAS_SENSOR_BME280
#define HAS_SENSOR_BME280 false
#endif

// Enable AHT10/AHT20 (I2C) temperature and humidity sensor adapter.
#ifndef HAS_SENSOR_AHT10
#define HAS_SENSOR_AHT10 false
#endif

// Enable shared battery telemetry, bindings, and metadata for boards with a battery provider.
#ifndef HAS_BATTERY_INFO
#define HAS_BATTERY_INFO false
#endif

#if HAS_AUTO_SHUTDOWN && !HAS_BATTERY_INFO
#error "HAS_AUTO_SHUTDOWN requires HAS_BATTERY_INFO"
#endif

// Enable an ADC-connected LiPo battery monitor sensor adapter.
#ifndef HAS_SENSOR_BATTERY_ADC
#define HAS_SENSOR_BATTERY_ADC false
#endif

#if HAS_SENSOR_BATTERY_ADC && !HAS_BATTERY_INFO
#error "HAS_SENSOR_BATTERY_ADC requires HAS_BATTERY_INFO"
#endif

// Enable LD2410 OUT pin presence sensor adapter.
#ifndef HAS_SENSOR_LD2410_OUT
#define HAS_SENSOR_LD2410_OUT false
#endif

// Enable dummy sensor adapter (synthetic values for testing).
#ifndef HAS_SENSOR_DUMMY
#define HAS_SENSOR_DUMMY false
#endif

// I2C pins for sensors. Use -1 to keep default Wire pins.
#ifndef SENSOR_I2C_SDA
#define SENSOR_I2C_SDA -1
#endif

// I2C SCL pin for sensors.
#ifndef SENSOR_I2C_SCL
#define SENSOR_I2C_SCL -1
#endif

// I2C clock for sensors (Hz).
#ifndef SENSOR_I2C_FREQUENCY
#define SENSOR_I2C_FREQUENCY 400000
#endif

// BME280 I2C address (0x76 or 0x77).
#ifndef BME280_I2C_ADDR
#define BME280_I2C_ADDR 0x76
#endif

// ADC GPIO connected to the battery divider. Use -1 to disable the adapter.
#ifndef BATTERY_ADC_PIN
#define BATTERY_ADC_PIN -1
#endif

// Battery voltage divided by this factor before reaching BATTERY_ADC_PIN.
#ifndef BATTERY_ADC_DIVIDER
#define BATTERY_ADC_DIVIDER 1.0f
#endif

// Calibration multiplier applied after ADC millivolt conversion and divider scaling.
#ifndef BATTERY_ADC_CALIBRATION
#define BATTERY_ADC_CALIBRATION 1.0f
#endif

// Number of ADC samples averaged for each battery reading.
#ifndef BATTERY_ADC_SAMPLE_COUNT
#define BATTERY_ADC_SAMPLE_COUNT 8
#endif

// LD2410 OUT pin (presence). Use -1 to disable.
#ifndef LD2410_OUT_PIN
#define LD2410_OUT_PIN -1
#endif

// Debounce for LD2410 OUT edge changes (ms).
#ifndef LD2410_OUT_DEBOUNCE_MS
#define LD2410_OUT_DEBOUNCE_MS 50
#endif

// NOTE: Shutter Tester defaults (SHUTTER_ADC_PIN_*, SHUTTER_SENSOR_MAX,
// SHUTTER_DEFAULT_*, SHUTTER_VERDICT_*, ...) are owned by the shutter_tester
// device class and live in
// src/app/device_classes/shutter_tester/shutter_defaults.h. Board override
// files may still pre-define any SHUTTER_* macro; those overrides are
// preserved by the #ifndef guards in shutter_defaults.h.

// Coffee Scale defaults (HAS_SENSOR_HX711, HAS_SENSOR_NAU7802, HAS_SCALE,
// HX711_DOUT_PIN, HX711_SCK_PIN) are owned by the coffee_scale device class
// and live in src/app/device_classes/coffee_scale/coffee_scale_defaults.h.
// Pulled in only on coffee-scale builds so the macros never leak into other
// device classes; board override files may still pre-define any of them and
// those overrides are preserved by the #ifndef guards in the header.
#if IS_COFFEE_SCALE
#include "device_classes/coffee_scale/coffee_scale_defaults.h"
#endif

// Darkroom Timer defaults (HAS_SENSOR_TSL2591, TSL2591_I2C_BUS/SDA/SCL/FREQUENCY)
// are owned by the darkroom_timer device class and live in
// src/app/device_classes/darkroom_timer/darkroom_timer_defaults.h. Pulled in
// only on darkroom-timer builds so the macros never leak into other device
// classes; board override files may still pre-define any of them and those
// overrides are preserved by the #ifndef guards in the header.
#if IS_DARKROOM_TIMER
#include "device_classes/darkroom_timer/darkroom_timer_defaults.h"
#endif

// ============================================================================
// Web Portal Health Widget
// ============================================================================
// How often the web UI polls /api/health.
#ifndef HEALTH_POLL_INTERVAL_MS
#define HEALTH_POLL_INTERVAL_MS 5000
#endif

// How much client-side history (sparklines) to keep.
#ifndef HEALTH_HISTORY_SECONDS
#define HEALTH_HISTORY_SECONDS 300
#endif

// ============================================================================
// Optional: Device-side Health History (/api/health/history)
// ============================================================================
// When enabled, firmware keeps a fixed-size ring buffer for sparklines so the
// portal can render history even when no client was connected.
// Default: enabled.
// Master switch for background telemetry tasks (CPU monitor, health-window
// timer).  Set to 0 on boards where these tasks interfere with real-time
// display rendering.  /api/health still works — it just returns
// point-in-time values without min/max window bands or CPU %.
#ifndef DEVICE_TELEMETRY_BACKGROUND_TASKS
#define DEVICE_TELEMETRY_BACKGROUND_TASKS 1
#endif

// Granular sub-flags — default to the master switch value so that
// DEVICE_TELEMETRY_BACKGROUND_TASKS=0 disables everything, but boards
// can selectively re-enable individual components.
// Enable CPU monitoring (idle-hook based, 1 Hz esp_timer).
#ifndef DEVICE_TELEMETRY_CPU_MONITOR
#define DEVICE_TELEMETRY_CPU_MONITOR DEVICE_TELEMETRY_BACKGROUND_TASKS
#endif
// Enable health-window min/max sampling timer.
#ifndef DEVICE_TELEMETRY_HEALTH_WINDOW
#define DEVICE_TELEMETRY_HEALTH_WINDOW DEVICE_TELEMETRY_BACKGROUND_TASKS
#endif
// Health window sampling period (ms).  Lower = finer min/max tracking but
// more frequent sampling.  Boards with PSRAM-backed framebuffers may need a
// higher value to avoid DMA bus contention.
#ifndef HEALTH_WINDOW_SAMPLE_PERIOD_MS
#define HEALTH_WINDOW_SAMPLE_PERIOD_MS 200
#endif

// Enable device-side health history ring buffer for charting in the web portal
#ifndef HEALTH_HISTORY_ENABLED
#define HEALTH_HISTORY_ENABLED 1
#endif

// Sampling cadence for the device-side history (ms). Default aligns with UI poll.
#ifndef HEALTH_HISTORY_PERIOD_MS
#define HEALTH_HISTORY_PERIOD_MS 5000
#endif

#if HEALTH_HISTORY_ENABLED
// Derived number of samples.
#ifndef HEALTH_HISTORY_SAMPLES
#define HEALTH_HISTORY_SAMPLES ((HEALTH_HISTORY_SECONDS * 1000) / HEALTH_HISTORY_PERIOD_MS)
#endif

// Guardrails (must compile in both C and C++ translation units).
#if (HEALTH_HISTORY_PERIOD_MS < 1000)
#error HEALTH_HISTORY_PERIOD_MS too small
#endif

#if (((HEALTH_HISTORY_SECONDS * 1000UL) % (HEALTH_HISTORY_PERIOD_MS)) != 0)
#error HEALTH_HISTORY_SECONDS must be divisible by HEALTH_HISTORY_PERIOD_MS
#endif

#if (HEALTH_HISTORY_SAMPLES < 10)
#error HEALTH_HISTORY_SAMPLES too small
#endif

#if (HEALTH_HISTORY_SAMPLES > 600)
#error HEALTH_HISTORY_SAMPLES too large
#endif
#endif

// ============================================================================
// Display Configuration
// ============================================================================
// Enable display + LVGL UI support.
#ifndef HAS_DISPLAY
#define HAS_DISPLAY false
#endif

// Blank backlight during pad save to hide PSRAM bus contention flicker on MIPI-DSI panels.
// Continuous DMA scan can produce cyan/blue flashes during heavy PSRAM I/O
// (LittleFS + lodepng). The browser blanks/restores via /api/display/brightness.
#ifndef DISPLAY_BLANK_ON_SAVE
#define DISPLAY_BLANK_ON_SAVE false
#endif

// Suppress visual transitions on slow-refresh displays while preserving state updates.
#ifndef DISPLAY_DISABLE_ANIMATIONS
#define DISPLAY_DISABLE_ANIMATIONS false
#endif

// Companion faces support animated LCD/OLED displays and slow interactive e-paper updates.
#ifndef HAS_FACE_WIDGET
#define HAS_FACE_WIDGET (HAS_DISPLAY && (HAS_LVGL_EPAPER || (!HAS_EPAPER_PANEL && !DISPLAY_DISABLE_ANIMATIONS)))
#endif

#if HAS_FACE_WIDGET && !HAS_DISPLAY
#error "HAS_FACE_WIDGET requires HAS_DISPLAY."
#endif

// Enable the Progress widget and its portal editor on display-equipped boards.
#ifndef HAS_PROGRESS_WIDGET
#define HAS_PROGRESS_WIDGET HAS_DISPLAY
#endif

#if HAS_PROGRESS_WIDGET && !HAS_DISPLAY
#error "HAS_PROGRESS_WIDGET requires HAS_DISPLAY."
#endif

// Enable the State icon widget and editor where PSRAM can retain mapping assets.
#ifndef HAS_STATE_ICON_WIDGET
#define HAS_STATE_ICON_WIDGET (HAS_DISPLAY && HAS_PSRAM)
#endif

#if HAS_STATE_ICON_WIDGET && (!HAS_DISPLAY || !HAS_PSRAM)
#error "HAS_STATE_ICON_WIDGET requires HAS_DISPLAY and HAS_PSRAM."
#endif

// Wall-clock-aligned interval between passive pad binding refreshes; 0 keeps every LVGL-cycle refresh.
#ifndef DISPLAY_BINDING_REFRESH_INTERVAL_MS
#define DISPLAY_BINDING_REFRESH_INTERVAL_MS 0
#endif

// E-paper panel-mode value for 1-bit black-and-white rendering.
#define EPAPER_RENDER_MODE_BW 0
// E-paper panel-mode value for 3-bit grayscale rendering.
#define EPAPER_RENDER_MODE_GRAYSCALE 1
// Default panel mode for an interactive LVGL e-paper driver.
#ifndef EPAPER_DEFAULT_RENDER_MODE
#define EPAPER_DEFAULT_RENDER_MODE EPAPER_RENDER_MODE_GRAYSCALE
#endif
// Default VCOM magnitude in millivolts for consuming e-paper drivers; 0 means unspecified.
#ifndef EPAPER_DEFAULT_VCOM_MV
#define EPAPER_DEFAULT_VCOM_MV 0
#endif
// Number of regional updates before a full refresh on supporting e-paper drivers.
#ifndef EPAPER_DEFAULT_FULL_REFRESH_THRESHOLD
#define EPAPER_DEFAULT_FULL_REFRESH_THRESHOLD 10
#endif

// Bounds for persisted e-paper refresh settings. Keep controller-specific
// physical limits in the owning e-paper driver configuration.
#ifndef EPAPER_BINDING_REFRESH_INTERVAL_MIN_MS
#define EPAPER_BINDING_REFRESH_INTERVAL_MIN_MS 100
#endif
// Maximum permitted passive e-paper binding refresh interval.
#ifndef EPAPER_BINDING_REFRESH_INTERVAL_MAX_MS
#define EPAPER_BINDING_REFRESH_INTERVAL_MAX_MS 60000
#endif
// Minimum permitted physical e-paper presentation interval.
#ifndef EPAPER_REFRESH_INTERVAL_MIN_MS
#define EPAPER_REFRESH_INTERVAL_MIN_MS 250
#endif
// Maximum permitted physical e-paper presentation interval.
#ifndef EPAPER_REFRESH_INTERVAL_MAX_MS
#define EPAPER_REFRESH_INTERVAL_MAX_MS 60000
#endif

// Uploaded static TrueType fonts require LVGL, persistent storage, and PSRAM.
#ifndef HAS_TTF_FONTS
#define HAS_TTF_FONTS (HAS_DISPLAY && HAS_FILESYSTEM && HAS_PSRAM)
#endif

// Auto-hinted monochrome uploaded fonts; grayscale retains the STB backend.
#ifndef HAS_FREETYPE_FONTS
#define HAS_FREETYPE_FONTS (HAS_TTF_FONTS && HAS_LVGL_EPAPER)
#endif

// Enable background image fetch for pad button tiles.
// Requires HAS_DISPLAY. Uses LVGL's built-in tjpgd (JPEG) and lodepng (PNG).
#ifndef HAS_IMAGE_FETCH
#define HAS_IMAGE_FETCH HAS_DISPLAY
#endif

// Enable local Storage-backed image loading for pad buttons and slideshows.
#ifndef HAS_IMAGE_LIBRARY
#define HAS_IMAGE_LIBRARY HAS_DISPLAY
#endif

// Enable an optional Storage-backed boot logo on display boards with PSRAM.
#ifndef HAS_BOOT_LOGO
#define HAS_BOOT_LOGO (HAS_DISPLAY && HAS_FILESYSTEM && HAS_PSRAM)
#endif

#if HAS_BOOT_LOGO && (!HAS_DISPLAY || !HAS_FILESYSTEM || !HAS_PSRAM)
#error "HAS_BOOT_LOGO requires HAS_DISPLAY, HAS_FILESYSTEM, and HAS_PSRAM."
#endif

// Device-defined boot appearance defaults; boards may override these values.
#ifndef BOOT_APPEARANCE_DEFAULT_FONT_SIZE
#define BOOT_APPEARANCE_DEFAULT_FONT_SIZE 0
#endif
// Default boot screen background, as an integer RGB color.
#ifndef BOOT_APPEARANCE_DEFAULT_BACKGROUND_RGB
#define BOOT_APPEARANCE_DEFAULT_BACKGROUND_RGB APPEARANCE_BOOT_BACKGROUND_RGB
#endif
// Default boot screen text, as an integer RGB color.
#ifndef BOOT_APPEARANCE_DEFAULT_TEXT_RGB
#define BOOT_APPEARANCE_DEFAULT_TEXT_RGB APPEARANCE_BOOT_TEXT_RGB
#endif

// Enable onboard camera hardware support.
#ifndef HAS_CAMERA
#define HAS_CAMERA false
#endif

// Camera driver selector values.
#define CAMERA_DRIVER_NONE 0
#define CAMERA_DRIVER_OV02C10_P4 1

// Select the board-specific camera driver.
#ifndef CAMERA_DRIVER
#define CAMERA_DRIVER CAMERA_DRIVER_NONE
#endif

// Camera sensor SCCB/I2C address.
#ifndef CAMERA_SCCB_ADDR
#define CAMERA_SCCB_ADDR 0x00
#endif

// Camera sensor product ID high-byte register.
#ifndef CAMERA_SENSOR_ID_REG_HIGH
#define CAMERA_SENSOR_ID_REG_HIGH 0x0000
#endif

// Camera sensor product ID expected from the high and low ID registers.
#ifndef CAMERA_SENSOR_EXPECTED_ID
#define CAMERA_SENSOR_EXPECTED_ID 0x0000
#endif

// Camera sensor raw capture width in pixels.
#ifndef CAMERA_CAPTURE_WIDTH
#define CAMERA_CAPTURE_WIDTH 0
#endif

// Camera sensor raw capture height in pixels.
#ifndef CAMERA_CAPTURE_HEIGHT
#define CAMERA_CAPTURE_HEIGHT 0
#endif

// Camera CSI data lane count.
#ifndef CAMERA_CSI_DATA_LANES
#define CAMERA_CSI_DATA_LANES 0
#endif

// Camera CSI lane bit rate in Mbps.
#ifndef CAMERA_CSI_LANE_BIT_RATE_MBPS
#define CAMERA_CSI_LANE_BIT_RATE_MBPS 0
#endif

// Display driver selection
// Available drivers:
//   DISPLAY_DRIVER_TFT_ESPI (1) - Bodmer's TFT_eSPI (supports ILI9341, ST7789, etc.)
//   DISPLAY_DRIVER_LOVYANGFX (3) - LovyanGFX (future support)
//   DISPLAY_DRIVER_ARDUINO_GFX (4) - Arduino_GFX (QSPI displays like AXS15231B)
//   DISPLAY_DRIVER_ST7701_RGB (6) - Arduino_GFX ST7701 RGB panel (ESP32-4848S040)
//   DISPLAY_DRIVER_ARDUINO_GFX_ST77916 (7) - Arduino_GFX ST77916 QSPI 360x360 (JC3636W518)
//   DISPLAY_DRIVER_ST7703_DSI (8) - Direct ESP-IDF ST7703 MIPI-DSI (ESP32-P4-WIFI6-Touch-LCD-4B)
//   DISPLAY_DRIVER_ST7701_DSI (9) - Direct ESP-IDF ST7701 MIPI-DSI (JC4880P433, ESP32-P4)
//   DISPLAY_DRIVER_JD9165_DSI (10) - Direct ESP-IDF JD9165 MIPI-DSI (JC1060P470C, ESP32-P4)
//   DISPLAY_DRIVER_ARDUINO_GFX_NV3041A (11) - Arduino_GFX NV3041A QSPI (JC4827W543C)
//   DISPLAY_DRIVER_INKPLATE6FLICK (12) - InkplateLibrary monochrome e-paper (experimental)
//   DISPLAY_DRIVER_IT8951 (13) - IT8951 grayscale e-paper (Waveshare HAT / reTerminal E1003)
#define DISPLAY_DRIVER_TFT_ESPI 1
#define DISPLAY_DRIVER_LOVYANGFX 3
#define DISPLAY_DRIVER_ARDUINO_GFX 4
#define DISPLAY_DRIVER_ST7701_RGB 6
#define DISPLAY_DRIVER_ARDUINO_GFX_ST77916 7
#define DISPLAY_DRIVER_ST7703_DSI 8
#define DISPLAY_DRIVER_ST7701_DSI 9
#define DISPLAY_DRIVER_JD9165_DSI 10
#define DISPLAY_DRIVER_ARDUINO_GFX_NV3041A 11
#define DISPLAY_DRIVER_INKPLATE6FLICK 12
#define DISPLAY_DRIVER_IT8951 13
#define DISPLAY_DRIVER_RETERMINAL_E1003 DISPLAY_DRIVER_IT8951
#define DISPLAY_DRIVER_ARDUINO_GFX_CO5300 14
#define DISPLAY_DRIVER_CROWPANEL_42 15
#define DISPLAY_DRIVER_TAB5_DSI 16
// Buffered reTerminal Sticky SSD1677/SSD2677 e-paper backend.
#define DISPLAY_DRIVER_STICKY_EPAPER 17
#define DISPLAY_DRIVER_EK79007_DSI 18

// Use reTerminal E1003's controller firmware and reversed image-packing protocol.
#ifndef IT8951_E1003_PROTOCOL
#define IT8951_E1003_PROTOCOL false
#endif
// Optional active-HIGH panel power enable; -1 means externally powered.
#ifndef IT8951_PANEL_POWER_PIN
#define IT8951_PANEL_POWER_PIN -1
#endif
// Optional active-HIGH controller power enable; -1 means externally powered.
#ifndef IT8951_CONTROLLER_POWER_PIN
#define IT8951_CONTROLLER_POWER_PIN -1
#endif

// Select the display HAL backend (one of the DISPLAY_DRIVER_* constants).
#ifndef DISPLAY_DRIVER
#define DISPLAY_DRIVER DISPLAY_DRIVER_TFT_ESPI  // Default to TFT_eSPI
#endif

// Use coherent framebuffer presentation for MIPI-DSI rendering.
#ifndef LVGL_DSI_FRAME_SWAP
#define LVGL_DSI_FRAME_SWAP false
#endif

// MIPI-DSI panels continuously DMA-scan a PSRAM framebuffer. A PSRAM heap
// free-list walk can starve that scan and produce a visible blue frame.
#ifndef TELEMETRY_ALLOW_PSRAM_POOL_WALK
#if HAS_DISPLAY && (DISPLAY_DRIVER == DISPLAY_DRIVER_ST7703_DSI || \
                    DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_DSI || \
                    DISPLAY_DRIVER == DISPLAY_DRIVER_JD9165_DSI || \
                    DISPLAY_DRIVER == DISPLAY_DRIVER_EK79007_DSI || \
                    DISPLAY_DRIVER == DISPLAY_DRIVER_TAB5_DSI)
#define TELEMETRY_ALLOW_PSRAM_POOL_WALK 0
#else
#define TELEMETRY_ALLOW_PSRAM_POOL_WALK 1
#endif
#endif

// DSI boards sample the internal largest-free-block metric off the LVGL task.
#ifndef TELEMETRY_CACHE_INTERNAL_POOL_WALK
#define TELEMETRY_CACHE_INTERNAL_POOL_WALK (!TELEMETRY_ALLOW_PSRAM_POOL_WALK)
#endif

// Sampling period for the cached internal largest-free-block metric (ms).
#ifndef TELEMETRY_INTERNAL_POOL_WALK_PERIOD_MS
#define TELEMETRY_INTERNAL_POOL_WALK_PERIOD_MS 30000
#endif

// Display shape constants (used by pad layout engine for grid/curated decisions)
#define DISPLAY_SHAPE_RECT   0  // Rectangular (landscape or portrait)
#define DISPLAY_SHAPE_SQUARE 1  // Square
#define DISPLAY_SHAPE_ROUND  2  // Circular panel

// Default display shape (boards override in board_overrides.h)
#ifndef DISPLAY_SHAPE
#define DISPLAY_SHAPE DISPLAY_SHAPE_RECT
#endif

// UI scale tier constants (selects font sizes and spacing for pad layout)
#define UI_SCALE_SMALL   0  // 320px-class displays
#define UI_SCALE_MEDIUM  1  // 360-480px displays
#define UI_SCALE_LARGE   2  // 480-720px displays
#define UI_SCALE_XLARGE  3  // 720px+ displays

// Default UI scale tier (boards override in board_overrides.h)
#ifndef UI_SCALE_TIER
#define UI_SCALE_TIER UI_SCALE_MEDIUM
#endif

// DPI pixel clock in Hz for ST7703 MIPI-DSI panels (ESP32-P4 only).
#ifndef ST7703_DPI_CLK_HZ
#define ST7703_DPI_CLK_HZ 38000000L
#endif

// MIPI-DSI lane bit rate in Mbps for ST7703 panels (ESP32-P4 only).
#ifndef ST7703_LANE_BIT_RATE
#define ST7703_LANE_BIT_RATE 480
#endif

// DSI timing defaults for ST7703 panels (ESP32-P4 only).
// Values from Waveshare BSP, validated on hardware.
// HSYNC pulse width in pixel clocks.
#ifndef ST7703_HSYNC_PULSE_WIDTH
#define ST7703_HSYNC_PULSE_WIDTH 20
#endif
// HSYNC back porch in pixel clocks.
#ifndef ST7703_HSYNC_BACK_PORCH
#define ST7703_HSYNC_BACK_PORCH 50
#endif
// HSYNC front porch in pixel clocks.
#ifndef ST7703_HSYNC_FRONT_PORCH
#define ST7703_HSYNC_FRONT_PORCH 50
#endif
// VSYNC pulse width in lines.
#ifndef ST7703_VSYNC_PULSE_WIDTH
#define ST7703_VSYNC_PULSE_WIDTH 4
#endif
// VSYNC back porch in lines.
#ifndef ST7703_VSYNC_BACK_PORCH
#define ST7703_VSYNC_BACK_PORCH 20
#endif
// VSYNC front porch in lines.
#ifndef ST7703_VSYNC_FRONT_PORCH
#define ST7703_VSYNC_FRONT_PORCH 20
#endif

// DSI timing defaults for ST7701 MIPI-DSI panels (ESP32-P4, direct ESP-IDF).
// Values from Arduino_GFX JC4880P433 example + GUITION BSP, validated on hardware.
// DPI pixel clock in Hz.
#ifndef ST7701_DSI_DPI_CLK_HZ
#define ST7701_DSI_DPI_CLK_HZ 34000000L
#endif
// MIPI-DSI lane bit rate in Mbps.
#ifndef ST7701_DSI_LANE_BIT_RATE
#define ST7701_DSI_LANE_BIT_RATE 500
#endif
// HSYNC pulse width in pixel clocks.
#ifndef ST7701_DSI_HSYNC_PULSE_WIDTH
#define ST7701_DSI_HSYNC_PULSE_WIDTH 12
#endif
// HSYNC back porch in pixel clocks.
#ifndef ST7701_DSI_HSYNC_BACK_PORCH
#define ST7701_DSI_HSYNC_BACK_PORCH 42
#endif
// HSYNC front porch in pixel clocks.
#ifndef ST7701_DSI_HSYNC_FRONT_PORCH
#define ST7701_DSI_HSYNC_FRONT_PORCH 42
#endif
// VSYNC pulse width in lines.
#ifndef ST7701_DSI_VSYNC_PULSE_WIDTH
#define ST7701_DSI_VSYNC_PULSE_WIDTH 2
#endif
// VSYNC back porch in lines.
#ifndef ST7701_DSI_VSYNC_BACK_PORCH
#define ST7701_DSI_VSYNC_BACK_PORCH 8
#endif
// VSYNC front porch in lines.
#ifndef ST7701_DSI_VSYNC_FRONT_PORCH
#define ST7701_DSI_VSYNC_FRONT_PORCH 166
#endif

// DSI timing defaults for JD9165 MIPI-DSI panels (ESP32-P4, direct ESP-IDF).
// Values from JC1060P470C BSP (HKC 7.0" IPS 1024x600), validated with vendor dtsi.
// DPI pixel clock in Hz.
#ifndef JD9165_DSI_DPI_CLK_HZ
#define JD9165_DSI_DPI_CLK_HZ 51200000L
#endif
// MIPI-DSI lane bit rate in Mbps.
#ifndef JD9165_DSI_LANE_BIT_RATE
#define JD9165_DSI_LANE_BIT_RATE 550
#endif
// HSYNC pulse width in pixel clocks.
#ifndef JD9165_DSI_HSYNC_PULSE_WIDTH
#define JD9165_DSI_HSYNC_PULSE_WIDTH 24
#endif
// HSYNC back porch in pixel clocks.
#ifndef JD9165_DSI_HSYNC_BACK_PORCH
#define JD9165_DSI_HSYNC_BACK_PORCH 136
#endif
// HSYNC front porch in pixel clocks.
#ifndef JD9165_DSI_HSYNC_FRONT_PORCH
#define JD9165_DSI_HSYNC_FRONT_PORCH 160
#endif
// VSYNC pulse width in lines.
#ifndef JD9165_DSI_VSYNC_PULSE_WIDTH
#define JD9165_DSI_VSYNC_PULSE_WIDTH 2
#endif
// VSYNC back porch in lines.
#ifndef JD9165_DSI_VSYNC_BACK_PORCH
#define JD9165_DSI_VSYNC_BACK_PORCH 21
#endif
// VSYNC front porch in lines.
#ifndef JD9165_DSI_VSYNC_FRONT_PORCH
#define JD9165_DSI_VSYNC_FRONT_PORCH 12
#endif

// ============================================================================
// LVGL Configuration
// ============================================================================
// Enable the LVGL PPA drawing backend on P4; independent of driver rotation.
#ifndef LVGL_USE_PPA
#if defined(CONFIG_IDF_TARGET_ESP32P4) && HAS_DISPLAY
#define LVGL_USE_PPA true
#else
#define LVGL_USE_PPA false
#endif
#endif

// Cache reusable pattern masks in bounded PSRAM on selected display boards.
#ifndef LVGL_CACHE_PATTERNS
#if defined(CONFIG_IDF_TARGET_ESP32P4) && HAS_DISPLAY && HAS_PSRAM
#define LVGL_CACHE_PATTERNS true
#else
#define LVGL_CACHE_PATTERNS false
#endif
#endif

#if LVGL_CACHE_PATTERNS && (!HAS_DISPLAY || !HAS_PSRAM || HAS_EPAPER_PANEL)
#error "LVGL_CACHE_PATTERNS requires a PSRAM-backed non-e-paper display"
#endif

// Aggregate pattern-cache allocation budget, including metadata and alignment.
#ifndef LVGL_PATTERN_CACHE_BYTES
#if defined(CONFIG_IDF_TARGET_ESP32P4)
#define LVGL_PATTERN_CACHE_BYTES (2 * 1024 * 1024)
#else
#define LVGL_PATTERN_CACHE_BYTES (256 * 1024)
#endif
#endif

// Free PSRAM retained when admitting an optional pattern-cache allocation.
#ifndef LVGL_PATTERN_CACHE_RESERVE
#if defined(CONFIG_IDF_TARGET_ESP32P4)
#define LVGL_PATTERN_CACHE_RESERVE (8 * 1024 * 1024)
#else
#define LVGL_PATTERN_CACHE_RESERVE (2 * 1024 * 1024)
#endif
#endif

// LVGL draw buffer size in pixels (larger = faster, more RAM).
#ifndef LVGL_BUFFER_SIZE
#define LVGL_BUFFER_SIZE (DISPLAY_WIDTH * 10)  // 10 lines buffer
#endif

// Number of LVGL draw buffers (1 = single, 2 = double-buffered).
// Double-buffering lets LVGL render the next frame while the previous one
// is being flushed (useful with async DMA2D or PPA rotation pipelines).
#ifndef LVGL_DRAW_BUF_COUNT
#define LVGL_DRAW_BUF_COUNT 1
#endif

// LVGL tick period in milliseconds.
#ifndef LVGL_TICK_PERIOD_MS
#define LVGL_TICK_PERIOD_MS 5
#endif

// Core to pin the LVGL render task to on dual-core chips (0 or 1).
#ifndef LVGL_TASK_CORE
#define LVGL_TASK_CORE 0
#endif

// FreeRTOS priority for the LVGL render task (1-24, higher = more CPU time).
// Default 4 matches ESP-IDF BSP convention; keeps rendering above WiFi (pri 2-3).
#ifndef LVGL_TASK_PRIORITY
#define LVGL_TASK_PRIORITY 4
#endif

// Allocate display render and presentation task stacks in PSRAM when supported.
// Disable on targets whose FreeRTOS port rejects external static task stacks.
#ifndef LVGL_TASK_USE_PSRAM_STACK
#define LVGL_TASK_USE_PSRAM_STACK true
#endif

// Select the default LVGL theme brightness. E-paper targets typically use a
// light theme to avoid a full-screen black background.
#ifndef LVGL_THEME_DARK_MODE
#define LVGL_THEME_DARK_MODE true
#endif

// Default pad background, as a literal #RRGGBB color.
#ifndef DEFAULT_PAD_BG_COLOR
#define DEFAULT_PAD_BG_COLOR APPEARANCE_PAD_BG_COLOR
#endif
// Default button background, as a literal #RRGGBB color.
#ifndef DEFAULT_BUTTON_BG_COLOR
#define DEFAULT_BUTTON_BG_COLOR APPEARANCE_BUTTON_BG_COLOR
#endif
// Default button text and icon color, as a literal #RRGGBB color.
#ifndef DEFAULT_BUTTON_FG_COLOR
#define DEFAULT_BUTTON_FG_COLOR APPEARANCE_BUTTON_FG_COLOR
#endif
// Default button border, as a literal #RRGGBB color.
#ifndef DEFAULT_BUTTON_BORDER_COLOR
#define DEFAULT_BUTTON_BORDER_COLOR APPEARANCE_BUTTON_BORDER_COLOR
#endif
// Default button border width, as a pixel-count string.
#ifndef DEFAULT_BUTTON_BORDER_WIDTH
#define DEFAULT_BUTTON_BORDER_WIDTH APPEARANCE_BUTTON_BORDER_WIDTH
#endif
// Default button corner radius, as a pixel-count string.
#ifndef DEFAULT_BUTTON_CORNER_RADIUS
#define DEFAULT_BUTTON_CORNER_RADIUS APPEARANCE_BUTTON_CORNER_RADIUS
#endif
// Default button content padding, as a pixel-count string.
#ifndef DEFAULT_BUTTON_CONTENT_PAD
#define DEFAULT_BUTTON_CONTENT_PAD "4"
#endif
// Default burn-in pixel shift distance in pixels (0 disables shifting).
#ifndef DEFAULT_PIXEL_SHIFT_DISTANCE
#define DEFAULT_PIXEL_SHIFT_DISTANCE 4
#endif
// Default spacing between buttons in pixels.
#ifndef DEFAULT_BUTTON_SPACING_PX
#define DEFAULT_BUTTON_SPACING_PX 6
#endif
// Default extra inset at the top of a pad in pixels.
#ifndef DEFAULT_PAD_INSET_TOP_PX
#define DEFAULT_PAD_INSET_TOP_PX 0
#endif
// Default extra inset at the right of a pad in pixels.
#ifndef DEFAULT_PAD_INSET_RIGHT_PX
#define DEFAULT_PAD_INSET_RIGHT_PX 0
#endif
// Default extra inset at the bottom of a pad in pixels.
#ifndef DEFAULT_PAD_INSET_BOTTOM_PX
#define DEFAULT_PAD_INSET_BOTTOM_PX 0
#endif
// Default extra inset at the left of a pad in pixels.
#ifndef DEFAULT_PAD_INSET_LEFT_PX
#define DEFAULT_PAD_INSET_LEFT_PX 0
#endif
// Whether buttons inherit an enabled shadow by default.
#ifndef DEFAULT_BUTTON_SHADOW_ENABLED
#define DEFAULT_BUTTON_SHADOW_ENABLED false
#endif
// Default shadow type: BUTTON_SHADOW_TYPE_OPAQUE or BUTTON_SHADOW_TYPE_DROP.
#ifndef DEFAULT_BUTTON_SHADOW_TYPE
#define DEFAULT_BUTTON_SHADOW_TYPE BUTTON_SHADOW_TYPE_OPAQUE
#endif
// Default shadow mode: BUTTON_SHADOW_COLOR_FIXED or BUTTON_SHADOW_COLOR_DARKEN_BACKGROUND.
#ifndef DEFAULT_BUTTON_SHADOW_COLOR_MODE
#define DEFAULT_BUTTON_SHADOW_COLOR_MODE BUTTON_SHADOW_COLOR_FIXED
#endif
// Default fixed shadow color, as a literal #RRGGBB color.
#ifndef DEFAULT_BUTTON_SHADOW_COLOR
#define DEFAULT_BUTTON_SHADOW_COLOR APPEARANCE_BUTTON_SHADOW_COLOR
#endif
// Default percentage used to darken a background-following shadow.
#ifndef DEFAULT_BUTTON_SHADOW_DARKEN_PCT
#define DEFAULT_BUTTON_SHADOW_DARKEN_PCT 35
#endif
// Default horizontal shadow offset in pixels.
#ifndef DEFAULT_BUTTON_SHADOW_OFFSET_X_PX
#define DEFAULT_BUTTON_SHADOW_OFFSET_X_PX 0
#endif
// Default vertical shadow offset in pixels.
#ifndef DEFAULT_BUTTON_SHADOW_OFFSET_Y_PX
#define DEFAULT_BUTTON_SHADOW_OFFSET_Y_PX 5
#endif
// Default drop-shadow blur width in pixels.
#ifndef DEFAULT_BUTTON_SHADOW_DROP_BLUR_PX
#define DEFAULT_BUTTON_SHADOW_DROP_BLUR_PX 4
#endif
// Default first series color for gauges, bar charts, and sparklines (#RRGGBB).
#ifndef DEFAULT_WIDGET_SERIES_COLOR
#define DEFAULT_WIDGET_SERIES_COLOR APPEARANCE_WIDGET_SERIES_COLOR
#endif
// Default second widget series color (#RRGGBB).
#ifndef DEFAULT_WIDGET_SERIES_COLOR_2
#define DEFAULT_WIDGET_SERIES_COLOR_2 APPEARANCE_WIDGET_SERIES_COLOR_2
#endif
// Default third widget series color (#RRGGBB).
#ifndef DEFAULT_WIDGET_SERIES_COLOR_3
#define DEFAULT_WIDGET_SERIES_COLOR_3 APPEARANCE_WIDGET_SERIES_COLOR_3
#endif
// Default fourth widget series color (#RRGGBB).
#ifndef DEFAULT_WIDGET_SERIES_COLOR_4
#define DEFAULT_WIDGET_SERIES_COLOR_4 APPEARANCE_WIDGET_SERIES_COLOR_4
#endif
// Default inactive gauge arc and bar chart track color (#RRGGBB).
#ifndef DEFAULT_WIDGET_TRACK_COLOR
#define DEFAULT_WIDGET_TRACK_COLOR APPEARANCE_WIDGET_TRACK_COLOR
#endif
// Default gauge and bar track outline width in pixels.
#ifndef DEFAULT_WIDGET_TRACK_OUTLINE_WIDTH
#define DEFAULT_WIDGET_TRACK_OUTLINE_WIDTH APPEARANCE_WIDGET_TRACK_OUTLINE_WIDTH
#endif
// Default gauge and bar track outline color.
#ifndef DEFAULT_WIDGET_TRACK_OUTLINE_COLOR
#define DEFAULT_WIDGET_TRACK_OUTLINE_COLOR APPEARANCE_WIDGET_TRACK_OUTLINE_COLOR
#endif
// Default gauge needle, marker line, and rocker indicator color (#RRGGBB).
#ifndef DEFAULT_WIDGET_INDICATOR_COLOR
#define DEFAULT_WIDGET_INDICATOR_COLOR APPEARANCE_WIDGET_INDICATOR_COLOR
#endif
// Default widget tick and gridline color (#RRGGBB).
#ifndef DEFAULT_WIDGET_TICK_COLOR
#define DEFAULT_WIDGET_TICK_COLOR APPEARANCE_WIDGET_TICK_COLOR
#endif
// Default widget marker zone color (#RRGGBB).
#ifndef DEFAULT_WIDGET_ZONE_COLOR
#define DEFAULT_WIDGET_ZONE_COLOR APPEARANCE_WIDGET_ZONE_COLOR
#endif
// Default sparkline reference line color (#RRGGBB).
#ifndef DEFAULT_WIDGET_REFERENCE_COLOR
#define DEFAULT_WIDGET_REFERENCE_COLOR APPEARANCE_WIDGET_REFERENCE_COLOR
#endif
// Default table widget cell background color (#RRGGBB).
#ifndef DEFAULT_WIDGET_TABLE_BG_COLOR
#define DEFAULT_WIDGET_TABLE_BG_COLOR APPEARANCE_WIDGET_TABLE_BG_COLOR
#endif
// Default table widget cell text color (#RRGGBB).
#ifndef DEFAULT_WIDGET_TABLE_FG_COLOR
#define DEFAULT_WIDGET_TABLE_FG_COLOR APPEARANCE_WIDGET_TABLE_FG_COLOR
#endif
// Default table widget header text color (#RRGGBB).
#ifndef DEFAULT_WIDGET_TABLE_HEADER_COLOR
#define DEFAULT_WIDGET_TABLE_HEADER_COLOR APPEARANCE_WIDGET_TABLE_HEADER_COLOR
#endif

// ============================================================================
// Backlight Configuration
// ============================================================================
// Enable backlight control (typically via PWM).
#ifndef HAS_BACKLIGHT
#define HAS_BACKLIGHT false
#endif

// LEDC channel used for backlight PWM.
#ifndef TFT_BACKLIGHT_PWM_CHANNEL
#define TFT_BACKLIGHT_PWM_CHANNEL 0  // LEDC channel for PWM control
#endif

// LEDC PWM frequency in Hz for backlight dimming.
// Optimal value depends on the board's MOSFET circuit.
// Lower frequencies give wider dimming range but may cause audible coil whine.
#ifndef TFT_BACKLIGHT_PWM_FREQ
#define TFT_BACKLIGHT_PWM_FREQ 1000  // 1 kHz default (wide range, may whine on some boards)
#endif

// LEDC duty range for backlight dimming (8-bit: 0-255).
// Maps the visible dimming range to 1-99% brightness.
// Below DUTY_MIN the backlight is off; above DUTY_MAX it's fully saturated.
// 100% always uses duty 255 (constant DC, max brightness).

// Duty cycle where backlight first turns on.
#ifndef TFT_BACKLIGHT_DUTY_MIN
#define TFT_BACKLIGHT_DUTY_MIN 0
#endif
// Duty cycle at full saturation (before constant DC).
#ifndef TFT_BACKLIGHT_DUTY_MAX
#define TFT_BACKLIGHT_DUTY_MAX 255
#endif

// Minimum brightness (%) a user can set via buttons, web UI, or API.
// The screen saver bypasses this floor to allow sleep (brightness 0).
#ifndef MIN_USER_BRIGHTNESS
#define MIN_USER_BRIGHTNESS 5
#endif

// ============================================================================
// Touch Configuration
// ============================================================================
// Enable touch input support.
#ifndef HAS_TOUCH
#define HAS_TOUCH false
#endif

// Enable the tap-to-talk Home Assistant Assist widget.
#ifndef HAS_HA_ASSIST
#define HAS_HA_ASSIST false
#endif

#if HAS_HA_ASSIST && (!HAS_DISPLAY || !HAS_TOUCH || !HAS_AUDIO_INPUT || !HAS_PSRAM || !HAS_HA_LIVE)
#error "HAS_HA_ASSIST requires HAS_DISPLAY, HAS_TOUCH, HAS_AUDIO_INPUT, HAS_PSRAM, and HAS_HA_LIVE."
#endif

// Add an encrypted ESPHome-native-API Assist satellite mode (port 6053) beside Direct Assist.
#ifndef HAS_HA_ASSIST_SATELLITE
#define HAS_HA_ASSIST_SATELLITE false
#endif

// Encrypted ESPHome API connection for Home Assistant.
#ifndef HAS_HA_NATIVE_API
#define HAS_HA_NATIVE_API HAS_HA_ASSIST_SATELLITE
#endif

// Screen, active screen, restart, and internal heap entities on the ESPHome connection.
#ifndef HAS_HA_NATIVE_DEVICE_ENTITIES
#define HAS_HA_NATIVE_DEVICE_ENTITIES false
#endif

#if HAS_HA_NATIVE_DEVICE_ENTITIES && (!HAS_HA_NATIVE_API || !HAS_DISPLAY)
#error "HAS_HA_NATIVE_DEVICE_ENTITIES requires HAS_HA_NATIVE_API and HAS_DISPLAY."
#endif

// Speaker media player entity on the ESPHome connection; needs no microphone or voice assistant.
#ifndef HAS_HA_MEDIA_PLAYER
#define HAS_HA_MEDIA_PLAYER HAS_HA_ASSIST_SATELLITE
#endif

#if HAS_HA_MEDIA_PLAYER && (!HAS_HA_NATIVE_API || !HAS_SOUND_PLAYER)
#error "HAS_HA_MEDIA_PLAYER requires HAS_HA_NATIVE_API and HAS_SOUND_PLAYER."
#endif

// Network MP3 streaming shared by Assist replies and the Home Assistant media player.
#define AUDIO_MP3_STREAMING (HAS_HA_ASSIST || HAS_HA_MEDIA_PLAYER)

#if HAS_HA_NATIVE_API && !HAS_PSRAM
#error "HAS_HA_NATIVE_API currently requires HAS_PSRAM."
#endif

#if HAS_HA_ASSIST_SATELLITE && (!HAS_HA_ASSIST || !HAS_AUDIO_INPUT || !HAS_HA_MEDIA_PLAYER)
#error "HAS_HA_ASSIST_SATELLITE requires HAS_HA_ASSIST, HAS_AUDIO_INPUT, and HAS_HA_MEDIA_PLAYER."
#endif

// Enable on-device wake-word detection (microWakeWord) that runs configurable actions.
#ifndef HAS_WAKE_WORD
#define HAS_WAKE_WORD false
#endif

// Boards enabling HAS_WAKE_WORD must set WAKE_WORD_ARENA_IN_PSRAM in
// board_overrides.h. true places the ~21 KB tensor arena in PSRAM, saving
// internal RAM; false keeps it internal, which runs faster with fewer
// microphone overruns.
#if HAS_WAKE_WORD && !defined(WAKE_WORD_ARENA_IN_PSRAM)
#error "Set WAKE_WORD_ARENA_IN_PSRAM (true saves ~21 KB internal RAM; false is faster) in board_overrides.h."
#endif

#if HAS_WAKE_WORD && !HAS_HA_ASSIST
#error "HAS_WAKE_WORD requires HAS_HA_ASSIST."
#endif

// Touch driver selection
// Available drivers:
//   TOUCH_DRIVER_XPT2046 (1) - XPT2046 resistive touch (via TFT_eSPI)
//   TOUCH_DRIVER_FT6236 (2) - FT6236 capacitive touch (future support)
//   TOUCH_DRIVER_AXS15231B_I2C (3) - AXS15231B capacitive touch (I2C, JC3248W535)
//   TOUCH_DRIVER_GT911 (5) - GT911 capacitive touch (I2C)
//   TOUCH_DRIVER_CST816S_WIRE (6) - CST816S capacitive touch (Wire I2C, JC3636W518)
//   TOUCH_DRIVER_INKPLATE6FLICK (7) - InkplateLibrary Cypress touch (experimental)
#define TOUCH_DRIVER_XPT2046 1
#define TOUCH_DRIVER_FT6236 2
#define TOUCH_DRIVER_AXS15231B_I2C 3
#define TOUCH_DRIVER_GT911 5
#define TOUCH_DRIVER_CST816S_WIRE 6
#define TOUCH_DRIVER_INKPLATE6FLICK 7
#define TOUCH_DRIVER_CST820B_WIRE 8
#define TOUCH_DRIVER_ST7123 9

// Maximum AXS15231B contacts (1 or 2); enable two only on verified panels.
#ifndef MAX_AXS15231B_CONTACTS
#define MAX_AXS15231B_CONTACTS 1
#endif

// Touch reset pin (-1 = no hardware reset, GT911 boots normally).
#ifndef TOUCH_RST
#define TOUCH_RST -1
#endif

// I2C bus for touch controller: 0 = Wire, 1 = Wire1.
// Default: Wire1 to avoid ISR contention with WiFi on dual-core ESP32.
// ESP32-P4 can use Wire (bus 0) since WiFi runs on external C6 over SDIO.
#ifndef TOUCH_I2C_BUS
#define TOUCH_I2C_BUS 1
#endif

// Read GT911 resolution and map a portrait configuration to the board's landscape canvas.
#ifndef TOUCH_GT911_CONFIG_ORIENTATION
#define TOUCH_GT911_CONFIG_ORIENTATION false
#endif

// Prefer allocating LVGL draw buffer in internal RAM before PSRAM.
// Default: false (keeps historical PSRAM-first behavior; boards can override).
// Prefer internal RAM over PSRAM for LVGL draw buffer allocation.
#ifndef LVGL_BUFFER_PREFER_INTERNAL
#define LVGL_BUFFER_PREFER_INTERNAL false
#endif

// Do not fall back to internal RAM for enlarged LVGL draw buffers.
#ifndef LVGL_BUFFER_PSRAM_ONLY
#define LVGL_BUFFER_PSRAM_ONLY false
#endif

#if LVGL_BUFFER_PSRAM_ONLY && (LVGL_BUFFER_PREFER_INTERNAL || !HAS_PSRAM)
#error "LVGL_BUFFER_PSRAM_ONLY requires PSRAM and PSRAM-first buffers"
#endif

// ============================================================================
// Web Portal
// ============================================================================
// Max JSON body size accepted by /api/config.
#ifndef WEB_PORTAL_CONFIG_MAX_JSON_BYTES
#define WEB_PORTAL_CONFIG_MAX_JSON_BYTES 4096
#endif

// Default startup fragment for board variants with a primary portal category.
#ifndef PORTAL_PRIMARY_FRAGMENT
#define PORTAL_PRIMARY_FRAGMENT ""
#endif

// Custom nav category ID promoted to first position (empty = standard behavior).
#ifndef PORTAL_PRIMARY_CATEGORY
#define PORTAL_PRIMARY_CATEGORY ""
#endif

// Display name for the primary portal category in the nav sidebar.
#ifndef PORTAL_PRIMARY_LABEL
#define PORTAL_PRIMARY_LABEL ""
#endif

// Icon (UTF-8) for the primary portal category in the nav sidebar.
#ifndef PORTAL_PRIMARY_ICON
#define PORTAL_PRIMARY_ICON ""
#endif

// Timeout for an incomplete /api/config upload (ms) before freeing the buffer.
#ifndef WEB_PORTAL_CONFIG_BODY_TIMEOUT_MS
#define WEB_PORTAL_CONFIG_BODY_TIMEOUT_MS 5000
#endif

// Select the touch HAL backend (one of the TOUCH_DRIVER_* constants).
#ifndef TOUCH_DRIVER
#define TOUCH_DRIVER TOUCH_DRIVER_XPT2046  // Default to XPT2046
#endif

// ============================================================================
// Screensaver
// ============================================================================
// Use the legacy timeout-only lighting policy with instant transitions.
#ifndef SCREENSAVER_BACKLIGHT_ONLY
#define SCREENSAVER_BACKLIGHT_ONLY false
#endif

// Keep the panel and rendering active during screen saver sleep, independently of fading.
#ifndef SCREENSAVER_KEEP_PANEL_AWAKE
#define SCREENSAVER_KEEP_PANEL_AWAKE SCREENSAVER_BACKLIGHT_ONLY
#endif

// Default inactivity timeout before the screen saver activates (seconds; 0 disables automatic sleep).
#ifndef SCREENSAVER_DEFAULT_TIMEOUT_SECONDS
#define SCREENSAVER_DEFAULT_TIMEOUT_SECONDS 300
#endif

// Default backlight fade-out duration when the screen saver activates (ms).
#ifndef SCREENSAVER_DEFAULT_FADE_OUT_MS
#define SCREENSAVER_DEFAULT_FADE_OUT_MS 800
#endif

// Default backlight fade-in duration when the screen saver wakes (ms).
#ifndef SCREENSAVER_DEFAULT_FADE_IN_MS
#define SCREENSAVER_DEFAULT_FADE_IN_MS 400
#endif

// LVGL task loop delay while the screensaver is fully asleep (ms).
// Higher values save more CPU but increase wake latency (default 200 ms ≈ 5 Hz).
#ifndef SCREENSAVER_SLEEP_TICK_MS
#define SCREENSAVER_SLEEP_TICK_MS 200
#endif

// Periodic interval (ms) at which the screensaver calls
// DisplayDriver::displayRefreshSleep() while the display is fully asleep,
// for image-retention / VCOM-drift mitigation on cheap IPS panels.
// Default 15 minutes; 0 disables.
// Interval in ms between periodic asleep-display refresh calls (0 = disabled).
#ifndef SCREENSAVER_SLEEP_REFRESH_MS
#define SCREENSAVER_SLEEP_REFRESH_MS 900000
#endif

// Active LC de-bias parameters used by displayRefreshSleep() when
// DISPLAY_HARD_RESET_ON_SLEEP is enabled. Each periodic refresh briefly powers
// the panel up and drives full-frame white↔black inversion cycles (backlight
// off) to cancel the DC bias that accumulates in cheap IPS cells during long
// idle, then powers the panel back down. More cycles / longer dwell = stronger
// de-bias, slightly more per-interval panel activity (still invisible).
// Number of white↔black inversion cycles per de-bias refresh.
#ifndef DISPLAY_DEBIAS_CYCLES
#define DISPLAY_DEBIAS_CYCLES 3
#endif
// Dwell time (ms) per half-cycle (white, then black) during de-bias.
#ifndef DISPLAY_DEBIAS_HOLD_MS
#define DISPLAY_DEBIAS_HOLD_MS 80
#endif
// Soft-landing settle (ms) used at the END of each de-bias refresh. After the
// inversion cycles the panel is held on a uniform black frame (Display On,
// backlight off) for this long so frame inversion averages out the residual
// LC/VCOM bias, then the same dwell is spent on Display Off so the panel's
// internal VCOM discharge can equalize before RST is re-asserted LOW. Without
// it the panel is frozen mid-equilibration and wakes into an unstable VCOM
// state that flickers for minutes (JD9165 + cheap IPS). 0 restores the abrupt
// power-down.
// Soft-landing VCOM settle (ms) at the end of each de-bias refresh; 0 disables.
#ifndef DISPLAY_DEBIAS_SETTLE_MS
#define DISPLAY_DEBIAS_SETTLE_MS 300
#endif

// Hold the panel hardware reset pin LOW during screensaver sleep so the
// panel IC fully powers down its internal regulators. Required on cheap
// IPS MIPI-DSI panels (e.g. JD9165 on jc1060p470c) where DCS Sleep In
// alone does not de-bias the TFT cells, leading to washed-out colors
// after multi-hour idle. Wake re-runs the full vendor init sequence,
// growing wake latency from ~120 ms to ~250-300 ms.
// Hold panel RST low during screensaver sleep (MipiDsiDriver only; needs LCD_RST_PIN).
#ifndef DISPLAY_HARD_RESET_ON_SLEEP
#define DISPLAY_HARD_RESET_ON_SLEEP false
#endif

// Keep the MIPI-DSI panel fully powered (normal Display On, scanning an
// all-black framebuffer with frame inversion active) for the entire
// screensaver sleep instead of issuing DCS Sleep In or holding RST low. The
// backlight is still faded to 0 so sleep looks identical to the user. This
// avoids both failure modes seen on the cheap JD9165 + IPS combo on
// jc1060p470c: the DC bias that DCS Sleep In leaves in the cells (washed-out
// colors after multi-hour idle) and the marginal VCOM/MIPI-lock state the
// repeated hard-reset power-cycling produced (morning flicker after a full
// night). Trades higher idle power (panel + DSI stay active) for a clean,
// power-cycle-free wake. Takes precedence over DISPLAY_HARD_RESET_ON_SLEEP in
// the MipiDsiDriver sleep/wake paths; the two are mutually exclusive.
// Keep the MIPI-DSI panel powered (Display On, black) during screensaver sleep; no DCS power-down.
#ifndef DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
#define DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP false
#endif

// ============================================================================
// Pad & Screen Limits
// ============================================================================
// Maximum number of user-configurable pads the device supports.
// Override per-board in board_overrides.h for memory-constrained targets.
#ifndef MAX_PADS
#define MAX_PADS 16
#endif

// Number of non-pad screens (info, test, fps, touch_test, + headroom).
#ifndef MAX_NON_PAD_SCREENS
#define MAX_NON_PAD_SCREENS 10
#endif

// Total screen registry slots (derived from pad count + non-pad screens).
#define MAX_SCREENS (MAX_PADS + MAX_NON_PAD_SCREENS)

// Screen history depth for back-navigation. Also controls the LRU pad cache size.
#ifndef SCREEN_HISTORY_MAX
#define SCREEN_HISTORY_MAX 8
#endif

// Maximum number of concurrent data streams (ring buffers for sparkline widgets).
// Each stream uses ~220 bytes static + ~240 bytes PSRAM ring buffer when active.
#ifndef DATA_STREAM_MAX_STREAMS
#define DATA_STREAM_MAX_STREAMS 64
#endif

// Requires PSRAM for the background fetch task and response buffers.
// Backfill sparkline history from Home Assistant Recorder statistics after a reboot.
#ifndef HAS_HA_HISTORY
#define HAS_HA_HISTORY (HAS_DISPLAY && (HAS_MQTT || HAS_HA_LIVE) && HAS_PSRAM)
#endif

#endif // BOARD_CONFIG_H
