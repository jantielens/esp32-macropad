#ifndef BOARD_OVERRIDES_ESP32_P4_LCD4B_H
#define BOARD_OVERRIDES_ESP32_P4_LCD4B_H

#ifndef HAS_REMOTE_LOG
#define HAS_REMOTE_LOG true
#endif

// ============================================================================
// Waveshare ESP32-P4-WIFI6-Touch-LCD-4B Board Configuration Overrides
// ============================================================================
// Hardware: ESP32-P4 (dual RISC-V 400 MHz) + ST7703 MIPI-DSI 720x720 + GT911 touch
// WiFi: External ESP32-C6 co-processor over SDIO (no onboard Bluetooth)
// Reference: https://www.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-4B

// ============================================================================
// Capabilities
// ============================================================================
#define HAS_BLE_HID true
#ifndef HAS_USB_HID
#define HAS_USB_HID true
#endif
#define HAS_DISPLAY true
#define HAS_TOUCH true
#ifndef HAS_HA_ASSIST
#define HAS_HA_ASSIST true
#endif
#define HAS_BACKLIGHT true
#define HAS_NATIVE_EXTENSIONS true
// Preserve internal DMA headroom for the Wi-Fi SDIO transport.
#define MALLOC_PSRAM_THRESHOLD_BYTES 512
// Pin LVGL render task to Core 1 (Core 0 handles WiFi SDIO + system tasks)
#define LVGL_TASK_CORE 1
// Keep minimp3's 16 KB per-frame workspace out of scarce internal RAM.
#define AUDIO_MP3_SCRATCH_PSRAM true
#define AUDIO_TASK_STACK_SIZE 12288
// Screenshot encoding and pad saves run from the AsyncTCP worker.
#define CONFIG_ASYNC_TCP_STACK_SIZE 8192

// ============================================================================
// Driver Selection (HAL)
// ============================================================================
#define DISPLAY_DRIVER DISPLAY_DRIVER_ST7703_DSI
// Panel IC name string (used by tools/generate-board-driver-table.py for the board→driver table).
#define DISPLAY_PANEL "ST7703"
#define TOUCH_DRIVER TOUCH_DRIVER_GT911

// ============================================================================
// Pad Layout
// ============================================================================
#define DISPLAY_SHAPE DISPLAY_SHAPE_SQUARE
#define UI_SCALE_TIER UI_SCALE_XLARGE

// ============================================================================
// Display geometry
// ============================================================================
#define DISPLAY_WIDTH 720
#define DISPLAY_HEIGHT 720
#define DISPLAY_ROTATION 0

// LVGL draw buffers in PSRAM.
// With DMA2D flush, PSRAM buffer is fine — the hardware DMA engine handles
// the copy to the framebuffer without CPU involvement.
#define LVGL_BUFFER_PREFER_INTERNAL false
#define LVGL_BUFFER_SIZE (DISPLAY_WIDTH * 80)
#define LVGL_DRAW_BUF_COUNT 2
#ifndef LVGL_DSI_FRAME_SWAP
#define LVGL_DSI_FRAME_SWAP true
#endif

// LVGL refresh period — 15 ms (~66 fps target) to match IDF reference projects.
// Default LVGL 8.4 is 30 ms (~33 fps). Panel hardware supports ~59 fps.
#define LVGL_REFR_PERIOD_MS 15

// ============================================================================
// Backlight (LEDC) — Active-Low
// ============================================================================
#define LCD_BL_PIN 26
#define TFT_BACKLIGHT_ON LOW   // Active-low backlight on this board
#define TFT_BACKLIGHT_PWM_CHANNEL 0
#define TFT_BACKLIGHT_PWM_FREQ 1000

// ============================================================================
// Panel Reset
// ============================================================================
#define LCD_RST_PIN 27

// ============================================================================
// DSI Timing
// ============================================================================
// MIPI-DSI: 2-lane, 480 Mbps/lane
// These can be overridden further if needed.
// DPI pixel clock in Hz (default 38 MHz for ST7703 720x720 panel)
#ifndef ST7703_DPI_CLK_HZ
#define ST7703_DPI_CLK_HZ 38000000L
#endif

#ifndef ST7703_LANE_BIT_RATE
#define ST7703_LANE_BIT_RATE 480
#endif

#ifndef ST7703_HSYNC_PULSE_WIDTH
#define ST7703_HSYNC_PULSE_WIDTH 20
#endif
#ifndef ST7703_HSYNC_BACK_PORCH
#define ST7703_HSYNC_BACK_PORCH 50
#endif
#ifndef ST7703_HSYNC_FRONT_PORCH
#define ST7703_HSYNC_FRONT_PORCH 50
#endif

#ifndef ST7703_VSYNC_PULSE_WIDTH
#define ST7703_VSYNC_PULSE_WIDTH 4
#endif
#ifndef ST7703_VSYNC_BACK_PORCH
#define ST7703_VSYNC_BACK_PORCH 20
#endif
#ifndef ST7703_VSYNC_FRONT_PORCH
#define ST7703_VSYNC_FRONT_PORCH 20
#endif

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
#define TOUCH_RST 23
#define TOUCH_INT -1

// ============================================================================
// Audio (ES8311 codec + NS4150B amplifier over I2S)
// ============================================================================
#define HAS_AUDIO true
#define HAS_AUDIO_INPUT true
#define HAS_ES7210_MIC true
#define HAS_MUSIC_ANALYSIS true
#define AUDIO_OUTPUT_DRIVER AUDIO_OUTPUT_DRIVER_ES8311
#define AUDIO_I2S_MCLK   13
#define AUDIO_I2S_BCLK   12
#define AUDIO_I2S_DOUT    9   // ESP32 TX → ES8311 DSDIN (codec data input)
#define AUDIO_I2S_LRCK   10
#define AUDIO_I2S_DIN    11   // ESP32 RX ← ES7210 SDOUT2 (microphone ADC output)
#define AUDIO_PA_PIN     53   // NS4150B power amplifier enable (active high)
#define AUDIO_CODEC_ADDR 0x18 // ES8311 I2C address
#define AUDIO_MIC_ADC_ADDR   0x40 // ES7210 I2C address

// ============================================================================
// Display: blank backlight during pad save to hide PSRAM bus contention
// ============================================================================
#define DISPLAY_BLANK_ON_SAVE true

// ============================================================================
// Telemetry tuning — reduce PSRAM bus contention with DPI DMA scan
// ============================================================================
// The MIPI-DSI DPI controller continuously DMA-scans the PSRAM framebuffer.
// Avoid PSRAM free-list walks (heap_caps_get_largest_free_block for SPIRAM)
// in high-frequency timers — they stall the bus and cause blue-flash
// buffer underruns (issue #7).
//
// Health window only tracks counter reads (internal_free, psram_free);
// internal_largest is read on-demand at /api/health request time.
#define DEVICE_TELEMETRY_BACKGROUND_TASKS 0
#define HEALTH_HISTORY_ENABLED            1
#define DEVICE_TELEMETRY_CPU_MONITOR      1
#define DEVICE_TELEMETRY_HEALTH_WINDOW    1

// ============================================================================
// Hardware Button (onboard BOOT)
// ============================================================================
// BOOT is the ESP32-P4 strapping button on GPIO35 (active-low, internal
// pull-up). Usable as a runtime action button — only matters at reset
// (holding it low at power-up enters serial download mode).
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

#endif // BOARD_OVERRIDES_ESP32_P4_LCD4B_H
