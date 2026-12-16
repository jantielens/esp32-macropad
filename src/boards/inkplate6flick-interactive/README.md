---
title: Inkplate 6FLICK Interactive
description: Touch, frontlight, rendering, storage, and update limits of the interactive 6FLICK target.
---

Target `inkplate6flick-interactive` uses the
[Inkplate 6FLICK hardware](../inkplate6flick-frame/README.md), but runs
interactive pads rather than the sleep-first Frame lifecycle.

## Touch and display behavior

Touchscreen input and frontlight brightness controls are enabled. Brightness
zero turns the frontlight off without changing the e-paper image.
The frontlight timeout controls illumination; it does not erase the panel.

The default black-and-white mode supports partial refreshes, with full
refreshes for initial presentation and ghosting control. Selecting grayscale
provides eight gray levels but requires a full waveform on every physical
update. Save render-mode changes and reboot.

Animations are disabled. Use slow-changing bindings/widgets and expect visible
refresh delays. Screen-saver behavior is frontlight-only rather than a
conventional LCD power-down.

Touch, navigation and variable-driven visual changes retain background
presentation cadence and settling; this target does not support
interaction-priority presentation. Full-refresh requests wake scheduling waits,
but do not bypass those intervals. Changes made during a waveform remain queued
for a later update.

Active refreshes run through the unchanged Inkplate library and cannot be
interrupted or given a wrapper-defined completion timeout. These limits differ
from interaction-priority targets; keep update rates modest.

## Storage and firmware limits

Wi-Fi, touch, and interactive pads are supported. MQTT and native Extensions
are disabled to keep the firmware image within its fixed app partition. MCP,
BLE keyboard output, audio, remote image fetching, the image library, and Home
Assistant history are also disabled.

> [!IMPORTANT]
> This layout has a single 3.5625 MiB application partition, a 280 KiB internal
> filesystem, and a 40 KiB Extension partition that this firmware does not use.
> It does **not** support OTA firmware updates.

Use a full USB flash for installation and every firmware update. Keep stored
files small enough for the limited filesystem.

The firmware retains the existing partition layout, including its unused
Extension partition. Before switching from Frame firmware or an older layout,
back up settings and files. The partitions move and the filesystem shrinks;
the old volume is not preserved. Flash the full partition layout and restore
the backup afterward.

## References

* [Variant assignments](board_overrides.h)
* [Interactive display driver](drivers/inkplate6flick_epaper_driver.cpp)
* [Hardware index](../../../docs/user/hardware.md)
