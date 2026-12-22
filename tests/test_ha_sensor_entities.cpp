#include "../src/app/ha_native_entities.cpp"
#include "../src/app/sensors/sensor_manager.cpp"
#include "../src/app/battery_info.cpp"

#include <cassert>
#include <cmath>
#include <cstring>

namespace {
uint32_t now_ms = 0;
bool indoor_failed = false;
uint32_t motion_epoch = 1791360000;
BatterySample battery_sample;

const SensorField temperature_field[] = {
    {"temperature", "Temperature in Celsius.", "\xC2\xB0" "C", "21.5", 0.1f},
};
const SensorField device_fields[] = {
    {"presence", "Presence state.", "", "1"},
    {"camera_presence", "Camera presence state.", "", "0"},
    {"camera_last_motion_at", "Last motion Unix timestamp.", "s", "1791360000"},
    {"weight_g", "Weight in grams.", "g", "250.5", 0.1f},
    {"flow_rate", "Flow rate in grams per second.", "g/s", "4.2"},
    {"dummy_value", "Synthetic reading.", "", "1"},
    {"humidity", "Relative humidity.", "ppm", "45"},
};

void sample_indoor(JsonObject& readings) {
    sensor_manager_set_number(readings, "temperature", 21.5f, !indoor_failed);
}

void sample_outdoor(JsonObject& readings) {
    sensor_manager_set_number(readings, "temperature", 18.25f, true);
}

void sample_device(JsonObject& readings) {
    sensor_manager_set_bool(readings, "presence", true, true);
    sensor_manager_set_bool(readings, "camera_presence", false, true);
    readings["camera_last_motion_at"] = motion_epoch;
    sensor_manager_set_number(readings, "weight_g", 250.5f, true);
    sensor_manager_set_number(readings, "flow_rate", 4.2f, true);
    sensor_manager_set_number(readings, "dummy_value", 1, true);
    sensor_manager_set_number(readings, "humidity", 45, true);
}

void sample_battery(BatterySample& sample) {
    sample = battery_sample;
}

void register_test_sensors(SensorRegistry& registry) {
    SensorCallbacks indoor = {};
    indoor.name = "indoor";
    indoor.instance_id = "indoor";
    indoor.report_min_interval_ms = 60000;
    indoor.report_max_interval_ms = 900000;
    indoor.fields = temperature_field;
    indoor.field_count = 1;
    indoor.sample = sample_indoor;
    assert(registry.add(indoor));

    SensorCallbacks outdoor = indoor;
    outdoor.name = "outdoor";
    outdoor.instance_id = "outdoor";
    outdoor.sample = sample_outdoor;
    assert(registry.add(outdoor));

    SensorCallbacks collision = outdoor;
    collision.instance_id = "sensor_zvrvhbuk";
    assert(registry.add(collision));
    collision.instance_id = "sensor_dhggoxuz";
    assert(registry.add(collision));

    SensorCallbacks device = {};
    device.name = "device";
    device.instance_id = "device";
    device.report_min_interval_ms = 1000;
    device.fields = device_fields;
    device.field_count = sizeof(device_fields) / sizeof(device_fields[0]);
    device.sample = sample_device;
    assert(registry.add(device));

    static const BatteryProvider provider = {
        "Host test battery.",
        battery_field_mask(BatteryField::Voltage) |
            battery_field_mask(BatteryField::Current) |
            battery_field_mask(BatteryField::Status) |
            battery_field_mask(BatteryField::TimeToFull),
        sample_battery,
    };
    SensorCallbacks battery = {};
    battery.name = "battery";
    battery.battery = &provider;
    battery.report_min_interval_ms = 60000;
    battery.report_max_interval_ms = 900000;
    assert(registry.add(battery));
}

size_t find_entity(const char* key) {
    for (size_t index = 0; index < sensor_entity_count; ++index) {
        if (strcmp(sensor_entities[index].key, key) == 0) return index;
    }
    return sensor_entity_count;
}
} // namespace

unsigned long millis() { return now_ms; }
bool ota_activity_is_active() { return false; }
static unsigned remote_requests = 0;
static uint8_t requested_remote = 255;
bool ha_remote_actions_request(uint8_t index) {
    ++remote_requests;
    requested_remote = index;
    return true;
}

void sensor_manager_register_all(SensorRegistry& registry) {
    register_test_sensors(registry);
}

int main() {
    for (uint8_t index = 0; index < 3; ++index) {
        const uint8_t command[] = {0x0d, static_cast<uint8_t>(0x31 + index), 0x54, 0x4d, 0x52};
        bool handled = false;
        assert(ha_native_entities_on_message(proto::ButtonCommandRequest, command, sizeof(command), handled));
        assert(handled && remote_requests == index + 1U && requested_remote == index);
        assert(ha_native_entities_on_message(proto::SwitchCommandRequest, command, sizeof(command), handled));
        assert(handled && remote_requests == index + 1U);
    }
    const uint8_t unknown[] = {0x0d, 0x34, 0x54, 0x4d, 0x52};
    bool handled = false;
    assert(ha_native_entities_on_message(proto::ButtonCommandRequest, unknown, sizeof(unknown), handled));
    assert(handled && remote_requests == 3);
    battery_sample.set(BatteryField::Voltage, 4.0f);
    battery_sample.set(BatteryField::Current, 0.5f);
    battery_sample.set_status(BatteryStatus::Charging);
    battery_sample.set(BatteryField::TimeToFull, 30);

    build_sensor_entities();
    assert(find_entity("indoor_temperature") < sensor_entity_count);
    assert(find_entity("outdoor_temperature") < sensor_entity_count);
    assert(find_entity("sensor_zvrvhbuk_temperature") < sensor_entity_count);
    assert(find_entity("sensor_dhggoxuz_temperature") == sensor_entity_count);
    assert(find_entity("device_presence") < sensor_entity_count);
    assert(find_entity("device_camera_presence") < sensor_entity_count);
    assert(find_entity("device_camera_last_motion_at") < sensor_entity_count);
    assert(find_entity("device_weight_g") < sensor_entity_count);
    assert(find_entity("device_flow_rate") < sensor_entity_count);
    assert(find_entity("device_dummy_value") == sensor_entity_count);
    assert(find_entity("device_humidity") == sensor_entity_count);
    assert(find_entity("external_power_present") == sensor_entity_count);

    const SensorEntity& indoor = sensor_entities[find_entity("indoor_temperature")];
    assert(indoor.report_min_interval_ms == 60000);
    assert(indoor.report_max_interval_ms == 900000);
    assert(indoor.report_min_change == 0.1f);
    const SensorEntity& battery_current = sensor_entities[find_entity("battery_current")];
    assert(battery_current.report_min_interval_ms == 60000);
    assert(battery_current.report_max_interval_ms == 900000);
    assert(battery_current.report_min_change == 0.01f);
    const SensorEntity& battery_status = sensor_entities[find_entity("battery_status")];

    for (size_t left = 0; left < sensor_entity_count; ++left) {
        for (size_t right = left + 1; right < sensor_entity_count; ++right) {
            assert(sensor_entities[left].wire_key != sensor_entities[right].wire_key);
        }
    }
    assert(sensor_wire_key("temperature") == 0xe9f2a935u);
    assert(sensor_wire_key("indoor_temperature") == 0xe3a4fcd3u);
    assert(sensor_wire_key("outdoor_temperature") == 0x07804c92u);

    SensorState value;
    BatterySnapshot empty_battery;
    size_t index = find_entity("indoor_temperature");
    read_sensor_entity(index, &empty_battery, value);
    assert(!value.valid);

    sensor_manager_sample_once();
    read_sensor_entity(index, &empty_battery, value);
    assert(value.valid && value.number == 21.5f);
    read_sensor_entity(find_entity("device_presence"), &empty_battery, value);
    assert(value.valid && value.binary);

    read_sensor_entity(find_entity("device_camera_last_motion_at"), &empty_battery, value);
    assert(value.valid);
    assert(strcmp(value.text, "2026-10-07T08:00:00Z") == 0);

    BatterySnapshot battery;
    sensor_manager_get_battery(battery);
    index = find_entity("battery_power");
    read_sensor_entity(index, &battery, value);
    assert(value.valid && value.number == 2.0f);
    read_sensor_entity(find_entity("battery_discharge_power"), &battery, value);
    assert(value.valid && value.number == 0.0f);
    read_sensor_entity(find_entity("battery_status"), &battery, value);
    assert(value.valid && strcmp(value.text, "Charging") == 0);

    indoor_failed = true;
    now_ms = 2000;
    sensor_manager_loop();
    read_sensor_entity(find_entity("indoor_temperature"), &battery, value);
    assert(!value.valid);
    read_sensor_entity(find_entity("outdoor_temperature"), &battery, value);
    assert(value.valid && value.number == 18.25f);
    indoor_failed = false;
    now_ms = 4000;
    sensor_manager_loop();
    read_sensor_entity(find_entity("indoor_temperature"), &battery, value);
    assert(value.valid && value.number == 21.5f);

    ReportedSensorState previous;
    previous.sent = true;
    previous.state.valid = true;
    previous.sent_at = 100;
    previous.state.number = 21.5f;
    SensorState pending;
    pending.valid = true;
    pending.number = 21.55f;
    assert(!sensor_state_should_report(indoor, previous, pending, 60100, false));
    pending.number = 21.61f;
    assert(!sensor_state_should_report(indoor, previous, pending, 1000, false));
    assert(sensor_state_should_report(indoor, previous, pending, 60100, false));
    pending.number = 21.55f;
    assert(!sensor_state_should_report(indoor, previous, pending, 899999, false));
    assert(sensor_state_should_report(indoor, previous, pending, 900100, false));
    assert(sensor_state_should_report(indoor, previous, pending, 900100, true));

    const SensorEntity& voltage = sensor_entities[find_entity("battery_voltage")];
    previous.state.number = 3.80f;
    pending.number = 3.81f;
    assert(sensor_state_should_report(voltage, previous, pending, 60100, false));
    pending.number = 3.8099f;
    assert(!sensor_state_should_report(voltage, previous, pending, 60100, false));

    const SensorEntity& scale = sensor_entities[find_entity("device_weight_g")];
    previous.state.number = 250.5f;
    pending.number = 250.6f;
    previous.sent_at = 100;
    assert(!sensor_state_should_report(scale, previous, pending, 1099, false));
    assert(sensor_state_should_report(scale, previous, pending, 1100, false));

    const SensorEntity& presence = sensor_entities[find_entity("device_presence")];
    previous.state.binary = false;
    pending.binary = true;
    assert(sensor_state_should_report(presence, previous, pending, 101, false));
    previous.state.text[0] = '\0';
    strlcpy(previous.state.text, "Charging", sizeof(previous.state.text));
    strlcpy(pending.text, "Discharging", sizeof(pending.text));
    assert(sensor_state_should_report(battery_status, previous, pending, 101, false));
    strlcpy(pending.text, "Charging", sizeof(pending.text));
    previous.sent_at = 100;
    assert(!sensor_state_should_report(battery_status, previous, pending, 899999, false));
    assert(sensor_state_should_report(battery_status, previous, pending, 900100, false));
    pending.valid = false;
    assert(sensor_state_should_report(scale, previous, pending, 101, false));
    previous.state.valid = false;
    pending.valid = true;
    assert(sensor_state_should_report(scale, previous, pending, 101, false));
}
