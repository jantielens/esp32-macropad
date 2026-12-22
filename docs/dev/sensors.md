---
title: Sensors Developer Guide
description: Register local sensors with sampling intervals, shared cached readings, and binding metadata.
---

## Overview of Sensor Pattern
This project uses a **registry-based sensor pattern** that keeps sensor implementations isolated in `src/app/sensors/`. Only a single registration point in `src/app/sensors.cpp` uses compile-time flags to include sensor adapters, which keeps the main app clean and avoids scattered `#if HAS_SENSOR_*` logic.

Key points:
- Each sensor adapter is a small wrapper around a library or the board hardware
  facade; board-specific register transactions stay in that facade.
- Adapters declare their fields and sampling interval, and produce one JSON sample.
- The manager schedules sampling and shares cached readings with the API,
  `[sensor:key;format]` and `[battery:key;format]` bindings; consumers never
  trigger hardware reads.
- ESPHome maps registered generic fields only when their key and unit have a
  compatible entity definition. Supported battery fields use the same typed
  cache; unmapped generic fields are not published as ESPHome entities.
- Only enabled sensors are compiled (guarded in `src/app/sensors.cpp`).

Optional testing helper:
- A dummy sensor can be enabled to emit a synthetic `dummy_value` for UI/API/BLE testing.

Battery-powered boards can enable the reusable ADC battery adapter. It averages
calibrated ADC millivolt readings, applies the board's divider and calibration
factor, and publishes voltage plus an approximate resting single-cell LiPo
percentage through the API and BTHome BLE telemetry. Supported battery fields
are also exposed as ESPHome entities when the Native API is enabled.

## Sampling Contract

The sensor owns hardware settings, its sampling callback, field descriptions,
and its requested interval. The manager owns timers, cached values, and locking.
No new task or user-facing sampling setting is required.

- Polled sensors default to `sample_interval_ms = 2000`. Set a different
  interval in the adapter registration for slower hardware.
- The first normal loop samples each sensor immediately. Later loops sample
  only sensors whose intervals have elapsed.
- Duty-cycle wakes call `sensor_manager_sample_once()` before reporting. It
  samples every sensor once, regardless of interval; repeated
  consumer reads and one-shot calls do not sample again in that wake.
- An event sensor sets `event_driven = true` and supplies a `loop` callback
  returning `true` when its sampled fields changed. Existing event publishing
  remains in that callback; the manager refreshes its cache on the same loop.
- Sampling pauses during OTA. Pending event snapshots are refreshed afterward.
- Omit a field when sampling was skipped to keep its cached value. Set it to
  `null` when the current reading is invalid; the manager accepts finite numbers
  and booleans and marks explicit null or invalid values unavailable.
  Before the first successful sample, consumers see an unavailable value.
- Cached values live only in RAM and are reset by reboot or deep sleep.
- Declare every field in a static `SensorField` array with a description,
  optional unit, and optional representative example value. Use `""` for a
  known unitless value and `nullptr` for an unknown unit. Only declared fields
  are cached. The array and strings must
  remain valid for the lifetime of the firmware.
- A provider can set `instance_id` when another provider publishes the same
  measurement key. Its local key becomes `<instance_id>_<measurement>`; without
  an ID, the measurement key stays unchanged. Duplicate local keys are rejected.

The API retains native JSON booleans. Cached readings remain available to
bindings even when a sensor is not represented by an ESPHome entity. A provider
with `instance_id` exposes the generated local key in the API and binding
reference.

Unnamed providers reuse their declared field keys. The registry allocates
generated keys only for named providers, and the ESPHome publisher allocates
its entity and reporting state table once, based on the registered fields and
supported battery fields. Both allocations prefer PSRAM and fall back to the
default heap. If generated-key allocation fails, the registry logs and rejects
the named provider. If the ESPHome table cannot be allocated, local sensor
consumers still work.

## ESPHome Reporting

ESPHome reporting is separate from sampling. The manager continues sampling and
updating the cache at each provider's normal rate; the Native API publisher
applies reporting policy when sending states.

Set `report_min_interval_ms` and `report_max_interval_ms` on `SensorCallbacks`.
Set `report_min_change` on each numeric `SensorField`; its unit is the field's
declared unit. Battery field thresholds live in `BatteryFieldInfo` and are
shared by all battery providers. Each value defaults to zero, which disables
that filter. A nonzero maximum interval must not be less than the minimum.

The minimum change is measured against the last value reported to Home
Assistant, not the last sample. Numeric changes report only when the change
reaches the threshold and the minimum interval has elapsed. The heartbeat
resends the current valid state when the maximum interval elapses, even if the
value has not changed. The publisher checks the latest cached value each loop;
it does not queue intermediate samples or cause additional sampling.

The initial state after connection, changes to or from unavailable, and changes
to non-numeric states are sent immediately. The heartbeat can resend unchanged
valid numeric, binary, and text states. With all three settings zero, changed
states are sent immediately and unchanged states are not repeated.

If two local fields produce the same ESPHome wire key, the publisher logs and
omits the later entity. Built-in entities take precedence. The sensor cache,
bindings, and local API still use the original local keys.

Current reporting policies:

| Provider | Minimum interval | Heartbeat | Minimum change |
|---|---:|---:|---|
| BME280, AHT10, Sticky SHT40 | 60 s | 15 min | Temperature 0.1 °C; humidity 1 percentage point; pressure 0.5 hPa |
| Battery providers | 60 s | 15 min | Shared per-field values below |
| HX711 / NAU7802 | 1 s | Off | Off |
| Presence, camera motion, dummy | Off | Off | Off |

Battery thresholds are 0.01 V, 1 percentage point, 0.01 A, 0.05 W for power
and discharge power, and 1 minute for runtime estimates. Battery status and
external-power presence have no delta; their changes still report immediately.

## Shared battery contract

`HAS_BATTERY_INFO` defaults to false. Enable it in board overrides only when
the firmware has a battery provider, including inherited board variants.
It gates the typed cache, battery sampling integration, API serialization,
ESPHome battery entities, binding resolver and generated reference metadata.
Ordinary sensor support is independent. `HAS_SENSOR_BATTERY_ADC` requires
`HAS_BATTERY_INFO`; native frame battery reads used for low-battery control
remain independent of telemetry.

Battery adapters register a `BatteryProvider` through `SensorCallbacks::battery`
instead of generic sensor fields. A board has one battery provider. It declares
supported `BatteryField` values, a persistent measurement description, and a
callback that fills a `BatterySample`. The sensor manager owns scheduling,
one typed battery cache, and its existing cache lock; there is no second polling
task or duplicate JSON reading cache. API serialization and ESPHome battery
entities use the shared field definitions.

```cpp
static void sample_battery(BatterySample &sample) {
  float voltage = 0, current = 0;
  if (!board_battery_read(voltage, current)) return;
  sample.set(BatteryField::Voltage, voltage);
  sample.set(BatteryField::Current, current);
}

static const BatteryProvider provider = {
  "Monitor conversion readings; current is positive when charging.",
  battery_field_mask(BatteryField::Voltage) |
    battery_field_mask(BatteryField::Current),
  sample_battery,
};

SensorCallbacks callbacks = {};
callbacks.name = "Battery monitor";
callbacks.battery = &provider;
callbacks.sample_interval_ms = 5000;
registry.add(callbacks);
```

Omitted or invalid sample values are unavailable, never successful empty strings
or default zero readings. Normalize hardware units and signed current in the
adapter. Voltage represents the whole battery pack, not necessarily one cell.
Power and positive discharge power are derived centrally from the same
voltage/current sample. A partial sample cannot synthesize power from cached
inputs. Describe sampled versus averaged measurements and calibration limits
in the provider description.

Supply `BatteryStatus` only from reliable device flags or documented thresholds.
Do not infer Full from percentage or charging from external supply detection.
A provider supplying runtime estimates must also establish the applicable
Charging/Discharging state. Convert native sentinel values to unavailable in
the adapter; zero minutes remains valid. Runtime comes from the provider, not
a generic guessed capacity model.

Each field expires after three sampling intervals without a successful sample,
excluding OTA pauses observed by the sensor loop or cache readers. Status and
runtime clear immediately on invalid or inapplicable samples. State changes
invalidate incompatible cached current/power before applying the new sample.
Generic sensor fields omitted from a sample retain their cached values;
explicit invalid values clear them.

Driver-owned sampling uses an event-driven registration with a null provider
callback. The driver calls `sensor_manager_record_battery()` after its existing
read, under normal task context, instead of adding periodic hardware polling.
E-Paper Frame providers use a 60-second freshness interval, giving three minutes
of active cache lifetime. This does not change frame refresh, sleep or low-battery
control behavior.

`[battery:...]` is registered only when `HAS_BATTERY_INFO` is enabled.
On those builds, all canonical keys validate; unsupported fields resolve
unavailable. Disabled builds omit the scheme, its metadata and cache entirely;
battery tokens produce `ERR:unknown` even with a fallback. Supported
and unsupported keys are grouped in generated binding metadata, with text status
and numeric measurement authoring types. Battery fields are not duplicated as
`[sensor:...]` aliases. The API includes only supported battery fields, using
the shared JSON names such as `battery_voltage`, `battery_power`,
`battery_status` (string), and `external_power_present` (boolean).

To add a genuinely new measurement, extend `BatteryField` and its shared
definition, then implement it only in providers that support its semantics.
Keep averaged power, capacity, battery temperature, cycle count and health
distinct from existing sampled measurements rather than mapping unlike gauge
registers onto one key. Update binding metadata and focused tests together.
See [battery pad examples](../user/pads/data-sources.md#show-battery-information).

## Step-by-Step: Add Your Own Sensor (BME280 Example)
This is the full pattern using the BME280 adapter as reference.

### 1) Add compile-time flags (defaults)
Add defaults in `src/app/board_config.h`:
- `HAS_SENSOR_BME280`
- I2C pins and address

Then enable in a board override:
- `src/boards/<board>/board_overrides.h`

Example:
```cpp
#define HAS_SENSOR_BME280 true
#define SENSOR_I2C_SDA 8
#define SENSOR_I2C_SCL 9
#define BME280_I2C_ADDR 0x76
```

### 2) Add adapter files
Create:
- `src/app/sensors/bme280_sensor.h`
- `src/app/sensors/bme280_sensor.cpp`

The adapter should:
- `begin()` → library init
- `appendJson(JsonObject &doc)` → write values into the JSON object

Tip: use the sensor framework helpers to keep adapters small:
- `sensor_manager_set_number()` / `sensor_manager_set_bool()` for JSON values

### 3) Register the sensor

Register the sampling contract in the adapter. Its field catalog also generates
binding keys and portal/MCP documentation; do not add a second sensor list to
the binding resolver.

```cpp
static void bme280_sample(JsonObject &doc) {
  g_bme280_adapter.appendJson(doc);
}

void register_bme280_sensor(SensorRegistry &registry) {
  static const SensorField fields[] = {
    {"temperature", "Temperature in degrees Celsius.", "\xC2\xB0" "C", "21.37"},
    {"humidity", "Relative humidity in percent.", "%", "54.2"},
    {"pressure", "Atmospheric pressure in hPa.", "hPa", "1013.25"},
  };
  SensorCallbacks callbacks = {};
  callbacks.name = "BME280";
  callbacks.init = bme280_init;
  callbacks.sample = bme280_sample;
  callbacks.sample_interval_ms = 10000;
  callbacks.fields = fields;
  callbacks.field_count = sizeof(fields) / sizeof(fields[0]);
  registry.add(callbacks);
}
```

Omit the interval assignment to use two seconds. Sampling callbacks run on
the main task, outside the cache lock; use the owning hardware facade's bus
lock when hardware is shared with another task. API and binding callbacks must
not call the adapter directly.

The field catalog also supplies numeric authoring metadata for binding and
button builders. Examples make previews available before a sensor has a valid
reading, but are never returned by the runtime resolver or stored as readings.
Sensor bindings accept a single floating-point format such as `%.1f`; display
units stay outside the token.

In `src/app/sensors.cpp`, include and register it behind a compile-time flag:
```cpp
#if HAS_SENSOR_BME280
#include "sensors/bme280_sensor.cpp"
#endif

void sensor_manager_register_all(SensorRegistry &registry) {
#if HAS_SENSOR_BME280
    register_bme280_sensor(registry);
#endif
}
```

### Example: LD2410 OUT pin (no UART)
For a simple presence-only LD2410 setup, use its **OUT** pin as a digital input:
- Add `HAS_SENSOR_LD2410_OUT` and `LD2410_OUT_PIN` in your board override.
- Implement an interrupt-based adapter that updates a cached `presence` boolean.
- Expose it in JSON as `sensors.presence` (true/false/null).
- Expose the reading through the sensor registry and `/api/health`.
- Add a separate ESPHome Native API entity in `ha_native_entities.*` only if
  the sensor should appear in Home Assistant.

### Example: AHT10 (I2C temperature and humidity)

Enable it in your board override:

```cpp
#define HAS_SENSOR_AHT10 true
#define SENSOR_I2C_SDA 19
#define SENSOR_I2C_SCL 20
```

The adapter supports AHT10 and AHT20 devices at address `0x38`. It publishes
`temperature` and `humidity` through `/api/health` and local bindings, and
advertises BTHome temperature and humidity objects when `HAS_BLE` is enabled.

### Example: Battery ADC

Enable the generic adapter with the hardware-specific voltage-divider values:

```cpp
#define HAS_BATTERY_INFO true
#define HAS_SENSOR_BATTERY_ADC true
#define BATTERY_ADC_PIN 0
#define BATTERY_ADC_DIVIDER 2.0f
#define BATTERY_ADC_CALIBRATION 1.0f
#define BATTERY_ADC_SAMPLE_COUNT 8
```

The adapter publishes `battery_voltage` in volts and `battery_percentage` as an
approximate state of charge for a resting single-cell LiPo. Adjust
`BATTERY_ADC_CALIBRATION` after comparing the reported voltage with a trusted
multimeter reading.

### StopWatch PMIC Battery

The StopWatch board selects
[src/boards/m5stack-stopwatch/stopwatch_battery_sensor.cpp](../../src/boards/m5stack-stopwatch/stopwatch_battery_sensor.cpp)
through `BOARD_SENSOR_SOURCE`. The sketch-root sensor aggregator includes it
and calls `board_register_sensors()`. This opt-in provider uses the existing
sensor registry; generic sensor code does not test board identity. The provider
rejects simultaneous `HAS_SENSOR_BATTERY_ADC` selection to avoid duplicate
battery fields, while reusing its single-cell voltage curve helper.

It reads M5PM1 through the board hardware facade on the already-initialized, locked
internal I2C bus. It does not enable an ESP32 battery ADC or reinitialize Wire.
Battery millivolts come from registers 0x22/0x23; input voltage and the
active-low charger-status GPIO determine charging state.

It publishes `battery_voltage` (volts), `battery_percentage` (the shared
approximate single-cell LiPo voltage curve), and `battery_status` (text)
plus `external_power_present` (boolean) in `/api/health`'s `sensors` object.
Supported voltage and percentage readings also appear as ESPHome entities.
PMIC input voltage above 4 V establishes
external power; a non-charging signal does not establish Discharging, Idle or Full.
Invalid readings produce `null` until a successful sample; subsequent failures
expire according to the shared battery contract. Percentage is not a fuel-gauge measurement and can vary under load or
while charging. Verify voltage and charging behavior on hardware before
relying on them. Charging-current configuration and power-button defaults are
not changed by telemetry.

### Example: Dummy sensor (synthetic values)
Enable it in your board override:
```cpp
#define HAS_SENSOR_DUMMY true
```
The dummy adapter publishes `dummy_value` (0.00–99.99) through `/api/health`
and local bindings.

### 4) Ensure library dependency
Add the library to `arduino-libraries.txt`:
```
Adafruit BME280 Library
Adafruit Unified Sensor
```

### 5) Build + test
```
./build.sh <board-name>
./upload.sh <board-name>
./monitor.sh
```


## Sensor JSON Schema (API)
### `/api/health`
Sensor values are nested under `sensors`:
```json
{
  "sensors": {
    "temperature": 21.7,
    "humidity": 39.6,
    "pressure": 995.4
  }
}
```
Before a field has a successful sample, it is `null`. Omitted fields retain
their cached value; explicit null or invalid readings clear it. BME280 no
longer emits missing-sensor sentinels.
```json
{
  "sensors": {
    "temperature": null,
    "humidity": null,
    "pressure": null
  }
}
```
If no sensors are enabled, `sensors` may be an empty object.

### Local Sensor Bindings

Display builds with registered sensor fields provide `[sensor:key;format]`.
For example, `[sensor:temperature;%.1f|N/A]` shows a temperature with one
decimal place, or `N/A` before a successful reading. Booleans resolve as `0`
or `1`, making them usable directly in expressions and numeric widgets.
Formatting accepts one float conversion such as `%.0f`, `%.2f`, or `%g`;
omit it for the default numeric representation. Invalid formats use the default.

The binding reads the shared cache without network I/O, hardware I/O, or
sampling side effects. Available keys and examples come from each adapter's field
catalog. Current-value bindings do not change existing history feature gates.

## Troubleshooting
- **Sensor missing**: `/api/health` shows `null` before the first successful
  sample and after an explicitly invalid reading. A skipped update leaves the
  previous cached value in place.
- **Wrong I2C address**: Try `0x76` and `0x77` (depending on SDO wiring).
- **No values in portal**: Ensure sensor is enabled in board overrides and device rebuilt.
- **Library missing**: add to `arduino-libraries.txt` and run `./setup.sh`.
