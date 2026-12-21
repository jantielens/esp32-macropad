#include "ha_native_entities.h"

#if HAS_HOME_ASSISTANT
#include "ha_native_api.h"
#include "ha_native_proto.h"
#include "ha_events.h"
#include "log_manager.h"
#include "wifi_manager.h"
#if HAS_BATTERY_INFO
#include "sensors/sensor_manager.h"
#include <math.h>
#endif
#if IS_EPAPER_FRAME
#include "device_classes/epaper_frame/epaper_frame_refresh.h"
#endif
#if HAS_DISPLAY
#include "display_manager.h"
#include "pad_config.h"
#include "reboot_service.h"
#include "screen_saver_manager.h"
#include <esp_heap_caps.h>
#endif

#if HAS_HA_MEDIA_PLAYER
#include "audio.h"
#include "ha_media_player.h"
#endif
#if HAS_CAMERA
#include "camera.h"
#include "camera_motion.h"
#include "main_loop_bridge.h"
#endif

#include <string.h>

namespace {
namespace api = ha_native_api;
namespace proto = ha_native_proto;

constexpr const char* TAG = "HA API";
constexpr uint32_t diagnostic_interval_ms = 60000;

// Last states sent to the active connection.
struct Reported {
    int rssi = 0;
    uint32_t diagnostics_at = 0;
#if HAS_BATTERY_INFO
    float battery_voltage = NAN;
    float battery_percentage = NAN;
#endif
#if HAS_DISPLAY
    uint32_t heap = 0;
    bool screen_on = false;
    const char* screen = nullptr;
#endif
#if HAS_HA_MEDIA_PLAYER
    bool playing = false;
    uint8_t volume = 0;
#endif
#if IS_EPAPER_FRAME
    const char* epaper_refresh_result = nullptr;
#endif
#if HAS_CAMERA
    int8_t camera_presence = -1; // -1 while motion sensing is off.
#endif
} reported;

int current_rssi() {
    // Avoid live ESP-Hosted RPCs from the HA task; use the last association reading.
    WifiConnectionDiagnostics diagnostics{};
    wifi_manager_get_diagnostics(&diagnostics);
    return diagnostics.associated ? diagnostics.rssi : 0;
}

#if IS_EPAPER_FRAME
const char* epaper_refresh_result_name(uint8_t result) {
    switch (static_cast<EpaperRefreshResult>(result)) {
    case EpaperRefreshResult::Skipped: return "skipped";
    case EpaperRefreshResult::Updated: return "updated";
    case EpaperRefreshResult::FailedFetch: return "fetch_failed";
    case EpaperRefreshResult::FailedDraw: return "draw_failed";
    case EpaperRefreshResult::Disabled: return "disabled";
    }
    return nullptr;
}

constexpr proto::TextSensorInfo epaper_refresh_result_sensor{
    0x45505253, "epaper_refresh_result", "E-paper refresh result",
    "mdi:monitor-dashboard", false, proto::entity_category_diagnostic, nullptr};
const char* epaper_refresh_result = nullptr;

bool list_epaper_frame_entities(api::Connection& connection) {
    return connection.send_encoded(proto::ListEntitiesTextSensorResponse,
        [](uint8_t* out, size_t capacity, size_t& size) {
            return proto::encode_text_sensor_info(out, capacity, size,
                                                   epaper_refresh_result_sensor);
        });
}

bool send_epaper_refresh_result(api::Connection& connection) {
    reported.epaper_refresh_result = epaper_refresh_result;
    return connection.send_encoded(proto::TextSensorStateResponse,
        [](uint8_t* out, size_t capacity, size_t& size) {
            return proto::encode_text_sensor_state(out, capacity, size,
                epaper_refresh_result_sensor.key, epaper_refresh_result,
                epaper_refresh_result == nullptr);
        });
}
#endif

#if HAS_CAMERA
constexpr proto::EntityInfo camera_presence_sensor{
    0x43505253, "camera_presence", "Camera presence", nullptr, "presence", 0}; // "CPRS"
constexpr proto::EntityInfo save_snapshot_button{
    0x534e4150, "save_snapshot", "Save snapshot", "mdi:camera", nullptr, 0}; // "SNAP"
// Set while handling a received message; consumed after the connection lock is released.
bool snapshot_pending = false;

int8_t current_camera_presence() {
    const CameraMotionStatus status = camera_motion_get_status();
    return status.enabled ? (status.presence ? 1 : 0) : -1;
}

bool send_camera_presence(api::Connection& connection, int8_t presence) {
    reported.camera_presence = presence;
    return connection.send_encoded(proto::BinarySensorStateResponse,
        [presence](uint8_t* out, size_t capacity, size_t& size) {
            return proto::encode_binary_sensor_state(out, capacity, size, camera_presence_sensor.key,
                                                     presence == 1, presence < 0);
        });
}

bool list_camera_entities(api::Connection& connection) {
    return connection.send_encoded(proto::ListEntitiesBinarySensorResponse,
               [](uint8_t* out, size_t capacity, size_t& size) {
                   return proto::encode_binary_sensor_info(out, capacity, size, camera_presence_sensor);
               }) &&
           connection.send_encoded(proto::ListEntitiesButtonResponse,
               [](uint8_t* out, size_t capacity, size_t& size) {
                   return proto::encode_button_info(out, capacity, size, save_snapshot_button);
               });
}

// Main loop only: capture uses the camera and writes storage.
void save_snapshot(const void* context, bool* ok, char*, size_t) {
    *ok = camera_capture_save(*static_cast<const CameraCaptureSaveTo*>(context));
    if (!*ok) LOGW(TAG, "Home Assistant snapshot could not be saved");
}
#endif

bool send_sensor(api::Connection& connection, uint32_t key, float value, bool missing) {
    return connection.send_encoded(proto::SensorStateResponse, [&](uint8_t* out, size_t capacity, size_t& size) {
        return proto::encode_sensor_state(out, capacity, size, key, value, missing);
    });
}

bool list_sensor(api::Connection& connection, const proto::SensorInfo& info) {
    return connection.send_encoded(proto::ListEntitiesSensorResponse, [&](uint8_t* out, size_t capacity, size_t& size) {
        return proto::encode_sensor_info(out, capacity, size, info);
    });
}

#if HAS_DISPLAY
// Commands received under the connection lock, run after it is released.
struct Pending {
    bool restart = false;
    int8_t screen_on = -1;
    char screen[CONFIG_SCREEN_ID_MAX_LEN]{};
} pending;

uint32_t current_heap() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }

// Returns the registered id of the visible screen, or null for screens outside the select options.
const char* current_screen() {
    const char* id = display_manager_get_current_screen_id();
    size_t count = 0;
    const ScreenInfo* screens = display_manager_get_available_screens(&count);
    for (size_t i = 0; id && screens && i < count; ++i)
        if (screens[i].id == id || strcmp(screens[i].id, id) == 0) return screens[i].id;
    return nullptr;
}

bool screen_is_on() { return !screen_saver_manager_is_asleep(); }

bool send_screen_on(api::Connection& connection, bool on) {
    reported.screen_on = on;
    return connection.send_encoded(proto::SwitchStateResponse, [on](uint8_t* out, size_t capacity, size_t& size) {
        return proto::encode_switch_state(out, capacity, size, proto::screen_on_switch.key, on);
    });
}

bool send_screen(api::Connection& connection, const char* screen) {
    reported.screen = screen;
    return connection.send_encoded(proto::SelectStateResponse, [screen](uint8_t* out, size_t capacity, size_t& size) {
        return proto::encode_select_state(out, capacity, size, proto::active_screen_select.key, screen);
    });
}

bool list_device_entities(api::Connection& connection) {
    size_t count = 0;
    const ScreenInfo* screens = display_manager_get_available_screens(&count);
    if (!screens || count > MAX_SCREENS) return false;
    const char* options[MAX_SCREENS];
    for (size_t i = 0; i < count; ++i) options[i] = screens[i].id;
    return list_sensor(connection, proto::internal_heap_sensor) &&
           connection.send_encoded(proto::ListEntitiesButtonResponse, [](uint8_t* out, size_t capacity, size_t& size) {
               return proto::encode_button_info(out, capacity, size, proto::restart_button);
           }) &&
           connection.send_encoded(proto::ListEntitiesSwitchResponse, [](uint8_t* out, size_t capacity, size_t& size) {
               return proto::encode_switch_info(out, capacity, size, proto::screen_on_switch);
           }) &&
           connection.send_encoded(proto::ListEntitiesSelectResponse, [&](uint8_t* out, size_t capacity, size_t& size) {
               return proto::encode_select_info(out, capacity, size, proto::active_screen_select, options, count);
           });
}
#endif

#if HAS_HA_MEDIA_PLAYER
bool send_speaker(api::Connection& connection) {
    reported.playing = ha_media_player_playing();
    reported.volume = audio_get_volume();
    const uint32_t state = reported.playing ? proto::media_player_state_playing : proto::media_player_state_idle;
    const float volume = reported.volume / 100.0f;
    return connection.send_encoded(proto::MediaPlayerStateResponse, [&](uint8_t* out, size_t capacity, size_t& size) {
        return proto::encode_media_player_state(out, capacity, size, proto::speaker_media_player.key, state, volume);
    });
}

// Applies one media command; HA sees the result through the next state update.
void run_speaker_command(const uint8_t* payload, size_t size) {
    proto::MediaPlayerCommand request;
    if (!proto::decode_media_player_command(payload, size, request) ||
        request.key != proto::speaker_media_player.key ||
        (request.has_command && request.command != proto::media_player_command_stop &&
         !(request.has_media_url && request.command == 0)) ||
        (request.has_command && request.command == proto::media_player_command_stop && request.has_media_url) ||
        (request.has_announcement && !request.has_media_url)) {
        LOGW(TAG, "Rejected an invalid media player command");
        return;
    }
    if (request.has_volume) audio_set_volume(static_cast<uint8_t>(request.volume * 100.0f + 0.5f));
    if (request.has_command && request.command == proto::media_player_command_stop) ha_media_player_stop();
    if (request.has_media_url && !ha_media_player_play(request.media_url, request.announcement))
        LOGW(TAG, "Could not start media playback");
}
#endif

bool send_diagnostics(api::Connection& connection, int rssi) {
    reported.rssi = rssi;
    reported.diagnostics_at = millis();
    bool ok = send_sensor(connection, proto::wifi_signal_sensor.key, static_cast<float>(rssi), rssi == 0);
#if HAS_DISPLAY
    reported.heap = current_heap();
    ok = ok && send_sensor(connection, proto::internal_heap_sensor.key, static_cast<float>(reported.heap), false);
#endif
    return ok;
}

#if HAS_BATTERY_INFO
constexpr proto::SensorInfo battery_voltage_sensor{
    0x4254564c, "battery_voltage", "Battery voltage", "V", "voltage",
    proto::sensor_state_class_measurement, proto::entity_category_diagnostic, 2, false};
constexpr proto::SensorInfo battery_percentage_sensor{
    0x42545043, "battery_percentage", "Battery", "%", "battery",
    proto::sensor_state_class_measurement, proto::entity_category_diagnostic, 0, false};

bool battery_has(const BatterySnapshot& battery, BatteryField field) {
    return (battery.supported & battery_field_mask(field)) != 0;
}

bool list_battery_entities(api::Connection& connection) {
    BatterySnapshot battery;
    sensor_manager_get_battery(battery);
    return (!battery_has(battery, BatteryField::Voltage) ||
            list_sensor(connection, battery_voltage_sensor)) &&
           (!battery_has(battery, BatteryField::Percentage) ||
            list_sensor(connection, battery_percentage_sensor));
}

bool send_battery_states(api::Connection& connection) {
    BatterySnapshot battery;
    sensor_manager_get_battery(battery);
    if (battery_has(battery, BatteryField::Voltage)) {
        reported.battery_voltage = battery.readings.get(BatteryField::Voltage);
        if (!send_sensor(connection, battery_voltage_sensor.key, reported.battery_voltage,
                         !isfinite(reported.battery_voltage))) return false;
    }
    if (battery_has(battery, BatteryField::Percentage)) {
        reported.battery_percentage = battery.readings.get(BatteryField::Percentage);
        if (!send_sensor(connection, battery_percentage_sensor.key, reported.battery_percentage,
                         !isfinite(reported.battery_percentage))) return false;
    }
    return true;
}

bool battery_changed() {
    BatterySnapshot battery;
    sensor_manager_get_battery(battery);
    const bool voltage_changed = battery_has(battery, BatteryField::Voltage) &&
        (isfinite(battery.readings.get(BatteryField::Voltage)) != isfinite(reported.battery_voltage) ||
         (isfinite(reported.battery_voltage) &&
          battery.readings.get(BatteryField::Voltage) != reported.battery_voltage));
    const bool percentage_changed = battery_has(battery, BatteryField::Percentage) &&
        (isfinite(battery.readings.get(BatteryField::Percentage)) != isfinite(reported.battery_percentage) ||
         (isfinite(reported.battery_percentage) &&
          battery.readings.get(BatteryField::Percentage) != reported.battery_percentage));
    return voltage_changed || percentage_changed;
}
#endif

bool diagnostics_changed(int rssi) {
#if HAS_DISPLAY
    if (current_heap() != reported.heap) return true;
#endif
#if HAS_BATTERY_INFO
    if (battery_changed()) return true;
#endif
    return rssi != reported.rssi;
}
} // namespace

bool ha_native_entities_list(api::Connection& connection) {
    return list_sensor(connection, proto::wifi_signal_sensor)
#if HAS_DISPLAY || HAS_BUTTON
           && connection.send_encoded(proto::ListEntitiesEventResponse,
               [](uint8_t* out, size_t capacity, size_t& size) {
                   return proto::encode_event_info(out, capacity, size, proto::automation_event,
                                                   ha_event_types(), HA_EVENT_TYPE_COUNT);
               })
#endif
#if HAS_BATTERY_INFO
           && list_battery_entities(connection)
#endif
#if HAS_DISPLAY
           && list_device_entities(connection)
#endif
#if HAS_HA_MEDIA_PLAYER
           && (!ha_media_player_ready() ||
               connection.send_encoded(proto::ListEntitiesMediaPlayerResponse,
                                       [](uint8_t* out, size_t capacity, size_t& size) {
                                           return proto::encode_media_player_info(out, capacity, size,
                                                                                  proto::speaker_media_player);
                                       }))
#endif
#if IS_EPAPER_FRAME
           && list_epaper_frame_entities(connection)
#endif
#if HAS_CAMERA
           && list_camera_entities(connection)
#endif
        ;
}

bool ha_native_entities_send_states(api::Connection& connection) {
    return send_diagnostics(connection, current_rssi())
#if HAS_BATTERY_INFO
           && send_battery_states(connection)
#endif
#if HAS_DISPLAY
           && send_screen_on(connection, screen_is_on()) && send_screen(connection, current_screen())
#endif
#if HAS_HA_MEDIA_PLAYER
           && (!ha_media_player_ready() || send_speaker(connection))
#endif
#if IS_EPAPER_FRAME
           && send_epaper_refresh_result(connection)
#endif
#if HAS_CAMERA
           && send_camera_presence(connection, current_camera_presence())
#endif
        ;
}

#if IS_EPAPER_FRAME
void ha_native_entities_set_epaper_refresh_result(bool available, uint8_t result) {
    const char* value = available ? epaper_refresh_result_name(result) : nullptr;
    if (available && !value) {
        LOGW(TAG, "Ignored an unknown e-paper refresh result");
        return;
    }
    epaper_refresh_result = value;
}
#endif

bool ha_native_entities_on_message(uint16_t type, const uint8_t* payload, size_t size, bool& handled) {
#if HAS_HA_MEDIA_PLAYER
    if (type == proto::MediaPlayerCommandRequest) {
        handled = true;
        if (ha_media_player_ready()) run_speaker_command(payload, size);
        return true;
    }
#endif
    handled = type == proto::ButtonCommandRequest || type == proto::SwitchCommandRequest ||
              type == proto::SelectCommandRequest;
    if (!handled) return true;
    proto::EntityCommand command;
    if (!proto::decode_entity_command(payload, size, command)) return false;
#if HAS_CAMERA
    if (type == proto::ButtonCommandRequest && command.key == save_snapshot_button.key) {
        snapshot_pending = true;
        return true;
    }
#endif
#if HAS_DISPLAY
    if (type == proto::ButtonCommandRequest && command.key == proto::restart_button.key) {
        pending.restart = true;
        return true;
    }
    if (type == proto::SwitchCommandRequest && command.key == proto::screen_on_switch.key) {
        pending.screen_on = command.state ? 1 : 0;
        return true;
    }
    if (type == proto::SelectCommandRequest && command.key == proto::active_screen_select.key) {
        strlcpy(pending.screen, command.option, sizeof(pending.screen));
        return true;
    }
#endif
    LOGW(TAG, "Ignored command for unknown entity 0x%08lx", static_cast<unsigned long>(command.key));
    return true;
}

void ha_native_entities_run_commands() {
#if HAS_CAMERA
    if (snapshot_pending) {
        snapshot_pending = false;
        const CameraCaptureSaveTo destination = CAMERA_CAPTURE_SAVE_BOTH;
        if (loop_bridge_enqueue(save_snapshot, &destination, sizeof(destination)) != LOOP_BRIDGE_OK)
            LOGW(TAG, "Home Assistant snapshot skipped: main loop is busy");
    }
#endif
#if HAS_DISPLAY
    if (pending.screen[0]) {
        bool shown = false;
        display_manager_show_screen(pending.screen, &shown, true);
        if (!shown) LOGW(TAG, "Home Assistant selected an unknown screen: %s", pending.screen);
        pending.screen[0] = '\0';
    }
    if (pending.screen_on >= 0) {
        if (pending.screen_on) screen_saver_manager_wake();
        else screen_saver_manager_sleep_now();
        pending.screen_on = -1;
    }
    if (pending.restart) {
        pending.restart = false;
        LOGI(TAG, "Restart requested by Home Assistant");
        reboot_request(200);
    }
#endif
}

bool ha_native_entities_update(api::Connection& connection) {
    bool ok = true;
    if (millis() - reported.diagnostics_at >= diagnostic_interval_ms) {
        const int rssi = current_rssi();
        if (diagnostics_changed(rssi)) ok = send_diagnostics(connection, rssi);
        else reported.diagnostics_at = millis();
    }
#if HAS_DISPLAY
    const bool on = screen_is_on();
    if (ok && on != reported.screen_on) ok = send_screen_on(connection, on);
    const char* screen = current_screen();
    if (ok && screen != reported.screen) ok = send_screen(connection, screen);
#endif
#if HAS_HA_MEDIA_PLAYER
    if (ok && ha_media_player_ready() &&
        (ha_media_player_playing() != reported.playing || audio_get_volume() != reported.volume))
        ok = send_speaker(connection);
#endif
#if IS_EPAPER_FRAME
    if (ok && epaper_refresh_result != reported.epaper_refresh_result)
        ok = send_epaper_refresh_result(connection);
#endif
#if HAS_CAMERA
    const int8_t presence = current_camera_presence();
    if (ok && presence != reported.camera_presence) ok = send_camera_presence(connection, presence);
#endif
    return ok;
}
#endif
