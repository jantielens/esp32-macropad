/*
 * MIPI-DSI Display Driver Base Implementation (Direct ESP-IDF)
 * 
 * Shared implementation for all MIPI-DSI panel drivers on ESP32-P4.
 * Calls ESP-IDF MIPI-DSI APIs directly for:
 *   - DMA2D async flush (hardware-accelerated pixel copy)
 *   - disable_lp=true (continuous HS mode during blanking)
 *   - Backlight PWM control
 *   - Panel reset and initialization
 * 
 * Subclasses only need to provide their vendor init commands and DSI timing.
 */

#include "mipi_dsi_driver.h"
#include "../dma2d_arbiter.h"
#include "../device_telemetry.h"
#include "../log_manager.h"
#include "../ota_activity.h"
#include "mipi_frame_fence.h"
#if HAS_DISPLAY_DIAGNOSTICS
#include <esp_timer.h>
#endif
#if LVGL_DSI_FRAME_SWAP && !CONFIG_FREERTOS_SMP
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#endif
#include <string.h>

// MIPI DSI PHY power supply (LDO channel 3 on ESP32-P4)
#define MIPI_DSI_PHY_PWR_LDO_CHAN       3
#define MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV 2500

static DRAM_ATTR portMUX_TYPE frameFenceMux = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR StaticSemaphore_t frameFenceStorage;
static DRAM_ATTR SemaphoreHandle_t frameFenceSemaphore = nullptr;
static DRAM_ATTR MipiFrameFence frameFence;
#if LVGL_DSI_FRAME_SWAP
static MipiDirectFrame directFrame;
#endif

static bool IRAM_ATTR onFrameComplete(esp_lcd_panel_handle_t,
                                      esp_lcd_dpi_panel_event_data_t*, void*) {
    BaseType_t woken = pdFALSE;
    portENTER_CRITICAL_ISR(&frameFenceMux);
    frameFence.observeCore(xPortGetCoreID());
    if (frameFence.complete()) xSemaphoreGiveFromISR(frameFenceSemaphore, &woken);
    portEXIT_CRITICAL_ISR(&frameFenceMux);
    return woken == pdTRUE;
}

#if LVGL_DSI_FRAME_SWAP
static bool IRAM_ATTR onFrameRotated(ppa_client_handle_t, ppa_event_data_t*, void*) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(frameFenceSemaphore, &woken);
    return woken == pdTRUE;
}
#endif

// Forward declaration of PPA completion callback (defined below pushColors).
bool onPpaDone(ppa_client_handle_t client,
               ppa_event_data_t* event_data,
               void* user_data);

// DMA2D completion callback — called from ISR when draw_bitmap finishes
// copying the LVGL buffer into the DPI framebuffer.  Signals LVGL that
// the draw buffer can be recycled.
static bool IRAM_ATTR onColorTransDone(esp_lcd_panel_handle_t panel,
                                       esp_lcd_dpi_panel_event_data_t* edata,
                                       void* user_ctx) {
    g_displayFlushBusy = false;
    dma2d_arbiter_release_from_isr();
    device_telemetry_mark_async_flush_completed_from_isr(false);
    lv_display_t* disp = (lv_display_t*)user_ctx;
    lv_display_flush_ready(disp);
    return false;
}

MipiDsiDriver::MipiDsiDriver()
    : framebuffer(nullptr), secondFramebuffer(nullptr), frameSwapEnabled(false),
      panel_handle(nullptr), ioHandle(nullptr),
      rotBuffer(nullptr), ppaClient(nullptr),
      currentBrightness(100),
      displayWidth(DISPLAY_WIDTH), displayHeight(DISPLAY_HEIGHT), displayRotation(DISPLAY_ROTATION),
      backlightOn(false), flushX(0), flushY(0), flushW(0), flushH(0), lvglDisplay(nullptr),
      physX(0), physY(0), physW(0), physH(0),
      drawErr(ESP_OK), drawErrCount(0), lastReportedDrawErrCount(0)
{
}

MipiDsiDriver::~MipiDsiDriver() {
    // Display is never torn down during normal operation.
}

void MipiDsiDriver::init() {
    const char* tag = getLogTag();
    MipiDsiTimingConfig timing = getTimingConfig();
    frameSwapEnabled = LVGL_DSI_FRAME_SWAP;

    // ----------------------------------------------------------------
    // Attach backlight PWM BEFORE the LCD panel starts.
    // Configuring PWM first avoids GPIO glitches during panel scan start.
    // ----------------------------------------------------------------
    #ifdef LCD_BL_PIN
    #if HAS_BACKLIGHT
    #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttachChannel(LCD_BL_PIN, TFT_BACKLIGHT_PWM_FREQ, 8, TFT_BACKLIGHT_PWM_CHANNEL);
    ledcWrite(LCD_BL_PIN, 0);
    LOGT(tag, "Backlight PWM: GPIO%d, %dHz, 8-bit, ch%d (OFF)",
         LCD_BL_PIN, TFT_BACKLIGHT_PWM_FREQ, TFT_BACKLIGHT_PWM_CHANNEL);
    #else
    ledcSetup(TFT_BACKLIGHT_PWM_CHANNEL, TFT_BACKLIGHT_PWM_FREQ, 8);
    ledcAttachPin(LCD_BL_PIN, TFT_BACKLIGHT_PWM_CHANNEL);
    ledcWrite(TFT_BACKLIGHT_PWM_CHANNEL, 0);
    LOGT(tag, "Backlight PWM: GPIO%d, %dHz, 8-bit, ch%d (OFF)",
         LCD_BL_PIN, TFT_BACKLIGHT_PWM_FREQ, TFT_BACKLIGHT_PWM_CHANNEL);
    #endif
    #else
    pinMode(LCD_BL_PIN, OUTPUT);
    #ifdef TFT_BACKLIGHT_ON
    digitalWrite(LCD_BL_PIN, !TFT_BACKLIGHT_ON);
    #else
    digitalWrite(LCD_BL_PIN, LOW);
    #endif
    LOGT(tag, "Backlight digital: GPIO%d (OFF)", LCD_BL_PIN);
    #endif
    #endif
    
    // ----------------------------------------------------------------
    // Panel hardware reset
    // ----------------------------------------------------------------
    #ifdef LCD_RST_PIN
    pinMode(LCD_RST_PIN, OUTPUT);
    digitalWrite(LCD_RST_PIN, HIGH);
    delay(5);
    digitalWrite(LCD_RST_PIN, LOW);
    delay(10);
    digitalWrite(LCD_RST_PIN, HIGH);
    delay(120);
    LOGT(tag, "Panel reset: GPIO%d (HIGH-LOW-HIGH, 120ms)", LCD_RST_PIN);
    #endif
    
    // ----------------------------------------------------------------
    // Direct ESP-IDF MIPI-DSI initialization
    // ----------------------------------------------------------------
    
    LOGT(tag, "Initializing MIPI-DSI via direct ESP-IDF calls");
    LOGT(tag, "DSI timing: DPI_CLK=%luHz, lane_rate=%lu Mbps",
         (unsigned long)timing.dpi_clock_hz, (unsigned long)timing.lane_bit_rate_mbps);
    LOGT(tag, "DSI HSYNC: pw=%lu, bp=%lu, fp=%lu",
         (unsigned long)timing.hsync_pulse_width, (unsigned long)timing.hsync_back_porch,
         (unsigned long)timing.hsync_front_porch);
    LOGT(tag, "DSI VSYNC: pw=%lu, bp=%lu, fp=%lu",
         (unsigned long)timing.vsync_pulse_width, (unsigned long)timing.vsync_back_porch,
         (unsigned long)timing.vsync_front_porch);
    LOGT(tag, "DSI flags: disable_lp=%s, use_dma2d=true",
         timing.disable_lp ? "true" : "false");
    
    // 1. Power on MIPI DSI PHY via internal LDO (LDO_VO3 → VDD_MIPI_DPHY)
    esp_ldo_channel_handle_t ldo_mipi_phy = NULL;
    esp_ldo_channel_config_t ldo_config = {
        .chan_id = MIPI_DSI_PHY_PWR_LDO_CHAN,
        .voltage_mv = MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV,
    };
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(&ldo_config, &ldo_mipi_phy));
    LOGT(tag, "MIPI DSI PHY powered on (LDO ch%d, %dmV)",
         MIPI_DSI_PHY_PWR_LDO_CHAN, MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV);
    
    // 2. Create DSI bus (2-lane, configured bit rate)
    esp_lcd_dsi_bus_config_t bus_config = {
        .bus_id = 0,
        .num_data_lanes = 2,
        // Let ESP-IDF select PLL_F20M for older P4 silicon or XTAL for v3.
        .phy_clk_src = {},
        .lane_bit_rate_mbps = timing.lane_bit_rate_mbps,
    };
    esp_lcd_dsi_bus_handle_t mipi_dsi_bus = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_dsi_bus(&bus_config, &mipi_dsi_bus));
    
    // 3. Create DBI IO for DSI command channel (vendor init commands)
    esp_lcd_dbi_io_config_t dbi_config = {
        .virtual_channel = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    esp_lcd_panel_io_handle_t io_handle = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_dbi(mipi_dsi_bus, &dbi_config, &io_handle));
    ioHandle = io_handle;  // Store for runtime DCS commands (sleep/wake)
    
    // 4. Create DPI panel with disable_lp=true and use_dma2d=true
    //    disable_lp: keeps D-PHY in HS mode during blanking (avoids flicker)
    //    use_dma2d: hardware-accelerated async pixel copy (avoids blocking CPU)
    // Panel-owned draw buffers select the SDK's zero-copy framebuffer path.
    esp_lcd_dpi_panel_config_t dpi_config = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = (uint32_t)(timing.dpi_clock_hz / 1000000),
        .pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,
        .num_fbs = static_cast<uint8_t>(frameSwapEnabled ? 2 : 1),
        .video_timing = {
            .h_size = displayWidth,
            .v_size = displayHeight,
            .hsync_pulse_width = timing.hsync_pulse_width,
            .hsync_back_porch = timing.hsync_back_porch,
            .hsync_front_porch = timing.hsync_front_porch,
            .vsync_pulse_width = timing.vsync_pulse_width,
            .vsync_back_porch = timing.vsync_back_porch,
            .vsync_front_porch = timing.vsync_front_porch,
        },
        .flags = {
            .use_dma2d = true,
            .disable_lp = timing.disable_lp,
        },
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_dpi(mipi_dsi_bus, &dpi_config, &panel_handle));
    
    // 5. Send vendor init commands via DSI command mode
    sendInitCommands();
    
    // 6. Initialize DPI panel — starts continuous DMA refresh from PSRAM
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
    
    // 7. Get the PSRAM framebuffer pointer (allocated by ESP-IDF during panel creation).
    void* fb0 = nullptr;
    void* fb1 = nullptr;
    if (frameSwapEnabled) {
        ESP_ERROR_CHECK(esp_lcd_dpi_panel_get_frame_buffer(panel_handle, 2, &fb0, &fb1));
        if (!fb0 || !fb1 || fb0 == fb1) {
            LOGE(tag, "Invalid panel framebuffers");
            abort();
        }
        frameFenceSemaphore = xSemaphoreCreateBinaryStatic(&frameFenceStorage);
        if (!frameFenceSemaphore) {
            LOGE(tag, "Failed to create framebuffer fence");
            abort();
        }
    } else {
        ESP_ERROR_CHECK(esp_lcd_dpi_panel_get_frame_buffer(panel_handle, 1, &fb0));
    }
    framebuffer = (uint16_t*)fb0;
    secondFramebuffer = (uint16_t*)fb1;
#if LVGL_DSI_FRAME_SWAP
    if (frameSwapEnabled) directFrame.reset(framebuffer);
#endif
    
    LOGI(tag, "DSI initialized: %dx%d, disable_lp=%s, use_dma2d=true, FB @ %p",
         displayWidth, displayHeight, timing.disable_lp ? "true" : "false", fb0);
    
    delay(50);
    setBacklightBrightness(currentBrightness);
    
    // The coherent path rotates a complete logical frame; the legacy path
    // rotates individual tiles before copying them into the scanout buffer.
    if (displayRotation != 0) {
        size_t rotBufSize = frameSwapEnabled
            ? (size_t)displayWidth * displayHeight * sizeof(uint16_t)
            : LVGL_BUFFER_SIZE * sizeof(uint16_t);
        rotBufSize = (rotBufSize + 63) & ~63; // cache-line alignment
        rotBuffer = (uint16_t*)heap_caps_aligned_alloc(64, rotBufSize, MALLOC_CAP_SPIRAM);
        if (!rotBuffer) {
            LOGE(tag, "Failed to allocate PPA rotation buffer (%u bytes)", (unsigned)rotBufSize);
            if (frameSwapEnabled) abort();
        } else {
            ppa_client_config_t ppa_cfg = { .oper_type = PPA_OPERATION_SRM };
            ESP_ERROR_CHECK(ppa_register_client(&ppa_cfg, &ppaClient));
            ppa_event_callbacks_t ppa_cbs = {};
#if LVGL_DSI_FRAME_SWAP
            ppa_cbs.on_trans_done = frameSwapEnabled ? onFrameRotated : onPpaDone;
#else
            ppa_cbs.on_trans_done = onPpaDone;
#endif
            ESP_ERROR_CHECK(ppa_client_register_event_callbacks(ppaClient, &ppa_cbs));
            LOGT(tag, "PPA %s rotation buffer: %u bytes @ %p",
                 frameSwapEnabled ? "frame" : "tile", (unsigned)rotBufSize, rotBuffer);
        }
    }

    LOGI(tag, "Display ready: %dx%d @ rotation %d", width(), height(), displayRotation);
}

void MipiDsiDriver::setRotation(uint8_t rotation) {
    displayRotation = rotation;
}

int MipiDsiDriver::width() {
    return (displayRotation == 1 || displayRotation == 3) ? displayHeight : displayWidth;
}

int MipiDsiDriver::height() {
    return (displayRotation == 1 || displayRotation == 3) ? displayWidth : displayHeight;
}

void MipiDsiDriver::setBacklight(bool on) {
    setBacklightBrightness(on ? 100 : 0);
}

void MipiDsiDriver::setBacklightBrightness(uint8_t brightness) {
    if (brightness > 100) brightness = 100;
    currentBrightness = brightness;
    backlightOn = (brightness > 0);

    #ifdef LCD_BL_PIN
    #if HAS_BACKLIGHT
    uint32_t duty = 0;
    if (brightness >= 100) {
        duty = 255;
    } else if (brightness > 0) {
        duty = TFT_BACKLIGHT_DUTY_MIN + ((uint32_t)(brightness - 1) * (TFT_BACKLIGHT_DUTY_MAX - TFT_BACKLIGHT_DUTY_MIN)) / 98;
    }
    #ifdef TFT_BACKLIGHT_ON
    if (!TFT_BACKLIGHT_ON) duty = 255 - duty;
    #endif
    #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(LCD_BL_PIN, duty);
    #else
    ledcWrite(TFT_BACKLIGHT_PWM_CHANNEL, duty);
    #endif
    #else
    #ifdef TFT_BACKLIGHT_ON
    digitalWrite(LCD_BL_PIN, backlightOn ? TFT_BACKLIGHT_ON : !TFT_BACKLIGHT_ON);
    #else
    digitalWrite(LCD_BL_PIN, backlightOn ? HIGH : LOW);
    #endif
    #endif
    #endif
}

uint8_t MipiDsiDriver::getBacklightBrightness() {
    return currentBrightness;
}

bool MipiDsiDriver::hasBacklightControl() {
    #ifdef LCD_BL_PIN
    return true;
    #else
    return false;
    #endif
}

void MipiDsiDriver::applyDisplayFixes() {
    // No specific fixes needed for MIPI-DSI panels
}

void MipiDsiDriver::startWrite() {
    // No-op: esp_lcd_panel_draw_bitmap() in pushColors() handles everything
}

void MipiDsiDriver::endWrite() {
    // No-op: esp_lcd_panel_draw_bitmap() in pushColors() handles everything
}

void MipiDsiDriver::setAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h) {
    flushX = x;
    flushY = y;
    flushW = w;
    flushH = h;
}

// PPA completion callback — called from PPA driver when async rotation finishes.
// Chains into draw_bitmap() which triggers DMA2D async copy to framebuffer.
// Safe because LVGL won't issue a new pushColors() until flush_ready() fires
// after the subsequent DMA2D copy completes (onColorTransDone ISR).
bool onPpaDone(ppa_client_handle_t client,
               ppa_event_data_t* event_data,
               void* user_ctx) {
    MipiDsiDriver* driver = (MipiDsiDriver*)user_ctx;
    // Issue DMA2D copy of rotated buffer to framebuffer.
    // g_displayFlushBusy was already set at the top of pushColors() and
    // remains true until onColorTransDone clears it.
    esp_err_t err = esp_lcd_panel_draw_bitmap(driver->panel_handle,
                                              driver->physX, driver->physY,
                                              driver->physX + driver->physW,
                                              driver->physY + driver->physH,
                                              driver->rotBuffer);
    if (err != ESP_OK) {
        // draw_bitmap returns ESP_ERR_INVALID_STATE when a previous DMA2D copy
        // is still in flight. In that case no completion callback ever fires,
        // so onColorTransDone would never run and LVGL would wait forever.
        // Release it here instead. This runs in ISR context, so record the
        // error for pushColors() to log from task context rather than
        // formatting a message here.
        driver->drawErr = err;
        driver->drawErrCount++;
        g_displayFlushBusy = false;
        dma2d_arbiter_release_from_isr();
        device_telemetry_mark_async_flush_completed_from_isr(true);
        lv_display_flush_ready(driver->lvglDisplay);
        return false;
    }
    // Note: DMA2D completion is handled by onColorTransDone → flush_ready
    return false;
}

void MipiDsiDriver::pushColors(uint16_t* data, uint32_t len, bool swap_bytes) {
    if (!panel_handle || !data || flushW == 0 || flushH == 0) {
#if LVGL_DSI_FRAME_SWAP
        if (frameSwapEnabled) {
            LOGE(getLogTag(), "Invalid direct framebuffer flush");
            abort();
        }
#endif
        return;
    }

#if LVGL_DSI_FRAME_SWAP
    if (frameSwapEnabled) {
        if (!lvglDisplay) {
            LOGE(getLogTag(), "Invalid direct framebuffer presentation");
            abort();
        }
        const bool last = lv_display_flush_is_last(lvglDisplay);
        uint16_t* presentBuffer = data;
        if (displayRotation != 0) {
            if (data != rotBuffer || !ppaClient) {
                LOGE(getLogTag(), "Invalid logical framebuffer");
                abort();
            }
            if (!last) return;
            presentBuffer = static_cast<uint16_t*>(directFrame.inactive(framebuffer, secondFramebuffer));
        }
        const auto flush = directFrame.accept(presentBuffer, framebuffer, secondFramebuffer, last);
        if (flush == MipiDirectFrame::Flush::Invalid) {
            LOGE(getLogTag(), "Invalid direct framebuffer ownership");
            abort();
        }
        if (flush == MipiDirectFrame::Flush::Pending) return;

        xSemaphoreTake(frameFenceSemaphore, 0);
        if (displayRotation != 0) {
            const size_t bytes = (size_t)displayWidth * displayHeight * sizeof(uint16_t);
            ppa_srm_oper_config_t srm = {};
            srm.in.buffer = rotBuffer;
            srm.in.pic_w = width();
            srm.in.pic_h = height();
            srm.in.block_w = width();
            srm.in.block_h = height();
            srm.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
            srm.out.buffer = presentBuffer;
            srm.out.buffer_size = bytes;
            srm.out.pic_w = displayWidth;
            srm.out.pic_h = displayHeight;
            srm.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
            srm.rotation_angle = displayRotation == 1 ? PPA_SRM_ROTATION_ANGLE_270 :
                                 displayRotation == 2 ? PPA_SRM_ROTATION_ANGLE_180 :
                                                        PPA_SRM_ROTATION_ANGLE_90;
            srm.scale_x = 1.0f;
            srm.scale_y = 1.0f;
            srm.mode = PPA_TRANS_MODE_NON_BLOCKING;
            if (!dma2d_arbiter_acquire(1000)) {
                LOGE(getLogTag(), "2D-DMA busy during frame rotation");
                abort();
            }
            if (ota_activity_is_active()) {
                dma2d_arbiter_release();
                directFrame.cancel();
                // Invalidation is forbidden inside a flush; retry after this refresh.
                const lv_result_t retry = lv_async_call([](void* display) {
                    lv_obj_invalidate(lv_display_get_layer_top(static_cast<lv_display_t*>(display)));
                }, lvglDisplay);
                if (retry != LV_RESULT_OK) {
                    LOGE(getLogTag(), "Failed to schedule deferred frame rotation");
                    abort();
                }
                LOGI(getLogTag(), "Frame rotation deferred during OTA");
                return;
            }
            // PPA's own cache maintenance ignores errors; check both transitions.
            ESP_ERROR_CHECK(esp_cache_msync(rotBuffer, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M));
            ESP_ERROR_CHECK(esp_cache_msync(presentBuffer, bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C));
            ESP_ERROR_CHECK(ppa_do_scale_rotate_mirror(ppaClient, &srm));
            if (xSemaphoreTake(frameFenceSemaphore, pdMS_TO_TICKS(1000)) != pdTRUE) {
                LOGE(getLogTag(), "Frame rotation timed out");
                abort();
            }
            dma2d_arbiter_release();
            xSemaphoreTake(frameFenceSemaphore, 0);
        }
        int presentingCore = MipiFrameFence::unknownCore;
#if !CONFIG_FREERTOS_SMP
        const BaseType_t affinity = xTaskGetCoreID(xTaskGetCurrentTaskHandle());
        if (affinity >= 0 && affinity < configNUM_CORES) presentingCore = affinity;
#endif
        // LVGL can copy earlier dirty areas outside this flush; write back all rows.
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel_handle, 0, 0,
                                                  displayWidth, displayHeight, presentBuffer));
        // On the same core the ISR cannot overlap submission. Otherwise an ISR
        // may have selected the old buffer and must be followed by another.
        portENTER_CRITICAL(&frameFenceMux);
        frameFence.arm(presentingCore);
        portEXIT_CRITICAL(&frameFenceMux);
#if HAS_DISPLAY_DIAGNOSTICS
        const uint64_t waitStartUs = esp_timer_get_time();
#endif
        if (xSemaphoreTake(frameFenceSemaphore, pdMS_TO_TICKS(1000)) != pdTRUE) {
            LOGE(getLogTag(), "Framebuffer fence timed out");
            abort();
        }
        directFrame.complete();
#if HAS_DISPLAY_DIAGNOSTICS
        const uint64_t waitEndUs = esp_timer_get_time();
        const uint32_t waitUs = static_cast<uint32_t>(waitEndUs - waitStartUs);
        static uint64_t windowStartUs = 0;
        static uint64_t totalWaitUs = 0;
        static uint32_t waitCount = 0;
        static uint32_t maxWaitUs = 0;
        if (!waitCount) windowStartUs = waitStartUs;
        ++waitCount;
        totalWaitUs += waitUs;
        if (waitUs > maxWaitUs) maxWaitUs = waitUs;
        if (waitEndUs - windowStartUs >= 5000000) {
            LOGI(getLogTag(), "Frame fence wait: count=%lu avg_us=%lu max_us=%lu",
                 (unsigned long)waitCount, (unsigned long)(totalWaitUs / waitCount),
                 (unsigned long)maxWaitUs);
            waitCount = 0;
            totalWaitUs = 0;
            maxWaitUs = 0;
        }
#endif
        return;
    }
#endif

    // Report any draw_bitmap failure recorded by onPpaDone (ISR context can't
    // log). Drained here so a persistent fault is visible in the serial log.
    if (drawErrCount != lastReportedDrawErrCount) {
        LOGE(getLogTag(), "draw_bitmap failed in PPA callback: 0x%x (%lu total)",
             (int)drawErr, (unsigned long)drawErrCount);
        lastReportedDrawErrCount = drawErrCount;
    }

    // Mark flush in-flight for the entire duration of the push, covering both
    // the non-rotated direct DMA2D path and the rotated PPA→DMA2D chain.
    // Cleared by onColorTransDone ISR after the final DMA2D copy completes.
    g_displayFlushBusy = true;
	device_telemetry_mark_async_flush_started();

    // Serialize against the hardware JPEG encoder on the shared 2D-DMA.
    if (!dma2d_arbiter_acquire(1000)) {
        LOGE(getLogTag(), "2D-DMA busy, dropping flush");
        g_displayFlushBusy = false;
		device_telemetry_mark_async_flush_completed(true);
        lv_display_flush_ready(lvglDisplay);
        return;
    }

    if (displayRotation == 0 || !rotBuffer || !ppaClient) {
        // No rotation — direct DMA2D async copy
        esp_err_t err = esp_lcd_panel_draw_bitmap(panel_handle,
                                                  flushX, flushY,
                                                  flushX + flushW, flushY + flushH,
                                                  data);
        if (err != ESP_OK) {
            // ESP_ERR_INVALID_STATE means a previous DMA2D copy is still in
            // flight; no completion callback will fire, so release LVGL here
            // or it waits on flush_ready forever.
            LOGE(getLogTag(), "draw_bitmap failed: 0x%x", (int)err);
            g_displayFlushBusy = false;
            dma2d_arbiter_release();
			device_telemetry_mark_async_flush_completed(true);
            lv_display_flush_ready(lvglDisplay);
        }
        return;
    }

    // Rotate tile via ESP32-P4 PPA hardware, then DMA2D copy to framebuffer.
    // LVGL works in logical (portrait) coordinates; we transform each tile
    // to physical (landscape) panel coordinates.
    int px, py, pw, ph;
    ppa_srm_rotation_angle_t angle;

    if (displayRotation == 1) {
        // 90° CW: portrait → landscape
        // Logical (lx,ly) → Physical (displayWidth-1-ly, lx)
        px = displayWidth - flushY - flushH;
        py = flushX;
        pw = flushH;
        ph = flushW;
        angle = PPA_SRM_ROTATION_ANGLE_270; // 270° CCW = 90° CW
    } else if (displayRotation == 2) {
        // 180°
        px = displayWidth - flushX - flushW;
        py = displayHeight - flushY - flushH;
        pw = flushW;
        ph = flushH;
        angle = PPA_SRM_ROTATION_ANGLE_180;
    } else {
        // 270° CW (rotation == 3)
        // Logical (lx,ly) → Physical (ly, displayHeight-1-lx)
        px = flushY;
        py = displayHeight - flushX - flushW;
        pw = flushH;
        ph = flushW;
        angle = PPA_SRM_ROTATION_ANGLE_90; // 90° CCW = 270° CW
    }

    size_t outBufSize = (size_t)pw * ph * sizeof(uint16_t);
    outBufSize = (outBufSize + 63) & ~63; // cache-line alignment

    ppa_srm_oper_config_t srm = {};
    srm.in.buffer = data;
    srm.in.pic_w = flushW;
    srm.in.pic_h = flushH;
    srm.in.block_offset_x = 0;
    srm.in.block_offset_y = 0;
    srm.in.block_w = flushW;
    srm.in.block_h = flushH;
    srm.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;

    srm.out.buffer = rotBuffer;
    srm.out.buffer_size = outBufSize;
    srm.out.pic_w = pw;
    srm.out.pic_h = ph;
    srm.out.block_offset_x = 0;
    srm.out.block_offset_y = 0;
    srm.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;

    srm.rotation_angle = angle;
    srm.scale_x = 1.0f;
    srm.scale_y = 1.0f;

    // Save physical coords for PPA done callback → draw_bitmap().
    // Safe: LVGL won't call pushColors again until flush_ready() fires.
    physX = px;
    physY = py;
    physW = pw;
    physH = ph;

    // Non-blocking: PPA rotates in hardware, then onPpaDone() chains
    // into draw_bitmap() for DMA2D copy.  Meanwhile LVGL can render
    // the next tile into the alternate draw buffer (double buffering).
    srm.mode = PPA_TRANS_MODE_NON_BLOCKING;
    srm.user_data = this;

    esp_err_t err = ppa_do_scale_rotate_mirror(ppaClient, &srm);
    if (err != ESP_OK) {
        LOGE(getLogTag(), "PPA rotate failed: 0x%x", err);
        // Signal flush_ready so LVGL doesn't stall. onColorTransDone will never
        // run for this flush, so clear the in-flight flag here too — otherwise
        // displayDriverIsFlushBusy() stays true forever and stalls pad polling.
        g_displayFlushBusy = false;
        dma2d_arbiter_release();
		device_telemetry_mark_async_flush_completed(true);
        lv_display_flush_ready(lvglDisplay);
        return;
    }
}

void MipiDsiDriver::configureLVGL(lv_display_t* disp, uint8_t rotation) {
    lvglDisplay = disp;
    // Register DMA2D completion callback so LVGL knows the draw buffer
    // can be recycled once the hardware copy finishes.
    esp_lcd_dpi_panel_event_callbacks_t cbs = {};
    if (frameSwapEnabled) {
        cbs.on_frame_buf_complete = onFrameComplete;
    } else {
        cbs.on_color_trans_done = onColorTransDone;
    }
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(
        panel_handle, &cbs, frameSwapEnabled ? nullptr : disp));
    LOGT(getLogTag(), "%s callback registered", frameSwapEnabled ? "Frame fence" : "DMA2D flush");
}

bool MipiDsiDriver::configureDrawBuffers(lv_display_t* disp) {
    if (!frameSwapEnabled || !panel_handle) return false;
    if (lv_display_get_color_format(disp) != LV_COLOR_FORMAT_RGB565 ||
        lv_draw_buf_width_to_stride(width(), LV_COLOR_FORMAT_RGB565) !=
            width() * sizeof(uint16_t)) {
        LOGE(getLogTag(), "Direct framebuffers require packed RGB565 rows");
        abort();
    }
    const size_t bytes = (size_t)displayWidth * displayHeight * sizeof(uint16_t);
    if (displayRotation != 0) {
        if (!rotBuffer || bytes % 64 || (uintptr_t)framebuffer % 64 ||
            (uintptr_t)secondFramebuffer % 64) {
            LOGE(getLogTag(), "Rotated framebuffers require cache-aligned PSRAM");
            abort();
        }
        lv_display_set_buffers(disp, rotBuffer, nullptr, bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
        LOGI(getLogTag(), "Rotated frame swap: logical buffer and two panel buffers, %u bytes each", (unsigned)bytes);
    } else {
        // SDK starts scanning framebuffer 0, so LVGL must render framebuffer 1 first.
        lv_display_set_buffers(disp, secondFramebuffer, framebuffer, bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
        LOGI(getLogTag(), "Direct frame swap: two panel buffers, %u bytes each", (unsigned)bytes);
    }
    return true;
}

bool MipiDsiDriver::asyncFlush() const {
    return !frameSwapEnabled;
}

// Zero the DPI framebuffer and flush PSRAM cache so the scanout sees black.
// The ESP-IDF DPI peripheral keeps streaming the framebuffer over the MIPI
// lanes at 60 Hz even after DCS Sleep In, so the only reliable way to
// protect IPS cells from hours of identical content (image-persistence /
// ghosting) is to make sure that ongoing scanout reads all-zeros.
// (Note: esp_lcd_panel_disp_on_off() on the DPI panel handle is not
// implemented in our ESP-IDF version — it returns ESP_ERR_NOT_SUPPORTED
// and logs an error — so framebuffer blanking is the actual mitigation.)
// Fill the DPI framebuffer with a byte-uniform RGB565 color (0x0000 black,
// 0xFFFF white) and flush the PSRAM cache so the DPI peripheral's continuous
// scanout reads the new content. The high and low bytes of `color` must match
// for memset to produce the intended pixel value.
void MipiDsiDriver::fillFramebuffers(uint16_t color) {
    if (!panel_handle) return;
    void* fb0 = nullptr;
    if (esp_lcd_dpi_panel_get_frame_buffer(panel_handle, 1, &fb0) != ESP_OK) {
        return;
    }
    if (!fb0) return;
    const int fill = (int)(color & 0xFF);
    const size_t fb_bytes = (size_t)displayWidth * (size_t)displayHeight * sizeof(uint16_t);
    memset(fb0, fill, fb_bytes);
    esp_cache_msync(fb0, fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    if (secondFramebuffer) {
        memset(secondFramebuffer, fill, fb_bytes);
        esp_cache_msync(secondFramebuffer, fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        // LVGL's saved dirty areas no longer describe the modified framebuffers.
        if (lvglDisplay) lv_obj_invalidate(lv_display_get_layer_top(lvglDisplay));
    }
}

void MipiDsiDriver::blankFramebuffers() {
    fillFramebuffers(0x0000);
}

void MipiDsiDriver::sendInitCommands() {
    if (!ioHandle) return;
    const mipi_dsi_init_cmd_t* cmds = getInitCommands();
    const size_t num_cmds = getInitCommandCount();
    for (size_t i = 0; i < num_cmds; i++) {
        ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(
            ioHandle, cmds[i].cmd, cmds[i].data, cmds[i].data_bytes
        ));
        if (cmds[i].delay_ms > 0) {
            delay(cmds[i].delay_ms);
        }
    }
    LOGT(getLogTag(), "Sent %d vendor init commands", (int)num_cmds);
}

#if DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
// Deassert RST, wait for the panel IC to come out of reset, then re-run
// the full vendor init sequence. The JD9165 (and most TDDI controllers)
// require only ~10-20 ms post-RST settle before accepting DBI commands;
// 50 ms is a conservative margin that still saves ~70 ms of wake latency
// versus the cold-boot 120 ms. The vendor init table ends with Sleep Out
// (0x11, +120 ms) and Display On (0x29, +50 ms), so no additional DCS
// commands are needed after this returns.
void MipiDsiDriver::wakeFromHardReset() {
    digitalWrite(LCD_RST_PIN, HIGH);
    delay(50);
    sendInitCommands();
}
#else
void MipiDsiDriver::wakeFromHardReset() {}
#endif

void MipiDsiDriver::displaySleep() {
    if (!ioHandle) return;

    // Blank framebuffers so the DPI peripheral's continuous scanout reads
    // black for the entire sleep period (image-retention mitigation).
    // We intentionally do NOT call esp_lcd_panel_disp_on_off(panel, false)
    // here — the DPI panel driver in our ESP-IDF version doesn't implement
    // it and would just log "disp_on_off is not supported by this panel".
    blankFramebuffers();

#if DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
    // Keep the panel fully powered in normal Display On, scanning the now-black
    // framebuffer with frame inversion active (backlight already faded to 0).
    // The opaque top-layer sleep overlay keeps LVGL rendering black, so the
    // panel scans a DC-balanced all-black frame throughout sleep. No DCS
    // power-down and no RST toggle: this avoids both the DC bias of Sleep In
    // (washed-out colors) and the hard-reset power-cycling (morning flicker).
    return;
#else
    // Standard DCS power-down: Display Off → Sleep In.
    esp_lcd_panel_io_tx_param(ioHandle, 0x28, NULL, 0);  // Display Off
    delay(20);
    esp_lcd_panel_io_tx_param(ioHandle, 0x10, NULL, 0);  // Sleep In

    // Optional deep sleep: hold panel RST LOW so the panel IC fully powers
    // down its internal regulators. Required on cheap IPS MIPI-DSI panels
    // (e.g. JD9165) where DCS Sleep In alone leaves the TFT cells DC-biased
    // and slowly drifts VCOM, producing washed-out colors after multi-hour
    // idle. Wake re-runs the vendor init sequence.
#if DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
    digitalWrite(LCD_RST_PIN, LOW);
#endif
#endif
}

void MipiDsiDriver::displayWake() {
    if (!ioHandle) return;
#if DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
    // Panel never slept; the backlight fade restores visibility. Nothing to do.
    return;
#elif DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
    wakeFromHardReset();
#else
    esp_lcd_panel_io_tx_param(ioHandle, 0x11, NULL, 0);  // Sleep Out
    delay(120);                                           // MIPI DCS spec minimum
    esp_lcd_panel_io_tx_param(ioHandle, 0x29, NULL, 0);  // Display On
#endif
}

void MipiDsiDriver::displayWakeSleepOut() {
    if (!ioHandle) return;
#if DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
    // Panel never slept (single-phase wake); nothing to do.
    return;
#elif DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
    // Hard-reset wake is single-phase (see needsTwoPhaseWake()): replay the
    // full init sequence here. The screensaver skips the 120 ms gap and the
    // second displayWakeDisplayOn() call so the display lock is only held
    // once, for the duration of wakeFromHardReset().
    wakeFromHardReset();
#else
    esp_lcd_panel_io_tx_param(ioHandle, 0x11, NULL, 0);  // Sleep Out
#endif
}

void MipiDsiDriver::displayWakeDisplayOn() {
    if (!ioHandle) return;
#if DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
    // Unreachable: needsTwoPhaseWake() returns false so the screensaver never
    // calls this. The panel never slept anyway. Guarded out for safety.
    return;
#elif DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
    // Unreachable: needsTwoPhaseWake() returns false in hard-reset mode so
    // screen_saver_manager never calls this. Guarded out for safety.
    return;
#else
    esp_lcd_panel_io_tx_param(ioHandle, 0x29, NULL, 0);  // Display On
#endif
}

bool MipiDsiDriver::needsTwoPhaseWake() const {
#if DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
    return false;
#elif DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
    return false;
#else
    return true;
#endif
}

// Periodic scrub during long idle, called by the screensaver every
// SCREENSAVER_SLEEP_REFRESH_MS while fully asleep.
//   - Keep-awake mode: the panel stays powered and scanning, so this just
//     re-blanks the framebuffer as insurance against any transient LVGL
//     write that slipped past the opaque overlay.
//   - Hard-reset mode: actively de-bias the LC by briefly powering the panel
//     up and driving full-frame white↔black inversion cycles (backlight off),
//     then powering it down again. Power-down alone does not de-bias these
//     cheap IPS cells — the trapped DC just relaxes slowly (the washed-out
//     colors that fade a few minutes after wake), so the periodic inversion is
//     what actually prevents the buildup. A soft-landing settle then lets the
//     panel reach VCOM equilibrium before RST is re-asserted LOW; freezing the
//     panel mid-equilibration leaves it in a marginal VCOM state that flickers
//     for minutes on the next wake. Leaves RST LOW + framebuffers black so the
//     normal hard-reset wake path is unchanged.
//   - Otherwise: re-blank the framebuffer as insurance against any transient
//     LVGL write that slipped past the opaque top-layer overlay (e.g. overlay
//     teardown race during fade-in) leaving stale pixels to ghost over hours.
void MipiDsiDriver::displayRefreshSleep() {
#if DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP
    // Panel stays in Display On scanning black; just re-blank as insurance.
    blankFramebuffers();
#elif DISPLAY_HARD_RESET_ON_SLEEP && defined(LCD_RST_PIN)
    if (!ioHandle) return;
    // Power the panel back up (replays vendor init; backlight stays at 0).
    wakeFromHardReset();
    // Drive opposite-polarity full-frame cycles to cancel accumulated DC bias.
    for (int i = 0; i < DISPLAY_DEBIAS_CYCLES; i++) {
        fillFramebuffers(0xFFFF);  // white
        delay(DISPLAY_DEBIAS_HOLD_MS);
        fillFramebuffers(0x0000);  // black
        delay(DISPLAY_DEBIAS_HOLD_MS);
    }
    // Soft landing: hold a uniform black frame with the panel still scanning so
    // its per-frame inversion averages the residual LC/VCOM bias toward zero,
    // instead of freezing the panel on the last-driven polarity. fillFramebuffers
    // already left black above; the settle is the dwell that matters.
    fillFramebuffers(0x0000);  // black (explicit; cheap and self-documenting)
#if DISPLAY_DEBIAS_SETTLE_MS > 0
    delay(DISPLAY_DEBIAS_SETTLE_MS);
#else
    delay(5);
#endif
    // Graceful DCS power-down: Display Off → (VCOM discharge window) → Sleep In,
    // then hold RST LOW. The dwell on Display Off gives the panel's internal
    // VCOM/source discharge time to equalize so it powers down from a balanced
    // state, mirroring displaySleep() but with the extra settle the abrupt
    // periodic path lacked. RST low alone would reset the controller regardless,
    // but mirroring the standard power-down keeps the resting state identical to
    // a normal sleep entry.
    esp_lcd_panel_io_tx_param(ioHandle, 0x28, NULL, 0);  // Display Off
#if DISPLAY_DEBIAS_SETTLE_MS > 0
    delay(DISPLAY_DEBIAS_SETTLE_MS);
#else
    delay(20);
#endif
    esp_lcd_panel_io_tx_param(ioHandle, 0x10, NULL, 0);  // Sleep In
    digitalWrite(LCD_RST_PIN, LOW);
#else
    blankFramebuffers();
#endif
}
