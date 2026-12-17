// portal_components.cpp — includes component definitions
//
// Arduino build system only compiles .cpp files in the sketch root directory.
// This translation unit centralizes the required component includes so each
// feature module can self-register via REGISTER_COMPONENT() without editing
// web_portal_routes.cpp. Same pattern as display_drivers.cpp.
//
// Components gated by compile flags are simply not included.

#include "board_config.h"

// --- Always-available components (no feature flag) ---
#include "components/setup_component.cpp"
#include "components/wifi_component.cpp"
#include "components/device_name_component.cpp"
#include "components/timezone_component.cpp"
#include "components/network_component.cpp"
#if HAS_REMOTE_LOG
#include "components/logs_component.cpp"
#endif
 #if !IS_EPAPER_FRAME
// On E-Paper Frame boards the Power Mode page is suppressed because frames
// always run in duty_cycle_epaper_frame, and that mode is set automatically when
// the E-Paper fragment is saved (hidden operating_mode field).
// TODO: allow mode override for debugging on frame builds (show mode page
// with duty_cycle_epaper_frame preselected and a "debug only" note).
#include "components/mode_component.cpp"
#endif
#if HAS_AUTO_SHUTDOWN
#include "components/power_savings_component.cpp"
#endif
#include "components/factory_reset_component.cpp"
#include "components/ota_update_component.cpp"
#include "components/manual_upload_component.cpp"
#include "components/version_info_component.cpp"
#include "components/sensor_data_component.cpp"
#if ALARM_ENABLED
#include "components/alarms_component.cpp"
#endif
#if HAS_NATIVE_EXTENSIONS
#include "components/extensions_component.cpp"
#endif
#if HAS_STORAGE_BROWSER
#include "components/storage_component.cpp"
#endif // HAS_STORAGE_BROWSER

#if HAS_CAMERA
#include "components/camera_component.cpp"
#endif // HAS_CAMERA

// --- Display-gated components ---
#if HAS_DISPLAY
#include "components/display_component.cpp"
#include "components/system_screens_component.cpp"
#if !SCREENSAVER_BACKLIGHT_ONLY
#include "components/screensaver_component.cpp"
#endif
#include "components/pad_editor_component.cpp"
#include "components/recipes_component.cpp"
#include "components/recipe_catalog_component.cpp"
#include "components/swipe_actions_component.cpp"
#include "components/boot_actions_component.cpp"
#include "components/button_defaults_component.cpp"
#include "components/named_colors_component.cpp"
#include "components/pad_defaults_component.cpp"
#include "components/fonts_component.cpp"
#include "components/dialog_appearance_component.cpp"
#include "components/timers_component.cpp"
#if HAS_WAKE_WORD
#include "components/wake_word_component.cpp"
#endif
#if HAS_LVGL_EPAPER
#include "components/epaper_refresh_component.cpp"
#endif
#if HAS_IMAGE_LIBRARY
#include "components/image_library_component.cpp"
#endif
#endif // HAS_DISPLAY

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM
#include "components/templates_component.cpp"
#endif

// --- MQTT-gated components ---
#if HAS_MQTT
#include "components/mqtt_component.cpp"
// MQTT-Triggered Actions. Self-gated on MQTT_TRIGGERS_ENABLED (HAS_MQTT &&
// (HAS_DISPLAY || HAS_BUTTON)); compiles to nothing on action-less boards
// (e.g. e-paper) where the action system is unavailable.
#include "components/mqtt_triggers_component.cpp"
#endif // HAS_MQTT

#if HAS_MQTT || HAS_HA_LIVE || HAS_DISPLAY || HAS_BUTTON
#include "components/ha_discovery_component.cpp"
#endif
#if HAS_EXTERNAL_DATA
#include "components/external_data_component.cpp"
#endif

// --- Hardware Button Actions (boards with GPIO buttons) ---
#if HAS_BUTTON
#include "components/hw_buttons_component.cpp"
#endif // HAS_BUTTON

// --- MCP server (AI assistant) ---
#if HAS_MCP
#include "components/mcp_component.cpp"
#endif // HAS_MCP

// --- BLE-gated components ---
#if HAS_BLE || HAS_BLE_HID
#include "components/bluetooth_component.cpp"
#endif
#if HAS_BLE_HID || HAS_USB_HID
#include "components/hid_component.cpp"
#endif

// --- Audio-gated components ---
#if HAS_AUDIO
#include "components/volume_component.cpp"
#include "components/feedback_component.cpp"
#endif // HAS_AUDIO

#if HAS_SOUND_PLAYER
#include "components/sounds_component.cpp"
#include "components/music_component.cpp"
#endif // HAS_SOUND_PLAYER

#if HAS_AUDIO_INPUT
#include "components/microphone_component.cpp"
#endif

#if HAS_VOICE_NOTES
#include "components/voice_notes_component.cpp"
#endif

// --- Shutter Tester components ---
#if IS_SHUTTER_TESTER
#include "device_classes/shutter_tester/components/shutter_component.cpp"
#include "device_classes/shutter_tester/components/shutter_session_actions_component.cpp"
// Module-local config singleton + DeviceClass.config_* hook implementations.
// Aggregated here (per project convention: one aggregation file per
// subsystem; portal_components.cpp owns non-route shutter-tester TUs).
#include "device_classes/shutter_tester/shutter_config.cpp"
#endif // IS_SHUTTER_TESTER

// --- Coffee Scale components ---
#if IS_COFFEE_SCALE
#include "device_classes/coffee_scale/components/coffee_scale_component.cpp"
#include "device_classes/coffee_scale/components/brews_component.cpp"
#include "device_classes/coffee_scale/components/brew_templates_component.cpp"
#endif // IS_COFFEE_SCALE

// --- Darkroom Timer components ---
#if IS_DARKROOM_TIMER
#include "device_classes/darkroom_timer/components/darkroom_component.cpp"
#include "device_classes/darkroom_timer/components/prints_component.cpp"
#endif // IS_DARKROOM_TIMER

// --- Voice Assistant components ---
#if IS_VOICE_ASSISTANT
#include "device_classes/voice_assistant/components/voice_component.cpp"
#endif // IS_VOICE_ASSISTANT

// --- E-Paper Frame components ---
// Split into one component per nav entry (Status / Image & Schedule /
// Status Overlay / VCOM) — all share the "epaper-frame" category. Image and
// Overlay are nav-only; their settings are saved via /api/config.
#if IS_EPAPER_FRAME
#include "device_classes/epaper_frame/components/epaper_status_component.cpp"
#include "device_classes/epaper_frame/components/epaper_image_component.cpp"
#include "device_classes/epaper_frame/components/epaper_overlay_component.cpp"
#include "device_classes/epaper_frame/components/epaper_vcom_component.cpp"
#endif // IS_EPAPER_FRAME
