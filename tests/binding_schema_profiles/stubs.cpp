#include "platform_stubs.h"
#include "named_colors.h"
#include <cstring>

char binding_test_color[8] = "#263238";
void named_colors_init() {}
bool named_color_get(const char* name, char* out, size_t size) {
    if (strcmp(name, "media-bg") || size < 8) return false;
    memcpy(out, binding_test_color, 8);
    return true;
}

#if HAS_HA_ASSIST
#include "ha_assist.h"
HaAssistSnapshot binding_test_assist_state;
const HaAssistSnapshot& ha_assist_display_state() {
    return binding_test_assist_state;
}
#endif

#include <WiFi.h>
#include "audio.h"
#include "audio_input.h"
#if HAS_VOICE_NOTES
#include "voice_notes.h"
#include "voice_notes_processing.h"
#if HAS_PSRAM
#include "voice_notes_loaded.h"
BindingResolverStatus voice_notes_loaded_resolve(const char* key, char* out, size_t size) {
    if (strcmp(key, "status") != 0) return BINDING_RESOLVER_UNAVAILABLE;
    strlcpy(out, "idle", size);
    return BINDING_RESOLVER_RESOLVED;
}
BindingResolverStatus voice_notes_loaded_acquire_text(const char*, BindingTextView*) {
    return BINDING_RESOLVER_UNAVAILABLE;
}
BindingResolverStatus voice_notes_latest_transcript_resolve(const char*, char*, size_t) {
    return BINDING_RESOLVER_UNAVAILABLE;
}
BindingResolverStatus voice_notes_latest_transcript_acquire_text(BindingTextView*) {
    return BINDING_RESOLVER_UNAVAILABLE;
}
#endif
void voice_notes_snapshot(VoiceNoteSnapshot* out) { *out = {}; }
const char* voice_notes_state_name(VoiceNoteState) { return "idle"; }
void voice_notes_transcription_snapshot(VoiceNotesTranscriptionSnapshot* out) { *out = {}; }
const char* voice_notes_transcription_state_name(VoiceNotesTranscriptionState) { return "idle"; }
void voice_notes_enrichment_snapshot(VoiceNotesEnrichmentSnapshot* out) { *out = {}; }
const char* voice_notes_enrichment_state_name(VoiceNotesEnrichmentState) { return "idle"; }
void voice_notes_processing_snapshot(VoiceNotesProcessingSnapshot* out) { *out = {}; }
const char* voice_notes_processing_state_name(VoiceNotesProcessingState) { return "idle"; }
#endif
#include "device_classes/voice_assistant/voice.h"
#include "music_analysis.h"
#include "net_activity.h"
#include "timer_engine.h"
#include "alarm_manager.h"
#include "log_manager.h"
#include "mqtt_sub_store.h"
#include "ha_live.h"
#include "binding_value.h"
#include "sensors/sensor_manager.h"
#include "wifi_manager.h"
#if HAS_CAMERA
#include "camera_motion.h"
#endif

#include <cstdio>
#include <cstring>

unsigned long binding_test_now_ms = 10000;
unsigned long millis() { return binding_test_now_ms; }
WifiNetworkSnapshot binding_test_network = {};
void wifi_manager_get_network_snapshot(WifiNetworkSnapshot* snapshot) {
    *snapshot = binding_test_network;
}

#if HAS_EXTERNAL_DATA
bool external_data_get_value(const char* name, const char* path, char* out, size_t size) {
    if (strcmp(name, "weather")) return false;
    const char* value = nullptr;
    if (!strcmp(path, "current.temperature_2m")) value = "12.5";
    else if (!strcmp(path, "scientific")) value = "1.23456789e+08";
    else if (!strcmp(path, "duration")) value = "99";
    else if (!strcmp(path, "@duration")) value = "100";
    if (!value) return false;
    const int written = snprintf(out, size, "%s", value);
    return written >= 0 && static_cast<size_t>(written) < size;
}
bool external_data_get_stat(const char* name, const char* key, char* out, size_t size) {
    if (strcmp(name, "weather") || strcmp(key, "duration")) return false;
    const int written = snprintf(out, size, "420");
    return written >= 0 && static_cast<size_t>(written) < size;
}
#endif

#if HAS_IMAGE_LIBRARY
bool image_library_runtime_current(char* out, size_t size) {
    snprintf(out, size, "/images/fixture.jpg");
    return true;
}
#endif

#if HAS_HA_LIVE
void ha_live_status(HaLiveStatus& status) {
    status = {true, true, 1, 0, 0, "connected", ""};
}
HaLiveRead ha_live_read(const char* entity, const char* path, char* value, size_t size) {
    if (!entity || !strchr(entity, '.')) return HaLiveRead::Invalid;
    const char* key = !path[0] || !strcmp(path, ".") ? "state" : path;
    return binding_value_extract_json_result("{\"state\":\"12.5\",\"attributes\":{\"brightness\":42}}", key,
                                             value, size) == BINDING_VALUE_EXTRACT_OK
        ? HaLiveRead::Ok : HaLiveRead::Unavailable;
}
#endif

static const SensorField kFixtureSensorFields[] = {
#if IS_COFFEE_SCALE
    {"weight_g", "Weight in grams.", "g", "250.5"},
    {"flow_rate", "Flow rate in grams per second.", "g/s", "4.2"},
#else
    {"temperature", "Temperature in degrees Celsius.", "\xC2\xB0" "C", "21.37"},
    {"humidity", "Relative humidity in percent.", "%", "54.2"},
    {"presence", "Presence detected: 1 or 0.", "", "1"},
#endif
};
size_t sensor_manager_field_count() {
#if defined(BINDING_SCHEMA_PROFILE_FULL) || IS_COFFEE_SCALE
    return sizeof(kFixtureSensorFields) / sizeof(kFixtureSensorFields[0]);
#else
    return 0;
#endif
}
const SensorField *sensor_manager_field_at(size_t index) {
    return index < sensor_manager_field_count() ? &kFixtureSensorFields[index] : nullptr;
}
bool sensor_manager_get_number(const char*, double*, bool*) { return false; }
#if HAS_BATTERY_INFO
void sensor_manager_get_battery(BatterySnapshot &snapshot) {
    snapshot = {};
#if defined(BINDING_SCHEMA_PROFILE_FULL)
    snapshot.supported = battery_supported_fields(
        battery_field_mask(BatteryField::Voltage) | battery_field_mask(BatteryField::Percentage) |
        battery_field_mask(BatteryField::Current));
    snapshot.description = "Fixture battery provider: voltage, percentage and signed current; no status or runtime estimates.";
#endif
}
#endif
#if ALARM_ENABLED
AlarmSnapshot binding_test_alarm = {true, 7, 30, ALARM_RINGING, true, false, false, false, 0};
AlarmSnapshot alarm_snapshot() { return binding_test_alarm; }
#endif

void log_write(LogLevel, const char*, const char*, ...) {}
bool log_diagnostics_enabled(const char*) { return false; }

HostEsp ESP;
HostWiFi WiFi;
DeviceConfig device_config = {};
HostLittleFS LittleFS;
static DisplayManager g_display_manager;
DisplayManager* displayManager = &g_display_manager;

const char* HostEsp::getChipModel() const { return "host"; }
int HostEsp::getChipRevision() const { return 1; }
int HostEsp::getChipCores() const { return 2; }
int HostEsp::getCpuFreqMHz() const { return 240; }
uint32_t HostEsp::getFlashChipSize() const { return 4 * 1024 * 1024; }

const char* HostString::c_str() const { return "host"; }
HostString HostIpAddress::toString() const { return {}; }
HostString HostWiFi::macAddress() const { return {}; }
int HostWiFi::status() const { return 0; }
HostString HostWiFi::SSID() const { return {}; }
HostIpAddress HostWiFi::localIP() const { return {}; }
const char* HostWiFi::getHostname() const { return "host"; }

uint32_t heap_caps_get_total_size(uint32_t) { return 0; }
void configTime(long, int, const char*) {}
esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
int16_t device_telemetry_get_cached_rssi(bool* valid) {
    if (valid) *valid = true;
    return -55;
}
void device_telemetry_get_cpu_usage_snapshot(int* aggregate, int* per_core_values, uint8_t max_cores) {
    if (aggregate) *aggregate = 73;
    for (uint8_t index = 0; index < max_cores; ++index) per_core_values[index] = 73;
}
DeviceMemorySnapshot device_telemetry_get_memory_snapshot() { return {}; }
uint8_t display_manager_get_backlight_brightness() { return 0; }
void display_manager_set_backlight_brightness(uint8_t) {}
lv_obj_t* lv_screen_active() { return nullptr; }
void lv_obj_invalidate(lv_obj_t*) {}

#if HAS_AUDIO
uint8_t audio_get_volume() { return 0; }
void audio_beep(const char*, uint8_t) {}
void audio_feedback(const char*) {}
#endif

#if IS_DARKROOM_TIMER
static bool g_relay_on = false;
bool relay_is_on() { return g_relay_on; }
void relay_request(bool on) { g_relay_on = on; }
float tsl2591_read_lux() { return -1.0f; }
DeviceConfig* web_portal_get_current_config() { return &device_config; }
#endif

#if IS_COFFEE_SCALE
#include "device_classes/coffee_scale/brew/brew_manager.h"

float scale_get_weight() { return 18.0f; }
float binding_test_scale_flow = 2.5f;
float scale_get_flow_rate() { return binding_test_scale_flow; }
float scale_get_calibration_factor() { return 1.0f; }
long scale_get_offset() { return 0; }
bool binding_test_scale_available = true;
bool scale_is_available() { return binding_test_scale_available; }
float scale_get_cal_weight() { return 100.0f; }
const char* scale_get_status() { return "idle"; }

BrewStage binding_test_brew_stage = {
    "Pour", "Pour steadily", "Next", STAGE_MANUAL, EFFECT_NONE, EFFECT_NONE,
    0.0f, 36.0f, 2.5f, 30000, {}, {}, {}, 0.0f, 0, {}, {}, {}, {}, {},
};

const char* brew_get_stage_name() { return "Pour"; }
uint32_t brew_get_timer_ms() { return 12000; }
bool brew_is_active() { return true; }
const char* brew_save_status() { return "none"; }
const char* brew_get_template_name() { return "fixture"; }
float binding_test_brew_dose = 18.0f;
float brew_get_dose_weight() { return binding_test_brew_dose; }
float brew_get_water_weight() { return 36.0f; }
float brew_get_stage_weight_target() { return 36.0f; }
float brew_get_stage_weight_remaining() { return 18.0f; }
float brew_get_stage_flow_target() { return 2.5f; }
uint32_t brew_get_stage_time_target_ms() { return 30000; }
uint32_t brew_get_stage_time_remaining_ms() { return 18000; }
uint32_t brew_get_stage_time_current_ms() { return 12000; }
const char* brew_get_display_name() { return "Fixture Brew"; }
const char* binding_test_brew_instruction = "Pour steadily";
const char* binding_test_brew_error = "";
const char* brew_get_instruction() { return binding_test_brew_instruction; }
const char* brew_get_next_label() { return "Next"; }
const char* brew_get_advance_state() { return "action"; }
void brew_format_stage_status(char* out, size_t out_len) { std::snprintf(out, out_len, "18/36 g"); }
BrewCapture binding_test_brew_capture = {};
bool binding_test_brew_capture_enabled = false;
uint8_t brew_get_capture_count() { return binding_test_brew_capture_enabled ? 1 : 0; }
const BrewCapture* brew_get_capture(uint8_t index) {
    return binding_test_brew_capture_enabled && index == 0 ? &binding_test_brew_capture : nullptr;
}
BrewPhase brew_get_phase() { return BREW_ACTIVE; }
uint8_t brew_get_stage_count() { return 1; }
uint8_t brew_get_stage_index() { return 0; }
const BrewStage* brew_get_stage(uint8_t index) { return index == 0 ? &binding_test_brew_stage : nullptr; }
void brew_status_snapshot(BrewStatusSnapshot& out) {
    out = {};
    out.phase = brew_get_phase();
    strlcpy(out.template_name, brew_get_template_name(), sizeof(out.template_name));
    strlcpy(out.display_name, brew_get_display_name(), sizeof(out.display_name));
    strlcpy(out.stage_name, brew_get_stage_name(), sizeof(out.stage_name));
    strlcpy(out.instruction, brew_get_instruction(), sizeof(out.instruction));
    strlcpy(out.error, binding_test_brew_error, sizeof(out.error));
    strlcpy(out.next_label, brew_get_next_label(), sizeof(out.next_label));
    brew_format_stage_status(out.stage_status, sizeof(out.stage_status));
    out.stage_count = brew_get_stage_count();
    out.stage_index = brew_get_stage_index();
    out.capture_count = brew_get_capture_count();
    if (out.capture_count) out.captures[0] = *brew_get_capture(0);
    out.timer_ms = brew_get_timer_ms();
    out.stage_time_target_ms = brew_get_stage_time_target_ms();
    out.stage_time_remaining_ms = brew_get_stage_time_remaining_ms();
    out.stage_time_current_ms = brew_get_stage_time_current_ms();
    out.dose_weight = brew_get_dose_weight();
    out.water_weight = brew_get_water_weight();
    out.stage_weight_target = brew_get_stage_weight_target();
    out.stage_weight_remaining = brew_get_stage_weight_remaining();
    out.stage_flow_target = brew_get_stage_flow_target();
    out.stage_weight_start = 10;
    out.stage_weight_added = 8;
    out.stage_weight_amount = 26;
    out.stage_flow_guidance_active = true;
    out.stage_transition = binding_test_brew_stage.type;
}
bool brew_stage_name_snapshot(uint32_t, uint8_t index, char* out, size_t out_len) {
    const BrewStage* stage = brew_get_stage(index);
    if (!stage) return false;
    strlcpy(out, stage->name, out_len);
    return true;
}
int brew_format_timer(char* out, size_t out_len) { return std::snprintf(out, out_len, "00:12"); }
#endif

#if IS_SHUTTER_TESTER
#include "device_classes/shutter_tester/shutter_capture.h"
#include "device_classes/shutter_tester/shutter_measure.h"

void shutter_capture_get_caps(ShutterCaptureCaps* out) {
    if (!out) return;
    *out = {};
    out->sensor_count = 1;
    out->preset_id_str = "fixture";
    out->preset_name = "Fixture";
}
bool shutter_capture_is_available() { return true; }
bool shutter_capture_is_calibrating() { return false; }
bool shutter_capture_is_running() { return false; }
bool shutter_measure_get_latest(ShutterMeasurement*) { return false; }
uint8_t shutter_measure_get_history(ShutterMeasurement*, uint8_t) { return 0; }
uint32_t shutter_measure_get_count() { return 0; }
void shutter_measure_get_target(char* out, size_t out_len, bool* locked) {
    if (out && out_len) out[0] = '\0';
    if (locked) *locked = false;
}
bool shutter_session_is_active() { return false; }
uint32_t shutter_session_get_count() { return 0; }
uint32_t shutter_session_get_id() { return 0; }
void shutter_session_get_type(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_target(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_step(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_steps(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_shot(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_shots(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_taking(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_total(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_name(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
void shutter_session_guide_get_id(char* out, size_t out_len) { if (out && out_len) out[0] = '\0'; }
bool shutter_align_binding_resolve(const char*, char* out, size_t out_len) {
    if (out && out_len) out[0] = '\0';
    return false;
}
#endif

#if HAS_AUDIO && HAS_SOUND_PLAYER
void audio_get_music_info(AudioMusicInfo* out) {
    if (out) *out = {};
}
void music_analysis_get_snapshot(MusicAnalysisSnapshot* out) {
    if (out) *out = {};
}
#endif

#if HAS_AUDIO_INPUT
void audio_input_meter_request() {}
bool audio_input_meter_get_snapshot(AudioInputMeterSnapshot* out) {
    if (out) *out = {};
    return false;
}
#endif

#if IS_VOICE_ASSISTANT
void voice_get_snapshot(VoiceSnapshot* out) {
    if (out) *out = {};
}
const char* voice_status_name(VoiceStatus) { return "idle"; }
#endif

#if HAS_BLE_HID
const char* ble_hid_status() { return "disabled"; }
const char* ble_hid_state() { return "disabled"; }
const char* ble_hid_name() { return ""; }
bool ble_hid_is_initialized() { return false; }
bool ble_hid_is_pairing() { return false; }
bool ble_hid_is_bonded() { return false; }
bool ble_hid_is_encrypted() { return false; }
const char* ble_hid_peer_addr() { return ""; }
const char* ble_hid_peer_id_addr() { return ""; }
#endif

void timer_engine_init() {}
#if HAS_CAMERA
CameraMotionSettings camera_motion_get_settings() {
    return {.enabled = false, .analyze_every_nth_frame = 2, .sensitivity = 5,
            .presence_hold_seconds = 60, .keep_display_awake = false};
}
CameraMotionThresholds camera_motion_get_thresholds(uint8_t) { return {}; }
CameraMotionStatus binding_test_camera{};
CameraMotionStatus camera_motion_get_status() { return binding_test_camera; }
#endif
uint32_t timer_get_target_seconds(uint8_t) { return 0; }
TimerState timer_get_state(uint8_t) { return TIMER_STOPPED; }
TimerMode timer_get_mode(uint8_t) { return TIMER_MODE_UP; }
bool timer_is_expired(uint8_t) { return false; }
int timer_format(uint8_t, char* out, size_t out_len) {
    if (out_len) std::snprintf(out, out_len, "0");
    return 1;
}

uint32_t net_activity_age_ms(net_channel_t) { return NET_ACTIVITY_NEVER; }
uint32_t net_activity_age_any_ms() { return NET_ACTIVITY_NEVER; }

bool mqtt_sub_store_active() { return false; }
bool mqtt_sub_store_get(const char*, char* buf, size_t buf_len, bool* changed, bool* truncated) {
    if (buf && buf_len) buf[0] = '\0';
    if (changed) *changed = false;
    if (truncated) *truncated = false;
    return false;
}
void mqtt_sub_store_collect_topic(void*, const char*) {}
void mqtt_sub_store_ensure_binding_subscribed(const char*) {}
uint32_t net_activity_age_mqtt_ms() { return NET_ACTIVITY_NEVER; }
#include "../../src/app/item_binding_scheme.h"

#if HAS_DISPLAY && HAS_PSRAM
BindingResolverStatus item_binding_resolve(const char*, char*, size_t) {
    return BINDING_RESOLVER_UNAVAILABLE;
}
BindingResolvedValueKind item_binding_value_kind(const char*) {
    return BINDING_VALUE_KIND_UNKNOWN;
}
#endif