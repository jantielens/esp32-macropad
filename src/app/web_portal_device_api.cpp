#include <Arduino.h>

#include "web_portal_device_api.h"
#include "web_portal_auth.h"
#include "web_portal_state.h"
#include "reboot_service.h"
#include "main_loop_bridge.h"
#include "portal_idle.h"

#include "board_config.h"
#include "ha_live.h"
#if HAS_HA_HISTORY
#include "ha_stats.h"
#endif
#if HAS_IMAGE_FETCH
#include "image_fetch.h"
#endif
#if HAS_IMAGE_LIBRARY
#include "local_image_loader.h"
#endif
#if HAS_AUDIO
#include "audio.h"
#endif
#if HAS_TTF_FONTS
#include "font_store.h"
#endif
#include "binding_schema.h"
#include "config_manager.h"
#include "device_telemetry.h"
#include <repo_slug_config.h>
#include "log_manager.h"
#include "psram_json_allocator.h"
#include <project_branding.h>
#include "class_branding.h"
#include "web_portal_json.h"
#if HEALTH_HISTORY_ENABLED
#include "health_history.h"
#endif
#include "version.h"
#include "touch_manager.h"
#if HAS_DISPLAY && HAS_PSRAM
#include "list_source.h"
#endif

#include <ArduinoJson.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

extern DeviceConfig device_config;
extern TaskHandle_t loopTaskHandle;

#if HAS_HOME_ASSISTANT && HAS_DISPLAY
void handleGetHaLive(AsyncWebServerRequest* request) {
    if (!portal_auth_gate(request)) return;
    HaLiveStatus status{};
    ha_live_status(status);
    BasicJsonDocument<PsramJsonAllocator> doc(1024);
    doc["enabled"] = true;
    doc["configured"] = status.configured;
    doc["connected"] = status.connected;
    doc["state"] = status.state;
    doc["entity_count"] = status.entity_count;
    doc["last_error"] = status.last_error;
    doc["messages"] = status.messages;
    doc["reconnects"] = status.reconnects;
    if (doc.overflowed()) {
        LOGE("HALive", "Status JSON allocation failed");
        request->send(503, "application/json", "{\"error\":\"HA status allocation failed\"}");
        return;
    }
    String body;
    serializeJson(doc, body);
    request->send(200, "application/json", body);
}
#endif

#if HAS_DISPLAY
#include "display_manager.h"
#include "icon_store.h"
#include "pad_config.h"
#include "widgets/widget_registry.h"
#endif
#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM
#include "widgets/template_widget_metrics.h"
#endif

#if HAS_DISPLAY || HAS_BUTTON
#include "action_catalog.h"
#endif

template <typename TJson, typename TDestination>
static bool write_json_buffered(const TJson& json, TDestination& response) {
		const size_t size = measureJson(json);
		PsramJsonAllocator allocator;
		void* buffer = allocator.allocate(size);
		if (!buffer) return serializeJson(json, response) == size;
		const size_t written = serializeJson(json, static_cast<char*>(buffer), size);
		const bool ok = written == size &&
				response.write(static_cast<const uint8_t*>(buffer), written) == written;
		allocator.deallocate(buffer);
		return ok;
}

static void print_json_string(AsyncResponseStream *response, const char *value) {
		response->print('"');
		for (const char *cursor = value ? value : ""; *cursor; ++cursor) {
			const unsigned char character = static_cast<unsigned char>(*cursor);
			switch (character) {
				case '"': response->print("\\\""); break;
				case '\\': response->print("\\\\"); break;
				case '\b': response->print("\\b"); break;
				case '\f': response->print("\\f"); break;
				case '\n': response->print("\\n"); break;
				case '\r': response->print("\\r"); break;
				case '\t': response->print("\\t"); break;
				default:
					if (character < 0x20) {
						char escaped[7];
						snprintf(escaped, sizeof(escaped), "\\u%04x", character);
						response->print(escaped);
					} else {
						response->print(static_cast<char>(character));
					}
			}
		}
		response->print('"');
}


// GET /api/info - Get device information
void handleGetVersion(AsyncWebServerRequest *request) {
		WebPortalTiming timing;
		if (!portal_auth_gate(request)) return;
		timing.mark("auth");

		AsyncResponseStream *response = request->beginResponseStream("application/json");
		response->print("{\"version\":\"");
		response->print(FIRMWARE_VERSION);
		response->print("\",\"ap_active\":");
		response->print(web_portal_is_ap_mode_active() ? "true" : "false");
		response->print(",\"recovery_ap\":");
		response->print(web_portal_is_recovery_ap_active() ? "true" : "false");
		response->print(",\"build_date\":\"");
		response->print(BUILD_DATE);
		response->print("\",\"build_time\":\"");
		response->print(BUILD_TIME);
		response->print("\",\"chip_model\":\"");
		response->print(ESP.getChipModel());
		response->print("\",\"chip_revision\":");
		response->print(ESP.getChipRevision());
		response->print(",\"chip_cores\":");
		response->print(ESP.getChipCores());
		response->print(",\"cpu_freq\":");
		response->print(ESP.getCpuFreqMHz());
		response->print(",\"heap_size\":");
		response->print(ESP.getHeapSize());
		response->print(",\"flash_chip_size\":");
		response->print(ESP.getFlashChipSize());
		response->print(",\"psram_size\":");
		response->print(ESP.getPsramSize());
#if HAS_DISPLAY
		response->print(",\"icon_max_dimension\":");
		response->print(ICON_MAX_DIMENSION);
		response->print(",\"icon_max_png_size\":");
		response->print(ICON_MAX_PNG_SIZE);
		response->print(",\"icon_max_source_json_size\":");
		response->print(ICON_MAX_SOURCE_JSON_SIZE);
#endif
		response->print(",\"free_heap\":");
		response->print(ESP.getFreeHeap());
		response->print(",\"sketch_size\":");
		response->print(device_telemetry_sketch_size());
		response->print(",\"free_sketch_space\":");
		response->print(device_telemetry_free_sketch_space());
		timing.mark("system");
		response->print(",\"mac_address\":\"");
		response->print(WiFi.macAddress());
		response->print("\",\"device_name\":");
		print_json_string(response, device_config.device_name);
		response->print(",\"wifi_hostname\":\"");
		response->print(WiFi.getHostname());
		response->print("\",\"mdns_name\":\"");
		response->print(WiFi.getHostname());
		response->print(".local\",\"hostname\":\"");
		response->print(WiFi.getHostname());
		response->print("\",\"project_name\":\"");
		timing.mark("wifi");
		response->print(PROJECT_NAME);
		response->print("\",\"project_display_name\":\"");
		response->print(device_class_get_full_name());
		response->print("\",\"device_class\":\"");
		response->print(device_class_get_display_name());
		response->print("\",\"device_class_slug\":\"");
		response->print(device_class_get_slug());

		// Build metadata for GitHub Pages-based updates
		response->print("\",\"board_name\":\"");
		#ifdef BUILD_BOARD_NAME
				response->print(BUILD_BOARD_NAME);
		#else
				response->print("unknown");
		#endif

		// Close board_name string value
		response->print("\"");
		response->print(",\"ota_mode\":");
		response->print(reboot_is_ota_mode() ? "true" : "false");

		// Health widget client tuning (sparklines + polling cadence)
		response->print(",\"health_poll_interval_ms\":");
		response->print((unsigned long)HEALTH_POLL_INTERVAL_MS);
		response->print(",\"health_history_seconds\":");
		response->print((unsigned long)HEALTH_HISTORY_SECONDS);

		// Optional: Device-side history endpoint (/api/health/history)
		#if HEALTH_HISTORY_ENABLED
				const bool hist_available = health_history_available();
				const HealthHistoryParams hist_params = health_history_params();
				response->print(",\"health_history_available\":");
				response->print(hist_available ? "true" : "false");
				response->print(",\"health_history_period_ms\":");
				response->print((unsigned long)hist_params.period_ms);
				response->print(",\"health_history_samples\":");
				response->print((unsigned long)hist_params.samples);
		#else
				response->print(",\"health_history_available\":false");
				response->print(",\"health_history_period_ms\":0");
				response->print(",\"health_history_samples\":0");
		#endif

		response->print(",\"github_owner\":\"");
		response->print(REPO_OWNER);
		response->print("\",\"github_repo\":\"");
		response->print(REPO_NAME);
		response->print("\"");
		timing.mark("metadata");

		response->print(",\"has_backlight\":");
		response->print(HAS_BACKLIGHT ? "true" : "false");
		response->print(",\"display_blank_on_save\":");
		response->print(DISPLAY_BLANK_ON_SAVE ? "true" : "false");
		response->print(",\"has_audio\":");
		response->print(HAS_AUDIO ? "true" : "false");
		response->print(",\"has_audio_amplifier_mute\":");
#if HAS_AUDIO
		response->print(audio_has_amplifier_control() ? "true" : "false");
#else
		response->print("false");
#endif
		response->print(",\"has_sound_player\":");
		response->print(HAS_SOUND_PLAYER ? "true" : "false");
		response->print(",\"has_alarm\":");
		response->print(ALARM_ENABLED ? "true" : "false");
		response->print(",\"has_native_extensions\":");
		response->print(HAS_NATIVE_EXTENSIONS ? "true" : "false");
	response->print(",\"has_ttf_fonts\":");
#if HAS_TTF_FONTS
	response->print(font_store_available() ? "true" : "false");
#else
	response->print("false");
#endif
		response->print(",\"has_camera\":");
		response->print(HAS_CAMERA ? "true" : "false");
		response->print(",\"has_usb_hid\":");
		response->print(HAS_USB_HID ? "true" : "false");
		response->print(",\"has_ble_hid\":");
		response->print(HAS_BLE_HID ? "true" : "false");
		const uint8_t touch_contact_capacity = touch_manager_contact_capacity();
		response->print(",\"touch_contact_capacity\":");
		response->print(touch_contact_capacity);
		response->print(",\"has_controller_multitouch\":");
			response->print(touch_manager_controller_multitouch() ? "true" : "false");
		response->print(",\"has_image_fetch\":");
		response->print(HAS_IMAGE_FETCH ? "true" : "false");
		response->print(",\"has_image_library\":");
		response->print(HAS_IMAGE_LIBRARY ? "true" : "false");
		timing.mark("capabilities");

		// Action authoring catalog: only computed and sent when explicitly
		// requested, so the bare response used by reboot connection polling
		// (up to 40 requests) stays lightweight. Portal projection only —
		// no field docs, since the portal renders pickers, not raw JSON.
		#if HAS_DISPLAY || HAS_BUTTON
				if (request->hasParam("catalog")) {
						auto catalog_doc = make_psram_json_doc(6144);
						if (!catalog_doc || !catalog_doc->capacity()) {
								delete response;
								web_portal_send_json_error(request, 503, "Action catalog unavailable", &timing);
								return;
						}
						JsonArray actions = catalog_doc->to<JsonArray>();
						action_catalog_emit(actions);
						timing.mark("actions_build");
						if (catalog_doc->overflowed()) {
								delete response;
								web_portal_send_json_error(request, 503, "Action catalog unavailable", &timing);
								return;
						}
						response->print(",\"catalog\":");
						if (!write_json_buffered(actions, *response)) {
								delete response;
								web_portal_send_json_error(request, 503, "Action catalog unavailable", &timing);
								return;
						}
						timing.mark("actions_json");
				}
		#endif

		#if HAS_DISPLAY
				if (request->hasParam("catalog")) {
#if HAS_PSRAM
						auto list_doc = make_psram_json_doc(4096);
						if (!list_doc || !list_doc->capacity() || !list_source_count()) {
								delete response;
								web_portal_send_json_error(request, 503, "List source catalog unavailable", &timing);
								return;
						}
						JsonArray sources = list_doc->to<JsonArray>();
						list_source_emit_metadata(sources);
						response->print(",\"list_sources\":");
						if (list_doc->overflowed() || !write_json_buffered(sources, *response)) {
								delete response;
								web_portal_send_json_error(request, 503, "List source catalog unavailable", &timing);
								return;
						}
#endif
						auto widget_doc = make_psram_json_doc(4096);
						if (!widget_doc || !widget_doc->capacity()) {
								delete response;
								web_portal_send_json_error(request, 503, "Widget catalog unavailable", &timing);
								return;
						}
						response->print(",\"widget_catalog\":");
						JsonArray widgets = widget_doc->to<JsonArray>();
						widget_preview_catalog_emit(widgets);
						timing.mark("widgets_build");
						if (widget_doc->overflowed() || !write_json_buffered(widgets, *response)) {
								delete response;
								web_portal_send_json_error(request, 503, "Widget catalog unavailable", &timing);
								return;
						}
						timing.mark("widgets_json");
				}
				// Display screen information
				response->print(",\"has_display\":true");
				response->print(",\"has_touch\":");
				response->print(HAS_TOUCH ? "true" : "false");
				response->print(",\"max_pads\":");
				response->print(MAX_PADS);
				response->print(",\"configured_pads\":[");
				bool first_pad = true;
				for (uint8_t page = 0; page < MAX_PADS; ++page) {
						const PadConfig* config = pad_config_acquire(page);
						if (!config) continue;
						pad_config_release(config);
						if (!first_pad) response->print(',');
						response->print(page);
						first_pad = false;
				}
				response->print(']');
				response->print(",\"max_pad_buttons\":");
				response->print(MAX_PAD_BUTTONS);
				response->print(",\"max_grid_cols\":");
				response->print(MAX_GRID_COLS);
				response->print(",\"max_grid_rows\":");
				response->print(MAX_GRID_ROWS);

				// Display resolution (driver coordinate space for direct writes / image upload)
				int display_coord_width = DISPLAY_WIDTH;
				int display_coord_height = DISPLAY_HEIGHT;
				if (displayManager && displayManager->getDriver()) {
						display_coord_width = displayManager->getDriver()->width();
						display_coord_height = displayManager->getDriver()->height();
				}
				response->print(",\"display_coord_width\":");
				response->print(display_coord_width);
				response->print(",\"display_coord_height\":");
				response->print(display_coord_height);
				timing.mark("display");

				// Get available screens
				size_t screen_count = 0;
				const ScreenInfo* screens = display_manager_get_available_screens(&screen_count);

				response->print(",\"available_screens\":[");
				for (size_t i = 0; i < screen_count; i++) {
						if (i > 0) response->print(",");
						response->print("{\"id\":\"");
						response->print(screens[i].id);
						response->print("\",\"name\":\"");

						// For pad screens, use the immutable cached config.
						const char* sid = screens[i].id;
						bool emitted = false;
						if (strncmp(sid, "pad_", 4) == 0) {
								uint8_t pg = (uint8_t)atoi(sid + 4);
								const PadConfig* config = pad_config_acquire(pg);
								if (config && config->name && config->name[0]) {
										response->print(screens[i].display_name);
										response->print(": ");
										response->print(config->name);
										emitted = true;
								}
								pad_config_release(config);
						}
						if (!emitted) response->print(screens[i].display_name);

						response->print("\"}");
				}
				response->print("]");
				timing.mark("pad_names");

				// Get current screen
				const char* current_screen = display_manager_get_current_screen_id();
				response->print(",\"current_screen\":");
				if (current_screen) {
						response->print("\"");
						response->print(current_screen);
						response->print("\"");
				} else {
						response->print("null");
				}
		#else
				response->print(",\"has_display\":false");
				response->print(",\"has_touch\":false");
		#endif

		response->print("}");
		timing.mark("response_setup");
		timing.attach(response);
		request->send(response);
}

// GET /api/bindings - Live binding scheme metadata; ?docs=1 adds the user-facing reference.
void handleGetBindings(AsyncWebServerRequest *request) {
		WebPortalTiming timing;
		if (!portal_auth_gate(request)) return;
		timing.mark("auth");

		const bool include_docs = request->hasParam("docs");
		std::shared_ptr<BasicJsonDocument<PsramJsonAllocator>> doc = make_psram_json_doc(4096);
		if (!doc || doc->capacity() == 0) {
			request->send(503, "application/json", "{\"error\":\"binding schema unavailable\"}");
			return;
		}
		JsonArray schemes = (*doc)["schemes"].to<JsonArray>();
		binding_schema_emit(&schemes, include_docs);
		timing.mark("schema");
		web_portal_send_json_chunked(request, doc, 200, &timing);
}

static bool fill_requested_task_stack(AsyncWebServerRequest* request, JsonDocument& doc) {
		const bool named_task = request->hasParam("task");
		const bool legacy_query = request->hasParam("async_tcp_stack") &&
				request->getParam("async_tcp_stack")->value() == "1";
		if (!named_task && !legacy_query) return true;

		const String task = named_task ? request->getParam("task")->value() : String("async_tcp");
		const char* task_name = nullptr;
		uint32_t minimum_free_bytes = 0;
		uint32_t configured_bytes = 0;
		if (task == "async_tcp") {
				task_name = pcTaskGetName(nullptr);
				minimum_free_bytes = uxTaskGetStackHighWaterMark(nullptr);
				#ifdef CONFIG_ASYNC_TCP_STACK_SIZE
				configured_bytes = CONFIG_ASYNC_TCP_STACK_SIZE;
				#endif
		} else if (task == "audio") {
				#if HAS_AUDIO
				if (!audio_get_stack_watermark(&minimum_free_bytes)) {
						request->send(503, "application/json", "{\"error\":\"audio task unavailable\"}");
						return false;
				}
				task_name = "audio";
				configured_bytes = AUDIO_TASK_STACK_SIZE;
				#else
				request->send(503, "application/json", "{\"error\":\"audio task unavailable\"}");
				return false;
				#endif
		} else if (task == "img_local") {
				#if HAS_IMAGE_LIBRARY
				if (!local_image_loader_get_stack_watermark(&minimum_free_bytes, &configured_bytes)) {
						request->send(503, "application/json", "{\"error\":\"local image task unavailable\"}");
						return false;
				}
				task_name = "img_local";
				#else
				request->send(503, "application/json", "{\"error\":\"local image task unavailable\"}");
				return false;
				#endif
		} else if (task == "img_fetch") {
				#if HAS_IMAGE_FETCH
				if (!image_fetch_get_stack_watermark(&minimum_free_bytes, &configured_bytes)) {
						request->send(503, "application/json", "{\"error\":\"image fetch task unavailable\"}");
						return false;
				}
				task_name = "img_fetch";
				#else
				request->send(503, "application/json", "{\"error\":\"image fetch task unavailable\"}");
				return false;
				#endif
		} else if (task == "ha_stats") {
				#if HAS_HA_HISTORY
				if (!ha_stats_get_stack_watermark(&minimum_free_bytes, &configured_bytes)) {
						request->send(503, "application/json", "{\"error\":\"HA statistics task unavailable\"}");
						return false;
				}
				task_name = "ha_stats";
				#else
				request->send(503, "application/json", "{\"error\":\"HA statistics task unavailable\"}");
				return false;
				#endif
		} else if (task == "LVGL") {
				#if HAS_DISPLAY
				if (!display_manager_get_stack_watermark(&minimum_free_bytes, &configured_bytes)) {
						request->send(503, "application/json", "{\"error\":\"LVGL task unavailable or busy\"}");
						return false;
				}
				task_name = "LVGL";
				#else
				request->send(503, "application/json", "{\"error\":\"LVGL task unavailable\"}");
				return false;
				#endif
		} else if (task == "loopTask") {
				if (!loopTaskHandle) {
						request->send(503, "application/json", "{\"error\":\"loop task unavailable\"}");
						return false;
				}
				task_name = "loopTask";
				minimum_free_bytes = uxTaskGetStackHighWaterMark(loopTaskHandle);
				configured_bytes = getArduinoLoopTaskStackSize();
		} else {
				request->send(task.length() == 0 ? 400 : 404, "application/json",
						"{\"error\":\"supported tasks: audio, async_tcp, img_local, img_fetch, ha_stats, LVGL, loopTask\"}");
				return false;
		}

		JsonObject stack = doc[named_task ? "task_stack" : "async_tcp_stack"].to<JsonObject>();
		stack["task"] = task_name;
		stack["minimum_free_bytes"] = minimum_free_bytes;
		if (configured_bytes) stack["configured_bytes"] = configured_bytes;
		return true;
}

// GET /api/health - Get device health statistics
void handleGetHealth(AsyncWebServerRequest *request) {
		WebPortalTiming timing;
		if (!portal_auth_gate(request)) return;
		timing.mark("auth");

		std::shared_ptr<BasicJsonDocument<PsramJsonAllocator>> doc = make_psram_json_doc(4096);
		if (doc && doc->capacity() > 0) {
				device_telemetry_fill_api(*doc);
#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM
				TemplateWidgetMetrics template_metrics;
				if (template_widget_metrics_snapshot(&template_metrics)) {
						JsonObject renderer = (*doc)["template_renderer"].to<JsonObject>();
						renderer["template_id"] = template_metrics.template_id;
						renderer["update_us"] = template_metrics.update_us;
						renderer["layout_us"] = template_metrics.layout_us;
						renderer["peak_update_us"] = template_metrics.peak_update_us;
						renderer["peak_layout_us"] = template_metrics.peak_layout_us;
						renderer["expanded_nodes"] = template_metrics.expanded_nodes;
						renderer["expanded_objects"] = template_metrics.expanded_objects;
						renderer["expanded_items"] = template_metrics.expanded_items;
						renderer["repeat_depth"] = template_metrics.repeat_depth;
						renderer["peak_expanded_nodes"] = template_metrics.peak_expanded_nodes;
						renderer["peak_expanded_objects"] = template_metrics.peak_expanded_objects;
						renderer["peak_expanded_items"] = template_metrics.peak_expanded_items;
						renderer["peak_repeat_depth"] = template_metrics.peak_repeat_depth;
						renderer["source_ready"] = template_metrics.source_ready;
						renderer["source_loading"] = template_metrics.source_loading;
						renderer["source_errors"] = template_metrics.source_errors;
						renderer["error_count"] = template_metrics.error_count;
						renderer["error_template_id"] = template_metrics.error_template_id[0] ?
								template_metrics.error_template_id : nullptr;
						renderer["property_path"] = template_metrics.property_path[0] ?
								template_metrics.property_path : nullptr;
						renderer["binding"] = template_metrics.binding[0] ?
								template_metrics.binding : nullptr;
						renderer["free_psram_bytes"] = template_metrics.free_psram_bytes;
						renderer["min_psram_bytes"] = template_metrics.min_psram_bytes;
						renderer["free_internal_bytes"] = template_metrics.free_internal_bytes;
						renderer["min_internal_bytes"] = template_metrics.min_internal_bytes;
						renderer["last_error"] = template_metrics.last_error[0] ?
								template_metrics.last_error : nullptr;
						renderer["node_path"] = template_metrics.node_path[0] ?
								template_metrics.node_path : nullptr;
						renderer["item_path"] = template_metrics.item_path[0] ?
								template_metrics.item_path : nullptr;
				}
#endif
				if (!fill_requested_task_stack(request, *doc)) return;
				if (doc->overflowed()) {
						LOGE("Portal", "/api/health JSON overflow");
				}
		}

		timing.mark("telemetry");
		web_portal_send_json_chunked(request, doc, 200, &timing);
}

// GET /api/health/history - Get device-side health history for sparklines
void handleGetHealthHistory(AsyncWebServerRequest *request) {
		WebPortalTiming timing;
		if (!portal_auth_gate(request)) return;
		timing.mark("auth");

		#if !HEALTH_HISTORY_ENABLED
				request->send(404, "application/json", "{\"available\":false}");
		#else

		if (!health_history_available()) {
				request->send(404, "application/json", "{\"available\":false}");
				return;
		}

		const HealthHistoryParams params = health_history_params();
		const size_t count = health_history_count();
		const size_t capacity = health_history_capacity();
		timing.mark("history_snapshot");

		AsyncResponseStream *response = request->beginResponseStream("application/json");
		response->addHeader("Cache-Control", "no-store");

		response->print("{\"available\":true");
		response->print(",\"period_ms\":");
		response->print((unsigned long)params.period_ms);
		response->print(",\"seconds\":");
		response->print((unsigned long)params.seconds);
		response->print(",\"samples\":");
		response->print((unsigned long)params.samples);
		response->print(",\"count\":");
		response->print((unsigned long)count);
		response->print(",\"capacity\":");
		response->print((unsigned long)capacity);

		// Helper macro to print a uint32 array field with minimal overhead.
#define PRINT_U32_ARRAY_FIELD(field_name, expr_u32) \
		do { \
				response->print(",\""); \
				response->print(field_name); \
				response->print("\":["); \
				for (size_t i = 0; i < count; i++) { \
						if (i > 0) response->print(","); \
						HealthHistorySample s = {}; \
						if (health_history_get_sample(i, &s)) { \
								response->print((unsigned long)(expr_u32)); \
						} else { \
								response->print("0"); \
						} \
				} \
				response->print("]"); \
		} while (0)

		// cpu_usage is int16 and may be -1 (unknown).
		response->print(",\"cpu_usage\":[");
		for (size_t i = 0; i < count; i++) {
				if (i > 0) response->print(",");
				HealthHistorySample s = {};
				if (health_history_get_sample(i, &s)) {
						if (s.cpu_usage < 0) {
								response->print("null");
						} else {
								response->print((int)s.cpu_usage);
						}
				} else {
						response->print("null");
				}
		}
		response->print("]");

		PRINT_U32_ARRAY_FIELD("uptime_ms", s.uptime_ms);

		PRINT_U32_ARRAY_FIELD("heap_internal_free", s.heap_internal_free);
		PRINT_U32_ARRAY_FIELD("heap_internal_free_min_window", s.heap_internal_free_min_window);
		PRINT_U32_ARRAY_FIELD("heap_internal_free_max_window", s.heap_internal_free_max_window);

		PRINT_U32_ARRAY_FIELD("psram_free", s.psram_free);
		PRINT_U32_ARRAY_FIELD("psram_free_min_window", s.psram_free_min_window);
		PRINT_U32_ARRAY_FIELD("psram_free_max_window", s.psram_free_max_window);

#undef PRINT_U32_ARRAY_FIELD

		response->print("}");
		timing.mark("history_json");
		timing.attach(response);
		request->send(response);

		#endif // HEALTH_HISTORY_ENABLED
}

// POST /api/reboot - Reboot device without saving
void handleReboot(AsyncWebServerRequest *request) {
		if (!portal_auth_gate(request)) return;

		LOGI("API", "POST /api/reboot");
		request->send(200, "application/json", "{\"success\":true,\"message\":\"Rebooting device...\"}");

		reboot_request(100);
}

void handleRebootOtaMode(AsyncWebServerRequest *request) {
		if (!portal_auth_gate(request)) return;
		if (!reboot_request_ota_mode(500)) {
				request->send(409, "application/json", "{\"success\":false,\"message\":\"Update, configuration write, or network transition in progress\"}");
				return;
		}
		request->send(200, "application/json", "{\"success\":true,\"message\":\"Rebooting into OTA mode\"}");
}

static void request_sleep_on_main_loop(const void* context, bool* ok, char*, size_t) {
		const uint32_t seconds = *static_cast<const uint32_t*>(context);
		*ok = portal_idle_request_sleep(seconds, 500);
}

void handleSleep(AsyncWebServerRequest *request) {
		if (!portal_auth_gate(request)) return;
		if (!request->hasParam("seconds")) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Sleep duration is required (1-65535 seconds)\"}");
				return;
		}
		const String value = request->getParam("seconds")->value();
		const char* text = value.c_str();
		if (!*text || strspn(text, "0123456789") != value.length()) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Sleep duration must be an integer from 1 to 65535 seconds\"}");
				return;
		}
		const unsigned long parsed = strtoul(text, nullptr, 10);
		if (parsed < 1 || parsed > 65535) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Sleep duration must be an integer from 1 to 65535 seconds\"}");
				return;
		}
		const uint32_t seconds = static_cast<uint32_t>(parsed);
		bool ok = false;
		const LoopBridgeResult dispatched = loop_bridge_dispatch(
				request_sleep_on_main_loop, &seconds, sizeof(seconds), 2000, &ok, nullptr, 0);
		if (dispatched != LOOP_BRIDGE_OK) {
				LOGW("API", "Sleep request dispatch failed (%d)", static_cast<int>(dispatched));
				request->send(503, "application/json", "{\"success\":false,\"message\":\"Device busy; sleep was not confirmed\"}");
				return;
		}
		if (!ok) {
				request->send(409, "application/json", "{\"success\":false,\"message\":\"Update, configuration upload, or network transition in progress\"}");
				return;
		}
		LOGI("API", "Deep sleep requested for %us", static_cast<unsigned>(seconds));
		request->send(200, "application/json", "{\"success\":true,\"message\":\"Entering deep sleep\"}");
}
