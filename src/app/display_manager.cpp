#include "board_config.h"

#if HAS_DISPLAY

#include "data_stream.h"
#include "display_manager.h"
#include "device_dialog.h"
#include "pad_layout.h"
#include "device_telemetry.h"
#include "log_manager.h"
#include "pad_config.h"
#include "pad_background.h"
#include "rtos_task_utils.h"
#include "screen_saver_manager.h"

#include <esp_timer.h>
#include <string.h>

// Include selected display driver header.
// Driver implementations are compiled via src/app/display_drivers.cpp.
#if DISPLAY_DRIVER == DISPLAY_DRIVER_TFT_ESPI
#include "drivers/tft_espi_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX
#include "drivers/arduino_gfx_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_ST77916
#include "drivers/arduino_gfx_st77916_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_NV3041A
#include "drivers/arduino_gfx_nv3041a_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_CO5300
#include "drivers/arduino_gfx_co5300_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_RGB
#include "drivers/st7701_rgb_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7703_DSI
#include "drivers/st7703_dsi_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_DSI
#include "drivers/st7701_dsi_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_JD9165_DSI
#include "drivers/jd9165_dsi_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_EK79007_DSI
#include "drivers/ek79007_dsi_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_TAB5_DSI
#include "boards/m5stack-tab5/drivers/tab5_dsi_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_INKPLATE6FLICK
#include "boards/inkplate6flick-interactive/drivers/inkplate6flick_epaper_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_IT8951
#include "drivers/it8951_epaper_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_CROWPANEL_42
#include "boards/crowpanel-4.2-interactive/drivers/display/crowpanel42_epaper_driver.h"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_STICKY_EPAPER
#include "boards/reterminal-sticky-interactive/drivers/display/sticky_epaper_driver.h"
#endif

#include <SPI.h>

portMUX_TYPE g_splash_status_mux = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE g_perf_mux = portMUX_INITIALIZER_UNLOCKED;

DisplayPerfStats g_perf = {};
DisplayPerfWindow g_perf_window;
bool g_perf_ready = false;

DRAM_ATTR static DeferredDispatchSlot<DISPLAY_TASK_DISPATCH_CTX_BYTES> g_display_job;

// Global instance
DisplayManager* displayManager = nullptr;

DisplayManager::DisplayManager(DeviceConfig* cfg) 
		: driver(nullptr), display(nullptr), config(cfg), currentScreen(nullptr), pendingScreen(nullptr),
		screenHistoryCount(0), skipHistoryPush(false), transientResumeScreen(nullptr), transientScreenActive(false),
					 infoScreen(cfg, this), wifiSetupScreen(cfg), testScreen(this), fpsScreen(this),
			#if HAS_TOUCH && LV_USE_CANVAS
			touchTestScreen(this),
			#endif
			padScreens(nullptr), padIds(nullptr), padNames(nullptr),
			lruCache(nullptr), lruCount(0),
							lvglTaskHandle(nullptr), lvglTaskAlloc{}, lvglMutex(nullptr), lvglStopRequested(false), lvglTaskStopped(false),
						 presentTaskHandle(nullptr), presentTaskAlloc{}, presentSem(nullptr),
						screenCount(0), buf(nullptr), buf2(nullptr), flushPending(false), pendingSplashStatusSet(false) {
				pendingSplashStatus[0] = '\0';
		displayJobSlot().init();
		// Instantiate selected display driver
		#if DISPLAY_DRIVER == DISPLAY_DRIVER_TFT_ESPI
		driver = new TFT_eSPI_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX
		driver = new Arduino_GFX_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_ST77916
		driver = new Arduino_GFX_ST77916_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_NV3041A
		driver = new Arduino_GFX_NV3041A_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ARDUINO_GFX_CO5300
		driver = new Arduino_GFX_CO5300_Driver(board_co5300_config());
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_RGB
		driver = new ST7701_RGB_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7703_DSI
		driver = new ST7703_DSI_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_ST7701_DSI
		driver = new ST7701_DSI_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_JD9165_DSI
		driver = new JD9165_DSI_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_EK79007_DSI
		driver = new EK79007_DSI_Driver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_TAB5_DSI
		driver = new Tab5DsiDriver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_INKPLATE6FLICK
		driver = new Inkplate6FlickEpaperDriver(config);
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_IT8951
		driver = new IT8951EpaperDriver(config);
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_CROWPANEL_42
		driver = new CrowPanel42EpaperDriver();
		#elif DISPLAY_DRIVER == DISPLAY_DRIVER_STICKY_EPAPER
		driver = new StickyEpaperDriver();
		#else
		#error "No display driver selected or unknown driver type"
		#endif
		
		// Create mutex for thread-safe LVGL access
		lvglMutex = xSemaphoreCreateMutex();

		// Allocate pad screens and their ID/name strings dynamically
		padScreens = new PadScreen*[MAX_PADS];
		padIds = new char*[MAX_PADS];
		padNames = new char*[MAX_PADS];
		lruCache = new uint8_t[SCREEN_HISTORY_MAX];

		for (uint8_t i = 0; i < MAX_PADS; i++) {
				padScreens[i] = new PadScreen(i, this);

				padIds[i] = new char[8];  // "pad_" + up to 2 digits + null
				snprintf(padIds[i], 8, "pad_%u", i);

				padNames[i] = new char[8]; // "Pad " + up to 2 digits + null
				snprintf(padNames[i], 8, "Pad %u", i + 1);
		}
		
		// Initialize screen registry (exclude splash - it's boot-specific)
		availableScreens[0] = {"info", "Info Screen", &infoScreen};
		availableScreens[1] = {"test", "Display Test", &testScreen};
		availableScreens[2] = {"fps", "FPS Benchmark", &fpsScreen};
		screenCount = 3;
		#if HAS_TOUCH && LV_USE_CANVAS
		availableScreens[screenCount++] = {"touch_test", "Touch Test", &touchTestScreen};
		#endif

		// Register pad screens
		for (uint8_t i = 0; i < MAX_PADS && screenCount < MAX_SCREENS; i++) {
				availableScreens[screenCount++] = {padIds[i], padNames[i], padScreens[i]};
		}
}

DisplayManager::~DisplayManager() {
		// Block producers, then leave the final pending completion and cleanup to
		// the LVGL consumer before tearing down the objects it can access.
		displayJobSlot().beginShutdown();
		lvglStopRequested = true;
		wakeRenderTask();
		if (!lvglTaskHandle) {
			device_dialog_close();
			lvglTaskStopped = true;
		}
		while (!displayJobSlot().shutdown() || !lvglTaskStopped) {
			vTaskDelay(pdMS_TO_TICKS(1));
		}

		// Stop present task first (depends on driver, must be deleted before LVGL task)
		if (presentTaskHandle) {
				if (driver->coherentFrames()) {
						presentStopRequested = true;
						driver->stopPresentation();
						xSemaphoreGive(presentSem);
						while (!presentTaskStopped) vTaskDelay(pdMS_TO_TICKS(1));
				}
				vTaskDelete(presentTaskHandle);
				presentTaskHandle = nullptr;
		}
		if (presentSem) {
				vSemaphoreDelete(presentSem);
				presentSem = nullptr;
		}
		
		// Stop rendering task
		if (lvglTaskHandle) {
				vTaskDelete(lvglTaskHandle);
				lvglTaskHandle = nullptr;
		}
		if (currentScreen) {
				currentScreen->hide();
		}
#if HAS_IMAGE_LIBRARY
		pad_background_release();
#endif
		
		infoScreen.destroy();
		wifiSetupScreen.destroy();
		splashScreen.destroy();
		testScreen.destroy();
		fpsScreen.destroy();
		#if HAS_TOUCH && LV_USE_CANVAS
		touchTestScreen.destroy();
		#endif
		for (uint8_t i = 0; i < MAX_PADS; i++) {
				padScreens[i]->destroy();
				delete padScreens[i];
				delete[] padIds[i];
				delete[] padNames[i];
		}
		delete[] padScreens;
		delete[] padIds;
		delete[] padNames;
		delete[] lruCache;
		
		// Delete display driver
		if (driver) {
				delete driver;
				driver = nullptr;
		}
		
		// Delete mutex
		if (lvglMutex) {
				vSemaphoreDelete(lvglMutex);
				lvglMutex = nullptr;
		}
		
		// Free LVGL buffers
		if (buf) {
				heap_caps_free(buf);
				buf = nullptr;
		}
		if (buf2) {
				heap_caps_free(buf2);
				buf2 = nullptr;
		}
}

DeferredDispatchSlot<DISPLAY_TASK_DISPATCH_CTX_BYTES>& DisplayManager::displayJobSlot() {
		return g_display_job;
}

bool DisplayManager::requestFullRefresh() {
		if (!driver || !driver->isAvailable()) return false;
		if (!driver->requestFullRefresh()) return false;
		if (presentSem) xSemaphoreGive(presentSem);
		return true;
}

// ============================================================================
// LRU Pad Cache
// ============================================================================
// Tracks which pad screens have their heavy arrays allocated.
// When a pad is shown, it's promoted to the front of the cache.
// When the cache exceeds SCREEN_HISTORY_MAX entries, the oldest pad is evicted.

void DisplayManager::lruPromote(uint8_t padIndex) {
		// Check if already in cache — remove it so we can re-insert at front
		for (uint8_t i = 0; i < lruCount; i++) {
				if (lruCache[i] == padIndex) {
						// Shift remaining entries down
						memmove(&lruCache[i], &lruCache[i + 1], (lruCount - i - 1) * sizeof(uint8_t));
						lruCount--;
						break;
				}
		}
		// Evict oldest if at capacity
		lruEvictIfNeeded();
		// Shift everything right and insert at front
		if (lruCount > 0) {
				memmove(&lruCache[1], &lruCache[0], lruCount * sizeof(uint8_t));
		}
		lruCache[0] = padIndex;
		lruCount++;
}

void DisplayManager::lruEvictIfNeeded() {
		while (lruCount >= SCREEN_HISTORY_MAX && lruCount > 0) {
				uint8_t victim = lruCache[lruCount - 1];
				LOGT("Display", "LRU evicting pad %u", victim);
				padScreens[victim]->evict();
				lruCount--;
		}
}

const char* DisplayManager::getScreenIdForInstance(const Screen* screen) const {
		if (!screen) return nullptr;

		// Splash is boot-specific and intentionally not part of availableScreens.
		if (screen == &splashScreen) {
				return "splash";
		}

		// Registered runtime screens.
		for (size_t i = 0; i < screenCount; i++) {
				if (availableScreens[i].instance == screen) {
						return availableScreens[i].id;
				}
		}

		return nullptr;
}

bool DisplayManager::isInLvglTask() const {
		if (!lvglTaskHandle) return false;
		return xTaskGetCurrentTaskHandle() == lvglTaskHandle;
}

void DisplayManager::lockIfNeeded(bool& didLock) {
		if (isInLvglTask() || (lvglMutex &&
				xSemaphoreGetMutexHolder(lvglMutex) == xTaskGetCurrentTaskHandle())) {
				didLock = false;
				return;
		}
		lock();
		didLock = true;
}

void DisplayManager::unlockIfNeeded(bool didLock) {
		if (didLock) {
				unlock();
		}
}

void DisplayManager::lock() {
		if (lvglMutex) {
				device_telemetry_mark_display_lock_wait();
				xSemaphoreTake(lvglMutex, portMAX_DELAY);
				device_telemetry_mark_display_lock_acquired(isInLvglTask());
		}
}

void DisplayManager::unlock() {
		if (lvglMutex) {
				device_telemetry_mark_display_lock_released();
				xSemaphoreGive(lvglMutex);
		}
}

bool DisplayManager::tryLock(uint32_t timeoutMs) {
		if (!lvglMutex) return false;
		return xSemaphoreTake(lvglMutex, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void DisplayManager::initHardware() {
		LOGT("Display", "Init start");
		
		// Initialize display driver
		const uint8_t rotation = (DISPLAY_ROTATION + config->display_rotation) & 3;
		#if DISPLAY_DRIVER != DISPLAY_DRIVER_TFT_ESPI
		driver->setRotation(rotation);
		#endif
		driver->init();
		driver->setRotation(rotation);
		
		// Apply saved brightness from config (or default to 100%)
		#if HAS_BACKLIGHT
		uint8_t brightness = config ? config->backlight_brightness : 100;
		if (brightness > 100) brightness = 100;
		driver->setBacklightBrightness(brightness);
		LOGT("Display", "Backlight: %d%%", brightness);
		#else
		// Turn on backlight (on/off only)
		driver->setBacklight(true);
		LOGT("Display", "Backlight: ON");
		#endif
		
		LOGT("Display", "Resolution: %dx%d", DISPLAY_WIDTH, DISPLAY_HEIGHT);
		LOGT("Display", "Rotation: %d", rotation);
		
		// Apply display-specific settings (inversion, gamma, etc.)
		driver->applyDisplayFixes();
		
		LOGT("Display", "Init complete");
}

void DisplayManager::initLVGL() {
		LOGT("Display", "LVGL v9 init start");
		
		lv_init();

		// Register tick callback (replaces v8 LV_TICK_CUSTOM macro)
		lv_tick_set_cb([]() -> uint32_t { return (uint32_t)millis(); });
		
		// Create display object (v9 API: resolution set at creation)
		display = lv_display_create(driver->width(), driver->height());
		if (!display) {
				LOGE("Display", "Failed to create lv_display");
				return;
		}
		
		// Set flush callback and user data
		lv_display_set_flush_cb(display, DisplayManager::flushCallback);
		lv_display_set_user_data(display, this);
#if HAS_DISPLAY_DIAGNOSTICS
		lv_display_add_event_cb(display, DisplayManager::displayEventCallback, LV_EVENT_ALL, this);
#else
		if (driver->coherentFrames())
				lv_display_add_event_cb(display, DisplayManager::displayEventCallback, LV_EVENT_ALL, this);
#endif
		
		if (!driver->configureDrawBuffers(display)) {
		// Allocate LVGL draw buffer(s).
		// v9 uses raw byte buffers; size = pixels × bytes_per_pixel (2 for RGB565).
		// Buffers must be aligned to LV_DRAW_BUF_ALIGN (64 bytes on P4) for PPA DMA.
		const size_t buf_size_bytes = LVGL_BUFFER_SIZE * sizeof(uint16_t);
		const size_t buf_align = LV_DRAW_BUF_ALIGN;
		
		if (LVGL_BUFFER_PREFER_INTERNAL) {
				buf = (uint8_t*)heap_caps_aligned_alloc(buf_align, buf_size_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
				if (!buf) {
						LOGW("Display", "Internal RAM alloc failed, trying PSRAM...");
						buf = (uint8_t*)heap_caps_aligned_alloc(buf_align, buf_size_bytes, MALLOC_CAP_SPIRAM);
				}
		} else {
				buf = (uint8_t*)heap_caps_aligned_alloc(buf_align, buf_size_bytes, MALLOC_CAP_SPIRAM);
#if !LVGL_BUFFER_PSRAM_ONLY
				if (!buf) {
						LOGW("Display", "PSRAM alloc failed, trying internal RAM...");
						buf = (uint8_t*)heap_caps_aligned_alloc(buf_align, buf_size_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
				}
#endif
		}
		if (!buf) {
				LOGE("Display", "Failed to allocate LVGL buffer");
				return;
		}
		LOGT("Display", "Buffer allocated: %d bytes (%d pixels, align=%d)", buf_size_bytes, LVGL_BUFFER_SIZE, buf_align);
		
		// Allocate second buffer for double-buffering if configured
		buf2 = NULL;
		#if defined(LVGL_DRAW_BUF_COUNT) && LVGL_DRAW_BUF_COUNT == 2
		if (LVGL_BUFFER_PREFER_INTERNAL) {
				buf2 = (uint8_t*)heap_caps_aligned_alloc(buf_align, buf_size_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
		} else {
				buf2 = (uint8_t*)heap_caps_aligned_alloc(buf_align, buf_size_bytes, MALLOC_CAP_SPIRAM);
		}
		if (buf2) {
				LOGT("Display", "Second buffer allocated for double-buffering: %d bytes", buf_size_bytes);
		} else {
				LOGW("Display", "Failed to allocate second buffer - using single-buffering");
		}
		#endif
		
		// Set buffers on display (v9 API)
		lv_display_set_buffers(display, buf, buf2, buf_size_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
		LOGT("Display", "Buffer: %d pixels (%d lines), %s",
				 LVGL_BUFFER_SIZE, LVGL_BUFFER_SIZE / driver->width(),
				 buf2 ? "double-buffered" : "single-buffered");
		}
		
		// Let driver set up hardware-specific LVGL configuration
		driver->configureLVGL(display, (DISPLAY_ROTATION + config->display_rotation) & 3);
		
		// Initialize the board-selected default theme with custom primary color.
		// v9: lv_theme_default_init takes lv_display_t* (not NULL)
		lv_theme_t* theme = lv_theme_default_init(
				display,                        // Display
				lv_color_hex(0x3399FF),        // Primary color (light blue)
				lv_color_hex(0x303030),        // Secondary color (dark gray)
				LVGL_THEME_DARK_MODE,           // Dark mode
				LV_FONT_DEFAULT                // Default font
		);
		lv_display_set_theme(display, theme);
		LOGT("Display", "Theme: Default %s mode initialized", LVGL_THEME_DARK_MODE ? "dark" : "light");
		
		// Override LVGL refresh period if board specifies a custom value.
		#ifdef LVGL_REFR_PERIOD_MS
		lv_timer_set_period(lv_display_get_refr_timer(display), LVGL_REFR_PERIOD_MS);
		LOGT("Display", "Refresh period: %d ms", LVGL_REFR_PERIOD_MS);
		#endif
		
		LOGT("Display", "LVGL v9 init complete");
}

void DisplayManager::initTypography(const char* font_name, uint16_t base_size) {
		lock();
		device_typography_init(font_name, base_size);
		lv_theme_t* theme = lv_theme_default_init(display, lv_color_hex(0x3399FF),
			lv_color_hex(0x303030), LVGL_THEME_DARK_MODE, pad_typography_font(LV_FONT_DEFAULT));
		lv_display_set_theme(display, theme);
		infoScreen.create();
		testScreen.create();
		fpsScreen.create();
		#if HAS_TOUCH && LV_USE_CANVAS
		touchTestScreen.create();
		#endif
		unlock();
}

void DisplayManager::init() {
		// Initialize hardware (TFT + gamma fix)
		initHardware();
		
		// Initialize LVGL
		initLVGL();
		
		LOGT("Display", "Manager init start");

#if HAS_DISPLAY
		data_stream_init();
#endif
		
		// Create all screens
#if HAS_DISPLAY
		const uint32_t boot_text = config &&
				config->boot_appearance_text_color != CONFIG_BOOT_COLOR_INHERIT
				? config->boot_appearance_text_color : BOOT_APPEARANCE_DEFAULT_TEXT_RGB;
		const uint32_t boot_background = config &&
				config->boot_appearance_background_color != CONFIG_BOOT_COLOR_INHERIT
				? config->boot_appearance_background_color : BOOT_APPEARANCE_DEFAULT_BACKGROUND_RGB;
		bool custom_logo_selected = false;
#if HAS_BOOT_LOGO
		custom_logo_selected = config &&
				config->boot_logo_slot != CONFIG_BOOT_LOGO_SLOT_NONE;
#endif
		const uint8_t boot_font_size =
				config ? config->boot_appearance_font_size : BOOT_APPEARANCE_DEFAULT_FONT_SIZE;
		splashScreen.setAppearance(boot_font_size, boot_text, boot_background, custom_logo_selected);
		wifiSetupScreen.setAppearance(boot_font_size, boot_text, boot_background);
		infoScreen.setAppearance(boot_font_size, boot_text, boot_background);
#endif
		splashScreen.create();
		wifiSetupScreen.create();
		for (uint8_t i = 0; i < MAX_PADS; i++) {
				padScreens[i]->create();
		}

		// Show splash immediately
		showSplash();
		
		// Create LVGL rendering task
		// Stack size: 16KB to accommodate image rendering (draw pipeline
		// for lv_image with RGB565 source needs ~10-12 KB with transforms).
		// On dual-core: pin to configured core (LVGL_TASK_CORE)
		// On single-core: runs on Core 0 (time-sliced with Arduino loop)
		// Stack location is selected per board. Classic ESP32 targets must keep
		// static task stacks in internal RAM.
		lvglTaskStopped = false;
		#if CONFIG_FREERTOS_UNICORE
		#if LVGL_TASK_USE_PSRAM_STACK && !(HAS_TTF_FONTS && !USE_SD_STORAGE)
		const bool lvglTaskCreated = rtos_create_task_psram_stack(
				lvglTask, "LVGL", kLvglStackBytes, this, LVGL_TASK_PRIORITY,
				&lvglTaskHandle, &lvglTaskAlloc);
		const char* lvglStackLocation = "PSRAM";
		#else
		const bool lvglTaskCreated = rtos_create_task_internal_stack(
				lvglTask, "LVGL", kLvglStackBytes, this, LVGL_TASK_PRIORITY,
				&lvglTaskHandle, &lvglTaskAlloc);
		const char* lvglStackLocation = "internal";
		#endif
		if (!lvglTaskCreated) {
				xTaskCreate(lvglTask, "LVGL", kLvglStackBytes, this, LVGL_TASK_PRIORITY, &lvglTaskHandle);
				LOGT("Display", "Rendering task created (single-core, internal stack)");
		} else {
				LOGT("Display", "Rendering task created (single-core, %s stack)", lvglStackLocation);
		}
		#else
		#if LVGL_TASK_USE_PSRAM_STACK && !(HAS_TTF_FONTS && !USE_SD_STORAGE)
		const bool lvglTaskCreated = rtos_create_task_psram_stack_pinned(
				lvglTask, "LVGL", kLvglStackBytes, this, LVGL_TASK_PRIORITY,
				&lvglTaskHandle, &lvglTaskAlloc, LVGL_TASK_CORE);
		const char* lvglStackLocation = "PSRAM";
		#else
		const bool lvglTaskCreated = rtos_create_task_internal_stack_pinned(
				lvglTask, "LVGL", kLvglStackBytes, this, LVGL_TASK_PRIORITY,
				&lvglTaskHandle, &lvglTaskAlloc, LVGL_TASK_CORE);
		const char* lvglStackLocation = "internal";
		#endif
		if (!lvglTaskCreated) {
				xTaskCreatePinnedToCore(lvglTask, "LVGL", kLvglStackBytes, this, LVGL_TASK_PRIORITY, &lvglTaskHandle, LVGL_TASK_CORE);
				LOGT("Display", "Rendering task created (Core %d, internal stack)", LVGL_TASK_CORE);
		} else {
				LOGT("Display", "Rendering task created (Core %d, %s stack)", LVGL_TASK_CORE, lvglStackLocation);
		}
		#endif
		
		// Create async present task for Buffered render mode.
		// Decouples the slow QSPI panel transfer from the LVGL timer/input loop,
		// allowing touch polling and animations to run at ~50 Hz instead of ~4 Hz.
		// On dual-core: pin to the OPPOSITE core from LVGL.  Both tasks are
		// priority 1, so sharing a core starves IDLE's WDT reset (the tasks
		// perfectly leapfrog and IDLE never runs).  Separate cores also give
		// true parallelism — the QSPI transfer runs while LVGL renders the
		// next frame.
		if (driver->renderMode() == DisplayDriver::RenderMode::Buffered) {
				presentSem = xSemaphoreCreateBinary();
				#if CONFIG_FREERTOS_UNICORE
				#if LVGL_TASK_USE_PSRAM_STACK
				const bool presentTaskCreated = rtos_create_task_psram_stack(
						presentTask, "Present", 4096, this, 1,
						&presentTaskHandle, &presentTaskAlloc);
				const char* presentStackLocation = "PSRAM";
				#else
				const bool presentTaskCreated = rtos_create_task_internal_stack(
						presentTask, "Present", 4096, this, 1,
						&presentTaskHandle, &presentTaskAlloc);
				const char* presentStackLocation = "internal";
				#endif
				if (!presentTaskCreated) {
						xTaskCreate(presentTask, "Present", 4096, this, 1, &presentTaskHandle);
						LOGT("Display", "Present task created (single-core, internal stack)");
				} else {
						LOGT("Display", "Present task created (single-core, %s stack)", presentStackLocation);
				}
				#else
				const BaseType_t presentCore = 1 - LVGL_TASK_CORE;
				#if LVGL_TASK_USE_PSRAM_STACK
				const bool presentTaskCreated = rtos_create_task_psram_stack_pinned(
						presentTask, "Present", 4096, this, 1,
						&presentTaskHandle, &presentTaskAlloc, presentCore);
				const char* presentStackLocation = "PSRAM";
				#else
				const bool presentTaskCreated = rtos_create_task_internal_stack_pinned(
						presentTask, "Present", 4096, this, 1,
						&presentTaskHandle, &presentTaskAlloc, presentCore);
				const char* presentStackLocation = "internal";
				#endif
				if (!presentTaskCreated) {
						xTaskCreatePinnedToCore(presentTask, "Present", 4096, this, 1, &presentTaskHandle, presentCore);
						LOGT("Display", "Present task created (Core %d, internal stack)", presentCore);
				} else {
						LOGT("Display", "Present task created (Core %d, %s stack)", presentCore, presentStackLocation);
				}
				#endif
		}
		
		LOGI("Display", "Manager init complete");
}

int DisplayManager::getActiveWidth() const {
		if (display) return lv_display_get_horizontal_resolution(display);
		return driver ? driver->width() : 0;
}

int DisplayManager::getActiveHeight() const {
		if (display) return lv_display_get_vertical_resolution(display);
		return driver ? driver->height() : 0;
}

#endif // HAS_DISPLAY
