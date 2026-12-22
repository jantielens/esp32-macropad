---
title: Build light controls with feedback
description: Configure Home Assistant light actions, state-driven color, and brightness steps.
---

A light-control pad combines a toggle, brightness adjustments, and feedback
from the light's reported state. A tap requests a change through Home Assistant;
the returned entity state determines what the pad shows.

Pair through the [ESPHome integration](../integrations/home-assistant.md#pair-through-esphome)
and enable device actions in Home Assistant. Replace `light.kitchen` with your
entity and verify its supported features.

## Toggle and show reported state

Add an ordinary button:

| Field | Value |
|---|---|
| Center label | `Kitchen` |
| Icon | `lightbulb` |
| Tap action | **Call Home Assistant service** |
| Entity ID | `light.kitchen` |
| Service | `toggle` |
| Service Data | Empty |
| Background color | `[expr:[ha:light.kitchen;state]=="on"?"#FFB300":"#374151"]` |

Open the background color swatch to enter the binding in its color dialog.
Save Pad, tap the button, and check that the light and its entity state change.
The color follows reported state, not optimistic tap state. Use an unavailable
fallback rather than treating missing state as OFF.

## Add brightness steps

Add Numeric Rocker with Small Step 10/Large Step 40.
Choose **Call Home Assistant service** as its **Adjustment Action**:

| Field | Value |
|---|---|
| Entity ID | `light.kitchen` |
| Service | `turn_on` |
| Service Data | `{"brightness_step_pct":[event:step]}` |

Use `[ha:light.kitchen;attributes.brightness]` as a feedback label. This
attribute is Home Assistant's 0-255 scale, not percent. Save and test both
directions at the light's limits. The service call requires the ESPHome
connection, a live HA connection, and permission for device actions.

[Rocker setup](../widgets/rockers.md) | [Examples](README.md) | [User guides](../README.md)
