---
title: Dial Mosaic Clock Extension
description: Configure and preview the Dial Mosaic Clock native extension
ms.date: 2026-12-17
ms.topic: reference
---

## Overview

Dial Mosaic Clock displays the time using a grid of 24 two-handed dials. The
hands move between digit patterns when the minute changes. The extension fits
the grid inside its button and uses the button's background and foreground
colors.

## Configuration

Add an **Extension** widget to a button, select `dial-mosaic-clock`, and
optionally provide this configuration:

```json
{
  "time": "[time:%H:%M:%S]",
  "mode": "active",
  "shadows": true,
  "transition_ms": 4000,
  "column_delay_ms": 150,
  "behavior": "clock",
  "effect": "cycle",
  "effect_duration_ms": 8000,
  "interval_ms": 20000,
  "time_display_ms": 10000
}
```

| Field | Default | Description |
| --- | --- | --- |
| `time` | `[time:%H:%M:%S]` | A binding that resolves to four hour and minute digits, optionally followed by two seconds digits. For 12-hour time, use `[time:%I:%M:%S]`; timezone parameters are supported. Seconds are not displayed. |
| `mode` | `active` | `active` uses a lively transition, `medium` uses a shorter transition, and `quiet` changes directly to the new time. |
| `shadows` | `true` | Shade the dial faces and add soft hand shadows. Set to `false` for a simpler, higher-contrast display. |
| `transition_ms` | `4000` active, `3000` medium | Duration of each dial's transition in milliseconds, from 100 to 30000. |
| `column_delay_ms` | `150` | Delay between diagonal groups in milliseconds, from 0 to 1000. Set to 0 for simultaneous movement. |
| `behavior` | `clock` | Choose `clock`, `between`, `before`, `after`, or `ambient` as described below. |
| `effect` | `cycle` | Choose `blinds`, `focal`, `pendulum`, `fan`, or `cycle` to alternate all four effects. |
| `effect_duration_ms` | `8000` | Effect duration in milliseconds, from 1000 to 30000, or `"until_minute"` in `ambient` behavior to keep one effect for the remainder of each minute. Requires seconds in the time binding. |
| `effect_iterations` | `1` | Number of repetitions per minute, from 1 to 15. Applies only when `effect_duration_ms` is `"until_minute"`. |
| `interval_ms` | `20000` | Time to display the clock between effects, from 0 to 3600000 milliseconds. Applies to `between`. |
| `time_display_ms` | `10000` | Time to display the completed clock before resuming effects, from 0 to 60000 milliseconds. Applies to `ambient`. |

### Behavior

* `clock` displays the time and animates only on minute changes.
* `between` displays the time for `interval_ms`, plays an effect, and restores
  the time. When seconds are available, it avoids starting an effect too close
  to the next minute.
* `before` starts an effect `effect_duration_ms` before a minute change and
  holds the effect until the new time arrives. The normal time transition then
  reveals the new time.
* `after` transitions to the new time, displays it for one second, plays an
  effect, and restores the time.
* `ambient` displays the time for `time_display_ms` after startup and each
  completed minute transition, then plays effects continuously.

The `blinds` effect rotates pairs of hands into lines. `focal` aims the hands
toward a moving point;
`pendulum` swings overlapping hands with a delay across columns; `fan` opens
and closes pairs of hands in a diagonal wave.

Effect motion limits speed and acceleration, including near the focal point.
Transitions preserve incoming hand speed instead of stopping abruptly.
Moving dials start their time transition immediately; stationary dials keep the
configured diagonal delay. These motion improvements do not require extra settings.

For `between` and `after`, the effect duration includes
entering and returning from the effect. For `ambient`, it sets the duration of
each continuous effect; for `before`, the time transition follows the minute
change separately.

For one effect per minute, use:

```json
{
  "behavior": "ambient",
  "effect": "cycle",
  "time_display_ms": 5000,
  "effect_duration_ms": "until_minute",
  "effect_iterations": 6
}
```

The clock transitions to each new minute, holds the completed time for five
seconds, then repeats one effect six times across the remaining time. For
example, 50 seconds remaining yields about 8.3 seconds per iteration. `cycle`
selects the next effect after the next minute's time display, not between
iterations. The clock reduces the iteration count when fewer than four seconds
per iteration remain; if less than four seconds remain, one iteration is used.
The seconds-aware binding schedules the end to within its one-second
resolution, and hands transition smoothly to the new time.

Startup follows the same hold-then-effect sequence. If the transition and
hold leave no time before the next minute, no effect starts. Numeric effect
durations retain their existing behavior and ignore `effect_iterations`.

A minute change interrupts an effect and takes priority. A time correction
also interrupts an effect. If a custom `time` binding used with `before` does
not include seconds, or `"until_minute"` is used without seconds, the clock
displays the time and logs an error instead of
playing the effect. The default seconds-aware binding uses one-second precision.

The wave travels from the top-left to the bottom-right. Dials with the same
row-plus-column index start together. The complete transition takes
`transition_ms + 9 * column_delay_ms`; by default this is 5.35 seconds in
active mode. Quiet mode and displays that disable animations ignore both timing
settings.

Animated clocks request a 33 ms update interval, though actual frame rate
depends on the device and display. For smoother animation on a large button,
try its `extension_upscale` setting at `2`; this renders at a lower resolution.

The clock shows an unavailable message until the time binding resolves to a
valid time. Displays that disable animations always show stationary hands and
update when the minute changes, regardless of `mode`. Shadows remain
configurable on these displays; their appearance depends on the display's
configured color mode. The extension does not alter display refresh settings.
Shaded faces use an additional 18 KiB cached texture per button instance.

## Preview locally

Build the host preview and render a PPM image before building the extension:

```bash
mkdir -p build/dial-mosaic
g++ -O2 -std=c++17 -DDIAL_MOSAIC_PREVIEW -Isrc/app extensions/dial-mosaic-clock/dial_mosaic_clock.cpp \
  extensions/dial-mosaic-clock/preview.cpp -o build/dial-mosaic/preview
build/dial-mosaic/preview --time 10:28 --width 800 --height 300 \
  --background f3f1ec --foreground 171717 \
  --config '{"mode":"quiet","shadows":true}' > build/dial-mosaic/preview.ppm
```

Open the PPM with an image viewer, or convert it to PNG with Pillow if
installed. Use `--from 09:59 --time 10:00 --phase 1200` to render a frame
1,200 ms into a transition. To preview an effect, use
`--phase 3000 --config '{"behavior":"ambient","effect":"blinds","time_display_ms":0}'`.
The preview uses the extension's drawing code and
emulates the firmware canvas rasterization and RGB565 colors. The unavailable
message uses a placeholder instead of the device font. Actual display refresh,
ghosting, and colors require hardware validation.

Use `--frames 275 --frame-ms 40` to output a sequence of concatenated PPM
frames at 25 frames per second for 11 seconds. The preview advances the actual
animation between frames, including effect changes. `--test` runs the host
checks; the preview build flag enables numeric motion-continuity checks as well.

## Build

Build the package for a supported target:

```bash
bash tools/build-extension.sh p4 extensions/dial-mosaic-clock/dial_mosaic_clock.cpp \
  build/extensions/dial-mosaic-clock@1.0.0-p4.elf
```

Use `s3` or `esp32` and the matching filename for those targets. See
[Native Extensions](../../docs/dev/extensions.md) for signing and installation.
