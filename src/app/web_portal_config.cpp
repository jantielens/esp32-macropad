#include "web_portal_config.h"

#include "web_portal_auth.h"
#include "web_portal_state.h"
#include "portal_idle.h"
#include "ota_activity.h"
#include "reboot_service.h"
#if HAS_VOICE_NOTES
#include "voice_notes.h"
#include "voice_notes_processing.h"
#include <esp_heap_caps.h>
#include <memory>
#include <new>
#include <utility>
#endif

#include "board_config.h"
#if HAS_AUTO_SHUTDOWN
#include "auto_shutdown.h"
#endif
#if HAS_TTF_FONTS
#include "font_store.h"
#endif
#include "config_manager.h"
#include "power_config.h"
#include "bthome_event_json.h"
#include "bthome_events.h"
#include "ble_backend.h"
#include "wifi_manager.h"
#include "time_service.h"
#include "keyboard_hid.h"
#include "device_class.h"
#if HAS_DISPLAY
#include "dialog_appearance.h"
#endif
#include "device_telemetry.h"
#include "log_manager.h"
#include "psram_json_allocator.h"
#include "json_key_validation.h"
#include "web_portal_json.h"
#include "web_mcp.h"
#include "ha_live.h"
#include "ha_assist.h"
#if HAS_HA_NATIVE_API
#include "ha_native.h"
#include "ha_native_proto.h"
#endif
#if HAS_HA_ASSIST_SATELLITE
#include "ha_satellite.h"
#endif
#if HAS_EXTERNAL_DATA
#include "external_data.h"
#include "pad_config.h"
#include <memory>
#include <new>
#endif
#if HAS_HA_HISTORY
#include "ha_stats.h"
#endif

#if HAS_DISPLAY
#include "display_manager.h"
#include "screen_saver_manager.h"
#endif

#if HAS_AUDIO
#include "audio.h"
#endif
#if HAS_AUDIO_INPUT
#include "audio_input.h"
#include "microphone_config_json.h"
#endif

#include <ArduinoJson.h>
#include <WiFi.h>
#include <strings.h>

#include <esp_heap_caps.h>
#include <errno.h>
#include <memory>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Parse a bool value from a JSON field that may arrive as string ("true"/"1"/"on") or native bool.
static bool parseBoolField(const JsonDocument &doc, const char* key) {
		if (doc[key].is<const char*>()) {
				const char* v = doc[key];
				return (v && (strcmp(v, "1") == 0 || strcasecmp(v, "true") == 0 || strcasecmp(v, "on") == 0));
		}
		return (bool)(doc[key] | false);
}

// Parse an unsigned integer that may arrive as string or numeric JSON.
static uint32_t parseUintField(const JsonVariantConst& field, uint32_t default_value) {
		if (field.is<const char*>()) {
				const char* v = field.as<const char*>();
				return v ? (uint32_t)strtoul(v, nullptr, 10) : default_value;
		}
		return (uint32_t)(field | default_value);
}

static bool parseStrictUintField(const JsonVariantConst& field, uint32_t* value) {
		if (!value) return false;
		if (field.is<uint32_t>()) {
				*value = field.as<uint32_t>();
				return true;
		}
		if (!field.is<const char*>()) return false;
		const char* text = field.as<const char*>();
		if (!text || !*text || strspn(text, "0123456789") != strlen(text)) return false;
		char* end = nullptr;
		errno = 0;
		const unsigned long long parsed = strtoull(text, &end, 10);
		if (errno == ERANGE || !end || *end || parsed > UINT32_MAX) return false;
		*value = static_cast<uint32_t>(parsed);
		return true;
}

static bool valid_boot_font_size(uint32_t size) {
		return size == 0 || size == 12 || size == 14 || size == 18 ||
				size == 24 || size == 32 || size == 36;
}

static bool parse_boot_color(const JsonVariantConst& field, uint32_t* value) {
		if (!value) return false;
		if (field.is<const char*>()) {
				const char* text = field.as<const char*>();
				if (text && strcmp(text, "default") == 0) {
						*value = CONFIG_BOOT_COLOR_INHERIT;
						return true;
				}
		}
		uint32_t parsed = 0;
		if (!parseStrictUintField(field, &parsed) ||
				(parsed != CONFIG_BOOT_COLOR_INHERIT && parsed > 0xFFFFFFUL)) return false;
		*value = parsed;
		return true;
}

static bool is_idle_pad_id(const char* id) {
	if (!id || strncmp(id, "pad_", 4) != 0 || !id[4]) return false;
	char* end = nullptr;
	const long index = strtol(id + 4, &end, 10);
	return end && !*end && index >= 0 && index < MAX_PADS;
}

// /api/config body accumulator (chunk-safe)
static portMUX_TYPE g_config_post_mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
		bool in_progress;
		uint32_t started_ms;
		size_t total;
		size_t received;
		uint8_t* buf;
} g_config_post = {false, 0, 0, 0, nullptr};

static void config_post_reset() {
		if (g_config_post.buf) {
				heap_caps_free(g_config_post.buf);
				g_config_post.buf = nullptr;
		}
		g_config_post.in_progress = false;
		g_config_post.total = 0;
		g_config_post.received = 0;
		g_config_post.started_ms = 0;
		portal_idle_set_config_upload_in_progress(false);
}

void web_portal_config_loop() {
		// Cleanup stuck /api/config uploads.
		const uint32_t now = millis();
		portENTER_CRITICAL(&g_config_post_mux);
		const bool stale = g_config_post.in_progress && g_config_post.started_ms && (now - g_config_post.started_ms > WEB_PORTAL_CONFIG_BODY_TIMEOUT_MS);
		if (stale) {
				config_post_reset();
		}
		portEXIT_CRITICAL(&g_config_post_mux);

		if (stale) {
				LOGW("Portal", "Config upload timed out (loop cleanup)");
		}
}

#if HAS_EXTERNAL_DATA
void handleGetExternalData(AsyncWebServerRequest *request) {
		if (!portal_auth_gate(request)) return;
		if (!request->hasParam("source")) {
				request->send(400, "application/json", "{\"error\":\"Source is required\"}");
				return;
		}
		const String source = request->getParam("source")->value();
		const String path = request->hasParam("path") ? request->getParam("path")->value() : ".";
		const String offset_text = request->hasParam("offset") ? request->getParam("offset")->value() : "0";
		char* end = nullptr;
		errno = 0;
		const unsigned long offset = strtoul(offset_text.c_str(), &end, 10);
		if (!external_data_valid_name(source.c_str(), source.length()) ||
				strlen(path.c_str()) != path.length() || path.length() >= CONFIG_JSON_PATH_MAX_LEN ||
				!offset_text.length() || strspn(offset_text.c_str(), "0123456789") != offset_text.length() ||
				errno || !end || *end || offset > 16384) {
				request->send(400, "application/json", "{\"error\":\"Invalid source, path or offset\"}");
				return;
		}
		auto doc = make_psram_json_doc(8192);
		if (!doc || !doc->capacity()) {
				web_portal_send_json_error(request, 503, "Out of memory");
				return;
		}
		switch (external_data_inspect(source.c_str(), path.c_str(), offset, doc->to<JsonObject>())) {
				case EXTERNAL_DATA_INSPECT_OK:
						web_portal_send_json_chunked(request, doc);
						return;
				case EXTERNAL_DATA_INSPECT_BUSY:
						web_portal_send_json_error(request, 503, "External data busy; retry");
						return;
				case EXTERNAL_DATA_INSPECT_UNAVAILABLE:
						web_portal_send_json_error(request, 503, "External data unavailable");
						return;
				case EXTERNAL_DATA_INSPECT_NOT_FOUND:
						web_portal_send_json_error(request, 404, "Source not found");
						return;
				case EXTERNAL_DATA_INSPECT_BAD_PATH:
						web_portal_send_json_error(request, 400, "Path missing, null or invalid");
						return;
		}
		web_portal_send_json_error(request, 500, "External data inspection failed");
}
#endif

void handleGetConfig(AsyncWebServerRequest *request) {
		WebPortalTiming timing;
		if (!portal_auth_gate(request)) return;
		timing.mark("auth");

		DeviceConfig *current_config = web_portal_get_current_config();
		if (!current_config) {
				request->send(500, "application/json", "{\"error\":\"Config not initialized\"}");
				return;
		}

		// Home Wi-Fi credentials remain write-only. The AP password is
		// intentionally ordinary, shareable configuration.
		std::shared_ptr<BasicJsonDocument<PsramJsonAllocator>> doc = make_psram_json_doc(HAS_DISPLAY ? 6144 : 2560);
		if (doc && doc->capacity() > 0) {
				(*doc)["wifi_ssid"] = current_config->wifi_ssid;
				(*doc)["wifi_password"] = ""; // Don't send password
				(*doc)["wifi_password_set"] = (strlen(current_config->wifi_password) > 0);
				(*doc)["wifi_failure_mode"] = current_config->wifi_failure_mode;
				(*doc)["ap_password"] = current_config->ap_password;
				(*doc)["device_name"] = current_config->device_name;
				(*doc)["timezone"] = current_config->timezone;
#if HAS_AUDIO_INPUT
				(*doc)["microphone_gain_db"] = current_config->microphone_gain_db;
				(*doc)["microphone_reduce_rumble"] = current_config->microphone_reduce_rumble;
				const auto microphone_current = audio_input_get_processing();
				(*doc)["current_microphone_gain_db"] = microphone_current.gain_db;
				(*doc)["current_microphone_reduce_rumble"] = microphone_current.reduce_rumble;
#endif

				// Sanitized name for display
				char sanitized[CONFIG_DEVICE_NAME_MAX_LEN];
				config_manager_sanitize_device_name(current_config->device_name, sanitized, CONFIG_DEVICE_NAME_MAX_LEN);
				(*doc)["device_name_sanitized"] = sanitized;

				// Fixed IP settings
				(*doc)["fixed_ip"] = current_config->fixed_ip;
				(*doc)["subnet_mask"] = current_config->subnet_mask;
				(*doc)["gateway"] = current_config->gateway;
				(*doc)["dns1"] = current_config->dns1;
				(*doc)["dns2"] = current_config->dns2;

				// MQTT settings (password not returned)
				(*doc)["mqtt_host"] = current_config->mqtt_host;
				(*doc)["mqtt_port"] = current_config->mqtt_port;
				(*doc)["mqtt_username"] = current_config->mqtt_username;
				(*doc)["mqtt_password"] = "";
				(*doc)["mqtt_password_set"] = (strlen(current_config->mqtt_password) > 0);

				// Home Assistant REST API (token not returned)
				(*doc)["ha_url"] = current_config->ha_url;
				(*doc)["ha_token"] = "";
				(*doc)["ha_token_set"] = (strlen(current_config->ha_token) > 0);
#if HAS_HA_NATIVE_API
				(*doc)["ha_api_key"] = "";
				(*doc)["ha_api_key_set"] = current_config->ha_api_key_set;
				(*doc)["ha_api_status"] = ha_native_status_text();
#endif
#if HAS_HA_ASSIST_SATELLITE
				(*doc)["ha_assist_transport"] =
						current_config->ha_assist_transport == CONFIG_HA_ASSIST_TRANSPORT_SATELLITE ? "satellite" : "direct";
				(*doc)["ha_assist_transport_active"] = ha_satellite_selected() ? "satellite" : "direct";
				(*doc)["ha_satellite_allow_start_conversation"] = current_config->ha_satellite_allow_start_conversation;
				(*doc)["ha_satellite_allow_start_conversation_active"] = ha_satellite_allows_start_conversation();
				if (ha_satellite_selected()) {
						const char* reason = ha_satellite_unavailable_reason();
						(*doc)["ha_satellite_status"] = reason ? reason : "Connected to Home Assistant.";
				}
#endif
#if HAS_VOICE_NOTES
				(*doc)["voice_notes_transcription_endpoint"] = current_config->voice_notes.transcription.endpoint;
				(*doc)["voice_notes_transcription_api_key"] = "";
				(*doc)["voice_notes_transcription_api_key_set"] = current_config->voice_notes.transcription.api_key[0] != '\0';
				(*doc)["voice_notes_transcription_deployment"] = current_config->voice_notes.transcription.deployment;
				(*doc)["voice_notes_llm_endpoint"] = current_config->voice_notes.llm.endpoint;
				(*doc)["voice_notes_llm_api_key"] = "";
				(*doc)["voice_notes_llm_api_key_set"] = current_config->voice_notes.llm.api_key[0] != '\0';
				(*doc)["voice_notes_llm_deployment"] = current_config->voice_notes.llm.deployment;
				(*doc)["voice_notes_auto_process"] = current_config->voice_notes.auto_process;
#endif

#if HAS_EXTERNAL_DATA
				external_data_write_status((*doc)["external_data"].to<JsonArray>(), current_config->external_data);
#endif
				// Power settings
				(*doc)["operating_mode"] = current_config->operating_mode;
				(*doc)["duty_cycle_wake_seconds"] = current_config->duty_cycle_wake_seconds;
				(*doc)["mqtt_publish_interval_seconds"] = current_config->mqtt_publish_interval_seconds;
				(*doc)["portal_idle_timeout_seconds"] = current_config->portal_idle_timeout_seconds;
#if HAS_AUTO_SHUTDOWN
				(*doc)["auto_shutdown_timeout_seconds"] = current_config->auto_shutdown_timeout_seconds;
#endif
				(*doc)["wifi_backoff_max_seconds"] = current_config->wifi_backoff_max_seconds;

				#if HAS_BLE
				(*doc)["ble_burst_count"] = current_config->ble_burst_count;
				(*doc)["ble_adv_interval_ms"] = current_config->ble_adv_interval_ms;
				#endif
#if HAS_BLE || HAS_BLE_HID
				if (ble_backend_power_supported()) {
						(*doc)["bluetooth_tx_power_dbm"] = current_config->bluetooth_tx_power_dbm;
						(*doc)["bluetooth_active_tx_power_dbm"] = ble_backend_tx_power_dbm();
				}
				(*doc)["bthome_event_burst_ms"] = current_config->bthome_event.burst_ms;
				(*doc)["bthome_event_adv_interval_ms"] = current_config->bthome_event.adv_interval_ms;
#endif

				// Build capability map so the portal UI can hide controls for
				// features that are not compiled into this firmware.
				JsonObject caps = (*doc).createNestedObject("caps");
				caps["ble"] = (bool)HAS_BLE;
				caps["mqtt"] = (bool)HAS_MQTT;
				caps["display"] = (bool)HAS_DISPLAY;
				caps["ble_hid"] = (bool)HAS_BLE_HID;
				caps["bthome_events"] = (bool)(HAS_BLE || HAS_BLE_HID);
#if HAS_BLE || HAS_BLE_HID
				caps["bluetooth_tx_power"] = ble_backend_power_supported();
#else
				caps["bluetooth_tx_power"] = false;
#endif
				caps["usb_hid"] = (bool)HAS_USB_HID;
				caps["mcp"] = (bool)HAS_MCP;
				caps["ha_history"] = (bool)HAS_HA_HISTORY;
				caps["ha_live"] = (bool)HAS_HA_LIVE;
				caps["boot_appearance"] = (bool)HAS_DISPLAY;
				caps["boot_logo"] = (bool)HAS_BOOT_LOGO;
#if HAS_TTF_FONTS
				caps["ttf_fonts"] = font_store_available();
#else
				caps["ttf_fonts"] = false;
#endif

				// MQTT scope
				(*doc)["mqtt_publish_scope"] = current_config->mqtt_publish_scope;

				// Web portal Basic Auth (password not returned)
				(*doc)["basic_auth_enabled"] = current_config->basic_auth_enabled;
				(*doc)["basic_auth_username"] = current_config->basic_auth_username;
				(*doc)["basic_auth_password"] = "";
				(*doc)["basic_auth_password_set"] = (strlen(current_config->basic_auth_password) > 0);

				// MCP server (token never returned; only whether one is set)
#if HAS_MCP
				(*doc)["mcp_enabled"] = current_config->mcp_enabled;
				(*doc)["mcp_control_enabled"] = current_config->mcp_control_enabled;
				(*doc)["mcp_authoring_enabled"] = current_config->mcp_authoring_enabled;
				(*doc)["mcp_token_set"] = (strlen(current_config->mcp_token) > 0);
#endif

				// Display settings
				(*doc)["backlight_brightness"] = current_config->backlight_brightness;
				#if HAS_DISPLAY
				(*doc)["current_backlight_brightness"] = screen_saver_manager_get_brightness();
				(*doc)["display_rotation"] = current_config->display_rotation;
				(*doc)["boot_appearance_font_size"] = current_config->boot_appearance_font_size;
				(*doc)["boot_appearance_text_color"] = current_config->boot_appearance_text_color;
				(*doc)["boot_appearance_background_color"] = current_config->boot_appearance_background_color;
				(*doc)["boot_appearance_default_text_color"] = BOOT_APPEARANCE_DEFAULT_TEXT_RGB;
				(*doc)["boot_appearance_default_background_color"] = BOOT_APPEARANCE_DEFAULT_BACKGROUND_RGB;
				#if HAS_BOOT_LOGO
				(*doc)["boot_logo_slot"] = current_config->boot_logo_slot;
				#endif
				#endif
				(*doc)["backlight_brightness_min"] = MIN_USER_BRIGHTNESS;
							(*doc)["screen_saver_backlight_only"] = SCREENSAVER_BACKLIGHT_ONLY;
				(*doc)["screen_saver_keeps_panel_awake"] = SCREENSAVER_KEEP_PANEL_AWAKE;
				#if HAS_LVGL_EPAPER
				(*doc)["epaper_render_mode"] = current_config->epaper_render_mode == EPAPER_RENDER_MODE_BW ? "bw" : "grayscale";
				(*doc)["epaper_bw_conversion"] = current_config->epaper_bw_conversion == MONOCHROME_CONVERSION_BAYER ? "bayer4x4" :
						current_config->epaper_bw_conversion == MONOCHROME_CONVERSION_BLUE_NOISE ? "blue_noise" : "threshold";
				(*doc)["epaper_bw_threshold"] = current_config->epaper_bw_threshold;
				(*doc)["epaper_vcom_mv"] = current_config->epaper_vcom_mv;
				(*doc)["epaper_default_vcom_mv"] = EPAPER_DEFAULT_VCOM_MV;
				JsonArray render_modes = (*doc)["epaper_supported_render_modes"].to<JsonArray>();
				render_modes.add("bw");
				if (HAS_EPAPER_GRAYSCALE) render_modes.add("grayscale");
				(*doc)["epaper_binding_refresh_interval_ms"] = current_config->epaper_binding_refresh_interval_ms;
				(*doc)["epaper_min_refresh_interval_ms"] = current_config->epaper_min_refresh_interval_ms;
				(*doc)["epaper_refresh_clock_on_minute_boundary"] = current_config->epaper_refresh_clock_on_minute_boundary;
				(*doc)["epaper_full_refresh_threshold"] = current_config->epaper_full_refresh_threshold;
				caps["epaper_refresh"] = true;
				#endif

				#if HAS_BLE_HID || HAS_USB_HID
				(*doc)["keyboard_transport"] = keyboard_transport_name(current_config->keyboard_transport);
				(*doc)["keyboard_layout"] = keyboard_layout_name(current_config->keyboard_layout);
				(*doc)["keyboard_active_layout"] = keyboard_layout_name(keyboard_hid_layout());
				(*doc)["keyboard_active_transport"] = keyboard_transport_name(keyboard_hid_transport());
				(*doc)["keyboard_status"] = keyboard_hid_status();
				#endif

				#if HAS_AUDIO
				(*doc)["audio_volume"] = current_config->audio_volume;
				(*doc)["current_audio_volume"] = audio_get_volume();
				(*doc)["audio_idle_mute"] = current_config->audio_idle_mute;
				(*doc)["audio_wake_delay_ms"] = current_config->audio_wake_delay_ms;
				caps["audio_amplifier_mute"] = audio_has_amplifier_control();
				(*doc)["tap_beep"] = current_config->tap_beep;
				(*doc)["lp_beep"] = current_config->lp_beep;
				#endif

				#if HAS_DISPLAY
				dialog_appearance_write((*doc)["dialog_appearance"].to<JsonObject>(), current_config->dialog_appearance);
				// Screen saver settings
				(*doc)["screen_saver_enabled"] = current_config->screen_saver_enabled;
				(*doc)["screen_saver_timeout_seconds"] = current_config->screen_saver_timeout_seconds;
				(*doc)["screen_saver_fade_out_ms"] = current_config->screen_saver_fade_out_ms;
				(*doc)["screen_saver_fade_in_ms"] = current_config->screen_saver_fade_in_ms;
				(*doc)["screen_saver_wake_on_touch"] = current_config->screen_saver_wake_on_touch;
				(*doc)["screen_saver_wake_binding"] = current_config->screen_saver_wake_binding;
				(*doc)["idle_screen_enabled"] = current_config->idle_screen_enabled;
				(*doc)["idle_screen_timeout_seconds"] = current_config->idle_screen_timeout_seconds;
				(*doc)["idle_screen_pad"] = current_config->idle_screen_pad;
				#endif

				// Let registered device classes append their own fields.
				timing.mark("config_json");
				{
						JsonObject root = doc->as<JsonObject>();
						device_class_dispatch_config_api_get(current_config, root);
				}
				timing.mark("device_class");

				if (doc->overflowed()) {
						LOGE("Portal", "/api/config JSON overflow");
				}
		}

		web_portal_send_json_chunked(request, doc, 200, &timing);
}

static void process_config_update(AsyncWebServerRequest* request, DeviceConfig* current_config, JsonDocument& doc,
                                  bool reboot_after_save) {
#if HAS_AUDIO_INPUT
		const int8_t previous_mic_gain = current_config->microphone_gain_db;
		const bool previous_mic_rumble = current_config->microphone_reduce_rumble;
		const bool microphone_update = doc.containsKey("microphone_gain_db") ||
				doc.containsKey("microphone_reduce_rumble");
		int8_t mic_gain = previous_mic_gain;
		bool mic_rumble = previous_mic_rumble;
		if (!microphone_parse_settings(doc.as<JsonObjectConst>(), &mic_gain, &mic_rumble)) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid microphone settings\"}");

				return;
		}
#endif

#if HAS_VOICE_NOTES
		struct VoiceNotesConfigUpdate {
				VoiceNotesConfig previous;
				VoiceNotesConfig candidate;
		};
		const bool voice_notes_update = doc.containsKey("voice_notes_transcription_endpoint") ||
				doc.containsKey("voice_notes_transcription_api_key") || doc.containsKey("voice_notes_transcription_deployment") ||
				doc.containsKey("voice_notes_llm_endpoint") || doc.containsKey("voice_notes_llm_api_key") ||
				doc.containsKey("voice_notes_llm_deployment") || doc.containsKey("voice_notes_auto_process");
		std::unique_ptr<VoiceNotesConfigUpdate, decltype(&free)> voice_notes_candidate(nullptr, &free);
		if (voice_notes_update) {
				voice_notes_candidate.reset(static_cast<VoiceNotesConfigUpdate*>(
						heap_caps_malloc(sizeof(VoiceNotesConfigUpdate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
				if (!voice_notes_candidate) {
						request->send(503, "application/json", "{\"success\":false,\"message\":\"Voice Notes settings memory unavailable\"}");

						return;
				}
				new (voice_notes_candidate.get()) VoiceNotesConfigUpdate{};
				voice_notes_candidate->previous = current_config->voice_notes;
				voice_notes_candidate->candidate = voice_notes_candidate->previous;
				auto& candidate = voice_notes_candidate->candidate;
				bool valid = true;
				if (doc.containsKey("voice_notes_auto_process")) {
						if (!doc["voice_notes_auto_process"].is<bool>()) valid = false;
						else candidate.auto_process = doc["voice_notes_auto_process"].as<bool>();
				}
				auto update_service = [&](VoiceNotesServiceConfig& service, const char* endpoint,
						const char* deployment, const char* key) {
						if (doc.containsKey(endpoint)) {
								JsonString value = doc[endpoint].as<JsonString>();
								if (!doc[endpoint].is<const char*>() || !value.c_str() ||
										strlen(value.c_str()) != value.size() ||
										!voice_notes_normalize_endpoint(value.c_str(), service.endpoint, sizeof(service.endpoint)))
										valid = false;
						}
						for (const auto& field : {std::pair<const char*, bool>{deployment, false},
								 std::pair<const char*, bool>{key, true}}) {
								if (!doc.containsKey(field.first)) continue;
								const JsonVariantConst input = doc[field.first];
								JsonString value = input.as<JsonString>();
								char* target = field.second ? service.api_key : service.deployment;
								const size_t size = field.second ? sizeof(service.api_key) : sizeof(service.deployment);
								if (!input.is<const char*>() || !value.c_str() ||
										strlen(value.c_str()) != value.size() || value.size() >= size ||
										strpbrk(value.c_str(), "\r\n")) valid = false;
								else if (!field.second || value.size()) strlcpy(target, value.c_str(), size);
						}
				};
				update_service(candidate.transcription, "voice_notes_transcription_endpoint",
						"voice_notes_transcription_deployment", "voice_notes_transcription_api_key");
				update_service(candidate.llm, "voice_notes_llm_endpoint",
						"voice_notes_llm_deployment", "voice_notes_llm_api_key");
				if (!valid) {
						request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid Voice Notes settings\"}");

						return;
				}
		}
#endif

#if HAS_HA_NATIVE_API
		uint8_t api_key[CONFIG_HA_API_KEY_LEN];
		memcpy(api_key, current_config->ha_api_key, sizeof(api_key));
		bool api_key_set = current_config->ha_api_key_set;
#if HAS_HA_ASSIST_SATELLITE
		uint8_t satellite_transport = current_config->ha_assist_transport;
		bool satellite_allow_start = current_config->ha_satellite_allow_start_conversation;
#endif
		{
				const char* ha_error = nullptr;
				const bool clear_key = doc["ha_api_key_clear"] | false;
				const char* key_text = doc["ha_api_key"] | "";
				if (doc.containsKey("ha_api_key_clear") && !doc["ha_api_key_clear"].is<bool>()) {
						ha_error = "ha_api_key_clear must be a boolean";
				} else if (doc.containsKey("ha_api_key") && !doc["ha_api_key"].is<const char*>()) {
						ha_error = "ha_api_key must be a string";
				} else if (clear_key && *key_text) {
						ha_error = "Enter a new encryption key or remove the saved key, not both";
				} else if (clear_key) {
						memset(api_key, 0, sizeof(api_key));
						api_key_set = false;
				} else if (*key_text) {
						if (ha_native_proto::decode_key(key_text, api_key)) api_key_set = true;
						else ha_error = "ha_api_key must be a base64 encoded 32-byte key";
				}
#if HAS_HA_ASSIST_SATELLITE
				if (!ha_error && doc.containsKey("ha_satellite_allow_start_conversation")) {
						if (!doc["ha_satellite_allow_start_conversation"].is<bool>())
								ha_error = "ha_satellite_allow_start_conversation must be a boolean";
						else satellite_allow_start = doc["ha_satellite_allow_start_conversation"].as<bool>();
				}
				if (!ha_error && doc.containsKey("ha_assist_transport")) {
						const char* mode = doc["ha_assist_transport"] | "";
						if (!strcmp(mode, "direct")) satellite_transport = CONFIG_HA_ASSIST_TRANSPORT_DIRECT;
						else if (!strcmp(mode, "satellite")) satellite_transport = CONFIG_HA_ASSIST_TRANSPORT_SATELLITE;
						else ha_error = "ha_assist_transport must be direct or satellite";
				}
				if (!ha_error && satellite_transport == CONFIG_HA_ASSIST_TRANSPORT_SATELLITE && !api_key_set &&
						(doc.containsKey("ha_assist_transport") || clear_key))
						ha_error = "Satellite mode needs an encryption key";
#endif
				if (ha_error) {
						StaticJsonDocument<160> response;
						response["success"] = false;
						response["message"] = ha_error;
						String response_body;
						serializeJson(response, response_body);
						request->send(400, "application/json", response_body);

						return;
				}
		}
#endif

		#if IS_EPAPER_FRAME
		if (doc.containsKey("operating_mode") &&
				strcasecmp(doc["operating_mode"] | "", "offline") == 0) {
				request->send(400, "application/json",
						"{\"success\":false,\"message\":\"Offline operating mode is unavailable on E-Paper Frame devices\"}");

				return;
		}
		#endif

#if HAS_AUTO_SHUTDOWN
		uint32_t auto_shutdown_candidate = current_config->auto_shutdown_timeout_seconds;
		const bool auto_shutdown_update = doc.containsKey("auto_shutdown_timeout_seconds");
		if (auto_shutdown_update &&
				(!parseStrictUintField(doc["auto_shutdown_timeout_seconds"], &auto_shutdown_candidate) ||
				 auto_shutdown_candidate > UINT16_MAX)) {
				request->send(400, "application/json",
						"{\"success\":false,\"message\":\"Auto-shutdown timeout must be an integer from 0 to 65535 seconds\"}");

				return;
		}
#endif
		const bool bthome_update = bthome::event_settings_update_present(doc.as<JsonObjectConst>());
#if HAS_BLE || HAS_BLE_HID
		const bthome::EventSettings previous_bthome_settings = current_config->bthome_event;
		const int8_t previous_bluetooth_power = current_config->bluetooth_tx_power_dbm;
		int32_t bluetooth_power_candidate = previous_bluetooth_power;
		const bool bluetooth_power_update = doc.containsKey("bluetooth_tx_power_dbm");
		bthome::EventSettings bthome_candidate = previous_bthome_settings;
		const char* bthome_error = bthome_update ? bthome::parse_event_settings_update(
				doc.as<JsonObjectConst>(), previous_bthome_settings, bthome_candidate) : nullptr;
		if (!bthome_error && bluetooth_power_update &&
				(!ble_backend_power_supported() ||
				 !parse_json_integer(doc["bluetooth_tx_power_dbm"], bluetooth_power_candidate) ||
				 !bluetooth_power_valid(bluetooth_power_candidate))) {
				bthome_error = ble_backend_power_supported() ?
						"Bluetooth transmit power must be -12 to +9 dBm in 3 dB steps" :
						"Bluetooth transmit power is controlled by the hosted co-processor";
		}
#else
		const char* bthome_error = (bthome_update || doc.containsKey("bluetooth_tx_power_dbm")) ?
				"Bluetooth is unavailable on this firmware" : nullptr;
#endif
		if (bthome_error) {
				StaticJsonDocument<192> response;
				response["success"] = false;
				response["message"] = bthome_error;
				String response_body;
				serializeJson(response, response_body);
				request->send(400, "application/json", response_body);

				return;
		}

#if HAS_EXTERNAL_DATA
		std::unique_ptr<ExternalDataConfig, decltype(&heap_caps_free)> external_candidate(nullptr, heap_caps_free);
		if (doc.containsKey("external_data")) {
				void* memory = heap_caps_malloc(sizeof(ExternalDataConfig), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
				if (!memory) {
						request->send(503, "application/json", "{\"success\":false,\"message\":\"External data configuration allocation failed\"}");

						return;
				}
				external_candidate.reset(new (memory) ExternalDataConfig{});
				if (!external_data_parse_config(doc["external_data"], *external_candidate)) {
						request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid external data sources\"}");

						return;
				}
		}
#endif

		char wifi_failure_mode_candidate[CONFIG_WIFI_FAILURE_MODE_MAX_LEN];
		char ap_password_candidate[CONFIG_AP_PASSWORD_MAX_LEN];
		strlcpy(wifi_failure_mode_candidate, current_config->wifi_failure_mode,
				sizeof(wifi_failure_mode_candidate));
		strlcpy(ap_password_candidate, current_config->ap_password, sizeof(ap_password_candidate));
		bool wifi_setup_fields_valid = true;
		if (doc.containsKey("wifi_failure_mode")) {
				const JsonVariantConst value = doc["wifi_failure_mode"];
				const char* text = value.is<const char*>() ? value.as<const char*>() : nullptr;
				wifi_setup_fields_valid = text &&
						(strlen(text) < sizeof(wifi_failure_mode_candidate)) &&
						(strcmp(text, "ap") == 0 || strcmp(text, "offline") == 0);
				if (wifi_setup_fields_valid) {
						strlcpy(wifi_failure_mode_candidate, text, sizeof(wifi_failure_mode_candidate));
				}
		}
		if (wifi_setup_fields_valid && doc.containsKey("ap_password")) {
				const JsonVariantConst value = doc["ap_password"];
				const char* text = value.is<const char*>() ? value.as<const char*>() : nullptr;
				wifi_setup_fields_valid = text &&
						(strlen(text) < sizeof(ap_password_candidate)) &&
						wifi_ap_password_is_valid(text);
				if (wifi_setup_fields_valid) {
						strlcpy(ap_password_candidate, text, sizeof(ap_password_candidate));
				}
		}
		if (!wifi_setup_fields_valid) {
				request->send(400, "application/json",
						"{\"success\":false,\"message\":\"Wi-Fi fallback must be ap or offline; AP password must be empty or 8-63 printable ASCII characters\"}");

				return;
		}

		#if HAS_DISPLAY
		const uint8_t previous_boot_font_size = current_config->boot_appearance_font_size;
		const uint32_t previous_boot_text_color = current_config->boot_appearance_text_color;
		const uint32_t previous_boot_background_color = current_config->boot_appearance_background_color;
		uint8_t boot_font_size = previous_boot_font_size;
		uint32_t boot_text_color = previous_boot_text_color;
		uint32_t boot_background_color = previous_boot_background_color;
		#if HAS_BOOT_LOGO
		const uint8_t previous_boot_logo_slot = current_config->boot_logo_slot;
		uint8_t boot_logo_slot = previous_boot_logo_slot;
		#endif
		bool boot_appearance_valid = true;
		uint32_t parsed_value = 0;
		if (doc.containsKey("boot_appearance_font_size")) {
				boot_appearance_valid = parseStrictUintField(
						doc["boot_appearance_font_size"], &parsed_value) && valid_boot_font_size(parsed_value);
				if (boot_appearance_valid) boot_font_size = static_cast<uint8_t>(parsed_value);
		}
		if (boot_appearance_valid && doc.containsKey("boot_appearance_text_color")) {
				boot_appearance_valid = parse_boot_color(doc["boot_appearance_text_color"], &boot_text_color);
		}
		if (boot_appearance_valid && doc.containsKey("boot_appearance_background_color")) {
				boot_appearance_valid = parse_boot_color(
						doc["boot_appearance_background_color"], &boot_background_color);
		}
		#if HAS_BOOT_LOGO
		if (boot_appearance_valid && doc.containsKey("boot_logo_slot")) {
				boot_appearance_valid = parseStrictUintField(doc["boot_logo_slot"], &parsed_value) &&
						(parsed_value <= 1 || parsed_value == CONFIG_BOOT_LOGO_SLOT_NONE);
				if (boot_appearance_valid) boot_logo_slot = static_cast<uint8_t>(parsed_value);
		}
		#endif
		if (!boot_appearance_valid) {
				request->send(400, "application/json",
						"{\"success\":false,\"message\":\"Invalid boot appearance settings\"}");

				return;
		}
		#endif

		// Security hardening: never allow changing Basic Auth settings in AP/core
		// mode AFTER initial setup. Otherwise, an attacker near the device could
		// wait for fallback AP mode and lock out the owner. EXCEPTION: during
		// true first-boot (no WiFi or Offline mode configured yet), the wizard
		// legitimately needs to set auth. A saved Offline mode with no SSID
		// still counts as configured, so its recovery session is protected.
		bool first_boot = (current_config->wifi_ssid[0] == '\0' &&
				power_config_parse_power_mode(current_config) != PowerMode::Offline);
		if (web_portal_is_recovery_ap_active() && !first_boot && (doc.containsKey("basic_auth_enabled") || doc.containsKey("basic_auth_username") || doc.containsKey("basic_auth_password"))) {
				request->send(403, "application/json", "{\"success\":false,\"message\":\"Basic Auth settings cannot be changed in recovery AP mode\"}");

				return;
		}

		#if HAS_DISPLAY
		DialogTemplates dialog_candidate = current_config->dialog_appearance;
		#endif
		{
				JsonObject body_object = doc.as<JsonObject>();
				const char *validation_error =
						device_class_dispatch_config_api_validate(current_config, body_object);
#if HAS_DISPLAY
				if (!validation_error && doc.containsKey("dialog_appearance")) {
						validation_error = !doc["dialog_appearance"].is<JsonObjectConst>() ?
							"dialog_appearance must be an object" :
							dialog_appearance_read(doc["dialog_appearance"].as<JsonObjectConst>(), dialog_candidate);
				}
#endif
				if (validation_error) {
						StaticJsonDocument<192> response;
						response["success"] = false;
						response["message"] = validation_error;
						String response_body;
						serializeJson(response, response_body);
						request->send(400, "application/json", response_body);

						return;
				}
		}

		#if HAS_LVGL_EPAPER
		uint16_t epaper_vcom_mv = current_config->epaper_vcom_mv;
		if (doc.containsKey("epaper_vcom_mv")) {
				uint32_t magnitude = UINT32_MAX;
				const JsonVariantConst field = doc["epaper_vcom_mv"];
				if (field.is<uint32_t>()) magnitude = field.as<uint32_t>();
				else if (field.is<const char*>()) {
						const char* text = field.as<const char*>();
						if (text && *text && strlen(text) <= 4 && strspn(text, "0123456789") == strlen(text)) {
								magnitude = strtoul(text, nullptr, 10);
						}
				}
				if (magnitude > EPAPER_VCOM_MAX_MV) {
						request->send(400, "application/json", "{\"success\":false,\"message\":\"epaper_vcom_mv must be an integer magnitude from 0 to 5000; 0 uses the board default\"}");

						return;
				}
				epaper_vcom_mv = uint16_t(magnitude);
		}
		#endif

		#if HAS_AUDIO
		int audio_wake_delay_ms = current_config->audio_wake_delay_ms;
		if (doc.containsKey("audio_wake_delay_ms")) {
				JsonVariant value = doc["audio_wake_delay_ms"];
				bool valid = false;
				if (value.is<int>()) {
						audio_wake_delay_ms = value.as<int>();
						valid = true;
				} else if (value.is<const char*>()) {
						const char* text = value.as<const char*>();
						char* end = nullptr;
						const long parsed = strtol(text, &end, 10);
						valid = end != text && *end == '\0' && parsed >= 0 && parsed <= AUDIO_WAKE_DELAY_MAX_MS;
						if (valid) audio_wake_delay_ms = static_cast<int>(parsed);
				}
				if (!valid || audio_wake_delay_ms < 0 || audio_wake_delay_ms > AUDIO_WAKE_DELAY_MAX_MS) {
						request->send(400, "application/json", "{\"success\":false,\"message\":\"Amplifier wake delay must be an integer from 0 to 1000 ms\"}");

						return;
				}
		}
		#endif

		KeyboardTransport requested_transport = KeyboardTransport::None;
		KeyboardLayout requested_layout = KeyboardLayout::Us;
		if (doc.containsKey("keyboard_layout") &&
				(!(HAS_BLE_HID || HAS_USB_HID) || !doc["keyboard_layout"].is<const char*>() ||
				 !keyboard_layout_parse(doc["keyboard_layout"].as<const char*>(), &requested_layout))) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid host keyboard layout\"}");
				return;
		}
		if (doc.containsKey("keyboard_transport")) {
				const bool valid = (HAS_BLE_HID || HAS_USB_HID) && doc["keyboard_transport"].is<const char*>() &&
						keyboard_transport_parse(doc["keyboard_transport"].as<const char*>(), &requested_transport) &&
						keyboard_transport_resolve(requested_transport, HAS_BLE_HID, HAS_USB_HID) == requested_transport;
				const bool busy_change = valid && requested_transport != keyboard_hid_transport() && keyboard_hid_is_busy();
				if (!valid || busy_change) {
						request->send(busy_change ? 409 : 400, "application/json", busy_change ?
								"{\"success\":false,\"message\":\"Keyboard is busy; try again when the macro finishes\"}" :
								"{\"success\":false,\"message\":\"Keyboard transport must be none or an available usb or ble backend\"}");

						return;
				}
		}

		char previous_timezone[CONFIG_TIMEZONE_MAX_LEN];
		strlcpy(previous_timezone, current_config->timezone, sizeof(previous_timezone));
		if (doc.containsKey("timezone") && (!doc["timezone"].is<const char*>() || !time_service_timezone_valid(doc["timezone"].as<const char*>()))) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid timezone\"}");

				return;
		}
		// Partial update: only update fields that are present in the request
		// This allows different pages to update only their relevant fields
		#if HAS_DISPLAY
		if (doc.containsKey("display_rotation")) {
				JsonVariant rotation_value = doc["display_rotation"];
				int rotation = -1;
				if (rotation_value.is<int>()) {
						rotation = rotation_value.as<int>();
				} else if (rotation_value.is<const char*>()) {
						const char* value = rotation_value.as<const char*>();
						if (value && value[0] >= '0' && value[0] <= '3' && value[1] == '\0') rotation = value[0] - '0';
				}
				if (rotation < 0 || rotation > 3) {
						request->send(400, "application/json", "{\"success\":false,\"message\":\"display_rotation must be 0-3\"}");

						return;
				}
				current_config->display_rotation = (uint8_t)rotation;
		}
		#endif

		// WiFi SSID - only update if field exists in JSON
		if (doc.containsKey("wifi_ssid")) {
				strlcpy(current_config->wifi_ssid, doc["wifi_ssid"] | "", CONFIG_SSID_MAX_LEN);
		}
		strlcpy(current_config->wifi_failure_mode, wifi_failure_mode_candidate,
				sizeof(current_config->wifi_failure_mode));
		strlcpy(current_config->ap_password, ap_password_candidate, sizeof(current_config->ap_password));

		// WiFi password - only update if provided and not empty
		if (doc.containsKey("wifi_password")) {
				const char* wifi_pass = doc["wifi_password"];
				if (wifi_pass && strlen(wifi_pass) > 0) {
						strlcpy(current_config->wifi_password, wifi_pass, CONFIG_PASSWORD_MAX_LEN);
				}
		}

		// Device name - only update if field exists
		if (doc.containsKey("device_name")) {
				const char* device_name = doc["device_name"];
				if (device_name && strlen(device_name) > 0) {
						strlcpy(current_config->device_name, device_name, CONFIG_DEVICE_NAME_MAX_LEN);
				}
		}

		// Fixed IP settings - only update if fields exist
		if (doc.containsKey("fixed_ip")) {
				strlcpy(current_config->fixed_ip, doc["fixed_ip"] | "", CONFIG_IP_STR_MAX_LEN);
		}
		if (doc.containsKey("subnet_mask")) {
				strlcpy(current_config->subnet_mask, doc["subnet_mask"] | "", CONFIG_IP_STR_MAX_LEN);
		}
		if (doc.containsKey("gateway")) {
				strlcpy(current_config->gateway, doc["gateway"] | "", CONFIG_IP_STR_MAX_LEN);
		}
		if (doc.containsKey("dns1")) {
				strlcpy(current_config->dns1, doc["dns1"] | "", CONFIG_IP_STR_MAX_LEN);
		}
		if (doc.containsKey("dns2")) {
				strlcpy(current_config->dns2, doc["dns2"] | "", CONFIG_IP_STR_MAX_LEN);
		}

		// MQTT host
		if (doc.containsKey("mqtt_host")) {
				strlcpy(current_config->mqtt_host, doc["mqtt_host"] | "", CONFIG_MQTT_HOST_MAX_LEN);
		}

		// MQTT port (optional; 0 means default 1883)
		if (doc.containsKey("mqtt_port")) {
				if (doc["mqtt_port"].is<const char*>()) {
						const char* port_str = doc["mqtt_port"];
						current_config->mqtt_port = (uint16_t)atoi(port_str ? port_str : "0");
				} else {
						current_config->mqtt_port = (uint16_t)(doc["mqtt_port"] | 0);
				}
		}

		// MQTT username
		if (doc.containsKey("mqtt_username")) {
				strlcpy(current_config->mqtt_username, doc["mqtt_username"] | "", CONFIG_MQTT_USERNAME_MAX_LEN);
		}

		// MQTT password (only update if provided and not empty)
		if (doc.containsKey("mqtt_password")) {
				const char* mqtt_pass = doc["mqtt_password"];
				if (mqtt_pass && strlen(mqtt_pass) > 0) {
						strlcpy(current_config->mqtt_password, mqtt_pass, CONFIG_MQTT_PASSWORD_MAX_LEN);
				}
		}

		// Home Assistant REST API URL
		if (doc.containsKey("ha_url")) {
				strlcpy(current_config->ha_url, doc["ha_url"] | "", CONFIG_HA_URL_MAX_LEN);
		}

		// Home Assistant token (only update if provided and not empty)
		if (doc.containsKey("ha_token")) {
				const char* ha_token = doc["ha_token"];
				if (ha_token && strlen(ha_token) > 0) {
						strlcpy(current_config->ha_token, ha_token, CONFIG_HA_TOKEN_MAX_LEN);
				}
		}


		// Operating mode (online/offline runtime + duty cycle selector)
		if (doc.containsKey("operating_mode")) {
				strlcpy(current_config->operating_mode, doc["operating_mode"] | "always_on", CONFIG_OPERATING_MODE_MAX_LEN);
		}

		// Duty-Cycle wake interval
		if (doc.containsKey("duty_cycle_wake_seconds")) {
				if (doc["duty_cycle_wake_seconds"].is<const char*>()) {
						const char* v = doc["duty_cycle_wake_seconds"];
						current_config->duty_cycle_wake_seconds = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->duty_cycle_wake_seconds = (uint16_t)(doc["duty_cycle_wake_seconds"] | 0);
				}
		}

		// MQTT publish interval (Always-On periodic publish; 0 = disabled)
		if (doc.containsKey("mqtt_publish_interval_seconds")) {
				if (doc["mqtt_publish_interval_seconds"].is<const char*>()) {
						const char* v = doc["mqtt_publish_interval_seconds"];
						current_config->mqtt_publish_interval_seconds = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->mqtt_publish_interval_seconds = (uint16_t)(doc["mqtt_publish_interval_seconds"] | 0);
				}
		}

		// Portal idle timeout
		if (doc.containsKey("portal_idle_timeout_seconds")) {
				if (doc["portal_idle_timeout_seconds"].is<const char*>()) {
						const char* v = doc["portal_idle_timeout_seconds"];
						current_config->portal_idle_timeout_seconds = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->portal_idle_timeout_seconds = (uint16_t)(doc["portal_idle_timeout_seconds"] | 0);
				}
		}

		// WiFi backoff max
		if (doc.containsKey("wifi_backoff_max_seconds")) {
				if (doc["wifi_backoff_max_seconds"].is<const char*>()) {
						const char* v = doc["wifi_backoff_max_seconds"];
						current_config->wifi_backoff_max_seconds = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->wifi_backoff_max_seconds = (uint16_t)(doc["wifi_backoff_max_seconds"] | 0);
				}
		}

		// MQTT publish scope
		if (doc.containsKey("mqtt_publish_scope")) {
				strlcpy(current_config->mqtt_publish_scope, doc["mqtt_publish_scope"] | "sensors_only", CONFIG_MQTT_SCOPE_MAX_LEN);
		}

		#if HAS_BLE
		// BLE telemetry advertising burst count (1..255)
		if (doc.containsKey("ble_burst_count")) {
				uint16_t v = doc["ble_burst_count"].is<const char*>()
						? (uint16_t)atoi(doc["ble_burst_count"] | "0")
						: (uint16_t)(doc["ble_burst_count"] | 0);
				if (v == 0) v = BLE_TELEMETRY_DEFAULT_BURST_COUNT;
				if (v > 255) v = 255;
				current_config->ble_burst_count = (uint8_t)v;
		}

		// BLE telemetry advertising interval (ms)
		if (doc.containsKey("ble_adv_interval_ms")) {
				uint16_t v = doc["ble_adv_interval_ms"].is<const char*>()
						? (uint16_t)atoi(doc["ble_adv_interval_ms"] | "0")
						: (uint16_t)(doc["ble_adv_interval_ms"] | 0);
				if (v == 0) v = BLE_TELEMETRY_DEFAULT_ADV_INTERVAL_MS;
				current_config->ble_adv_interval_ms = v;
		}
		#endif

		// Basic Auth enabled
		if (doc.containsKey("basic_auth_enabled")) {
				current_config->basic_auth_enabled = parseBoolField(doc, "basic_auth_enabled");
		}

		#if HAS_BLE_HID || HAS_USB_HID
		if (doc.containsKey("keyboard_transport")) {
				current_config->keyboard_transport = requested_transport;
		}
		if (doc.containsKey("keyboard_layout")) {
				current_config->keyboard_layout = requested_layout;
		}
		#endif

		#if HAS_AUDIO
		if (doc.containsKey("audio_idle_mute")) {
				current_config->audio_idle_mute = parseBoolField(doc, "audio_idle_mute");
		}
		if (doc.containsKey("audio_wake_delay_ms")) {
				current_config->audio_wake_delay_ms = static_cast<uint16_t>(audio_wake_delay_ms);
		}
		if (doc.containsKey("audio_idle_mute") || doc.containsKey("audio_wake_delay_ms")) {
				audio_set_amplifier_policy(current_config->audio_idle_mute, current_config->audio_wake_delay_ms);
		}
		if (doc.containsKey("audio_volume")) {
				uint8_t vol;
				if (doc["audio_volume"].is<const char*>()) {
						vol = (uint8_t)atoi(doc["audio_volume"] | "70");
				} else {
						vol = (uint8_t)(doc["audio_volume"] | 70);
				}
				if (vol > 100) vol = 100;
				current_config->audio_volume = vol;
				audio_set_volume(vol);
		}
		if (doc.containsKey("tap_beep")) {
				strlcpy(current_config->tap_beep, doc["tap_beep"] | "", CONFIG_BEEP_PATTERN_MAX_LEN);
		}
		if (doc.containsKey("lp_beep")) {
				strlcpy(current_config->lp_beep, doc["lp_beep"] | "", CONFIG_BEEP_PATTERN_MAX_LEN);
		}
		#endif

		// Basic Auth username
		if (doc.containsKey("basic_auth_username")) {
				strlcpy(current_config->basic_auth_username, doc["basic_auth_username"] | "", CONFIG_BASIC_AUTH_USERNAME_MAX_LEN);
		}

		// Basic Auth password (only update if provided and not empty)
		if (doc.containsKey("basic_auth_password")) {
				const char* pass = doc["basic_auth_password"];
				if (pass && strlen(pass) > 0) {
						strlcpy(current_config->basic_auth_password, pass, CONFIG_BASIC_AUTH_PASSWORD_MAX_LEN);
				}
		}

		// MCP server settings. Token is minted server-side on explicit request and
		// returned exactly once in this POST response (never echoed via GET).
#if HAS_MCP
		bool mcp_token_minted = false;
		if (doc.containsKey("mcp_enabled")) {
				current_config->mcp_enabled = parseBoolField(doc, "mcp_enabled");
		}
		if (doc.containsKey("mcp_control_enabled")) {
				current_config->mcp_control_enabled = parseBoolField(doc, "mcp_control_enabled");
		}
		if (doc.containsKey("mcp_authoring_enabled")) {
				current_config->mcp_authoring_enabled = parseBoolField(doc, "mcp_authoring_enabled");
		}
		if (doc.containsKey("mcp_generate_token") && parseBoolField(doc, "mcp_generate_token")) {
				char tok[CONFIG_MCP_TOKEN_MAX_LEN];
				if (mcp_token_generate(tok, sizeof(tok)) > 0) {
						strlcpy(current_config->mcp_token, tok, CONFIG_MCP_TOKEN_MAX_LEN);
						mcp_token_minted = true;
				}
		}
#endif

		// Display settings - backlight brightness (0-100%)
		if (doc.containsKey("backlight_brightness")) {
				uint8_t brightness;
				// Handle both string and integer values from form
				if (doc["backlight_brightness"].is<const char*>()) {
						const char* brightness_str = doc["backlight_brightness"];
						brightness = (uint8_t)atoi(brightness_str ? brightness_str : "100");
				} else {
						brightness = (uint8_t)(doc["backlight_brightness"] | 100);
				}

				if (brightness > 100) brightness = 100;
				if (brightness < MIN_USER_BRIGHTNESS) brightness = MIN_USER_BRIGHTNESS;
				current_config->backlight_brightness = brightness;

				LOGI("Config", "Backlight brightness set to %d%%", brightness);

				// Apply brightness immediately (will also be persisted when config saved)
				#if HAS_DISPLAY
				screen_saver_manager_set_brightness(brightness);

				// Edge case: if the device was in screen saver (backlight at 0), changing brightness
				// externally would light the screen without updating the screen saver state.
				// Treat this as explicit activity+wake so auto-sleep keeps working.
				screen_saver_manager_notify_activity(true);
				#endif
		}

		#if HAS_LVGL_EPAPER
		const EpaperRefreshSettings previous_presentation_settings = {
				current_config->epaper_render_mode,
				current_config->epaper_binding_refresh_interval_ms,
				current_config->epaper_min_refresh_interval_ms,
				current_config->epaper_refresh_clock_on_minute_boundary,
				current_config->epaper_full_refresh_threshold,
				current_config->epaper_bw_conversion,
				current_config->epaper_bw_threshold,
		};
		if (doc.containsKey("epaper_render_mode")) {
			const char* mode = doc["epaper_render_mode"] | "";
			if (!strcmp(mode, "bw")) current_config->epaper_render_mode = EPAPER_RENDER_MODE_BW;
			else if (!strcmp(mode, "grayscale")) current_config->epaper_render_mode = EPAPER_RENDER_MODE_GRAYSCALE;
			else {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"epaper_render_mode must be grayscale or bw\"}");

				return;
			}
		}
		if (doc.containsKey("epaper_bw_conversion")) {
			const char* conversion = doc["epaper_bw_conversion"] | "";
			current_config->epaper_bw_conversion = !strcmp(conversion, "threshold") ? MONOCHROME_CONVERSION_THRESHOLD :
					!strcmp(conversion, "bayer4x4") ? MONOCHROME_CONVERSION_BAYER :
					!strcmp(conversion, "blue_noise") ? MONOCHROME_CONVERSION_BLUE_NOISE : UINT8_MAX;
		}
		if (doc.containsKey("epaper_bw_threshold")) {
			uint32_t threshold = 0;
			const JsonVariantConst field = doc["epaper_bw_threshold"];
			if (field.is<uint32_t>()) threshold = field.as<uint32_t>();
			else if (field.is<const char*>()) {
				const char* text = field.as<const char*>();
				if (text && *text && strlen(text) <= 3 && strspn(text, "0123456789") == strlen(text)) {
					threshold = strtoul(text, nullptr, 10);
				}
			}
			current_config->epaper_bw_threshold = threshold > 0 && threshold <= UINT8_MAX ? uint8_t(threshold) : 0;
		}
		if (doc.containsKey("epaper_binding_refresh_interval_ms")) current_config->epaper_binding_refresh_interval_ms = parseUintField(doc["epaper_binding_refresh_interval_ms"], 0);
		if (doc.containsKey("epaper_min_refresh_interval_ms")) current_config->epaper_min_refresh_interval_ms = parseUintField(doc["epaper_min_refresh_interval_ms"], 0);
		if (doc.containsKey("epaper_refresh_clock_on_minute_boundary")) current_config->epaper_refresh_clock_on_minute_boundary = parseBoolField(doc, "epaper_refresh_clock_on_minute_boundary");
		if (doc.containsKey("epaper_full_refresh_threshold")) {
			const uint32_t threshold = parseUintField(doc["epaper_full_refresh_threshold"], 0);
			current_config->epaper_full_refresh_threshold = threshold > UINT16_MAX ? UINT16_MAX : (uint16_t)threshold;
		}
		if (!config_manager_validate_epaper_refresh_settings({
				current_config->epaper_render_mode,
				current_config->epaper_binding_refresh_interval_ms,
				current_config->epaper_min_refresh_interval_ms,
				current_config->epaper_refresh_clock_on_minute_boundary,
				current_config->epaper_full_refresh_threshold,
				current_config->epaper_bw_conversion,
				current_config->epaper_bw_threshold,
		})) {
			current_config->epaper_render_mode = previous_presentation_settings.epaper_render_mode;
			current_config->epaper_binding_refresh_interval_ms = previous_presentation_settings.epaper_binding_refresh_interval_ms;
			current_config->epaper_min_refresh_interval_ms = previous_presentation_settings.epaper_min_refresh_interval_ms;
			current_config->epaper_refresh_clock_on_minute_boundary = previous_presentation_settings.epaper_refresh_clock_on_minute_boundary;
			current_config->epaper_full_refresh_threshold = previous_presentation_settings.epaper_full_refresh_threshold;
			current_config->epaper_bw_conversion = previous_presentation_settings.epaper_bw_conversion;
			current_config->epaper_bw_threshold = previous_presentation_settings.epaper_bw_threshold;
			request->send(400, "application/json", "{\"success\":false,\"message\":\"invalid e-paper presentation settings\"}");

			return;
		}
		config_manager_publish_epaper_refresh_settings(current_config);
		current_config->epaper_vcom_mv = epaper_vcom_mv;
		#endif

		#if HAS_DISPLAY
		// Screen saver settings
		if (doc.containsKey("screen_saver_enabled")) {
							#if !SCREENSAVER_BACKLIGHT_ONLY
				current_config->screen_saver_enabled = parseBoolField(doc, "screen_saver_enabled");
							#endif
		}

		if (doc.containsKey("screen_saver_timeout_seconds")) {
				if (doc["screen_saver_timeout_seconds"].is<const char*>()) {
						const char* v = doc["screen_saver_timeout_seconds"];
						current_config->screen_saver_timeout_seconds = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->screen_saver_timeout_seconds = (uint16_t)(doc["screen_saver_timeout_seconds"] | 0);
				}
		}

		if (doc.containsKey("screen_saver_fade_out_ms")) {
				if (doc["screen_saver_fade_out_ms"].is<const char*>()) {
						const char* v = doc["screen_saver_fade_out_ms"];
						current_config->screen_saver_fade_out_ms = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->screen_saver_fade_out_ms = (uint16_t)(doc["screen_saver_fade_out_ms"] | 0);
				}
		}

		if (doc.containsKey("screen_saver_fade_in_ms")) {
				if (doc["screen_saver_fade_in_ms"].is<const char*>()) {
						const char* v = doc["screen_saver_fade_in_ms"];
						current_config->screen_saver_fade_in_ms = (uint16_t)atoi(v ? v : "0");
				} else {
						current_config->screen_saver_fade_in_ms = (uint16_t)(doc["screen_saver_fade_in_ms"] | 0);
				}
		}

		if (doc.containsKey("screen_saver_wake_on_touch")) {
				current_config->screen_saver_wake_on_touch = parseBoolField(doc, "screen_saver_wake_on_touch");
		}

		if (doc.containsKey("screen_saver_wake_binding")) {
				strlcpy(current_config->screen_saver_wake_binding, doc["screen_saver_wake_binding"] | "", CONFIG_SS_WAKE_BINDING_MAX_LEN);
		}

		if (doc.containsKey("idle_screen_enabled")) {
				current_config->idle_screen_enabled = parseBoolField(doc, "idle_screen_enabled");
		}

		if (doc.containsKey("idle_screen_timeout_seconds")) {
				if (doc["idle_screen_timeout_seconds"].is<const char*>()) {
					const char* v = doc["idle_screen_timeout_seconds"];
					current_config->idle_screen_timeout_seconds = (uint16_t)atoi(v ? v : "0");
				} else {
					current_config->idle_screen_timeout_seconds = (uint16_t)(doc["idle_screen_timeout_seconds"] | 0);
				}
		}

		if (doc.containsKey("idle_screen_pad")) {
				strlcpy(current_config->idle_screen_pad, doc["idle_screen_pad"] | "", CONFIG_IDLE_SCREEN_PAD_MAX_LEN);
		}
		#endif

		// Let registered device classes parse their own fields before save.
		{
				JsonObject body = doc.as<JsonObject>();
				device_class_dispatch_config_api_set(current_config, body);
		}

		#if HAS_DISPLAY
		if (current_config->idle_screen_enabled &&
				(!current_config->idle_screen_pad[0] ||
					!is_idle_pad_id(current_config->idle_screen_pad) ||
					current_config->idle_screen_timeout_seconds == 0 ||
					(current_config->screen_saver_enabled &&
						current_config->idle_screen_timeout_seconds >= current_config->screen_saver_timeout_seconds))) {
			request->send(400, "application/json", "{\"success\":false,\"message\":\"Idle Screen requires a pad, a positive timeout, and a shorter timeout than Display Sleep when it is enabled\"}");

			return;
		}
		#endif

		if (doc.containsKey("timezone")) strlcpy(current_config->timezone, doc["timezone"], sizeof(current_config->timezone));
#if HAS_DISPLAY
		current_config->boot_appearance_font_size = boot_font_size;
		current_config->boot_appearance_text_color = boot_text_color;
		current_config->boot_appearance_background_color = boot_background_color;
#if HAS_BOOT_LOGO
		current_config->boot_logo_slot = boot_logo_slot;
#endif
#endif
		current_config->magic = CONFIG_MAGIC;

		// Validate config
		if (!config_manager_is_valid(current_config)) {
				strlcpy(current_config->timezone, previous_timezone, sizeof(current_config->timezone));
#if HAS_DISPLAY
				current_config->boot_appearance_font_size = previous_boot_font_size;
				current_config->boot_appearance_text_color = previous_boot_text_color;
				current_config->boot_appearance_background_color = previous_boot_background_color;
#if HAS_BOOT_LOGO
				current_config->boot_logo_slot = previous_boot_logo_slot;
#endif
#endif
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid configuration\"}");

				return;
		}

		// Save to NVS
		#if HAS_DISPLAY
		const uint8_t previous_saved_brightness = current_config->backlight_brightness;
		if (parseBoolField(doc, "save_current_brightness")) {
				const uint8_t brightness = screen_saver_manager_get_brightness();
				if (brightness < MIN_USER_BRIGHTNESS) {
						request->send(400, "application/json", "{\"success\":false,\"message\":\"Current brightness is below the allowed minimum\"}");

						return;
				}
				current_config->backlight_brightness = brightness;
		}
		#endif
		#if HAS_AUDIO
		const uint8_t previous_saved_volume = current_config->audio_volume;
		if (parseBoolField(doc, "save_current_volume"))
				current_config->audio_volume = audio_get_volume();
		#endif
		#if HAS_DISPLAY
		const DialogTemplates previous_dialog_appearance = current_config->dialog_appearance;
		current_config->dialog_appearance = dialog_candidate;
		#endif
#if HAS_BLE || HAS_BLE_HID
		current_config->bthome_event = bthome_candidate;
		current_config->bluetooth_tx_power_dbm = static_cast<int8_t>(bluetooth_power_candidate);
#endif
#if HAS_AUTO_SHUTDOWN
		const uint16_t previous_auto_shutdown = current_config->auto_shutdown_timeout_seconds;
		current_config->auto_shutdown_timeout_seconds = static_cast<uint16_t>(auto_shutdown_candidate);
#endif
#if HAS_VOICE_NOTES
		if (voice_notes_update) current_config->voice_notes = voice_notes_candidate->candidate;
#endif
#if HAS_AUDIO_INPUT
		current_config->microphone_gain_db = mic_gain;
		current_config->microphone_reduce_rumble = mic_rumble;
#endif
#if HAS_HA_ASSIST_SATELLITE
		const uint8_t previous_satellite_transport = current_config->ha_assist_transport;
		const bool previous_satellite_allow_start = current_config->ha_satellite_allow_start_conversation;
		current_config->ha_assist_transport = satellite_transport;
		current_config->ha_satellite_allow_start_conversation = satellite_allow_start;
#endif
#if HAS_HA_NATIVE_API
		uint8_t previous_api_key[CONFIG_HA_API_KEY_LEN];
		memcpy(previous_api_key, current_config->ha_api_key, sizeof(previous_api_key));
		const bool previous_api_key_set = current_config->ha_api_key_set;
		memcpy(current_config->ha_api_key, api_key, sizeof(api_key));
		current_config->ha_api_key_set = api_key_set;
#endif
#if HAS_EXTERNAL_DATA
		if (config_manager_save(current_config, external_candidate.get())) {
#else
		if (config_manager_save(current_config)) {
#endif
#if HAS_AUDIO_INPUT
				if (microphone_update)
						audio_input_set_processing({current_config->microphone_gain_db, current_config->microphone_reduce_rumble});
#endif
#if HAS_VOICE_NOTES
				if (voice_notes_update && !voice_notes_processing_configure(current_config->voice_notes)) {
						LOGE("Portal", "Voice Notes settings persisted but could not be applied");
						request->send(503, "application/json", "{\"success\":false,\"message\":\"Settings saved but Voice Notes is unavailable\"}");

						return;
				}
#endif
#if HAS_BLE || HAS_BLE_HID
				if (bthome_update) bthome_events_apply_settings(bthome_candidate);
#endif
#if HAS_HA_LIVE
				if (doc.containsKey("ha_url") || doc.containsKey("ha_token"))
						ha_live_configure(current_config->ha_url, current_config->ha_token);
#endif
#if HAS_HA_ASSIST
				if (doc.containsKey("ha_url") || doc.containsKey("ha_token"))
						ha_assist_configure(current_config->ha_url, current_config->ha_token);
#endif
#if HAS_HA_HISTORY
				if (doc.containsKey("ha_url") || doc.containsKey("ha_token"))
						ha_stats_config_changed();
#endif
				LOGI("Portal", "Config saved");
#if HAS_AUTO_SHUTDOWN
				if (auto_shutdown_update)
						auto_shutdown_configure(current_config->auto_shutdown_timeout_seconds);
#endif
#if HAS_MCP
				if (mcp_token_minted) {
						// Return the freshly minted MCP token exactly once.
						String resp = "{\"success\":true,\"message\":\"Configuration saved\",\"mcp_token\":\"";
						resp += current_config->mcp_token;
						resp += "\"}";
						request->send(200, "application/json", resp);
				} else
#endif
				{
						request->send(200, "application/json", "{\"success\":true,\"message\":\"Configuration saved\"}");
				}


				// Check for no_reboot parameter
				if (reboot_after_save) {
						LOGI("Portal", "Rebooting device");
						reboot_request(100);
				}
		} else {
				LOGE("Portal", "Config save failed");
#if HAS_HA_ASSIST_SATELLITE
				current_config->ha_assist_transport = previous_satellite_transport;
				current_config->ha_satellite_allow_start_conversation = previous_satellite_allow_start;
#endif
#if HAS_HA_NATIVE_API
				memcpy(current_config->ha_api_key, previous_api_key, sizeof(previous_api_key));
				current_config->ha_api_key_set = previous_api_key_set;
#endif
#if HAS_AUDIO_INPUT
				current_config->microphone_gain_db = previous_mic_gain;
				current_config->microphone_reduce_rumble = previous_mic_rumble;
#endif
#if HAS_VOICE_NOTES
				if (voice_notes_update) current_config->voice_notes = voice_notes_candidate->previous;
#endif
#if HAS_AUTO_SHUTDOWN
				current_config->auto_shutdown_timeout_seconds = previous_auto_shutdown;
#endif
#if HAS_BLE || HAS_BLE_HID
				current_config->bthome_event = previous_bthome_settings;
				current_config->bluetooth_tx_power_dbm = previous_bluetooth_power;
#endif
				#if HAS_DISPLAY
				current_config->backlight_brightness = previous_saved_brightness;
				current_config->dialog_appearance = previous_dialog_appearance;
				#endif
				#if HAS_AUDIO
				current_config->audio_volume = previous_saved_volume;
				#endif
				strlcpy(current_config->timezone, previous_timezone, sizeof(current_config->timezone));
#if HAS_DISPLAY
				current_config->boot_appearance_font_size = previous_boot_font_size;
				current_config->boot_appearance_text_color = previous_boot_text_color;
				current_config->boot_appearance_background_color = previous_boot_background_color;
#if HAS_BOOT_LOGO
				current_config->boot_logo_slot = previous_boot_logo_slot;
#endif
#endif
				request->send(500, "application/json", "{\"success\":false,\"message\":\"Failed to save\"}");

		}
}

void handlePostConfig(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
		if (!portal_auth_gate(request)) return;

		DeviceConfig *current_config = web_portal_get_current_config();
		if (!current_config) {
				request->send(500, "application/json", "{\"success\":false,\"message\":\"Config not initialized\"}");
				return;
		}

		// Accumulate the full body (chunk-safe) then parse once.
		if (index == 0) {
				// If a previous upload got stuck, reset it.
				const uint32_t now = millis();
				portENTER_CRITICAL(&g_config_post_mux);
				const bool stale = g_config_post.in_progress && g_config_post.started_ms && (now - g_config_post.started_ms > WEB_PORTAL_CONFIG_BODY_TIMEOUT_MS);
				portEXIT_CRITICAL(&g_config_post_mux);
				if (stale) {
						LOGW("Portal", "Config upload timed out; resetting state");
						portENTER_CRITICAL(&g_config_post_mux);
						config_post_reset();
						portEXIT_CRITICAL(&g_config_post_mux);
				}

				portENTER_CRITICAL(&g_config_post_mux);
				if (g_config_post.in_progress) {
						portEXIT_CRITICAL(&g_config_post_mux);
						request->send(409, "application/json", "{\"success\":false,\"message\":\"Config update already in progress\"}");
						return;
				}
				g_config_post.in_progress = true;
				g_config_post.started_ms = now;
				g_config_post.total = total;
				g_config_post.received = 0;
				g_config_post.buf = nullptr;
				portal_idle_set_config_upload_in_progress(true);
				portEXIT_CRITICAL(&g_config_post_mux);

				if (total == 0 || total > WEB_PORTAL_CONFIG_MAX_JSON_BYTES) {
						portENTER_CRITICAL(&g_config_post_mux);
						config_post_reset();
						portEXIT_CRITICAL(&g_config_post_mux);
						request->send(413, "application/json", "{\"success\":false,\"message\":\"JSON body too large\"}");
						return;
				}

				uint8_t* buf = nullptr;
				if (psramFound()) {
						buf = (uint8_t*)heap_caps_malloc(total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
				}
				if (!buf) {
						buf = (uint8_t*)heap_caps_malloc(total + 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
				}
				if (!buf) {
						portENTER_CRITICAL(&g_config_post_mux);
						config_post_reset();
						portEXIT_CRITICAL(&g_config_post_mux);
						request->send(503, "application/json", "{\"success\":false,\"message\":\"Out of memory\"}");
						return;
				}

				portENTER_CRITICAL(&g_config_post_mux);
				g_config_post.buf = buf;
				portEXIT_CRITICAL(&g_config_post_mux);
		}

		// Copy this chunk.
		portENTER_CRITICAL(&g_config_post_mux);
		const bool ok = g_config_post.in_progress && g_config_post.buf && g_config_post.total == total && (index + len) <= total;
		uint8_t* dst = g_config_post.buf;
		portEXIT_CRITICAL(&g_config_post_mux);

		if (!ok) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid upload state\"}");
				portENTER_CRITICAL(&g_config_post_mux);
				config_post_reset();
				portEXIT_CRITICAL(&g_config_post_mux);
				return;
		}

		memcpy(dst + index, data, len);

		portENTER_CRITICAL(&g_config_post_mux);
		const size_t new_received = index + len;
		if (new_received > g_config_post.received) {
				g_config_post.received = new_received;
		}
		const bool done = (g_config_post.received >= g_config_post.total);
		portEXIT_CRITICAL(&g_config_post_mux);

		if (!done) {
				// More chunks to come.
				return;
		}

		if (!ota_activity_try_begin_config_write()) {
				LOGW("Portal", "Config update rejected: update or network transition is active");
				request->send(409, "application/json", "{\"success\":false,\"message\":\"Update or network transition in progress\"}");
				portENTER_CRITICAL(&g_config_post_mux);
				config_post_reset();
				portEXIT_CRITICAL(&g_config_post_mux);
				return;
		}
		struct ConfigUpdateGuard {
				~ConfigUpdateGuard() { ota_activity_finish_config_write(); }
		} config_update_guard;

		// Finalize buffer and parse.
		uint8_t* body = nullptr;
		size_t body_len = 0;
		portENTER_CRITICAL(&g_config_post_mux);
		body = g_config_post.buf;
		body_len = g_config_post.total;
		if (body) body[body_len] = 0;
		portEXIT_CRITICAL(&g_config_post_mux);

		if (!json_keys_valid(body, body_len)) {
				LOGW("Portal", "Config JSON contains an invalid NUL");
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid JSON NUL\"}");
				portENTER_CRITICAL(&g_config_post_mux); config_post_reset(); portEXIT_CRITICAL(&g_config_post_mux);
				return;
		}

		BasicJsonDocument<PsramJsonAllocator> doc(HAS_DISPLAY ? 6144 : 2560);
		DeserializationError error = deserializeJson(doc, body, body_len);

		if (error) {
				LOGE("Portal", "JSON parse error: %s", error.c_str());
				if (error == DeserializationError::NoMemory) {
						request->send(413, "application/json", "{\"success\":false,\"message\":\"JSON body too large\"}");
						portENTER_CRITICAL(&g_config_post_mux);
						config_post_reset();
						portEXIT_CRITICAL(&g_config_post_mux);
						return;
				}
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Invalid JSON\"}");
				portENTER_CRITICAL(&g_config_post_mux);
				config_post_reset();
				portEXIT_CRITICAL(&g_config_post_mux);
				return;
		}
		if (!doc.is<JsonObject>()) {
				request->send(400, "application/json", "{\"success\":false,\"message\":\"Config must be an object\"}");
				portENTER_CRITICAL(&g_config_post_mux); config_post_reset(); portEXIT_CRITICAL(&g_config_post_mux);
				return;
		}

		process_config_update(request, current_config, doc, !request->hasParam("no_reboot"));
		portENTER_CRITICAL(&g_config_post_mux);
		config_post_reset();
		portEXIT_CRITICAL(&g_config_post_mux);
}

void handleDeleteConfig(AsyncWebServerRequest *request) {
		if (!portal_auth_gate(request)) return;
		if (!ota_activity_try_begin_config_write()) {
				request->send(409, "application/json", "{\"success\":false,\"message\":\"Device busy\"}");
				return;
		}

#if HAS_VOICE_NOTES
		const VoiceNoteCancelStatus recorder = voice_notes_cancel();
		if (recorder != VoiceNoteCancelStatus::Ready) {
				request->send(recorder == VoiceNoteCancelStatus::Pending ? 409 : 503,
						"application/json", recorder == VoiceNoteCancelStatus::Pending
						? "{\"success\":false,\"message\":\"Stopping voice recording; retry reset\"}"
						: "{\"success\":false,\"message\":\"Voice recorder could not stop safely\"}");
				ota_activity_finish_config_write();
				return;
		}
#endif

		// Send the success response FIRST so the client receives it before the
		// long blocking wipe (NVS erase + LittleFS.format() / SD rmrf, several
		// seconds total) starves the AsyncTCP task. The client interprets a
		// network failure here as success too, but delivering the JSON is the
		// happy path and makes debugging much easier.
		request->send(200, "application/json", "{\"success\":true,\"message\":\"Configuration reset\"}");
		// Give AsyncWebServer time to flush the response before we block.
		delay(100);

		config_manager_factory_reset();
		reboot_request(0);
		ota_activity_finish_config_write();
}
