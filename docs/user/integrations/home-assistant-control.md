---
title: Control the device from Home Assistant
description: Use ESPHome entities to run configured actions, navigate screens, switch the display, and restart the device.
---

ESPHome-capable firmware can expose device controls to Home Assistant. The
available entities depend on the board; see the [entity list](home-assistant.md#esphome-entities).

## Run configured actions

On firmware with a display or physical buttons, three ESPHome button entities
let Home Assistant automations run device actions without a visible pad button.
Pair through [ESPHome](home-assistant.md#pair-through-esphome), then:

1. Open **Actions > Home Assistant Actions** in the device portal.
2. Expand **Remote action 1**, **Remote action 2**, or **Remote action 3** and
   configure its action list using the shared [action editor](../pads/actions.md).
   Each list supports the same limit as other device buttons, normally three actions.
3. Select **Save Home Assistant Actions**. Changes apply immediately without
   restarting the device. An already-running list keeps its original actions.
4. In your HA automation, use **Button: Press** and select the corresponding
   **Remote action** entity. You can rename these entities in HA.

For example, configure Remote action 1 to open a pad and play a sound, then add
this to an HA automation's action sequence:

```yaml
actions:
  - action: button.press
    target:
      entity_id: button.hallway_macropad_remote_action_1
```

Replace the example entity ID with the one HA assigned to your device.
This incoming command needs neither an HA URL/token nor the permission for
the device to perform HA actions. If the configured list calls HA services,
those outgoing calls still require that permission.

The three buttons always appear on supported firmware, even when their lists
are empty. Empty lists do nothing. Another press of the same button is ignored
while its list is queued or running, including waits; the device logs a warning.
Different slots can run independently, subject to shared device resources.
HA does not receive confirmation that the list completed.

These are device-wide actions, not actions on the active pad. Pad and List-item
context are not supplied. The display does not wake automatically; configure
an appropriate display or screen action when needed. The device must be online
and running normally. Commands are not stored for delivery after reconnecting.
Requests during firmware updates are rejected, and queued requests are
discarded if an update starts before execution.

Back up this configuration separately from
[Export Device Config](../device/backup-and-restore.md#choose-the-backup-scope).

## Navigate and wake

Use the **Active screen** Select entity to choose an advertised pad or system
screen. Pad options use IDs such as `pad_0`, not their display labels. Selecting
a screen wakes the display and resets its inactivity timer.

The **Screen** switch turns the display on or puts it to sleep. The device
reports the state it observes, so local touch and screen-saver activity update
Home Assistant too. A system screen that is not in the selectable list can
appear as an unknown Active screen state.

## Restart

Use the **Restart** diagnostic button to reboot the device. Do not restart
during an update or while the device is saving configuration.

## E-Paper Frame status

An E-Paper Frame is not an always-connected remote-control endpoint. During an
online wake it reports the refresh result and supported battery readings.
Offline refreshes are not sent later, so Home Assistant can show stale data
while the Frame sleeps. See [Frame status](../specialized/epaper-frame/status.md)
for interpreting refresh outcomes.

[Integration tasks](README.md) | [User guides](../README.md)
