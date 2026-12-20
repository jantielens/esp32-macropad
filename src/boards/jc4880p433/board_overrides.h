#ifndef BOARD_OVERRIDES_JC4880P433_H
#define BOARD_OVERRIDES_JC4880P433_H

#ifndef HAS_REMOTE_LOG
#define HAS_REMOTE_LOG true
#endif
#define HAS_USB_SERIAL_JTAG_LOG true

// ============================================================================
// GUITION JC4880P433 Board Configuration Overrides
// ============================================================================
// Hardware: ESP32-P4 (dual RISC-V 400 MHz) + ST7701S MIPI-DSI 480x800 + GT911 touch
// WiFi: External ESP32-C6 co-processor over SDIO (no onboard Bluetooth)
// Reference: https://github.com/csvke/esp32_p4_jc4880p433c_bsp

// ============================================================================
// Capabilities
// ============================================================================
#define HAS_BLE_HID true
#ifndef HAS_USB_HID
#define HAS_USB_HID true
#endif
#define HAS_DISPLAY true
#define HAS_TOUCH true
#define HAS_BACKLIGHT true
#define HAS_NATIVE_EXTENSIONS true
#ifndef HAS_HA_NATIVE_API
#define HAS_HA_NATIVE_API true
#endif
#ifndef HAS_HA_NATIVE_DEVICE_ENTITIES
#define HAS_HA_NATIVE_DEVICE_ENTITIES true
#endif
#ifndef HAS_HA_MEDIA_PLAYER
#define HAS_HA_MEDIA_PLAYER true
#endif
#define HAS_CAMERA true
#define CAMERA_DRIVER CAMERA_DRIVER_OV02C10_P4
#define CAMERA_SCCB_ADDR 0x36  // OV02C10 sensor, shared I2C bus with GT911
#define CAMERA_SENSOR_ID_REG_HIGH 0x300A
#define CAMERA_SENSOR_EXPECTED_ID 0x5602
#define CAMERA_CAPTURE_WIDTH 1280
#define CAMERA_CAPTURE_HEIGHT 720
#define CAMERA_CSI_DATA_LANES 1
#define CAMERA_CSI_LANE_BIT_RATE_MBPS 400
// The shared JPEG feed encodes once per frame regardless of client count, so
// extra stream clients only add per-client TCP copies.
#define CAMERA_MJPEG_MAX_CLIENTS 3
// Pin LVGL render task to Core 1 (Core 0 handles WiFi SDIO + system tasks)
#define LVGL_TASK_CORE 1

// ============================================================================
// Driver Selection (HAL)
// ============================================================================
#define DISPLAY_DRIVER DISPLAY_DRIVER_ST7701_DSI
// Panel IC name string (used by tools/generate-board-driver-table.py for the board→driver table).
#define DISPLAY_PANEL "ST7701"
#define TOUCH_DRIVER TOUCH_DRIVER_GT911

// ============================================================================
// Pad Layout
// ============================================================================
#define DISPLAY_SHAPE DISPLAY_SHAPE_RECT
#define UI_SCALE_TIER UI_SCALE_LARGE

// ============================================================================
// Display geometry
// ============================================================================
#define DISPLAY_WIDTH 480
#define DISPLAY_HEIGHT 800
#define DISPLAY_ROTATION 0

// LVGL draw buffer: PSRAM is fine — DMA2D handles the copy to the framebuffer.
#define LVGL_BUFFER_PREFER_INTERNAL false
#define LVGL_BUFFER_SIZE (DISPLAY_WIDTH * 80)
#define LVGL_DRAW_BUF_COUNT 2
#ifndef LVGL_DSI_FRAME_SWAP
#define LVGL_DSI_FRAME_SWAP true
#endif

// LVGL refresh period — 15 ms (~66 fps target).
#define LVGL_REFR_PERIOD_MS 15

// ============================================================================
// Backlight (LEDC) — Active-High
// ============================================================================
#define LCD_BL_PIN 23
#define TFT_BACKLIGHT_ON HIGH  // Active-high backlight
#define TFT_BACKLIGHT_PWM_CHANNEL 0
#define TFT_BACKLIGHT_PWM_FREQ 20000  // 20 kHz (from BSP defaults)

// ============================================================================
// Panel Reset
// ============================================================================
#define LCD_RST_PIN 5          // From GUITION BSP

// ============================================================================
// DSI Timing (from Arduino_GFX + GUITION BSP)
// ============================================================================
// MIPI-DSI: 2-lane, 500 Mbps/lane, 34 MHz DPI clock
// Defaults in board_config.h match JC4880P433 — no overrides needed.
// Uncomment only if tuning is required:
// #define ST7701_DSI_DPI_CLK_HZ        34000000L
// #define ST7701_DSI_LANE_BIT_RATE      500
// #define ST7701_DSI_HSYNC_PULSE_WIDTH  12
// #define ST7701_DSI_HSYNC_BACK_PORCH   42
// #define ST7701_DSI_HSYNC_FRONT_PORCH  42
// #define ST7701_DSI_VSYNC_PULSE_WIDTH  2
// #define ST7701_DSI_VSYNC_BACK_PORCH   8
// #define ST7701_DSI_VSYNC_FRONT_PORCH  166

// ============================================================================
// Touch (GT911 on I2C bus 0)
// ============================================================================
// ESP32-P4: WiFi runs on external ESP32-C6 over SDIO, so no ISR contention
// on Wire (bus 0). Use Wire instead of Wire1.
#define TOUCH_I2C_BUS 0
#define TOUCH_I2C_SDA 7
#define TOUCH_I2C_SCL 8
#define TOUCH_I2C_ADDR 0x5D
#define TOUCH_I2C_ADDR_ALT 0x14
#define TOUCH_RST -1           // No hardware reset (NC per BSP)
#define TOUCH_INT -1           // No interrupt pin (NC per BSP)

// ============================================================================
// Audio (ES8311 codec over I2S, I2C control on shared bus 0)
// Pin mapping from BSP: https://github.com/csvke/esp32_p4_jc4880p433c_bsp
// ============================================================================
#define HAS_AUDIO true
#define HAS_MUSIC_ANALYSIS true
#define AUDIO_OUTPUT_DRIVER AUDIO_OUTPUT_DRIVER_ES8311
// minimp3's per-frame decode scratch is roughly 16 KB. Keep it in PSRAM so
// Music playback fits the internal audio task stack.
#define AUDIO_MP3_SCRATCH_PSRAM true
#define AUDIO_I2S_MCLK   13    // ES8311 MCLK (master clock)
#define AUDIO_I2S_BCLK   12    // ES8311 SCLK (bit clock)
#define AUDIO_I2S_LRCK   10    // ES8311 LRCK (word select)
#define AUDIO_I2S_DOUT    9    // ESP32 TX → ES8311 DSDIN (codec DAC input)
#define AUDIO_I2S_DIN    -1    // Not used (mic path on GPIO 48)
#define AUDIO_PA_PIN     11    // Power amplifier enable (active high)
#define AUDIO_CODEC_ADDR 0x18  // ES8311 I2C address (shared Wire bus 0)

// ============================================================================
// Hardware Button (onboard SW1 / BOOT)
// ============================================================================
// SW1 is the ESP32-P4 BOOT strapping button on GPIO35 (active-low, internal
// pull-up), matching the GUITION sibling board jc1060p470c. Usable as a
// runtime action button — only matters at reset (holding it low at power-up
// enters serial download mode).
#define HAS_BUTTON true
// BUTTON_PIN / BUTTON_ACTIVE_LOW drive boot-hold config-mode detection in
// check_config_mode_button(); keep them aligned with HW_BUTTON_DEFS[0] below
// (which drives the runtime tap/hold action dispatcher).
#define BUTTON_PIN 35
#define BUTTON_ACTIVE_LOW true
#define NUM_HW_BUTTONS 1
#ifdef __cplusplus
static constexpr HwButtonDef HW_BUTTON_DEFS[NUM_HW_BUTTONS] = {
    { .pin = 35, .active_low = true, .label = "BOOT" },
};
#endif

#endif // BOARD_OVERRIDES_JC4880P433_H
