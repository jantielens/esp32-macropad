---
title: Build a climate setpoint control
description: Use Home Assistant entities and service calls for a bounded thermostat adjustment with confirmed feedback.
---

A climate-control rocker requests small or large changes to a thermostat's
setpoint while a label shows its confirmed setting. Use the actual climate
entity's supported temperature range and units. This is a convenience control,
not a safety thermostat.

## Build the rocker

On firmware paired through the ESPHome Native API, add a Numeric Rocker with
Small Step 0.5 and Large Step 2. Set its label to:

```text
Set [ha:climate.living_room;attributes.temperature;%.1f] °C
```

Set its Adjustment Action to **Call Home Assistant service**:

| Field | Value |
|---|---|
| Entity ID | `climate.living_room` |
| Service | `set_temperature` |
| Service Data | `{"temperature":[expr:clamp([ha:climate.living_room;attributes.temperature]+[event:step],16,26)]}` |

Change the entity and 16-26 bounds to the thermostat's actual supported range.
The adjustment uses the reported setpoint, not measured room temperature.
Save Pad and test both directions at the bounds.

The label follows the entity's confirmed state, not the requested delta. If
the current setpoint is unavailable, the adjustment expression cannot provide
a valid request; verify the entity state before relying on the control.
Home Assistant must be connected and allow device actions. See
[Home Assistant service actions](../integrations/home-assistant.md#add-a-service-action).

[Numeric Rocker](../widgets/rockers.md) | [Examples](README.md) | [User guides](../README.md)
