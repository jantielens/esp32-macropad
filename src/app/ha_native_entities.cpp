#include "ha_native_entities.h"

#if HAS_HOME_ASSISTANT
#include "config_psram.h"
#include "ha_native_api.h"
#include "ha_native_proto.h"
#include "ha_events.h"
#include "ha_remote_actions.h"
#include "log_manager.h"
#include "sensors/sensor_manager.h"
#include "wifi_manager.h"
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
#include "main_loop_bridge.h"
#endif

#include <math.h>
#include <new>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace {
namespace api = ha_native_api;
namespace proto = ha_native_proto;

constexpr const char* TAG = "HA API";
constexpr uint32_t diagnostic_interval_ms = 60000;

#if HAS_DISPLAY || HAS_BUTTON
constexpr proto::EntityInfo remote_action_buttons[HA_REMOTE_ACTION_COUNT] = {
    {0x524d5431, "remote_action_1", "Remote action 1", "mdi:gesture-tap-button", nullptr, 0},
    {0x524d5432, "remote_action_2", "Remote action 2", "mdi:gesture-tap-button", nullptr, 0},
    {0x524d5433, "remote_action_3", "Remote action 3", "mdi:gesture-tap-button", nullptr, 0},
};

bool list_remote_action_buttons(api::Connection& connection) {
    for (const auto& button : remote_action_buttons) {
        if (!connection.send_encoded(proto::ListEntitiesButtonResponse,
                [&](uint8_t* out, size_t capacity, size_t& size) {
                    return proto::encode_button_info(out, capacity, size, button);
                })) return false;
    }
    return true;
}
#endif

// Last states sent to the active connection.
struct Reported {
    int rssi = 0;
    uint32_t diagnostics_at = 0;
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
constexpr proto::EntityInfo save_snapshot_button{
    0x534e4150, "save_snapshot", "Save snapshot", "mdi:camera", nullptr, 0}; // "SNAP"
// Set while handling a received message; consumed after the connection lock is released.
bool snapshot_pending = false;

bool list_camera_entities(api::Connection& connection) {
    return connection.send_encoded(proto::ListEntitiesButtonResponse,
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

enum class SensorEntityKind : uint8_t { Numeric, Binary, Timestamp, Text };

struct SensorMapping {
    const char* measurement;
    SensorEntityKind kind;
    const char* unit;
    const char* device_class;
    uint32_t state_class;
    uint32_t accuracy_decimals;
};

constexpr SensorMapping sensor_mappings[] = {
    {"temperature", SensorEntityKind::Numeric, "\xC2\xB0" "C", "temperature",
     proto::sensor_state_class_measurement, 1},
    {"humidity", SensorEntityKind::Numeric, "%", "humidity",
     proto::sensor_state_class_measurement, 1},
    {"pressure", SensorEntityKind::Numeric, "hPa", "pressure",
     proto::sensor_state_class_measurement, 1},
    {"presence", SensorEntityKind::Binary, "", "presence", 0, 0},
    {"camera_presence", SensorEntityKind::Binary, "", "presence", 0, 0},
    {"weight_g", SensorEntityKind::Numeric, "g", "weight",
     proto::sensor_state_class_measurement, 1},
    {"flow_rate", SensorEntityKind::Numeric, "g/s", nullptr,
     proto::sensor_state_class_measurement, 1},
    {"camera_last_motion_at", SensorEntityKind::Timestamp, "s", "timestamp", 0, 0},
};

#if HAS_BATTERY_INFO
struct BatteryMapping {
    BatteryField field;
    SensorEntityKind kind;
    const char* device_class;
    uint32_t state_class;
    uint32_t accuracy_decimals;
};

constexpr BatteryMapping battery_mappings[] = {
    {BatteryField::Voltage, SensorEntityKind::Numeric, "voltage",
     proto::sensor_state_class_measurement, 2},
    {BatteryField::Percentage, SensorEntityKind::Numeric, "battery",
     proto::sensor_state_class_measurement, 0},
    {BatteryField::Current, SensorEntityKind::Numeric, "current",
     proto::sensor_state_class_measurement, 2},
    {BatteryField::Power, SensorEntityKind::Numeric, "power",
     proto::sensor_state_class_measurement, 2},
    {BatteryField::DischargePower, SensorEntityKind::Numeric, "power",
     proto::sensor_state_class_measurement, 2},
    {BatteryField::Status, SensorEntityKind::Text, nullptr, 0, 0},
    {BatteryField::ExternalPowerPresent, SensorEntityKind::Binary, nullptr, 0, 0},
    {BatteryField::TimeRemaining, SensorEntityKind::Numeric, "duration",
     proto::sensor_state_class_measurement, 0},
    {BatteryField::TimeToFull, SensorEntityKind::Numeric, "duration",
     proto::sensor_state_class_measurement, 0},
};
static_assert(sizeof(battery_mappings) / sizeof(battery_mappings[0]) == BATTERY_FIELD_COUNT);
#endif

struct SensorState {
    bool valid = false;
    float number = 0;
    bool binary = false;
    char text[32] = {};
};

struct ReportedSensorState {
    SensorState state;
    uint32_t sent_at = 0;
    bool sent = false;
    bool type_warning_logged = false;
};

struct SensorEntity {
    const char* key;
    uint32_t wire_key;
    SensorEntityKind kind;
    const char* unit;
    const char* device_class;
    uint32_t state_class;
    uint32_t entity_category;
    uint32_t accuracy_decimals;
    uint32_t report_min_interval_ms;
    uint32_t report_max_interval_ms;
    float report_min_change;
    bool battery;
#if HAS_BATTERY_INFO
    BatteryField battery_field;
#endif
    ReportedSensorState reported;
};

SensorEntity* sensor_entities = nullptr;
size_t sensor_entity_count = 0;
bool sensor_entities_built = false;

uint32_t sensor_wire_key(const char* key) {
    uint32_t hash = 2166136261u;
    for (const unsigned char* current = reinterpret_cast<const unsigned char*>(key); *current; ++current) {
        hash = (hash ^ *current) * 16777619u;
    }
    return hash;
}

const char* sensor_wire_key_owner(uint32_t key) {
    constexpr const proto::EntityInfo* built_in_entities[] = {
        &proto::screen_on_switch, &proto::active_screen_select, &proto::restart_button,
        &proto::automation_event, &proto::speaker_media_player,
#if HAS_CAMERA
        &save_snapshot_button,
#endif
    };
    if (key == proto::wifi_signal_sensor.key) return proto::wifi_signal_sensor.object_id;
    if (key == proto::internal_heap_sensor.key) return proto::internal_heap_sensor.object_id;
#if IS_EPAPER_FRAME
    if (key == epaper_refresh_result_sensor.key) return epaper_refresh_result_sensor.object_id;
#endif
    for (const auto* entity : built_in_entities) {
        if (key == entity->key) return entity->object_id;
    }
    for (size_t index = 0; index < sensor_entity_count; ++index) {
        if (key == sensor_entities[index].wire_key) return sensor_entities[index].key;
    }
    return nullptr;
}

void append_sensor_entity(const char* key, const SensorMapping& mapping, bool battery,
                          const SensorReportPolicy& report_policy, float report_min_change
#if HAS_BATTERY_INFO
                         , BatteryField battery_field
#endif
) {
    const uint32_t wire_key = sensor_wire_key(key);
    if (const char* owner = sensor_wire_key_owner(wire_key)) {
        LOGW(TAG, "Omitting sensor %s: ESPHome key conflicts with %s", key, owner);
        return;
    }
    SensorEntity& entity = sensor_entities[sensor_entity_count++];
    entity.key = key;
    entity.wire_key = wire_key;
    entity.kind = mapping.kind;
    entity.unit = mapping.unit;
    entity.device_class = mapping.device_class;
    entity.state_class = mapping.state_class;
    entity.entity_category = battery ? proto::entity_category_diagnostic : 0;
    entity.accuracy_decimals = mapping.accuracy_decimals;
    entity.report_min_interval_ms = report_policy.min_interval_ms;
    entity.report_max_interval_ms = report_policy.max_interval_ms;
    entity.report_min_change = report_min_change;
    entity.battery = battery;
#if HAS_BATTERY_INFO
    entity.battery_field = battery_field;
#endif
}

const SensorMapping* mapping_for(const char* measurement) {
    for (const SensorMapping& mapping : sensor_mappings) {
        if (strcmp(measurement, mapping.measurement) == 0) return &mapping;
    }
    return nullptr;
}

void build_sensor_entities() {
    if (sensor_entities_built) return;
    sensor_entities_built = true;
    const size_t field_count = sensor_manager_field_count();
    size_t capacity = field_count;
#if HAS_BATTERY_INFO
    BatterySnapshot battery;
    sensor_manager_get_battery(battery);
    SensorReportPolicy battery_report_policy{};
    if (battery.supported && !sensor_manager_battery_report_policy(battery_report_policy)) {
        LOGE(TAG, "Could not read battery report policy");
        battery.supported = 0;
    }
    for (const BatteryMapping& mapping : battery_mappings) {
        if (battery.supported & battery_field_mask(mapping.field)) ++capacity;
    }
#endif
    if (!capacity) return;
    void* memory = config_psram_alloc(capacity * sizeof(SensorEntity), "ESPHome sensors");
    if (!memory) return;
    sensor_entities = new (memory) SensorEntity[capacity]{};

    for (size_t index = 0; index < field_count; ++index) {
        const SensorField* field = sensor_manager_field_at(index);
        const char* key = sensor_manager_key_at(index);
        if (!field || !key) continue;
        const SensorMapping* mapping = mapping_for(field->key);
        if (!mapping) continue;
        if (!field->unit || strcmp(field->unit, mapping->unit) != 0) {
            LOGW(TAG, "Omitting sensor %s: unit '%s' does not match mapping '%s'",
                 key, field->unit ? field->unit : "(unknown)", mapping->unit);
            continue;
        }
        SensorReportPolicy report_policy{};
        if (!sensor_manager_field_report_policy_at(index, report_policy)) {
            LOGE(TAG, "Could not read report policy for sensor %s", key);
            continue;
        }
        append_sensor_entity(key, *mapping, false, report_policy, field->report_min_change
#if HAS_BATTERY_INFO
                             , BatteryField::Count
#endif
        );
    }
#if HAS_BATTERY_INFO
    for (const BatteryMapping& mapping : battery_mappings) {
        if (!(battery.supported & battery_field_mask(mapping.field))) continue;
        const BatteryFieldInfo& field = battery_field_info(mapping.field);
        append_sensor_entity(field.json_key,
            {nullptr, mapping.kind, field.unit, mapping.device_class, mapping.state_class,
             mapping.accuracy_decimals},
            true, battery_report_policy, field.report_min_change,
            mapping.field);
    }
#endif
}

void sensor_entity_name(const char* key, char* name, size_t name_size) {
    size_t output = 0;
    bool capitalize = true;
    while (*key && output + 1 < name_size) {
        if (*key == '_') {
            name[output++] = ' ';
            capitalize = true;
        } else {
            const char character = *key++;
            name[output++] = capitalize && character >= 'a' && character <= 'z'
                ? static_cast<char>(character - 'a' + 'A') : character;
            capitalize = false;
            continue;
        }
        ++key;
    }
    name[output] = '\0';
}

void report_type_mismatch(size_t index) {
    ReportedSensorState& reported_state = sensor_entities[index].reported;
    if (!reported_state.type_warning_logged) {
        LOGW(TAG, "Sensor %s returned a value with an incompatible type",
             sensor_entities[index].key);
        reported_state.type_warning_logged = true;
    }
}

void read_sensor_entity(size_t index
#if HAS_BATTERY_INFO
                        , const BatterySnapshot* battery
#endif
                        , SensorState& state) {
    const SensorEntity& entity = sensor_entities[index];
    ReportedSensorState& reported_state = sensor_entities[index].reported;
    state = {};
    if (entity.battery) {
#if HAS_BATTERY_INFO
        if (!battery || !(battery->supported & battery_field_mask(entity.battery_field))) return;
        const float value = battery->readings.get(entity.battery_field);
        if (!isfinite(value)) return;
        if (entity.kind == SensorEntityKind::Text) {
            const char* text = battery_status_text(value);
            if (text) {
                state.valid = true;
                strlcpy(state.text, text, sizeof(state.text));
            }
        } else if (entity.kind == SensorEntityKind::Binary) {
            state.valid = true;
            state.binary = value != 0;
        } else {
            state.valid = true;
            state.number = value;
        }
#endif
        return;
    }

    if (entity.kind == SensorEntityKind::Timestamp) {
        uint32_t epoch = 0;
        if (!sensor_manager_get_uint32(entity.key, &epoch)) {
            double number = 0;
            if (sensor_manager_get_number(entity.key, &number)) report_type_mismatch(index);
            return;
        }
        const time_t timestamp = static_cast<time_t>(epoch);
        struct tm utc;
        if (!gmtime_r(&timestamp, &utc)) return;
        if (!strftime(state.text, sizeof(state.text), "%Y-%m-%dT%H:%M:%SZ", &utc)) return;
        state.valid = true;
        reported_state.type_warning_logged = false;
        return;
    }

    double number = 0;
    bool is_bool = false;
    if (!sensor_manager_get_number(entity.key, &number, &is_bool)) return;
    if ((entity.kind == SensorEntityKind::Binary) != is_bool) {
        report_type_mismatch(index);
        return;
    }
    reported_state.type_warning_logged = false;
    state.valid = true;
    if (entity.kind == SensorEntityKind::Binary) state.binary = number != 0;
    else {
        state.number = static_cast<float>(number);
        if (!isfinite(state.number)) state.valid = false;
    }
}

bool sensor_state_equal(const SensorState& left, const SensorState& right, SensorEntityKind kind) {
    if (left.valid != right.valid) return false;
    if (!left.valid) return true;
    switch (kind) {
    case SensorEntityKind::Numeric: return left.number == right.number;
    case SensorEntityKind::Binary: return left.binary == right.binary;
    case SensorEntityKind::Timestamp:
    case SensorEntityKind::Text: return strcmp(left.text, right.text) == 0;
    }
    return false;
}

bool meets_min_change(float current, float previous, float minimum) {
    const double high = current > previous ? current : previous;
    const double low = current > previous ? previous : current;
    const double change = high - low;
    if (change >= minimum) return true;
    // Allow half a float step of rounding at each operand, including the threshold.
    const double rounding = ((high - nextafterf(high, low)) + (nextafterf(low, high) - low) +
                             (static_cast<double>(minimum) - nextafterf(minimum, 0))) * 0.5;
    return change + rounding >= minimum;
}

bool sensor_state_should_report(const SensorEntity& entity, const ReportedSensorState& previous,
                                const SensorState& current, uint32_t now, bool force) {
    if (force || !previous.sent) return true;

    const uint32_t elapsed = now - previous.sent_at;
    const bool heartbeat_due = entity.report_max_interval_ms && current.valid &&
        elapsed >= entity.report_max_interval_ms;
    if (!sensor_state_equal(previous.state, current, entity.kind)) {
        if (!previous.state.valid || !current.valid || entity.kind != SensorEntityKind::Numeric) return true;

        const bool change_due = entity.report_min_change <= 0 ||
            meets_min_change(current.number, previous.state.number, entity.report_min_change);
        const bool interval_due = !entity.report_min_interval_ms ||
            elapsed >= entity.report_min_interval_ms;
        if (change_due && interval_due) return true;
    }
    return heartbeat_due;
}

bool list_sensor_entity(api::Connection& connection, const SensorEntity& entity) {
    char name[SENSOR_LOCAL_KEY_MAX_LEN + 1];
    sensor_entity_name(entity.key, name, sizeof(name));
    switch (entity.kind) {
    case SensorEntityKind::Numeric: {
        const proto::SensorInfo info{entity.wire_key, entity.key, name, entity.unit,
            entity.device_class, entity.state_class, entity.entity_category,
            entity.accuracy_decimals, false};
        return list_sensor(connection, info);
    }
    case SensorEntityKind::Binary: {
        const proto::EntityInfo info{entity.wire_key, entity.key, name, nullptr,
                                     entity.device_class, entity.entity_category};
        return connection.send_encoded(proto::ListEntitiesBinarySensorResponse,
            [&](uint8_t* out, size_t capacity, size_t& size) {
                return proto::encode_binary_sensor_info(out, capacity, size, info);
            });
    }
    case SensorEntityKind::Timestamp:
    case SensorEntityKind::Text: {
        const proto::TextSensorInfo info{entity.wire_key, entity.key, name, nullptr,
                                         false, entity.entity_category, entity.device_class};
        return connection.send_encoded(proto::ListEntitiesTextSensorResponse,
            [&](uint8_t* out, size_t capacity, size_t& size) {
                return proto::encode_text_sensor_info(out, capacity, size, info);
            });
    }
    }
    return false;
}

bool send_sensor_entity_state(api::Connection& connection, const SensorEntity& entity,
                              const SensorState& state) {
    switch (entity.kind) {
    case SensorEntityKind::Numeric:
        return send_sensor(connection, entity.wire_key, state.number, !state.valid);
    case SensorEntityKind::Binary:
        return connection.send_encoded(proto::BinarySensorStateResponse,
            [&](uint8_t* out, size_t capacity, size_t& size) {
                return proto::encode_binary_sensor_state(out, capacity, size,
                    entity.wire_key, state.binary, !state.valid);
            });
    case SensorEntityKind::Timestamp:
    case SensorEntityKind::Text:
        return connection.send_encoded(proto::TextSensorStateResponse,
            [&](uint8_t* out, size_t capacity, size_t& size) {
                return proto::encode_text_sensor_state(out, capacity, size,
                    entity.wire_key, state.text, !state.valid);
            });
    }
    return false;
}

bool list_sensor_entities(api::Connection& connection) {
    build_sensor_entities();
    for (size_t index = 0; index < sensor_entity_count; ++index) {
        if (!list_sensor_entity(connection, sensor_entities[index])) return false;
    }
    return true;
}

bool send_sensor_entity_states(api::Connection& connection, bool force) {
    build_sensor_entities();
#if HAS_BATTERY_INFO
    BatterySnapshot battery;
    sensor_manager_get_battery(battery);
#endif
    for (size_t index = 0; index < sensor_entity_count; ++index) {
        SensorState current;
        read_sensor_entity(index
#if HAS_BATTERY_INFO
                           , &battery
#endif
                           , current);
        ReportedSensorState& previous = sensor_entities[index].reported;
        const SensorEntity& entity = sensor_entities[index];
        if (!sensor_state_should_report(entity, previous, current, millis(), force)) continue;
        if (!send_sensor_entity_state(connection, entity, current)) return false;
        previous.state = current;
        previous.sent_at = millis();
        previous.sent = true;
    }
    return true;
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

bool diagnostics_changed(int rssi) {
#if HAS_DISPLAY
    if (current_heap() != reported.heap) return true;
#endif
    return rssi != reported.rssi;
}
} // namespace

bool ha_native_entities_list(api::Connection& connection) {
    return list_sensor(connection, proto::wifi_signal_sensor)
           && list_sensor_entities(connection)
#if HAS_DISPLAY || HAS_BUTTON
           && list_remote_action_buttons(connection)
           && connection.send_encoded(proto::ListEntitiesEventResponse,
               [](uint8_t* out, size_t capacity, size_t& size) {
                   return proto::encode_event_info(out, capacity, size, proto::automation_event,
                                                   ha_event_types(), HA_EVENT_TYPE_COUNT);
               })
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
           && send_sensor_entity_states(connection, true)
#if HAS_DISPLAY
           && send_screen_on(connection, screen_is_on()) && send_screen(connection, current_screen())
#endif
#if HAS_HA_MEDIA_PLAYER
           && (!ha_media_player_ready() || send_speaker(connection))
#endif
#if IS_EPAPER_FRAME
           && send_epaper_refresh_result(connection)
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
#if HAS_DISPLAY || HAS_BUTTON
    if (type == proto::ButtonCommandRequest) {
        for (uint8_t index = 0; index < HA_REMOTE_ACTION_COUNT; ++index) {
            if (command.key == remote_action_buttons[index].key) {
                ha_remote_actions_request(index);
                return true;
            }
        }
    }
#endif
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
    if (ok) ok = send_sensor_entity_states(connection, false);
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
    return ok;
}
#endif
