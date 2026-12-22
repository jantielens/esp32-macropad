#include "delay_action.cpp"
#include "set_var_action.cpp"
#include "back_action.cpp"
#include "volume_action.cpp"
#include "brightness_action.cpp"
#include "save_volume_action.cpp"
#include "save_brightness_action.cpp"
#include "system_action.cpp"
#include "music_action.cpp"
#include "screen_action.cpp"
#include "key_action.cpp"
#include "mouse_button_action.cpp"
#include "gamepad_action.cpp"
#include "ble_pair_action.cpp"
#include "cycle_pad_action.cpp"
#include "button_navigation_action.cpp"
#if HAS_DISPLAY && HAS_PSRAM
#include "list_navigation_action.cpp"
#endif
#include "bthome_action.cpp"
#include "ha_service_action.cpp"
#include "ha_event_action.cpp"
#if HAS_HA_VOICE
#include "ha_assist_action.cpp"
#endif
#if HAS_WAKE_WORD
#include "wake_word_action.cpp"
#endif
#include "sound_alert_action.cpp"
#include "notify_action.cpp"
#include "confirm_action.cpp"
#include "visual_alert_action.cpp"
#if HAS_LVGL_EPAPER
#include "display_refresh_action.cpp"
#endif
#include "timer_action.cpp"
#if ALARM_ENABLED
#include "alarm_action.cpp"
#include "alarm_tone_action.cpp"
#include "alarm_mp3_action.cpp"
#endif
#if HAS_IMAGE_LIBRARY
#include "image_next_action.cpp"
#include "image_previous_action.cpp"
#endif
#if HAS_CAMERA
#include "camera_capture_action.cpp"
#endif
#if HAS_VOICE_NOTES
#include "voice_note_record_action.cpp"
#include "voice_note_process_action.cpp"
#include "voice_note_delete_action.cpp"
#if HAS_DISPLAY && HAS_PSRAM
#include "voice_note_load_action.cpp"
#endif
#endif
