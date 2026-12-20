#include "ha_native_entities.h"

#if HAS_HA_NATIVE_API
#include "ha_native_api.h"
#include "ha_native_proto.h"
#include "log_manager.h"
#if HAS_HA_NATIVE_DEVICE_ENTITIES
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

#include <WiFi.h>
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
#if HAS_HA_NATIVE_DEVICE_ENTITIES
    uint32_t heap = 0;
    bool screen_on = false;
    const char* screen = nullptr;
#endif
#if HAS_HA_MEDIA_PLAYER
    bool playing = false;
    uint8_t volume = 0;
#endif
} reported;

// Arduino reports 0 when the signal is unknown.
int current_rssi() { return WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0; }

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

#if HAS_HA_NATIVE_DEVICE_ENTITIES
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
#if HAS_HA_NATIVE_DEVICE_ENTITIES
    reported.heap = current_heap();
    ok = ok && send_sensor(connection, proto::internal_heap_sensor.key, static_cast<float>(reported.heap), false);
#endif
    return ok;
}

bool diagnostics_changed(int rssi) {
#if HAS_HA_NATIVE_DEVICE_ENTITIES
    if (current_heap() != reported.heap) return true;
#endif
    return rssi != reported.rssi;
}
} // namespace

bool ha_native_entities_list(api::Connection& connection) {
    return list_sensor(connection, proto::wifi_signal_sensor)
#if HAS_HA_NATIVE_DEVICE_ENTITIES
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
        ;
}

bool ha_native_entities_send_states(api::Connection& connection) {
    return send_diagnostics(connection, current_rssi())
#if HAS_HA_NATIVE_DEVICE_ENTITIES
           && send_screen_on(connection, screen_is_on()) && send_screen(connection, current_screen())
#endif
#if HAS_HA_MEDIA_PLAYER
           && (!ha_media_player_ready() || send_speaker(connection))
#endif
        ;
}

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
#if HAS_HA_NATIVE_DEVICE_ENTITIES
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
#if HAS_HA_NATIVE_DEVICE_ENTITIES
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
#if HAS_HA_NATIVE_DEVICE_ENTITIES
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
    return ok;
}
#endif
