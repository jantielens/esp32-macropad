/*
 * Configuration Manager Implementation
 * 
 * Uses ESP32 Preferences library (NVS wrapper) for persistent storage.
 * Stores configuration in "device_cfg" namespace.
 */

#include "config_manager.h"
#include "board_config.h"
#include "device_class.h"
#include "class_branding.h"
#include "log_manager.h"
#include "power_config.h"
#include "storage.h"
#include "time_service.h"
#include "ota_activity.h"
#include "wifi_manager.h"
#include "ble_backend.h"
#if HAS_VOICE_NOTES
#include <esp_heap_caps.h>
#endif
#if HAS_EXTERNAL_DATA
#include "external_data.h"
#endif
#if HAS_DISPLAY
#include "device_dialog.h"
#include "psram_json_allocator.h"
#include "screen_saver_manager.h"
#endif
#if HAS_AUDIO
#include "audio.h"
#endif
#if HAS_CAMERA
#include "camera_motion.h"
#endif
#include <Preferences.h>
#include "config_nvs_write.h"
#include <nvs_flash.h>
#include <atomic>

// NVS namespace
#define CONFIG_NAMESPACE "device_cfg"

// Preferences keys
#if HAS_EXTERNAL_DATA
#define KEY_EXTERNAL_DATA  "external_data"
#endif
#if HAS_VOICE_NOTES
#define KEY_VN_TX_URL "vn_tx_url"
#define KEY_VN_TX_KEY "vn_tx_key"
#define KEY_VN_TX_DEPLOY "vn_tx_deploy"
#define KEY_VN_LLM_URL "vn_llm_url"
#define KEY_VN_LLM_KEY "vn_llm_key"
#define KEY_VN_LLM_DEPLOY "vn_llm_deploy"
#define KEY_VN_AUTO_PROCESS "vn_auto_proc"
#endif
#if HAS_AUDIO_INPUT
#define KEY_MIC_GAIN "mic_gain"
#define KEY_MIC_RUMBLE "mic_rumble"
#endif
#define KEY_WIFI_SSID      "wifi_ssid"
#define KEY_WIFI_PASS      "wifi_pass"
#define KEY_WIFI_FAILURE   "wifi_fail"
#define KEY_AP_PASSWORD    "ap_pass"
#define KEY_DEVICE_NAME    "device_name"
#define KEY_TIMEZONE       "timezone"
#define KEY_FIXED_IP       "fixed_ip"
#define KEY_SUBNET_MASK    "subnet_mask"
#define KEY_GATEWAY        "gateway"
#define KEY_DNS1           "dns1"
#define KEY_DNS2           "dns2"
#define KEY_MQTT_HOST      "mqtt_host"
#define KEY_MQTT_PORT      "mqtt_port"
#define KEY_MQTT_USER      "mqtt_user"
#define KEY_MQTT_PASS      "mqtt_pass"
#define KEY_HA_URL         "ha_url"
#define KEY_HA_TOKEN       "ha_token"
#if HAS_HA_NATIVE_API
#define KEY_HA_API_KEY     "ha_api_key"
#endif
#if HAS_HA_ASSIST_SATELLITE
#define KEY_HA_ASSIST_MODE "ha_asst_mode"
#define KEY_HA_SAT_START   "ha_sat_start"
#endif
#define KEY_OPERATING_MODE "op_mode"
#define KEY_DC_WAKE        "dc_wake_s"
#define KEY_MQTT_PUB       "mqtt_pub_s"
#define KEY_PORTAL_IDLE    "portal_idle"
#if HAS_AUTO_SHUTDOWN
#define KEY_AUTO_SHUTDOWN "auto_shutdown"
#endif
#define KEY_WIFI_BACKOFF_MAX "wifi_bomax"
#define KEY_MQTT_SCOPE     "mqtt_scope"
#define KEY_BACKLIGHT_BRIGHTNESS "bl_bright"
#define KEY_DISPLAY_ROTATION "disp_rot"
#if HAS_DISPLAY
#define KEY_BOOT_APPEARANCE_FONT "boot_font"
#define KEY_BOOT_APPEARANCE_TEXT "boot_text"
#define KEY_BOOT_APPEARANCE_BG "boot_bg"
#if HAS_BOOT_LOGO
#define KEY_BOOT_LOGO_SLOT "boot_logo"
#endif
#endif
#if HAS_CAMERA
#define KEY_CAMERA_JPEG_QUALITY "cam_jpg_q"
#define KEY_CAMERA_FEED_TARGET_FPS "cam_fps"
#define KEY_CAMERA_MOTION_ENABLED "cam_mot_en"
#define KEY_CAMERA_MOTION_ANALYZE_EVERY "cam_mot_div"
#define KEY_CAMERA_MOTION_FPS_LEGACY "cam_mot_fps"
#define KEY_CAMERA_MOTION_SENSITIVITY "cam_mot_sens"
#define KEY_CAMERA_PRESENCE_HOLD "cam_prs_hold"
#if HAS_DISPLAY
#define KEY_CAMERA_MOTION_KEEP_DISPLAY_AWAKE "cam_mot_wake"
#endif
#define KEY_CAMERA_ROTATION "cam_rot"
#define KEY_CAMERA_OUTPUT_WIDTH "cam_out_w"
#define KEY_CAMERA_OUTPUT_HEIGHT "cam_out_h"
#define KEY_CAMERA_EXPOSURE_LINES "cam_exp"
#define KEY_CAMERA_WHITE_BALANCE_RED "cam_wb_r"
#define KEY_CAMERA_WHITE_BALANCE_BLUE "cam_wb_b"
#endif

#if HAS_BLE
#define KEY_BLE_BURST_COUNT     "ble_brst"
#define KEY_BLE_ADV_INTERVAL_MS "ble_adv"
#endif

// Web portal Basic Auth
#define KEY_BASIC_AUTH_ENABLED "ba_en"
#define KEY_BASIC_AUTH_USER    "ba_user"
#define KEY_BASIC_AUTH_PASS    "ba_pass"
// MCP server (Model Context Protocol)
#if HAS_MCP
#define KEY_MCP_ENABLED        "mcp_en"
#define KEY_MCP_CTRL_EN        "mcp_ctrl_en"
#define KEY_MCP_AUTH_EN        "mcp_auth_en"
#define KEY_MCP_TOKEN          "mcp_token"
#endif
#if HAS_BLE_HID || HAS_USB_HID
#define KEY_KEYBOARD_TRANSPORT "kbd_transport"
#define KEY_KEYBOARD_LAYOUT "kbd_layout"
#endif
#if HAS_BLE_HID
#define KEY_BLE_OWNER      "ble_owner"
#define KEY_BLE_OWNER_ADDR "ble_oaddr"
#endif
#if HAS_DISPLAY
#define KEY_SCREEN_SAVER_ENABLED "ss_en"
#define KEY_SCREEN_SAVER_TIMEOUT "ss_to"
#define KEY_SCREEN_SAVER_FADE_OUT "ss_fo"
#define KEY_SCREEN_SAVER_FADE_IN "ss_fi"
#define KEY_SCREEN_SAVER_WAKE_TOUCH "ss_wt"
#define KEY_SCREEN_SAVER_WAKE_BINDING "ss_wb"
#define KEY_IDLE_SCREEN_ENABLED "idle_en"
#define KEY_IDLE_SCREEN_TIMEOUT "idle_to"
#define KEY_IDLE_SCREEN_PAD "idle_pad"
#endif
#if HAS_LVGL_EPAPER
#define KEY_EPAPER_PANEL_MODE "ep_mode"
#define KEY_EPAPER_BIND "ep_bind"
#define KEY_EPAPER_MIN "ep_min"
#define KEY_EPAPER_CLOCK_MINUTE "ep_clock"
#define KEY_EPAPER_THRESHOLD "ep_thr"
#define KEY_EPAPER_BW_CONVERSION "ep_bw_conv"
#define KEY_EPAPER_BW_THRESHOLD "ep_bw_thr"
#define KEY_EPAPER_VCOM "ep_vcom"
#endif
#if HAS_AUDIO
#define KEY_AUDIO_VOLUME   "audio_vol"
#define KEY_AUDIO_IDLE_MUTE "audio_idle_mute"
#define KEY_AUDIO_WAKE_DELAY "audio_wake_ms"
#define KEY_TAP_BEEP       "tap_beep"
#define KEY_LP_BEEP        "lp_beep"
#endif
#define KEY_MAGIC          "magic"

static Preferences preferences;
static std::atomic<bool> g_config_save_in_progress{false};

struct ConfigSaveGuard {
		bool admitted = false;
		bool locked = false;
		bool begin() {
				bool expected = false;
				locked = g_config_save_in_progress.compare_exchange_strong(expected, true, std::memory_order_acq_rel);
				if (!locked) return false;
				admitted = ota_activity_try_begin_config_write();
				return admitted;
		}
		~ConfigSaveGuard() {
				if (admitted) ota_activity_finish_config_write();
				if (locked) g_config_save_in_progress.store(false, std::memory_order_release);
		}
};

#if HAS_DISPLAY || HAS_AUDIO
static bool save_current_level(DeviceConfig *config, const char* key, uint8_t value, uint8_t* saved_value) {
		if (!config || !saved_value || value > 100) return false;
		ConfigSaveGuard guard;
		if (!guard.begin()) return false;
		Serial.flush();
		delay(1);
		if (!preferences.begin(CONFIG_NAMESPACE, false)) return false;
		const bool saved = preferences.putUChar(key, value) == sizeof(uint8_t);
		preferences.end();
		if (saved) *saved_value = value;
		return saved;
}
#endif

#if HAS_DISPLAY
bool config_manager_save_brightness(DeviceConfig *config, uint8_t brightness) {
		if (!config) return false;
		if (brightness < MIN_USER_BRIGHTNESS) return false;
		return save_current_level(config, KEY_BACKLIGHT_BRIGHTNESS, brightness, &config->backlight_brightness);
}

bool config_manager_save_current_brightness(DeviceConfig *config) {
		return config_manager_save_brightness(config, screen_saver_manager_get_brightness());
}
#endif

#if HAS_AUDIO
bool config_manager_save_volume(DeviceConfig *config, uint8_t volume) {
		if (!config) return false;
		return save_current_level(config, KEY_AUDIO_VOLUME, volume, &config->audio_volume);
}

bool config_manager_save_current_volume(DeviceConfig *config) {
		return config_manager_save_volume(config, audio_get_volume());
}
#endif

#if HAS_LVGL_EPAPER
static portMUX_TYPE epaper_refresh_settings_mux = portMUX_INITIALIZER_UNLOCKED;
static EpaperRefreshSettings epaper_refresh_settings = {};

static EpaperRefreshSettings epaper_refresh_defaults() {
		return {
				EPAPER_DEFAULT_RENDER_MODE,
				DISPLAY_BINDING_REFRESH_INTERVAL_MS,
				EPAPER_MIN_REFRESH_INTERVAL_MS,
				true,
				EPAPER_DEFAULT_FULL_REFRESH_THRESHOLD,
				MONOCHROME_CONVERSION_THRESHOLD,
				MONOCHROME_THRESHOLD,
		};
}

void config_manager_apply_epaper_refresh_defaults(DeviceConfig* config) {
		if (!config) return;
		const EpaperRefreshSettings defaults = epaper_refresh_defaults();
		config->epaper_render_mode = defaults.epaper_render_mode;
		config->epaper_binding_refresh_interval_ms = defaults.epaper_binding_refresh_interval_ms;
		config->epaper_min_refresh_interval_ms = defaults.epaper_min_refresh_interval_ms;
		config->epaper_refresh_clock_on_minute_boundary = defaults.epaper_refresh_clock_on_minute_boundary;
		config->epaper_full_refresh_threshold = defaults.epaper_full_refresh_threshold;
		config->epaper_bw_conversion = defaults.epaper_bw_conversion;
		config->epaper_bw_threshold = defaults.epaper_bw_threshold;
}

static EpaperRefreshSettings epaper_refresh_from_config(const DeviceConfig* config) {
		return {
				config->epaper_render_mode,
				config->epaper_binding_refresh_interval_ms,
				config->epaper_min_refresh_interval_ms,
				config->epaper_refresh_clock_on_minute_boundary,
				config->epaper_full_refresh_threshold,
				config->epaper_bw_conversion,
				config->epaper_bw_threshold,
		};
}

bool config_manager_validate_epaper_refresh_settings(const EpaperRefreshSettings& settings) {
		return config_manager_epaper_mode_supported(settings.epaper_render_mode) &&
				settings.epaper_bw_conversion <= MONOCHROME_CONVERSION_BLUE_NOISE &&
				settings.epaper_bw_threshold > 0 &&
				settings.epaper_binding_refresh_interval_ms >= EPAPER_BINDING_REFRESH_INTERVAL_MIN_MS &&
				settings.epaper_binding_refresh_interval_ms <= EPAPER_BINDING_REFRESH_INTERVAL_MAX_MS &&
				settings.epaper_min_refresh_interval_ms >= EPAPER_REFRESH_INTERVAL_MIN_MS &&
				settings.epaper_min_refresh_interval_ms <= EPAPER_REFRESH_INTERVAL_MAX_MS;
}

bool config_manager_normalize_epaper_refresh_settings(DeviceConfig* config) {
		if (!config) return false;
		const EpaperRefreshSettings defaults = epaper_refresh_defaults();
		bool changed = false;
		if (!config_manager_epaper_mode_supported(config->epaper_render_mode)) {
				config->epaper_render_mode = defaults.epaper_render_mode;
				changed = true;
		}
		const auto normalize_interval = [&changed](uint32_t& value, uint32_t min_value, uint32_t max_value,
																				uint32_t default_value) {
				if (value < min_value || value > max_value) {
						value = default_value;
						changed = true;
				}
		};
		if (config->epaper_bw_conversion > MONOCHROME_CONVERSION_BLUE_NOISE) {
				config->epaper_bw_conversion = defaults.epaper_bw_conversion;
				changed = true;
		}
		if (!config->epaper_bw_threshold) {
				config->epaper_bw_threshold = defaults.epaper_bw_threshold;
				changed = true;
		}
		normalize_interval(config->epaper_binding_refresh_interval_ms,
				EPAPER_BINDING_REFRESH_INTERVAL_MIN_MS, EPAPER_BINDING_REFRESH_INTERVAL_MAX_MS,
				defaults.epaper_binding_refresh_interval_ms);
		normalize_interval(config->epaper_min_refresh_interval_ms,
				EPAPER_REFRESH_INTERVAL_MIN_MS, EPAPER_REFRESH_INTERVAL_MAX_MS,
				defaults.epaper_min_refresh_interval_ms);
		return changed;
}

void config_manager_publish_epaper_refresh_settings(const DeviceConfig* config) {
		if (!config) return;
		const EpaperRefreshSettings settings = epaper_refresh_from_config(config);
		portENTER_CRITICAL(&epaper_refresh_settings_mux);
		epaper_refresh_settings = settings;
		portEXIT_CRITICAL(&epaper_refresh_settings_mux);
}

EpaperRefreshSettings config_manager_get_epaper_refresh_settings() {
		EpaperRefreshSettings settings;
		portENTER_CRITICAL(&epaper_refresh_settings_mux);
		settings = epaper_refresh_settings;
		portEXIT_CRITICAL(&epaper_refresh_settings_mux);
		return settings;
}
#endif

// Initialize NVS
bool config_manager_init() {
		LOGT("Config", "NVS init start");
		esp_err_t err = nvs_flash_init();
#if !(HAS_DISPLAY && HAS_FILESYSTEM)
		if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
				LOGW("Config", "NVS init error (%d) - erasing NVS", (int)err);
				nvs_flash_erase();
				err = nvs_flash_init();
		}
#endif

		if (err != ESP_OK) {
				LOGE("Config", "NVS init FAILED (%d)", (int)err);
				return false;
		}

		LOGT("Config", "NVS init OK");
		return true;
}

// Get default device name with unique chip ID
String config_manager_get_default_device_name() {
		uint32_t chipId = 0;
		for (int i = 0; i < 17; i = i + 8) {
				chipId |= ((ESP.getEfuseMac() >> (40 - i)) & 0xff) << i;
		}
		char name[40];
		snprintf(name, sizeof(name), "%s %04X", device_class_get_full_name(), (uint16_t)(chipId & 0xFFFF));
		return String(name);
}

// Sanitize device name for mDNS (lowercase, alphanumeric + hyphens only)
void config_manager_sanitize_device_name(const char *input, char *output, size_t max_len) {
		if (!input || !output || max_len == 0) return;
		
		size_t j = 0;
		for (size_t i = 0; input[i] != '\0' && j < max_len - 1; i++) {
				char c = input[i];
				
				// Convert to lowercase
				if (c >= 'A' && c <= 'Z') {
						c = c + ('a' - 'A');
				}
				
				// Keep alphanumeric and convert spaces/special chars to hyphens
				if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
						output[j++] = c;
				} else if (c == ' ' || c == '_' || c == '-') {
						// Don't add hyphen if previous char was already a hyphen
						if (j > 0 && output[j-1] != '-') {
								output[j++] = '-';
						}
				}
		}
		
		// Remove trailing hyphen if present
		if (j > 0 && output[j-1] == '-') {
				j--;
		}
		
		output[j] = '\0';
}

// Load configuration from NVS
bool config_manager_load(DeviceConfig *config) {
		if (!config) {
				LOGE("Config", "Load failed: NULL pointer");
				return false;
		}

		strlcpy(config->wifi_failure_mode, "ap", sizeof(config->wifi_failure_mode));
		config->ap_password[0] = '\0';
#if HAS_AUDIO_INPUT
		config->microphone_gain_db = 0;
		config->microphone_reduce_rumble = false;
#endif
#if HAS_VOICE_NOTES
		config->voice_notes = {};
#endif
#if HAS_HA_ASSIST_SATELLITE
		config->ha_assist_transport = CONFIG_HA_ASSIST_TRANSPORT_DIRECT;
		config->ha_satellite_allow_start_conversation = true;
#endif
#if HAS_HA_NATIVE_API
		memset(config->ha_api_key, 0, sizeof(config->ha_api_key));
		config->ha_api_key_set = false;
#endif
#if HAS_EXTERNAL_DATA
		config->external_data = {};
#endif

		#if HAS_BLE
		config->ble_burst_count = BLE_TELEMETRY_DEFAULT_BURST_COUNT;
		config->ble_adv_interval_ms = BLE_TELEMETRY_DEFAULT_ADV_INTERVAL_MS;
		#endif
#if HAS_BLE || HAS_BLE_HID
		config->bluetooth_tx_power_dbm = CONFIG_DEFAULT_BLUETOOTH_TX_POWER_DBM;
		config->bthome_event = {};
#endif

#if HAS_DISPLAY
		config->boot_appearance_font_size = BOOT_APPEARANCE_DEFAULT_FONT_SIZE;
		config->boot_appearance_text_color = CONFIG_BOOT_COLOR_INHERIT;
		config->boot_appearance_background_color = CONFIG_BOOT_COLOR_INHERIT;
#if HAS_BOOT_LOGO
		config->boot_logo_slot = CONFIG_BOOT_LOGO_SLOT_NONE;
#endif
#endif

		#if HAS_BLE_HID || HAS_USB_HID
		config->keyboard_transport = keyboard_transport_default(HAS_BLE_HID, HAS_USB_HID);
		config->keyboard_layout = KeyboardLayout::Us;
		#endif

		#if HAS_AUDIO
		config->audio_volume = AUDIO_DEFAULT_VOLUME;
		config->audio_idle_mute = true;
		config->audio_wake_delay_ms = AUDIO_WAKE_DELAY_DEFAULT_MS;
		strlcpy(config->tap_beep, "500:40", CONFIG_BEEP_PATTERN_MAX_LEN);
		strlcpy(config->lp_beep, "500:40 60 1000:40", CONFIG_BEEP_PATTERN_MAX_LEN);
		#endif

		#if HAS_LVGL_EPAPER
		config->epaper_vcom_mv = 0;
		config_manager_apply_epaper_refresh_defaults(config);
		config_manager_publish_epaper_refresh_settings(config);
		#endif

		// Defaults must also apply when the NVS namespace does not exist yet.
		config->backlight_brightness = 100;
		config->mqtt_port = 0;

		strlcpy(config->operating_mode, "always_on", CONFIG_OPERATING_MODE_MAX_LEN);
		config->duty_cycle_wake_seconds = 120;
		config->mqtt_publish_interval_seconds = 120;
		config->portal_idle_timeout_seconds = CONFIG_DEFAULT_PORTAL_IDLE_SECONDS;
#if HAS_AUTO_SHUTDOWN
		config->auto_shutdown_timeout_seconds = AUTO_SHUTDOWN_DEFAULT_SECONDS;
#endif
		config->wifi_backoff_max_seconds = 900;

		strlcpy(config->mqtt_publish_scope, "sensors_only", CONFIG_MQTT_SCOPE_MAX_LEN);

		config->basic_auth_enabled = false;
		config->basic_auth_username[0] = '\0';
		config->basic_auth_password[0] = '\0';

#if HAS_MCP
		config->mcp_enabled = false;
		config->mcp_control_enabled = false;
		config->mcp_authoring_enabled = false;
		config->mcp_token[0] = '\0';
#endif

		#if HAS_DISPLAY
		config->dialog_appearance = DialogTemplates{};
		device_dialog_set_templates(config->dialog_appearance);
		config->screen_saver_enabled = !HAS_EPAPER_PANEL || SCREENSAVER_BACKLIGHT_ONLY;
		config->screen_saver_timeout_seconds = SCREENSAVER_DEFAULT_TIMEOUT_SECONDS;
		config->screen_saver_fade_out_ms = SCREENSAVER_DEFAULT_FADE_OUT_MS;
		config->screen_saver_fade_in_ms = SCREENSAVER_DEFAULT_FADE_IN_MS;
		config->screen_saver_wake_on_touch = HAS_TOUCH;
		config->screen_saver_wake_binding[0] = '\0';
		config->idle_screen_enabled = false;
		config->idle_screen_timeout_seconds = 300;
		config->idle_screen_pad[0] = '\0';
		#endif

		#if HAS_CAMERA
		config->camera_jpeg_quality = CAMERA_JPEG_QUALITY_DEFAULT;
		config->camera_feed_target_fps = CAMERA_FEED_TARGET_FPS_DEFAULT;
		config->camera_motion_enabled = false;
		config->camera_motion_analyze_every_nth_frame = CAMERA_MOTION_ANALYZE_EVERY_DEFAULT;
		config->camera_motion_sensitivity = CAMERA_MOTION_SENSITIVITY_DEFAULT;
		config->camera_presence_hold_seconds = CAMERA_PRESENCE_HOLD_SECONDS_DEFAULT;
		#if HAS_DISPLAY
		config->camera_motion_keep_display_awake = false;
		#endif
		config->camera_rotation = CAMERA_ROTATION_DEFAULT;
		config->camera_output_width = CAMERA_OUTPUT_WIDTH_DEFAULT;
		config->camera_output_height = CAMERA_OUTPUT_HEIGHT_DEFAULT;
		config->camera_exposure_lines = CAMERA_EXPOSURE_LINES_DEFAULT;
		config->camera_white_balance_red_q8 = CAMERA_WHITE_BALANCE_Q8_DEFAULT;
		config->camera_white_balance_blue_q8 = CAMERA_WHITE_BALANCE_Q8_DEFAULT;
		#endif

		device_class_dispatch_config_defaults(config);

		LOGT("Config", "Load start");

		if (!preferences.begin(CONFIG_NAMESPACE, true)) { // Read-only mode
				LOGE("Config", "Preferences begin failed");
				return false;
		}

		uint32_t magic = preferences.getUInt(KEY_MAGIC, 0);
		if (magic != CONFIG_MAGIC) {
				preferences.end();
				LOGW("Config", "No config found");
				return false;
		}
		
		// Load WiFi settings
#if HAS_AUDIO_INPUT
		config->microphone_gain_db = preferences.getChar(KEY_MIC_GAIN, 0);
		config->microphone_reduce_rumble = preferences.getBool(KEY_MIC_RUMBLE, false);
		if (config->microphone_gain_db < -12 || config->microphone_gain_db > 24) {
				LOGW("Config", "Invalid stored microphone gain; using 0 dB");
				config->microphone_gain_db = 0;
		}
#endif
#if HAS_VOICE_NOTES
		preferences.getString(KEY_VN_TX_URL, config->voice_notes.transcription.endpoint,
				sizeof(config->voice_notes.transcription.endpoint));
		preferences.getString(KEY_VN_TX_KEY, config->voice_notes.transcription.api_key,
				sizeof(config->voice_notes.transcription.api_key));
		preferences.getString(KEY_VN_TX_DEPLOY, config->voice_notes.transcription.deployment,
				sizeof(config->voice_notes.transcription.deployment));
		preferences.getString(KEY_VN_LLM_URL, config->voice_notes.llm.endpoint,
				sizeof(config->voice_notes.llm.endpoint));
		preferences.getString(KEY_VN_LLM_KEY, config->voice_notes.llm.api_key,
				sizeof(config->voice_notes.llm.api_key));
		preferences.getString(KEY_VN_LLM_DEPLOY, config->voice_notes.llm.deployment,
				sizeof(config->voice_notes.llm.deployment));
		config->voice_notes.auto_process = preferences.getBool(KEY_VN_AUTO_PROCESS, false);
#endif
#if HAS_EXTERNAL_DATA
		if (preferences.isKey(KEY_EXTERNAL_DATA)) {
				if (preferences.getBytesLength(KEY_EXTERNAL_DATA) != sizeof(config->external_data) ||
						preferences.getBytes(KEY_EXTERNAL_DATA, &config->external_data,
								sizeof(config->external_data)) != sizeof(config->external_data) ||
						!external_data_config_valid(config->external_data)) {
						LOGE("Config", "Invalid stored external data sources");
						config->external_data = {};
						preferences.end();
						return false;
				}
		}
#endif
		preferences.getString(KEY_WIFI_SSID, config->wifi_ssid, CONFIG_SSID_MAX_LEN);
		preferences.getString(KEY_WIFI_PASS, config->wifi_password, CONFIG_PASSWORD_MAX_LEN);
		preferences.getString(KEY_WIFI_FAILURE, config->wifi_failure_mode, CONFIG_WIFI_FAILURE_MODE_MAX_LEN);
		preferences.getString(KEY_AP_PASSWORD, config->ap_password, CONFIG_AP_PASSWORD_MAX_LEN);
		
		// Load device settings
		String default_name = config_manager_get_default_device_name();
		preferences.getString(KEY_DEVICE_NAME, config->device_name, CONFIG_DEVICE_NAME_MAX_LEN);
		preferences.getString(KEY_TIMEZONE, config->timezone, CONFIG_TIMEZONE_MAX_LEN);
		if (!time_service_timezone_valid(config->timezone)) strlcpy(config->timezone, "UTC0", sizeof(config->timezone));
		if (strlen(config->device_name) == 0) {
				strlcpy(config->device_name, default_name.c_str(), CONFIG_DEVICE_NAME_MAX_LEN);
		}
		
		// Load fixed IP settings
		preferences.getString(KEY_FIXED_IP, config->fixed_ip, CONFIG_IP_STR_MAX_LEN);
		preferences.getString(KEY_SUBNET_MASK, config->subnet_mask, CONFIG_IP_STR_MAX_LEN);
		preferences.getString(KEY_GATEWAY, config->gateway, CONFIG_IP_STR_MAX_LEN);
		preferences.getString(KEY_DNS1, config->dns1, CONFIG_IP_STR_MAX_LEN);
		preferences.getString(KEY_DNS2, config->dns2, CONFIG_IP_STR_MAX_LEN);

		// Load MQTT settings (all optional)
		preferences.getString(KEY_MQTT_HOST, config->mqtt_host, CONFIG_MQTT_HOST_MAX_LEN);
		config->mqtt_port = preferences.getUShort(KEY_MQTT_PORT, 0);
		preferences.getString(KEY_MQTT_USER, config->mqtt_username, CONFIG_MQTT_USERNAME_MAX_LEN);
		preferences.getString(KEY_MQTT_PASS, config->mqtt_password, CONFIG_MQTT_PASSWORD_MAX_LEN);

		// Load Home Assistant REST API settings (optional)
		preferences.getString(KEY_HA_URL, config->ha_url, CONFIG_HA_URL_MAX_LEN);
		preferences.getString(KEY_HA_TOKEN, config->ha_token, CONFIG_HA_TOKEN_MAX_LEN);
#if HAS_HA_ASSIST_SATELLITE
		config->ha_assist_transport = preferences.getUChar(KEY_HA_ASSIST_MODE, CONFIG_HA_ASSIST_TRANSPORT_DIRECT) ==
				CONFIG_HA_ASSIST_TRANSPORT_SATELLITE ? CONFIG_HA_ASSIST_TRANSPORT_SATELLITE : CONFIG_HA_ASSIST_TRANSPORT_DIRECT;
		config->ha_satellite_allow_start_conversation = preferences.getBool(KEY_HA_SAT_START, true);
#endif
#if HAS_HA_NATIVE_API
		if (preferences.isKey(KEY_HA_API_KEY)) {
				config->ha_api_key_set = preferences.getBytesLength(KEY_HA_API_KEY) == sizeof(config->ha_api_key) &&
						preferences.getBytes(KEY_HA_API_KEY, config->ha_api_key, sizeof(config->ha_api_key)) ==
								sizeof(config->ha_api_key);
				if (!config->ha_api_key_set) {
						memset(config->ha_api_key, 0, sizeof(config->ha_api_key));
						LOGE("Config", "Could not load the ESPHome encryption key");
				}
		}
#endif

		// Load power settings
		preferences.getString(KEY_OPERATING_MODE, config->operating_mode, CONFIG_OPERATING_MODE_MAX_LEN);
		if (strlen(config->operating_mode) == 0) {
				strlcpy(config->operating_mode, "always_on", CONFIG_OPERATING_MODE_MAX_LEN);
		}

		config->duty_cycle_wake_seconds = preferences.getUShort(KEY_DC_WAKE, 120);
		config->mqtt_publish_interval_seconds = preferences.getUShort(KEY_MQTT_PUB, 120);
		config->portal_idle_timeout_seconds = preferences.getUShort(KEY_PORTAL_IDLE, CONFIG_DEFAULT_PORTAL_IDLE_SECONDS);
#if HAS_AUTO_SHUTDOWN
		config->auto_shutdown_timeout_seconds = preferences.getUShort(KEY_AUTO_SHUTDOWN, AUTO_SHUTDOWN_DEFAULT_SECONDS);
#endif
		config->wifi_backoff_max_seconds = preferences.getUShort(KEY_WIFI_BACKOFF_MAX, 900);

		preferences.getString(KEY_MQTT_SCOPE, config->mqtt_publish_scope, CONFIG_MQTT_SCOPE_MAX_LEN);
		if (strlen(config->mqtt_publish_scope) == 0) {
				strlcpy(config->mqtt_publish_scope, "sensors_only", CONFIG_MQTT_SCOPE_MAX_LEN);
		}

		#if HAS_BLE
		config->ble_burst_count = preferences.getUChar(KEY_BLE_BURST_COUNT, BLE_TELEMETRY_DEFAULT_BURST_COUNT);
		config->ble_adv_interval_ms = preferences.getUShort(KEY_BLE_ADV_INTERVAL_MS, BLE_TELEMETRY_DEFAULT_ADV_INTERVAL_MS);
		#endif
#if HAS_BLE || HAS_BLE_HID
		const auto bluetooth = bthome::load_bluetooth_settings(preferences, CONFIG_DEFAULT_BLUETOOTH_TX_POWER_DBM);
		config->bluetooth_tx_power_dbm = bluetooth.tx_power_dbm;
		config->bthome_event = bluetooth.events;
#endif
		
		// Load display settings
		config->backlight_brightness = preferences.getUChar(KEY_BACKLIGHT_BRIGHTNESS, 100);
		config->display_rotation = preferences.getUChar(KEY_DISPLAY_ROTATION, 0);
		if (config->display_rotation > 3) config->display_rotation = 0;
#if HAS_DISPLAY
		config->boot_appearance_font_size = preferences.getUChar(
				KEY_BOOT_APPEARANCE_FONT, BOOT_APPEARANCE_DEFAULT_FONT_SIZE);
		switch (config->boot_appearance_font_size) {
				case 0: case 12: case 14: case 18: case 24: case 32: case 36: break;
				default: config->boot_appearance_font_size = BOOT_APPEARANCE_DEFAULT_FONT_SIZE; break;
		}
		config->boot_appearance_text_color = preferences.getUInt(
				KEY_BOOT_APPEARANCE_TEXT, CONFIG_BOOT_COLOR_INHERIT);
		if (config->boot_appearance_text_color != CONFIG_BOOT_COLOR_INHERIT &&
				config->boot_appearance_text_color > 0xFFFFFFUL) {
				config->boot_appearance_text_color = CONFIG_BOOT_COLOR_INHERIT;
		}
		config->boot_appearance_background_color = preferences.getUInt(
				KEY_BOOT_APPEARANCE_BG, CONFIG_BOOT_COLOR_INHERIT);
		if (config->boot_appearance_background_color != CONFIG_BOOT_COLOR_INHERIT &&
				config->boot_appearance_background_color > 0xFFFFFFUL) {
				config->boot_appearance_background_color = CONFIG_BOOT_COLOR_INHERIT;
		}
#if HAS_BOOT_LOGO
		config->boot_logo_slot = preferences.getUChar(KEY_BOOT_LOGO_SLOT, CONFIG_BOOT_LOGO_SLOT_NONE);
		if (config->boot_logo_slot > 1 && config->boot_logo_slot != CONFIG_BOOT_LOGO_SLOT_NONE) {
				config->boot_logo_slot = CONFIG_BOOT_LOGO_SLOT_NONE;
		}
#endif
#endif
		LOGT("Config", "Loaded brightness: %d%%", config->backlight_brightness);
		LOGT("Config", "Display rotation offset: %u quarter turns", config->display_rotation);

		// Load Basic Auth settings
		config->basic_auth_enabled = preferences.getBool(KEY_BASIC_AUTH_ENABLED, false);
		preferences.getString(KEY_BASIC_AUTH_USER, config->basic_auth_username, CONFIG_BASIC_AUTH_USERNAME_MAX_LEN);
		preferences.getString(KEY_BASIC_AUTH_PASS, config->basic_auth_password, CONFIG_BASIC_AUTH_PASSWORD_MAX_LEN);

		// Load MCP server settings
#if HAS_MCP
		config->mcp_enabled = preferences.getBool(KEY_MCP_ENABLED, false);
		config->mcp_control_enabled = preferences.getBool(KEY_MCP_CTRL_EN, false);
		config->mcp_authoring_enabled = preferences.getBool(KEY_MCP_AUTH_EN, false);
		config->mcp_token[0] = '\0';
		preferences.getString(KEY_MCP_TOKEN, config->mcp_token, CONFIG_MCP_TOKEN_MAX_LEN);
#endif

		#if HAS_BLE_HID || HAS_USB_HID
		config->keyboard_transport = keyboard_transport_default(HAS_BLE_HID, HAS_USB_HID);
		config->keyboard_transport = keyboard_transport_resolve(
			static_cast<KeyboardTransport>(preferences.getUChar(KEY_KEYBOARD_TRANSPORT,
				static_cast<uint8_t>(config->keyboard_transport))), HAS_BLE_HID, HAS_USB_HID);
		const uint8_t stored_layout = preferences.getUChar(KEY_KEYBOARD_LAYOUT, 0);
		if (!keyboard_layout_name(static_cast<KeyboardLayout>(stored_layout))) {
			LOGW("Config", "Invalid stored keyboard layout; using US");
			config->keyboard_layout = KeyboardLayout::Us;
		} else {
			config->keyboard_layout = static_cast<KeyboardLayout>(stored_layout);
		}
		#endif

		#if HAS_AUDIO
		config->audio_volume = preferences.getUChar(KEY_AUDIO_VOLUME, config->audio_volume);
		config->audio_idle_mute = preferences.getBool(KEY_AUDIO_IDLE_MUTE, config->audio_idle_mute);
		config->audio_wake_delay_ms = preferences.getUShort(KEY_AUDIO_WAKE_DELAY, config->audio_wake_delay_ms);
		if (config->audio_wake_delay_ms > AUDIO_WAKE_DELAY_MAX_MS) config->audio_wake_delay_ms = AUDIO_WAKE_DELAY_MAX_MS;
		if (preferences.isKey(KEY_TAP_BEEP)) {
			preferences.getString(KEY_TAP_BEEP, config->tap_beep, CONFIG_BEEP_PATTERN_MAX_LEN);
		}
		if (preferences.isKey(KEY_LP_BEEP)) {
			preferences.getString(KEY_LP_BEEP, config->lp_beep, CONFIG_BEEP_PATTERN_MAX_LEN);
		}
		#endif

		#if HAS_DISPLAY
		config->dialog_appearance = DialogTemplates{};
		{
				BasicJsonDocument<PsramJsonAllocator> dialog_doc(4096);
				const String stored = preferences.getString("dialogs", "");
				if (stored.length()) {
						const auto error = deserializeJson(dialog_doc, stored);
						const char* validation = error ? "invalid stored JSON" :
							dialog_appearance_read(dialog_doc.as<JsonObjectConst>(), config->dialog_appearance);
						if (validation) LOGW("Config", "Dialog appearance: %s; using defaults", validation);
				}
				device_dialog_set_templates(config->dialog_appearance);
		}
		// Load screen saver settings
		#if SCREENSAVER_BACKLIGHT_ONLY
		config->screen_saver_enabled = true;
		#else
		config->screen_saver_enabled = preferences.getBool(KEY_SCREEN_SAVER_ENABLED, config->screen_saver_enabled);
		#endif
		config->screen_saver_timeout_seconds = preferences.getUShort(KEY_SCREEN_SAVER_TIMEOUT, config->screen_saver_timeout_seconds);
		config->screen_saver_fade_out_ms = preferences.getUShort(KEY_SCREEN_SAVER_FADE_OUT, config->screen_saver_fade_out_ms);
		config->screen_saver_fade_in_ms = preferences.getUShort(KEY_SCREEN_SAVER_FADE_IN, config->screen_saver_fade_in_ms);
		config->screen_saver_wake_on_touch = preferences.getBool(KEY_SCREEN_SAVER_WAKE_TOUCH, config->screen_saver_wake_on_touch);
		preferences.getString(KEY_SCREEN_SAVER_WAKE_BINDING, config->screen_saver_wake_binding, CONFIG_SS_WAKE_BINDING_MAX_LEN);
		config->idle_screen_enabled = preferences.getBool(KEY_IDLE_SCREEN_ENABLED, false);
		config->idle_screen_timeout_seconds = preferences.getUShort(KEY_IDLE_SCREEN_TIMEOUT, 300);
		preferences.getString(KEY_IDLE_SCREEN_PAD, config->idle_screen_pad, CONFIG_IDLE_SCREEN_PAD_MAX_LEN);
		#endif

		#if HAS_LVGL_EPAPER
		config_manager_apply_epaper_refresh_defaults(config);
		config->epaper_render_mode = preferences.getUChar(KEY_EPAPER_PANEL_MODE, config->epaper_render_mode);
		config->epaper_binding_refresh_interval_ms = preferences.getUInt(KEY_EPAPER_BIND, config->epaper_binding_refresh_interval_ms);
		config->epaper_min_refresh_interval_ms = preferences.getUInt(KEY_EPAPER_MIN, config->epaper_min_refresh_interval_ms);
		config->epaper_refresh_clock_on_minute_boundary = preferences.getBool(KEY_EPAPER_CLOCK_MINUTE, config->epaper_refresh_clock_on_minute_boundary);
		config->epaper_full_refresh_threshold = preferences.getUShort(KEY_EPAPER_THRESHOLD, config->epaper_full_refresh_threshold);
		config->epaper_bw_conversion = preferences.getUChar(KEY_EPAPER_BW_CONVERSION, config->epaper_bw_conversion);
		config->epaper_bw_threshold = preferences.getUChar(KEY_EPAPER_BW_THRESHOLD, config->epaper_bw_threshold);
		config->epaper_vcom_mv = preferences.getUShort(KEY_EPAPER_VCOM, 0);
		if (config->epaper_vcom_mv > EPAPER_VCOM_MAX_MV) {
				LOGW("Config", "Invalid persisted VCOM magnitude %u mV; using board default", config->epaper_vcom_mv);
				config->epaper_vcom_mv = 0;
		}
		if (config_manager_normalize_epaper_refresh_settings(config)) {
				LOGW("Config", "Normalized invalid persisted e-paper presentation settings");
		}
		#endif

		#if HAS_CAMERA
		config->camera_jpeg_quality = preferences.getUChar(KEY_CAMERA_JPEG_QUALITY, CAMERA_JPEG_QUALITY_DEFAULT);
		config->camera_feed_target_fps = preferences.getUChar(KEY_CAMERA_FEED_TARGET_FPS, CAMERA_FEED_TARGET_FPS_DEFAULT);
		config->camera_motion_enabled = preferences.getBool(KEY_CAMERA_MOTION_ENABLED, false);
		if (preferences.isKey(KEY_CAMERA_MOTION_ANALYZE_EVERY)) {
				config->camera_motion_analyze_every_nth_frame = preferences.getUChar(
						KEY_CAMERA_MOTION_ANALYZE_EVERY, CAMERA_MOTION_ANALYZE_EVERY_DEFAULT);
		} else if (preferences.isKey(KEY_CAMERA_MOTION_FPS_LEGACY)) {
				const uint8_t legacy_fps = preferences.getUChar(KEY_CAMERA_MOTION_FPS_LEGACY, 1);
				const uint8_t safe_fps = legacy_fps ? legacy_fps : 1;
				const uint8_t rounded_divider = static_cast<uint8_t>(
						(config->camera_feed_target_fps + safe_fps / 2) / safe_fps);
				config->camera_motion_analyze_every_nth_frame = constrain(
						rounded_divider, CAMERA_MOTION_ANALYZE_EVERY_MIN, CAMERA_MOTION_ANALYZE_EVERY_MAX);
		} else {
				config->camera_motion_analyze_every_nth_frame = CAMERA_MOTION_ANALYZE_EVERY_DEFAULT;
		}
		config->camera_motion_sensitivity = preferences.getUChar(KEY_CAMERA_MOTION_SENSITIVITY, CAMERA_MOTION_SENSITIVITY_DEFAULT);
		config->camera_presence_hold_seconds = preferences.getUShort(KEY_CAMERA_PRESENCE_HOLD, CAMERA_PRESENCE_HOLD_SECONDS_DEFAULT);
		#if HAS_DISPLAY
		config->camera_motion_keep_display_awake = preferences.getBool(KEY_CAMERA_MOTION_KEEP_DISPLAY_AWAKE, false);
		#endif
		config->camera_rotation = static_cast<CameraRotation>(
			preferences.getUShort(KEY_CAMERA_ROTATION, CAMERA_ROTATION_DEFAULT));
		config->camera_output_width = preferences.getUShort(KEY_CAMERA_OUTPUT_WIDTH, CAMERA_OUTPUT_WIDTH_DEFAULT);
		config->camera_output_height = preferences.getUShort(KEY_CAMERA_OUTPUT_HEIGHT, CAMERA_OUTPUT_HEIGHT_DEFAULT);
		config->camera_exposure_lines = preferences.getUShort(KEY_CAMERA_EXPOSURE_LINES, CAMERA_EXPOSURE_LINES_DEFAULT);
		config->camera_white_balance_red_q8 = preferences.getUShort(KEY_CAMERA_WHITE_BALANCE_RED, CAMERA_WHITE_BALANCE_Q8_DEFAULT);
		config->camera_white_balance_blue_q8 = preferences.getUShort(KEY_CAMERA_WHITE_BALANCE_BLUE, CAMERA_WHITE_BALANCE_Q8_DEFAULT);
		#endif

		// Let registered device classes load their own fields from the same
		// already-open namespace.
		device_class_dispatch_config_load(config, preferences);
		
		config->magic = magic;
		
		preferences.end();
		
		// Validate loaded config
		if (!config_manager_is_valid(config)) {
				LOGE("Config", "Invalid config");
				return false;
		}
		#if HAS_LVGL_EPAPER
		config_manager_publish_epaper_refresh_settings(config);
		#endif
		
		config_manager_print(config);
		LOGT("Config", "Load complete");
		return true;
}

#if HAS_EXTERNAL_DATA
static bool save_config_locked(DeviceConfig *config, const ExternalDataConfig* external_override) {
#else
static bool save_config_locked(const DeviceConfig *config) {
#endif
		if (!config) {
				LOGE("Config", "Save failed: NULL pointer");
				return false;
		}
		
		if (!config_manager_is_valid(config)) {
				LOGE("Config", "Save failed: Invalid config");
				return false;
		}
#if HAS_EXTERNAL_DATA
		const ExternalDataConfig& external = external_override ? *external_override : config->external_data;
		if (!external_data_config_valid(external)) {
				LOGE("Config", "Save failed: invalid external data sources");
				return false;
		}
#endif

		LOGT("Config", "Save start");
		// ESP32-P4 USB CDC keeps its TX ring buffer in external RAM. Let the
		// final logging ISR finish before Preferences starts flash writes, which
		// temporarily make that memory inaccessible.
		Serial.flush();
		delay(1);
		
		if (!preferences.begin(CONFIG_NAMESPACE, false)) {
				LOGE("Config", "Save failed: could not open NVS namespace");
				return false;
		}
#if HAS_VOICE_NOTES
		{
				const auto& vn = config->voice_notes;
				char* verify = static_cast<char*>(heap_caps_malloc(sizeof(vn.transcription.endpoint), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
				if (!verify) {
						LOGE("Config", "Voice Notes settings verification memory unavailable");
						preferences.end();
						return false;
				}
				const char* keys[] = {KEY_VN_TX_URL, KEY_VN_TX_KEY, KEY_VN_TX_DEPLOY,
						KEY_VN_LLM_URL, KEY_VN_LLM_KEY, KEY_VN_LLM_DEPLOY};
				const char* values[] = {vn.transcription.endpoint, vn.transcription.api_key,
						vn.transcription.deployment, vn.llm.endpoint, vn.llm.api_key, vn.llm.deployment};
				bool saved = true;
				for (size_t i = 0; i < 6; ++i) {
						preferences.putString(keys[i], values[i]);
						if (!preferences.getString(keys[i], verify, sizeof(vn.transcription.endpoint)) ||
								strcmp(verify, values[i]) != 0) {
								saved = false;
								break;
						}
				}
				if (preferences.putBool(KEY_VN_AUTO_PROCESS, vn.auto_process) != sizeof(uint8_t) ||
						preferences.getBool(KEY_VN_AUTO_PROCESS, !vn.auto_process) != vn.auto_process)
						saved = false;
				free(verify);
				if (!saved) {
						LOGE("Config", "Failed to persist Voice Notes settings");
						preferences.end();
						return false;
				}
		}
#endif
#if HAS_DISPLAY
		{
				BasicJsonDocument<PsramJsonAllocator> dialog_doc(4096);
				dialog_appearance_write(dialog_doc.to<JsonObject>(), config->dialog_appearance);
				String stored;
				if (dialog_doc.overflowed() || !serializeJson(dialog_doc, stored) ||
					preferences.putString("dialogs", stored) != stored.length()) {
						LOGE("Config", "Failed to persist dialog appearance");
						preferences.end();
						return false;
				}
		}
#endif
		
		bool writes_ok = true;
		const auto save_String = [](const char* key, const char* value) {
				return config_nvs_put_string(preferences, key, value);
		};
		const auto save_UChar = [](const char* key, uint8_t value) {
				return preferences.putUChar(key, value) == sizeof(value);
		};
		const auto save_UShort = [](const char* key, uint16_t value) {
				return preferences.putUShort(key, value) == sizeof(value);
		};
		const auto save_UInt = [](const char* key, uint32_t value) {
				return preferences.putUInt(key, value) == sizeof(value);
		};
		const auto save_Bool = [](const char* key, bool value) {
				return preferences.putBool(key, value) == sizeof(uint8_t);
		};
		// Save WiFi settings
		writes_ok = save_String(KEY_WIFI_SSID, config->wifi_ssid) && writes_ok;
		writes_ok = save_String(KEY_WIFI_PASS, config->wifi_password) && writes_ok;
		const bool wifi_failure_saved = save_String(KEY_WIFI_FAILURE, config->wifi_failure_mode);
		// putString() returns 0 for a successfully stored empty string, so
		// verify by read-back. getString() returns 0 on failure.
		preferences.putString(KEY_AP_PASSWORD, config->ap_password);
		char stored_ap_password[CONFIG_AP_PASSWORD_MAX_LEN] = {};
		const bool ap_password_saved = preferences.getString(KEY_AP_PASSWORD, stored_ap_password, sizeof(stored_ap_password)) > 0 &&
				strcmp(stored_ap_password, config->ap_password) == 0;
		if (!wifi_failure_saved || !ap_password_saved) {
				LOGE("Config", "Failed to persist Wi-Fi setup settings");
				preferences.end();
				return false;
		}
		
		// Save device settings
		writes_ok = save_String(KEY_DEVICE_NAME, config->device_name) && writes_ok;
		
		// Save fixed IP settings
		writes_ok = save_String(KEY_FIXED_IP, config->fixed_ip) && writes_ok;
		writes_ok = save_String(KEY_SUBNET_MASK, config->subnet_mask) && writes_ok;
		writes_ok = save_String(KEY_GATEWAY, config->gateway) && writes_ok;
		writes_ok = save_String(KEY_DNS1, config->dns1) && writes_ok;
		writes_ok = save_String(KEY_DNS2, config->dns2) && writes_ok;

		// Save MQTT settings
		writes_ok = save_String(KEY_MQTT_HOST, config->mqtt_host) && writes_ok;
		writes_ok = save_UShort(KEY_MQTT_PORT, config->mqtt_port) && writes_ok;
		writes_ok = save_String(KEY_MQTT_USER, config->mqtt_username) && writes_ok;
		writes_ok = save_String(KEY_MQTT_PASS, config->mqtt_password) && writes_ok;

		// Save Home Assistant REST API settings
		writes_ok = save_String(KEY_HA_URL, config->ha_url) && writes_ok;
		writes_ok = save_String(KEY_HA_TOKEN, config->ha_token) && writes_ok;
#if HAS_HA_ASSIST_SATELLITE
		writes_ok = save_UChar(KEY_HA_ASSIST_MODE, config->ha_assist_transport) && writes_ok;
		writes_ok = save_Bool(KEY_HA_SAT_START, config->ha_satellite_allow_start_conversation) && writes_ok;
#endif
#if HAS_HA_NATIVE_API
		if (config->ha_api_key_set)
				writes_ok = preferences.putBytes(KEY_HA_API_KEY, config->ha_api_key, sizeof(config->ha_api_key)) ==
						sizeof(config->ha_api_key) && writes_ok;
		else if (preferences.isKey(KEY_HA_API_KEY))
				writes_ok = preferences.remove(KEY_HA_API_KEY) && writes_ok;
#endif

		// Save power settings
		writes_ok = save_String(KEY_OPERATING_MODE, config->operating_mode) && writes_ok;
		writes_ok = save_UShort(KEY_DC_WAKE, config->duty_cycle_wake_seconds) && writes_ok;
		writes_ok = save_UShort(KEY_MQTT_PUB, config->mqtt_publish_interval_seconds) && writes_ok;
		writes_ok = save_UShort(KEY_PORTAL_IDLE, config->portal_idle_timeout_seconds) && writes_ok;
#if HAS_AUTO_SHUTDOWN
		if (preferences.putUShort(KEY_AUTO_SHUTDOWN, config->auto_shutdown_timeout_seconds) != sizeof(uint16_t)) {
				LOGE("Config", "Failed to persist auto-shutdown timeout");
				preferences.end();
				return false;
		}
#endif
		writes_ok = save_UShort(KEY_WIFI_BACKOFF_MAX, config->wifi_backoff_max_seconds) && writes_ok;

		writes_ok = save_String(KEY_MQTT_SCOPE, config->mqtt_publish_scope) && writes_ok;

		#if HAS_BLE
		writes_ok = save_UChar(KEY_BLE_BURST_COUNT, config->ble_burst_count) && writes_ok;
		writes_ok = save_UShort(KEY_BLE_ADV_INTERVAL_MS, config->ble_adv_interval_ms) && writes_ok;
		#endif

		// Save display settings
		LOGI("Config", "Saving brightness: %d%%", config->backlight_brightness);
		const bool brightness_saved = preferences.putUChar(KEY_BACKLIGHT_BRIGHTNESS, config->backlight_brightness) == sizeof(uint8_t);
		writes_ok = save_UChar(KEY_DISPLAY_ROTATION, config->display_rotation) && writes_ok;
#if HAS_DISPLAY
		const bool boot_font_saved = preferences.putUChar(
				KEY_BOOT_APPEARANCE_FONT, config->boot_appearance_font_size) == sizeof(uint8_t);
		const bool boot_text_saved = preferences.putUInt(
				KEY_BOOT_APPEARANCE_TEXT, config->boot_appearance_text_color) == sizeof(uint32_t);
		const bool boot_background_saved = preferences.putUInt(
				KEY_BOOT_APPEARANCE_BG, config->boot_appearance_background_color) == sizeof(uint32_t);
		if (!boot_font_saved) LOGE("Config", "Failed to persist boot appearance font size");
		if (!boot_text_saved) LOGE("Config", "Failed to persist boot appearance text color");
		if (!boot_background_saved) LOGE("Config", "Failed to persist boot appearance background color");
#if HAS_BOOT_LOGO
		const bool boot_logo_saved = preferences.putUChar(
				KEY_BOOT_LOGO_SLOT, config->boot_logo_slot) == sizeof(uint8_t);
		if (!boot_logo_saved) LOGE("Config", "Failed to persist boot logo selection");
#else
		const bool boot_logo_saved = true;
#endif
#else
		const bool boot_font_saved = true;
		const bool boot_text_saved = true;
		const bool boot_background_saved = true;
		const bool boot_logo_saved = true;
#endif

		// Save Basic Auth settings
		writes_ok = save_Bool(KEY_BASIC_AUTH_ENABLED, config->basic_auth_enabled) && writes_ok;
		writes_ok = save_String(KEY_BASIC_AUTH_USER, config->basic_auth_username) && writes_ok;
		writes_ok = save_String(KEY_BASIC_AUTH_PASS, config->basic_auth_password) && writes_ok;

		// Save MCP server settings
#if HAS_MCP
		writes_ok = save_Bool(KEY_MCP_ENABLED, config->mcp_enabled) && writes_ok;
		writes_ok = save_Bool(KEY_MCP_CTRL_EN, config->mcp_control_enabled) && writes_ok;
		writes_ok = save_Bool(KEY_MCP_AUTH_EN, config->mcp_authoring_enabled) && writes_ok;
		writes_ok = save_String(KEY_MCP_TOKEN, config->mcp_token) && writes_ok;
#endif

		#if HAS_BLE_HID || HAS_USB_HID
		writes_ok = save_UChar(KEY_KEYBOARD_TRANSPORT, static_cast<uint8_t>(config->keyboard_transport)) && writes_ok;
		writes_ok = save_UChar(KEY_KEYBOARD_LAYOUT, static_cast<uint8_t>(config->keyboard_layout)) && writes_ok;
		#endif

		#if HAS_AUDIO
		const bool volume_saved = preferences.putUChar(KEY_AUDIO_VOLUME, config->audio_volume) == sizeof(uint8_t);
		writes_ok = save_Bool(KEY_AUDIO_IDLE_MUTE, config->audio_idle_mute) && writes_ok;
		writes_ok = save_UShort(KEY_AUDIO_WAKE_DELAY, config->audio_wake_delay_ms) && writes_ok;
		writes_ok = save_String(KEY_TAP_BEEP, config->tap_beep) && writes_ok;
		writes_ok = save_String(KEY_LP_BEEP, config->lp_beep) && writes_ok;
		#endif

		#if HAS_DISPLAY
		// Save screen saver settings
		writes_ok = save_Bool(KEY_SCREEN_SAVER_ENABLED, config->screen_saver_enabled) && writes_ok;
		writes_ok = save_UShort(KEY_SCREEN_SAVER_TIMEOUT, config->screen_saver_timeout_seconds) && writes_ok;
		writes_ok = save_UShort(KEY_SCREEN_SAVER_FADE_OUT, config->screen_saver_fade_out_ms) && writes_ok;
		writes_ok = save_UShort(KEY_SCREEN_SAVER_FADE_IN, config->screen_saver_fade_in_ms) && writes_ok;
		writes_ok = save_Bool(KEY_SCREEN_SAVER_WAKE_TOUCH, config->screen_saver_wake_on_touch) && writes_ok;
		writes_ok = save_String(KEY_SCREEN_SAVER_WAKE_BINDING, config->screen_saver_wake_binding) && writes_ok;
		writes_ok = save_Bool(KEY_IDLE_SCREEN_ENABLED, config->idle_screen_enabled) && writes_ok;
		writes_ok = save_UShort(KEY_IDLE_SCREEN_TIMEOUT, config->idle_screen_timeout_seconds) && writes_ok;
		writes_ok = save_String(KEY_IDLE_SCREEN_PAD, config->idle_screen_pad) && writes_ok;
		#endif

		#if HAS_LVGL_EPAPER
		writes_ok = save_UChar(KEY_EPAPER_PANEL_MODE, config->epaper_render_mode) && writes_ok;
		writes_ok = save_UInt(KEY_EPAPER_BIND, config->epaper_binding_refresh_interval_ms) && writes_ok;
		writes_ok = save_UInt(KEY_EPAPER_MIN, config->epaper_min_refresh_interval_ms) && writes_ok;
		writes_ok = save_Bool(KEY_EPAPER_CLOCK_MINUTE, config->epaper_refresh_clock_on_minute_boundary) && writes_ok;
		writes_ok = save_UShort(KEY_EPAPER_THRESHOLD, config->epaper_full_refresh_threshold) && writes_ok;
		writes_ok = save_UChar(KEY_EPAPER_BW_CONVERSION, config->epaper_bw_conversion) && writes_ok;
		writes_ok = save_UChar(KEY_EPAPER_BW_THRESHOLD, config->epaper_bw_threshold) && writes_ok;
		writes_ok = save_UShort(KEY_EPAPER_VCOM, config->epaper_vcom_mv) && writes_ok;
		#endif

		#if HAS_CAMERA
		writes_ok = save_UChar(KEY_CAMERA_JPEG_QUALITY, config->camera_jpeg_quality) && writes_ok;
		writes_ok = save_UChar(KEY_CAMERA_FEED_TARGET_FPS, config->camera_feed_target_fps) && writes_ok;
		writes_ok = save_Bool(KEY_CAMERA_MOTION_ENABLED, config->camera_motion_enabled) && writes_ok;
		writes_ok = save_UChar(KEY_CAMERA_MOTION_ANALYZE_EVERY, config->camera_motion_analyze_every_nth_frame) && writes_ok;
		writes_ok = save_UChar(KEY_CAMERA_MOTION_SENSITIVITY, config->camera_motion_sensitivity) && writes_ok;
		writes_ok = save_UShort(KEY_CAMERA_PRESENCE_HOLD, config->camera_presence_hold_seconds) && writes_ok;
		#if HAS_DISPLAY
		writes_ok = save_Bool(KEY_CAMERA_MOTION_KEEP_DISPLAY_AWAKE, config->camera_motion_keep_display_awake) && writes_ok;
		#endif
		writes_ok = save_UShort(KEY_CAMERA_ROTATION, config->camera_rotation) && writes_ok;
		writes_ok = save_UShort(KEY_CAMERA_OUTPUT_WIDTH, config->camera_output_width) && writes_ok;
		writes_ok = save_UShort(KEY_CAMERA_OUTPUT_HEIGHT, config->camera_output_height) && writes_ok;
		writes_ok = save_UShort(KEY_CAMERA_EXPOSURE_LINES, config->camera_exposure_lines) && writes_ok;
		writes_ok = save_UShort(KEY_CAMERA_WHITE_BALANCE_RED, config->camera_white_balance_red_q8) && writes_ok;
		writes_ok = save_UShort(KEY_CAMERA_WHITE_BALANCE_BLUE, config->camera_white_balance_blue_q8) && writes_ok;
		#endif

		// Let registered device classes persist their own fields.
		writes_ok = device_class_dispatch_config_save(config, preferences) && writes_ok;
		
		const char* timezone = config->timezone[0] ? config->timezone : "UTC0";
		const bool timezone_saved = preferences.putString(KEY_TIMEZONE, timezone) == strlen(timezone);
		#if !HAS_AUDIO
		const bool volume_saved = true;
		#endif
		if (!writes_ok || !timezone_saved || !boot_font_saved || !boot_text_saved ||
				!boot_background_saved || !boot_logo_saved || !brightness_saved || !volume_saved) {
				LOGE("Config", "Save failed: one or more configuration fields were not persisted");
				preferences.end();
				return false;
		}
#if HAS_EXTERNAL_DATA
		if (preferences.putBytes(KEY_EXTERNAL_DATA, &external, sizeof(external)) != sizeof(external)) {
				LOGE("Config", "Failed to persist external data sources");
				preferences.end();
				return false;
		}
#endif
#if HAS_BLE || HAS_BLE_HID
		if (!bthome::save_bluetooth_settings(preferences, {config->bluetooth_tx_power_dbm, config->bthome_event})) {
				LOGE("Config", "Failed to persist Bluetooth settings");
				preferences.end();
				return false;
		}
#endif
#if HAS_AUDIO_INPUT
		if (preferences.putChar(KEY_MIC_GAIN, config->microphone_gain_db) != sizeof(int8_t) ||
				preferences.putBool(KEY_MIC_RUMBLE, config->microphone_reduce_rumble) != sizeof(uint8_t)) {
				LOGE("Config", "Failed to persist microphone settings");
				preferences.end();
				return false;
		}
#endif
		if (!save_UInt(KEY_MAGIC, CONFIG_MAGIC)) {
				preferences.end();
				return false;
		}
		preferences.end();
#if HAS_EXTERNAL_DATA
		if (external_override) {
				config->external_data = *external_override;
				external_data_configure(config->external_data);
		}
#endif
		time_service_set_timezone(timezone);
		#if HAS_DISPLAY
		device_dialog_set_templates(config->dialog_appearance);
		#endif
		
		config_manager_print(config);
		LOGI("Config", "Save complete");
		return true;
}

// Save configuration to NVS
#if HAS_EXTERNAL_DATA
bool config_manager_save(DeviceConfig *config, const ExternalDataConfig* external_override) {
#else
bool config_manager_save(const DeviceConfig *config) {
#endif
		ConfigSaveGuard guard;
		if (!guard.begin()) {
				LOGW("Config", "Save rejected: another write, update or network transition is active");
				return false;
		}
#if HAS_EXTERNAL_DATA
		return save_config_locked(config, external_override);
#else
		return save_config_locked(config);
#endif
}

#if HAS_EXTERNAL_DATA && HAS_MCP
bool config_manager_copy_external_sources(const DeviceConfig *config, ExternalDataConfig& snapshot) {
		if (!config) return false;
		bool expected = false;
		if (!g_config_save_in_progress.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
				return false;
		snapshot = config->external_data;
		g_config_save_in_progress.store(false, std::memory_order_release);
		return true;
}

ExternalDataSaveResult config_manager_save_external_source(DeviceConfig *config,
		const ExternalDataSourceUpdate& update, ExternalDataConfig& candidate) {
		ConfigSaveGuard guard;
		if (!guard.begin()) {
				LOGW("Config", "External source update rejected: another write, update or network transition is active");
				return EXTERNAL_DATA_SAVE_FAILED;
		}
		if (!config) return EXTERNAL_DATA_SAVE_FAILED;
		candidate = config->external_data;
		if (!external_data_apply_update(candidate, update)) return EXTERNAL_DATA_SAVE_INVALID;
		return save_config_locked(config, &candidate) ? EXTERNAL_DATA_SAVE_OK : EXTERNAL_DATA_SAVE_FAILED;
}
#endif

// Recursively remove a directory tree on the active Storage backend.
// Returns true if `path` no longer exists (or never did) after the call.
// Individual remove/rmdir failures are logged.
#if HAS_FILESYSTEM && USE_SD_STORAGE
static bool factory_reset_rmrf(const char* path) {
		if (!path || !*path) return true;
		if (!Storage.exists(path)) return true;

		File root = Storage.open(path);
		if (!root) {
				LOGW("Config", "rmrf: cannot open %s", path);
				return false;
		}
		if (!root.isDirectory()) {
				root.close();
				if (Storage.remove(path)) return true;
				LOGW("Config", "rmrf: failed to remove file %s", path);
				return false;
		}

		bool ok = true;
		File entry = root.openNextFile();
		while (entry) {
				// Build the child's full path. Filesystem implementations can return
				// either the complete child path or a root-relative name.
				const char* name = entry.name();
				String child;
				const size_t path_len = strlen(path);
				if (name && strncmp(name, path, path_len) == 0 && name[path_len] == '/') {
						child = name;
				} else {
						while (name && name[0] == '/') name++;
						child = String(path);
						if (!child.endsWith("/")) child += "/";
						child += (name ? name : "");
				}

				bool is_dir = entry.isDirectory();
				entry.close();
				if (is_dir) {
						if (!factory_reset_rmrf(child.c_str())) ok = false;
				} else {
						if (!Storage.remove(child.c_str())) {
								LOGW("Config", "rmrf: failed to remove %s", child.c_str());
								ok = false;
						}
				}
				entry = root.openNextFile();
		}
		root.close();

		if (!Storage.rmdir(path)) {
				LOGW("Config", "rmrf: failed to rmdir %s", path);
				ok = false;
		}
		return ok;
}
#endif

// Factory reset: erase the entire NVS partition and wipe user data on the
// filesystem (pad configs, button defaults, timer/swipe/boot actions, icons,
// sounds, indexed stores). Caller is expected to reboot immediately after.
// Returns true only if BOTH the NVS erase and the filesystem wipe succeeded.
bool config_manager_factory_reset() {
		LOGI("Config", "Factory reset: erasing NVS partition");
		esp_err_t err = nvs_flash_erase();
		if (err != ESP_OK) {
				LOGE("Config", "nvs_flash_erase failed (%d)", (int)err);
		}
		// Re-init NVS so any code path that runs before the imminent reboot
		// (logging, BLE deinit, etc.) does not crash on a closed partition.
		nvs_flash_init();

		bool fs_ok = true;
#if HAS_FILESYSTEM
		LOGI("Config", "Factory reset: wiping filesystem");
#if USE_SD_STORAGE
		// SD: cannot safely format from firmware. Selectively remove the
		// directories the firmware owns; leave any user files at root alone.
		fs_ok &= storage_remove_sd_owned_roots([](const char* root) {
			return factory_reset_rmrf(root);
		});
#else
		// LittleFS: format wipes everything in the data partition cleanly.
		if (!Storage.format()) {
				LOGE("Config", "LittleFS.format() failed");
				fs_ok = false;
		} else {
				LOGI("Config", "LittleFS formatted");
		}
#endif
#endif

		const bool ok = (err == ESP_OK) && fs_ok;
		LOGI("Config", "Factory reset %s", ok ? "complete" : "FAILED (partial wipe)");
		return ok;
}

#if HAS_BLE_HID
bool config_manager_get_ble_owner_claimed() {
		if (!preferences.begin(CONFIG_NAMESPACE, true)) {
				LOGE("Config", "Failed to open NVS for BLE owner read");
				return false;
		}
		const bool claimed = preferences.getBool(KEY_BLE_OWNER, false);
		preferences.end();
		return claimed;
}

bool config_manager_set_ble_owner_claimed(bool claimed) {
		ConfigSaveGuard guard;
		if (!guard.begin()) return false;
		if (!preferences.begin(CONFIG_NAMESPACE, false)) {
				LOGE("Config", "Failed to open NVS for BLE owner write");
				return false;
		}
		const bool ok = preferences.putBool(KEY_BLE_OWNER, claimed);
		preferences.end();
		return ok;
}

bool config_manager_get_ble_owner_addr(char* out, size_t out_len) {
		if (!out || out_len == 0) return false;
		out[0] = '\0';
		if (!preferences.begin(CONFIG_NAMESPACE, true)) {
				LOGE("Config", "Failed to open NVS for BLE owner addr read");
				return false;
		}
		preferences.getString(KEY_BLE_OWNER_ADDR, out, out_len);
		preferences.end();
		return out[0] != '\0';
}

bool config_manager_set_ble_owner_addr(const char* addr) {
		ConfigSaveGuard guard;
		if (!guard.begin()) return false;
		if (!preferences.begin(CONFIG_NAMESPACE, false)) {
				LOGE("Config", "Failed to open NVS for BLE owner addr write");
				return false;
		}
		const bool ok = preferences.putString(KEY_BLE_OWNER_ADDR, addr ? addr : "");
		preferences.end();
		return ok;
}

#endif

// Check if configuration is valid
bool config_manager_is_valid(const DeviceConfig *config) {
		if (!config) return false;
		if (config->magic != CONFIG_MAGIC) return false;
		if (config->timezone[0] && !time_service_timezone_valid(config->timezone)) return false;
		if (strlen(config->device_name) == 0) return false;
		if (strcmp(config->wifi_failure_mode, "ap") != 0 &&
				strcmp(config->wifi_failure_mode, "offline") != 0) return false;
		if (!wifi_ap_password_is_valid(config->ap_password)) return false;
#if HAS_AUDIO_INPUT
		if (config->microphone_gain_db < -12 || config->microphone_gain_db > 24) return false;
#endif
#if HAS_BLE || HAS_BLE_HID
		if (!bthome::valid_event_settings(config->bthome_event)) return false;
		if (!bluetooth_power_valid(config->bluetooth_tx_power_dbm)) return false;
#endif

		const PowerMode mode = power_config_parse_power_mode(config);
		const bool needs_wifi = (mode != PowerMode::Offline &&
				mode != PowerMode::DutyCycle && mode != PowerMode::DutyCycleBle);

		if (needs_wifi && strlen(config->wifi_ssid) == 0) return false;

		if (config->basic_auth_enabled) {
				if (strlen(config->basic_auth_username) == 0) return false;
				if (strlen(config->basic_auth_password) == 0) return false;
		}
#if HAS_DISPLAY
		switch (config->boot_appearance_font_size) {
				case 0: case 12: case 14: case 18: case 24: case 32: case 36: break;
				default: return false;
		}
		if ((config->boot_appearance_text_color != CONFIG_BOOT_COLOR_INHERIT &&
				 config->boot_appearance_text_color > 0xFFFFFFUL) ||
				(config->boot_appearance_background_color != CONFIG_BOOT_COLOR_INHERIT &&
				 config->boot_appearance_background_color > 0xFFFFFFUL)) return false;
#if HAS_BOOT_LOGO
		if (config->boot_logo_slot > 1 &&
				config->boot_logo_slot != CONFIG_BOOT_LOGO_SLOT_NONE) return false;
#endif
#endif
			#if HAS_LVGL_EPAPER
			if (!config_manager_validate_epaper_refresh_settings(epaper_refresh_from_config(config))) return false;
			#endif
		return true;
}

// Print configuration (for debugging)
void config_manager_print(const DeviceConfig *config) {
		if (!config) return;
		#if HAS_DISPLAY
		LOGI("Config", "Loaded: device='%s' power=%s brightness=%u%% sleep=%us",
		     config->device_name, config->operating_mode, unsigned(config->backlight_brightness),
		     unsigned(config->screen_saver_timeout_seconds));
				LOGI("Config", "Boot appearance: font=%u logo_slot=%u",
				     unsigned(config->boot_appearance_font_size),
		#if HAS_BOOT_LOGO
				     unsigned(config->boot_logo_slot)
		#else
				     unsigned(CONFIG_BOOT_LOGO_SLOT_NONE)
		#endif
				);
		#else
		LOGI("Config", "Loaded: device='%s' power=%s", config->device_name, config->operating_mode);
		#endif
		if (LOG_LEVEL < LOG_LEVEL_DEBUG || !log_diagnostics_enabled("Config")) return;
		
		LOGI("Config", "Device: %s", config->device_name);
		
		// Show sanitized name for mDNS
		char sanitized[CONFIG_DEVICE_NAME_MAX_LEN];
		config_manager_sanitize_device_name(config->device_name, sanitized, CONFIG_DEVICE_NAME_MAX_LEN);
		LOGI("Config", "mDNS: %s.local", sanitized);
		
		LOGI("Config", "WiFi SSID: %s", config->wifi_ssid);
		
		if (strlen(config->fixed_ip) > 0) {
				LOGI("Config", "IP: %s", config->fixed_ip);
				LOGI("Config", "Subnet: %s", config->subnet_mask);
				LOGI("Config", "Gateway: %s", config->gateway);
				LOGI("Config", "DNS: %s, %s", config->dns1, strlen(config->dns2) > 0 ? config->dns2 : "(none)");
		} else {
				LOGI("Config", "IP: DHCP");
		}

LOGI("Config", "Power: mode=%s dc_wake=%us idle=%us backoff_max=%us",
			config->operating_mode,
			(unsigned)config->duty_cycle_wake_seconds,
			(unsigned)config->portal_idle_timeout_seconds,
			(unsigned)config->wifi_backoff_max_seconds
		);

		LOGI("Config", "MQTT scope: %s", config->mqtt_publish_scope);
#if HAS_AUTO_SHUTDOWN
		LOGI("Config", "Battery auto-shutdown: %us (0 disables)", unsigned(config->auto_shutdown_timeout_seconds));
#endif
#if HAS_BLE || HAS_BLE_HID
		LOGI("Config", "Bluetooth power: %+d dBm (applied at boot)", int(config->bluetooth_tx_power_dbm));
		LOGI("Config", "BTHome events: burst=%ums interval=%ums",
			unsigned(config->bthome_event.burst_ms), unsigned(config->bthome_event.adv_interval_ms));
#endif

#if HAS_BLE
		LOGI("Config", "BLE telemetry: burst=%u interval=%ums",
			(unsigned)config->ble_burst_count,
			(unsigned)config->ble_adv_interval_ms);
#endif

#if HAS_MQTT
		if (strlen(config->mqtt_host) > 0) {
				uint16_t port = config->mqtt_port > 0 ? config->mqtt_port : 1883;
				if (config->mqtt_publish_interval_seconds > 0) {
						LOGI("Config", "MQTT: %s:%d (publish interval %us)", config->mqtt_host, port, (unsigned)config->mqtt_publish_interval_seconds);
				} else {
						LOGI("Config", "MQTT: %s:%d (publish disabled)", config->mqtt_host, port);
				}
				LOGD("Config", "MQTT authentication: user=%u password=%u", unsigned(config->mqtt_username[0] != 0), unsigned(config->mqtt_password[0] != 0));
		} else {
				LOGI("Config", "MQTT: disabled");
		}
#else
		// MQTT config can still exist in NVS, but the firmware has MQTT support compiled out.
		LOGI("Config", "MQTT: disabled (feature not compiled into firmware)");
#endif

		// Home Assistant REST API (independent of MQTT)
		if (strlen(config->ha_url) > 0) {
				LOGD("Config", "HA REST: configured token=%u", unsigned(config->ha_token[0] != 0));
		} else {
				LOGI("Config", "HA REST: disabled");
		}
#if HAS_HA_ASSIST_SATELLITE
		LOGI("Config", "HA Assist transport: %s",
				config->ha_assist_transport == CONFIG_HA_ASSIST_TRANSPORT_SATELLITE ? "satellite" : "direct");
#endif

#if HAS_BLE_HID || HAS_USB_HID
		LOGI("Config", "Keyboard transport: %s", keyboard_transport_name(config->keyboard_transport));
		LOGI("Config", "Host keyboard layout: %s", keyboard_layout_name(config->keyboard_layout));
#endif

#if HAS_AUDIO
		LOGI("Config", "Audio volume: %u%%", config->audio_volume);
		LOGI("Config", "Audio idle mute: %s, wake delay: %u ms", config->audio_idle_mute ? "on" : "off", config->audio_wake_delay_ms);
		if (config->tap_beep[0]) LOGI("Config", "Tap beep: %s", config->tap_beep);
		if (config->lp_beep[0]) LOGI("Config", "LP beep: %s", config->lp_beep);
#endif

#if HAS_CAMERA
		#if HAS_DISPLAY
		LOGI("Config", "Camera motion: %s analyze_every=%u sensitivity=%u hold=%us awake=%d",
				config->camera_motion_enabled ? "enabled" : "disabled",
				(unsigned)config->camera_motion_analyze_every_nth_frame,
				(unsigned)config->camera_motion_sensitivity,
				(unsigned)config->camera_presence_hold_seconds,
				(int)config->camera_motion_keep_display_awake);
		#else
		LOGI("Config", "Camera motion: %s analyze_every=%u sensitivity=%u hold=%us",
				config->camera_motion_enabled ? "enabled" : "disabled",
				(unsigned)config->camera_motion_analyze_every_nth_frame,
				(unsigned)config->camera_motion_sensitivity,
				(unsigned)config->camera_presence_hold_seconds);
		#endif
#endif

#if HAS_DISPLAY
		LOGI("Config", "Display Sleep: %s after %us", config->screen_saver_enabled ? "enabled" : "disabled",
				(unsigned)config->screen_saver_timeout_seconds);
		if (config->idle_screen_enabled) {
			LOGI("Config", "Idle Screen: %s after %us", config->idle_screen_pad[0] ? config->idle_screen_pad : "(unset)",
					(unsigned)config->idle_screen_timeout_seconds);
		}
		if (strlen(config->screen_saver_wake_binding) > 0) {
				LOGI("Config", "SS wake binding: %s", config->screen_saver_wake_binding);
		}
#endif

#if HAS_LVGL_EPAPER
		LOGI("Config", "E-paper: mode=%s bind=%lums min=%lums clock_minute=%s full_threshold=%u bw_conversion=%u bw_threshold=%u",
				config->epaper_render_mode == EPAPER_RENDER_MODE_BW ? "bw" : "grayscale",
				(unsigned long)config->epaper_binding_refresh_interval_ms,
				(unsigned long)config->epaper_min_refresh_interval_ms,
				config->epaper_refresh_clock_on_minute_boundary ? "on" : "off",
				config->epaper_full_refresh_threshold, config->epaper_bw_conversion, config->epaper_bw_threshold);
		LOGI("Config", "E-paper VCOM: magnitude=%u mV (0=board default, default=%u mV)",
				config->epaper_vcom_mv, EPAPER_DEFAULT_VCOM_MV);
#endif

#if HAS_CAMERA
		LOGI("Config", "Camera: quality=%u fps=%u rotation=%u output=%ux%u exposure=%u WB=%u/%u", config->camera_jpeg_quality,
				(unsigned)config->camera_feed_target_fps,
				(unsigned)config->camera_rotation,
				(unsigned)config->camera_output_width, (unsigned)config->camera_output_height,
				(unsigned)config->camera_exposure_lines,
				(unsigned)config->camera_white_balance_red_q8,
				(unsigned)config->camera_white_balance_blue_q8);
#endif
}
