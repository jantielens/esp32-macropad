---
title: Control the device from Home Assistant
description: Use ESPHome entities to navigate supported screens, switch the display, and restart the device.
---

ESPHome-capable firmware can expose device controls to Home Assistant. The
available entities depend on the board; see the [entity list](home-assistant.md#esphome-entities).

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
