---
title: Display & Touch Architecture
description: Display and touch drivers, rendering, screen lifecycle, and input ownership.
---

This document describes the display and touch subsystem architecture, design patterns, and extension points for adding new displays, touch controllers, and screens.

## Table of Contents

- [Overview](#overview)
- [Architecture Layers](#architecture-layers)
- [Display Driver HAL](#display-driver-hal)
- [Touch Driver HAL](#touch-driver-hal)
- [Screen Management](#screen-management)
- [Rendering System](#rendering-system)
  - [Explicitly Loaded Provider Data](#explicitly-loaded-provider-data)
- [Adding New Display Drivers](#adding-new-display-drivers)
- [Adding New Touch Drivers](#adding-new-touch-drivers)
- [Adding New Screens](#adding-new-screens)
- [Multi-Board Support](#multi-board-support)
- [Performance Considerations](#performance-considerations)

## Overview

The display and touch subsystem is built on four main pillars:

1. **Display HAL** - Isolates display hardware library specifics
2. **Touch HAL** - Isolates touch controller library specifics
3. **Screen Pattern** - Base class for creating reusable UI screens
4. **Manager Classes** - Centralized management of hardware, LVGL, and lifecycle

**Key Technologies:**
- **LVGL 9.6.0** - Embedded graphics library
- **TFT_eSPI** - Default display driver (supports ILI9341, ST7789, ST7735, etc.)
- **XPT2046_Touchscreen** - Resistive touch support
- **FreeRTOS** - Task-based continuous rendering

Non-P4 targets use LVGL 9.6.0; P4 builds select the upstream revision pinned in
`config.sh`. The P4 LVGL PPA drawing backend is enabled independently of the
MIPI-DSI driver's PPA rotation path. Set `LVGL_USE_PPA` to false in a board
override to use software drawing instead. One software draw unit remains enabled
for operations the PPA backend does not support. The candidate requires
patterned-button and bar-track checks, rounded clipping, partial redraws,
repeated pad navigation, and a hardware soak test.

P4 partial rendering requests two draw buffers, preferring PSRAM: 80 rows on
LCD4B and JC4880, 160 rows on Tab5, and 80 logical rows on JC1060. Tab5's
enlarged strip buffer does not fall back to internal RAM if allocation fails.
P4 MIPI-DSI profiles use direct framebuffer swapping instead, as described in
the MIPI-DSI section. The strip profiles remain the independent rollback path.

Patterned fills can reuse A8 masks on P4 and the configured S3 LCD/AMOLED
boards. Cache state, draw-buffer descriptors, and pixel storage use PSRAM-only
allocations with an aggregate cap of 2 MiB on P4 or 256 KiB on S3. Allocation
charges include alignment and a conservative allocator-overhead allowance.
Each admission also checks for at least 8 MiB free PSRAM on P4 or 2 MiB on S3.
When admission fails, the original uncached drawing path remains active; the
same geometry is not retried until it changes. Set `LVGL_CACHE_PATTERNS` to
false in a board override to disable this cache independently of PPA drawing.

LVGL still uses its existing PSRAM-first allocator for ordinary draw tasks and
transient image-decoder state; that allocator can fall back to internal RAM.
The cache budget does not measure those transient allocations or SDK control
objects. The pinned LVGL A8 decoder also does not handle every transient
allocation failure safely. Hardware memory-pressure checks are required before
considering these profiles validated.

## Architecture Layers

```mermaid
graph TD
    App["**Application Code** (app.ino)<br/>display_manager_init()<br/>touch_manager_init()<br/>display_manager_show_info()"]
    App --> DM["**DisplayManager**<br/>Hardware · LVGL display<br/>Screens · Navigation<br/>Rendering task"]
    App --> TM["**TouchManager**<br/>Hardware · LVGL input<br/>Callbacks"]
    DM --> Screens["**Screen Base Class**<br/>SplashScreen · InfoScreen<br/>TestScreen · Custom screens"]
    DM --> DD["**DisplayDriver**<br/>(HAL Interface)"]
    TM --> TD["**TouchDriver**<br/>(HAL Interface)"]
    DD --> DImpl["TFT_eSPI_Driver<br/>Arduino_GFX_Drv<br/>ST7701_RGB_Driver<br/>MipiDsiDriver<br/>(ST7703 / ST7701 / JD9165 / Tab5 DSI subclasses)"]
    TD --> TImpl["XPT2046_Driver<br/>AXS15231B_Touch<br/>CST816S_Driver<br/>GT911_Driver<br/>ST7123TouchDriver"]
    DImpl --> Lib1["TFT_eSPI library<br/>Arduino_GFX lib"]
    TImpl --> Lib2["XPT2046 library<br/>Wire.h (I2C)<br/>Vendored drivers"]
    Lib1 --> LVGL["**LVGL 9.6.0**<br/>Widget rendering<br/>Themes · Fonts · Animations"]
    Lib2 --> LVGL
    LVGL --> HW["**Hardware**<br/>(SPI · Display Panel · Touch Controller)"]
```

## Display Driver HAL

### reTerminal Sticky Interactive

`DISPLAY_DRIVER_STICKY_EPAPER` selects a buffered 800 x 480 SSD1677/SSD2677
driver, compiled through `display_drivers.cpp`. Its board-specific implementation
lives under `src/boards/reterminal-sticky-interactive/drivers/display/`, rather than the
shared driver collection. The driver-scoped protocol subset in its
`sticky_epaper/` subdirectory adapts Seeed_GFX2 revision
`0e8bac1188cb915d5ea26ea16d538aed13b3cf48` (MIT; retained license alongside
the adapted code). It does not import the vendor graphics framework or demo
application. Hardware acceptance is pending for both controllers.

The optional `BOARD_EARLY_POWER_INIT` hook runs first in `setup()` only for
boards that declare it. Sticky asserts GPIO45 hold before GPIO46 lock using
checked GPIO operations; errors are reported once logging is available.
Other boards retain their startup order. `BOARD_HARDWARE_SOURCE` owns safe
peripheral states, Wire0 initialization under `i2c_bus`, and rail settling.
The display/touch preparation hooks refuse initialization after a board error.

The SD-primary Sticky variant initializes one board-owned SPI instance before
display startup. Display and SD transfers use its transaction lock and separate
chip selects; panel reads and writes clock a deselected card before selecting
the panel so the card can release MISO. SD mount failure powers down the slot
without ending the shared bus. Panel teardown also leaves the bus running.
This shared-bus behavior requires physical validation.

Panel probing uses command 0x70, then a bounded reset BUSY-transition fallback
for 0x00/0xff reads. Unlike the vendor's steady-level fallback, a disconnected
or static BUSY line is not accepted as presence evidence. A failed initialization
may retry the other controller only after a matching BUSY transition.
Unwired/invalid SSD2677 temperature reads produce a warning and use the vendor's
25 C waveform baseline, not a sensor measurement.

LVGL flushes update only the drawing buffer. Presentation owns a separate
in-flight buffer and a last-completed buffer/baseline. All three are checked
PSRAM allocations: 144,000 bytes total in B&W or 576,000 bytes in grayscale.
B&W uses 1-bpp snapshots; grayscale stores four levels as 4-bpp values
0/5/10/15, preserving the shared snapshot ABI. Software rotation and clipping
precede controller packing. The vendor's net native-X mirror is applied once
for mono and not for grayscale; on-glass orientation remains an acceptance gate.

Conversion traverses packed native bytes, merging each byte once rather than
repeatedly touching rotated pixels in PSRAM. Clipped edge bits/nibbles are
preserved. RGB565 luminance uses the same 256-byte compile-time channel table
as IT8951, with unchanged rounding and logical-coordinate dithering.
Controller packing reverses mono bytes/bits, spreads SSD2677 old/new bits,
and extracts Gray4 levels/planes without per-pixel framebuffer lookups.
Transfers pack rows into an 800-byte panel-owned buffer, with cancellation
checks per row and before submission. A cumulative 4 ms upload work budget
triggers one-tick sleeps between bounded batches, after releasing CS and ending
the transaction. The budget spans both SSD1677 planes. Writes use experimental
20 MHz SPI, while reads remain at 4 MHz, MSB-first, mode 0. Waveforms and
full-frame payload sizes are unchanged.

SSD1677 reuses base preparation only between consecutive successful B&W
partials. The presentation task owns the cache flag, clears it before risky
work and republishes it only after physical completion. Full/grayscale,
lifecycle, reset, rail changes and incomplete work invalidate it. Each plane
explicitly restores the full RAM window and X/Y counters; partial border and
update mode are still programmed every time. Cached uploads retain the ready
check.

SSD2677 uses the same validity flag with a render-mode, full/partial-intent and
waveform-code key. Each presentation explicitly restores the initialized
`0xE0=0x10` selection before a fresh temperature read, preserving the existing
buckets and 25 C fallback. A changed or invalid key resets and initializes
before latching; compatible updates skip only reset/static setup. Every update
retains the `0xE0=0x12` waveform latch, checked BUSY wait, 10 ms settle,
full-frame transfer and checked power-off. Only successful physical completion
and cleanup validate the key. Temperature/latch/setup errors and cancellation
invalidate it. Retained-state temperature behavior and image quality still
require SSD2677 hardware validation; normal power-off policy is unchanged.

SSD1677 receives full previous/current mono planes, or two Gray4 bitplanes.
SSD2677 receives a full 2-bpp mono/gray frame or full-frame old/new transition
pairs for partial waveforms, with 800 x 680 internal scan geometry and
800 x 480 visible pixels. Grayscale always refreshes fully. Background updates
retain configured cadence and settling. Committed interaction frames bypass
these software waits, but not hardware BUSY, required power transitions,
recovery or periodic/manual full cleanup.
Unchanged content causes no physical update. Failed/interrupted presentations
invalidate the baseline and retry full on the next presentation request.
Availability reflects successful initialization, not the last presentation result,
so a transient timeout does not block the manual full-refresh recovery path.

BUSY waits are bounded to 15 seconds per operation and yield to FreeRTOS.
Refresh completion observes assertion followed by release; a missing assertion
within the experimental 20 ms window is an error. Ordinary command-ready waits
allow one propagation tick without requiring a visible pulse.
OTA is checked before work, while settling/waiting, and between transferred
rows. Cancellation closes the driver's own SPI transaction and defers further
rendering. An already-started SSD2677 drive session still finishes its bounded
ready/power-off cleanup, yielding without pausing OTA transport or another task.
If SSD2677 drive cleanup fails, the driver cuts the display rail, allows 100 ms off, and
restores it with 100 ms settling before the next full-refresh retry.

With `HAS_AUTO_SHUTDOWN`, the board's shutdown request reserves OTA activity,
and an active-presentation counter keeps the power latch on until `present()`
has returned, including refresh cancellation and panel cleanup. Automatic
shutdown also drains the current LVGL frame under its existing display lock.
Before taking that shutdown reservation, the inactivity policy wakes display
sleep and shows a non-expiring **Powered off automatically** notification.
The dialog's generation identifies the owned notice; its interaction request
sequence is acknowledged only after a successful physical presentation, or
when the same pixels are already on the panel. After acknowledgement,
automatic shutdown allows one second of settling. The board-owned
`sticky_prepare_shutdown_notice()` then holds the existing display lock while
checking the owned notification and requesting a final full-refresh interaction
through `DisplayManager`. The dialog API has no waveform or shutdown option.
Sticky applies the rendered frame's `full_refresh` flag at commit, after its
pixels have reached the drawing buffer. Even unchanged pixels require that
requested full waveform. Failed refreshes retain the request through retry.
After successful physical completion, the driver holds presentation until
power-off: later LVGL frames cannot partially update the retained image.
Only then does shutdown reserve OTA activity. Cancellation or failure releases
the presentation hold.
The policy reserves a continuation while polling without
blocking the Arduino loop and proceeds without the notice after 60 seconds
only if it was never presented. An unfinished final refresh cancels shutdown
instead of removing power with an unconfirmed retained image.
The hardware shutdown retains its own continuation watchdog. New activity, power
changes, or competing OTA/configuration work cancel preparation. Failed
shutdown clears only the policy's own notification, not a replacement dialog.

Manual Sticky shutdown optionally accepts a persistent message and a bounded
non-blocking delay. A single atomic admission flag reserves that board request;
resolved message text is copied before publishing its token to the main loop.
Manual and automatic shutdown share the board's final-presentation helper. The
optional `BOARD_AUTO_SHUTDOWN_PREPARE(generation)` and
`BOARD_AUTO_SHUTDOWN_CANCEL(generation)` hooks select that preparation and cleanup
policy; boards without the hooks keep the ordinary notification path. The shared
inactivity policy still owns presentation polling, settling, and cancellation.
Message creation and the delay run before acquiring OTA activity, allowing both
button feedback to run. After the owned notification is presented and the
configured minimum delay from notification creation has elapsed, this path
requests and holds the final full refresh. Pending presentation never acquires the activity
gate; the existing 60-second preparation timeout fails shutdown and clears
only its owned notice. Audio completion is not tracked separately. An
empty message and zero delay retain immediate activity admission. Before
power-off, the existing activity gate still protects writes and the recorder
cancellation and active-presentation checks still apply.

GT911 uses Wire1 SDA3/SCL2 at 400 kHz after touch power has settled for 250 ms.
Wire0 remains on SDA1/SCL0 for later sensor adapters. The board-gated
`TOUCH_GT911_CONFIG_ORIENTATION` option reads the GT911 resolution without
programming it: native landscape passes through; portrait swaps X/Y without
inversion before existing calibration/user rotation. This aligns Sticky's
touch coordinates with the display at every user rotation.
Unreadable/unsupported configuration
or out-of-range coordinates report an error rather than synthesizing input.
A fully read frame with invalid coordinates is acknowledged before discarding
it, allowing the controller to deliver a subsequent release or valid contact.
Existing boards leave this option disabled and retain their original mapping.

### StopWatch AMOLED Bring-Up

`m5stack-stopwatch` uses a CO5300 adapter over the existing Arduino_GFX QSPI
transport, selected with `DISPLAY_DRIVER_ARDUINO_GFX_CO5300`. It does not need
M5Unified/M5GFX as runtime dependencies. The shared Wire bus on SDA47/SCL48
must be initialized and locked before M5PM1/M5IOE1 power/reset operations,
which precede display initialization. After enabling the PMIC rails, firmware
polls the expander every 10 ms for up to 2 seconds. On timeout, a failure-only
diagnostic compares address acknowledgments and two-byte UID register reads
at both `0x4f` and `0x6f`. Each address receives a wake transaction, a 10 ms
wait, a 100 kHz attempt, another 100 kHz attempt after 800 ms, then a 400 kHz
attempt. The shared bus returns to 100 kHz before PMIC diagnostics. These
checks add about 1.66 seconds plus transaction time and leave peripherals
unavailable even if a diagnostic read succeeds. Repeated cold boots confirmed
display, touch, and audible audio operation with the extended timeout; one
observed boot discovered the expander after 250 ms, beyond the previous
200 ms limit. The failure-only diagnostic was not exercised on those boots.
Expander IO8 powers the display; IO5
resets it and IO4 resets touch. They are not ordinary GPIOs.

After releasing reset, board startup waits 200 ms before returning to display
initialization. The CO5300 datasheet (section 6.6) requires at least 120 ms
before Sleep Out when resetting an active panel. Software restarts leave the
panel powered, so this wait must precede Sleep Out rather than rely on the
150 ms delay after that command. This replaces the previous 50 ms reset wait
and adds 150 ms to startup. User hardware testing on 2026-10-19 confirmed the
fix works for the reported software-reboot symptom; a broader repeated-reboot
and cold-boot matrix remains unverified.

The logical canvas is the documented 466 × 466 round area. The factory
reference configures 468 × 466 at panel offset (6, 0), while M5GFX has used
468 × 468. This adapter crops one horizontal pixel per side, giving the
466 × 466 canvas a physical origin of (7, 0). A 468 × 466 RGB565 backing
buffer in PSRAM preserves adjacent pixels while expanding partial updates
to even physical X/Y coordinates and even widths/heights, matching the
vendor AMOLED framebuffer path. The panel transport retains offset (6, 0), including the cropped
columns. Software rotation is applied before alignment. The backing buffer
uses 436,176 bytes; the temporary transfer buffer uses 18,656 bytes.
Touch defaults to raw X 0–467 and Y 0–465, removing the extra horizontal
column when mapping to the logical canvas. Physical center/edge and framing
validation remains necessary for each hardware revision.

Brightness uses CO5300 command 0x51 rather than LEDC/backlight PWM. Existing
brightness controls and display sleep/wake ownership remain unchanged.
Screensaver brightness updates must hold the display manager mutex, just like
sleep/wake commands, because they share the QSPI device with LVGL pixel flushes.
The main-loop fade must not issue panel commands concurrently with the LVGL
task; SPI polling transactions are not safe to interleave on the same device.
CO5300 uses Arduino_GFX's controller-specific sleep/wake sequence instead of
the generic two-phase DCS wake. Display Off and Sleep In each settle for 120 ms;
wake sends Display On, waits 120 ms, then Sleep Out and another 120 ms before
restoring brightness. The existing single-step wake contract keeps that sequence
under the display lock, pausing rendering for approximately 240 ms. This avoids
interleaving pixel writes with controller settling and leaves other drivers'
two-phase behavior unchanged. After wake, the driver uploads its full native
backing framebuffer before restoring brightness. Removing the sleep overlay
can trigger LVGL redraws before the panel wakes; those redraws update the backing
buffer but may not reach a sleeping panel. Re-uploading it avoids relying on
LVGL to invalidate the same content again. The library sequence alone did not
resolve the reported black-panel symptom. With framebuffer restoration added,
user testing on 2026-10-10 confirmed two touch-wake cycles without the previous
crash or black panel. The necessity of the library sequence has not been tested
independently of framebuffer restoration; long-duration sleep remains unverified.
Rotation and partial writes must be checked with asymmetric patterns and
RGB565 color bars on hardware; the adapter does not inherit the AXS15231B
full-frame workaround.

StopWatch content uses the full 466 × 466 canvas, like other round boards.
`display_safe_content_rect()` returns the full display bounds for pad grid
computation (including the portal button-size calculation), splash/status text,
info labels, and notifications. The physical circle clips the canvas corners.
Runtime pad insets and pixel-shift reserves still apply; this does not introduce
a stopwatch screen or device class.

User testing on 2026-10-10 confirmed corrected partial updates, including
horizontal lines, and reported improvement after bounded cold-start discovery.
Touch mapping and audio playback were also confirmed. All rotations, the
USB/battery boot matrix, and sleep/wake acceptance remain to be verified.

These hardware observations precede the board-composition refactor. Repeat
the acceptance checks after that refactor; host tests and compilation do not
establish physical timing, framing, or startup silence.

### Board Composition Contract

Boards that coordinate shared power, reset, or buses opt in with
`BOARD_HARDWARE_SOURCE` in their board override. The sketch-root
[src/app/board_hardware.cpp](../../src/app/board_hardware.cpp) includes that
board-local implementation because Arduino does not compile subdirectory
sources independently. Existing boards use the default initialization and
need no new board files. This is compile-time composition, not a peripheral
registry or a catch-all board HAL.

`board_hardware_init()` runs before dependent display, touch, and audio
initialization. A board implementation must be idempotent, report failure,
and retain safe owned outputs on failure where hardware communication permits.
Shared-register updates and I2C transactions use the existing bus mutex;
drivers must not reinitialize a bus already owned by board hardware. The
StopWatch implementation preserves unrelated PMIC and expander bits and
configures the owned charging and power-button fields. Charging defaults to
low (nominal 185 mA), with CHG_PROG (PMIC GPIO3) driven high as a push-pull output
without pulls. CHG_STAT (GPIO2) is configured as an input
without pulls, and the RTC/IMU LDO retained after power-off. PMIC idle sleep and
watchdog remain disabled. The power button uses a 1-second single-click delay
with single-click reset disabled; long-press, double-click, and download-lock
fields are preserved. The charge-programming latch is set before enabling its
output. Battery percentage remains the existing voltage-based estimate, not
the factory demo's filtering or percentage calculation.

`STOPWATCH_CHARGING_MODE` in `src/boards/m5stack-stopwatch/board_overrides.h`
selects the boot policy: `0` off, `1` low (default, nominal 185 mA, CHG_PROG high), or
`2` high (nominal 425 mA, CHG_PROG low). Change this board-local setting
and rebuild StopWatch to select another default. Invalid values fail compilation.
Startup disables retained charging before configuring CHG_PROG; an off boot
never deliberately enables charging. The board-local charging operation
uses `{"op":"power.charging.set_mode","args":{"mode":"low"}}`; its mode is
`off`, `low`, or `high`. Runtime changes are not persisted: reboot applies the
boot setting again, before any configured boot actions.

Boot and runtime share the PMIC setter, which holds the I2C mutex, disables
charging, changes CHG_PROG for low/high, then enables charging only on success.
Off changes only CHG_EN, not the power rails. I2C failure returns failure without
attempting a later enable; if the initial disable itself fails, the previous
charging state may remain. Physical validation of all three modes and continued
USB operation with charging off remains required.

`BOARD_ACTION_SOURCE` selects the board-local action module through `actions.cpp`.
`stopwatch_actions.cpp` registers `charging_mode`, `status_led`, `vibrate`, and
`shutdown` under **M5Stack StopWatch**. Their payloads use the existing opaque
action storage. Other boards do not compile this
module, its metadata, or the StopWatch hardware implementation. The generic
catalog-driven editor supplies the controls; there are no board-specific portal
assets or generic configuration settings.

`device.status_led.set` uses `{"op":"device.status_led.set","args":{"mode":"on"}}`
or `"off"` and changes
only PWR_CFG bit 4 (LED_EN). No preference is persisted. Every firmware boot
explicitly restores LED_EN high before boot actions, including ESP32-only
restarts that do not reset the PMIC. This controls the PMIC's LED enable level;
its proprietary status/download signalling may override the visible state.
Physical on/off behavior still needs hardware validation.

`device.vibrate` accepts `{"op":"device.vibrate","args":{"pattern":"200"}}`;
`pattern: "0"` stops vibration. IO9 is driven
through the expander GPIO latch without changing shared PWM frequency or other
channels. `{"op":"device.vibrate","args":{"pattern":"20,100,20"}}` runs
20 ms on, 100 ms off, and 20 ms on. Patterns accept whitespace around commas,
1-15 positive whole-millisecond steps with an odd count, and at most 5000 ms
total including pauses. A standalone `0` is the only zero-duration pattern.
`pattern` is the sole action field; `duration_ms` is not supported.
The driver copies compiled durations into a fixed array without heap
allocation. Pulses and patterns are nonblocking; a new request replaces the
active sequence, and a successful `0` pattern cancels it.
`BOARD_HARDWARE_LOOP` selects the board-only main-loop hook, which checks motor
deadlines even during OTA and retries failed motor-off writes. A failed start
also leaves a precautionary stop scheduled. Failed pattern transitions cancel
remaining steps and retry motor-off. Each step's deadline is measured from its
actual transition, so delayed servicing does not skip pulses. Timing depends on main-loop
service and I2C availability, so the deadline is not a hardware timer guarantee.
Startup disables retained motor PWM and clears its output.

`{"op":"device.shutdown","args":{}}` is a terminal pausable action. A nonzero continuation
token is required; the action reserves the existing OTA activity gate before
queueing power-off, so an active update rejects it and a new update cannot race
the power cut. The main-loop hook stops audio outside the I2C lock, clears motor
and amplifier outputs, cuts the audio rail, then writes SYS_CMD `0xA1`.
The RTC/IMU LDO hold policy and charging configuration are preserved. If I2C
fails, or execution continues 500 ms after the command, the gate is released
and the continuation fails, discarding the suffix. Successful power-off retains
ownership until power is removed. Shutdown does not save unsaved portal drafts
or flush unrelated uploads; finish saves/uploads before invoking it. PMIC
power-off and subsequent power-button recovery still need hardware validation.

The StopWatch QSPI clock is now 80 MHz for hardware evaluation against the
factory configuration. The previously confirmed display, touch, audio, and
cold-boot behavior does not establish acceptance of this clock or power-policy
change. Check charging status and voltage trend, battery temperature, display
integrity during updates and animations, repeated cold boots, and sleep/wake
on the device before declaring these changes verified.

The CO5300 and CST820B factories receive concrete, copied configuration values
from `board_co5300_config()` and `board_cst820b_config()`. Factories perform no
I/O. Native dimensions, offsets, crop, interrupt/tearing pins, and optional
callbacks describe hardware without testing board identity inside a driver.
Callbacks must remain valid for the driver's lifetime. StopWatch preparation
callbacks check board readiness; its panel callback supplies the module's
command sequence while the driver owns bus transactions and rendering.
The default CST820B preparation initializes its otherwise unowned bus once.

Board hardware owns shared rails, resets, wiring, and provider selection.
Drivers own controller protocols, alignment, transport resources, timing, and
errors. Managers own application resources and state. UI code uses canvas
geometry and bounded text presentation, not board identity: pads retain the
full 466 x 466 logical canvas, and status/info text is bounded generically.
Audio control uses the existing audio HAL's injected board callbacks; see
[the audio lifecycle contract](audio-architecture.md#output-lifecycle-contract).

### StopWatch CST820B Touch

`TOUCH_DRIVER_CST820B_WIRE` selects a dedicated CST820B adapter on the same
shared I2C bus, address 0x15, with interrupt GPIO13. Its coordinate report uses
five bytes at register 0x02, like CST816S, but it does not assume CST816S's
0xFE auto-sleep-disable command is valid. Board hardware owns touch reset.
Transport failures are not fresh release samples; the existing touch sample
filter provides error cancellation and recovery.

Keep touch independent from AMOLED sleep so it can wake the display. Verify
idle/wake behavior and release handling on a physical unit. Reference sources:
[factory HAL](https://github.com/m5stack/M5StopWatch-UserDemo/tree/6b4aa125288b6fe9dca661f10159f6e1e5ee785c/main/hal),
[M5GFX bring-up](https://github.com/m5stack/M5GFX/blob/22e94f1eaa7d5eb40eab65f42bf10713e7e89294/src/M5GFX.cpp),
and [hardware documentation](https://docs.m5stack.com/en/core/StopWatch).

### Tab5 Display And Touch

Tab5 board initialization holds the backlight off, releases the expander-owned
LCD reset as an input with pull-up, and identifies the ST touch firmware over
shared I2C. Version 1 selects ST7121 DSI timing and version 3 selects ST7123;
unknown versions leave the display and touch unavailable. The older
ILI9881C/GT911 hardware is not supported. The DSI driver uses PSRAM
framebuffers; panel command payloads
remain in flash. The display and touch adapters and licensed panel command
table live in `src/boards/m5stack-tab5/drivers/`, shared with the SD variant;
the MIPI DSI base remains central. The ST touch driver reads bounded 7-byte contact records and
reports I2C errors distinctly from releases. It reads up to 10 controller records
and reports up to the configured contact capacity. Display and touch have been
observed on Tab5; the SD variant remains unverified.

### Inkplate 6 Flick LVGL

`inkplate6flick-interactive` is an experimental always-on e-paper target. Its Inkplate
display and touch adapters live in `src/boards/inkplate6flick-interactive/drivers/`.
The display driver is buffered: LVGL flushes update a framebuffer, then a presentation task
coalesces changes before a physical waveform. B/W mode uses partial updates with
periodic full refreshes; grayscale uses full waveforms. The Cypress touch driver
continues polling while a presentation is pending. This target uses a no-OTA
partition and must be updated over USB.

LVGL's JPEG decoder uses project-prefixed entry points on this target to avoid
colliding with InkplateLibrary's separate TJpgDec implementation. The display
and touch drivers temporarily remove those aliases around `Inkplate.h`, keeping
its declarations unchanged. Both decoders remain available, including JPEG boot
logos; installed library files are not patched.

The wrapper owns a private PSRAM drawing buffer and borrows the library's
mode-specific current framebuffer as its upload/capture snapshot. It never
reassigns `_partial` or `DMemory4Bit`, and the library retains its previous-frame
bookkeeping. This reverses the buffers' former ownership roles without adding an
allocation: the wrapper still allocates 97,024 bytes in B/W or 388,096 bytes in
grayscale. Under the framebuffer mutex it copies drawing into the library's
buffer, then releases the mutex before the blocking waveform.
That preserves writes made during the waveform for the next
presentation and permits no-op detection against the last presented frame. B/W
pixels use the boot-selected threshold, Bayer, or blue-noise conversion and can
use `partialUpdate()`; 3-bit grayscale can
only use full waveforms. The driver, rather than InkplateLibrary's automatic
threshold, owns the periodic B/W full-refresh cadence.

Background cadence and uncapped 150 ms settling remain unchanged. Manual-full
requests wake a driver-owned semaphore; waits recheck at most every 20 ms,
including the generic OTA-activity gate before library entry. If activity begins
after power-on but before the waveform call, the wrapper powers the panel down
and queues full recovery. This does not enable OTA on this no-OTA profile.
Power-on failures leave capture invalid and preserve pending full recovery.
Wrapper teardown frees only its private buffer, and reinitialization clears
its resources without rebinding or freeing library-owned buffers.

InkplateLibrary remains unmodified. Its refresh calls synchronously wait for DMA
EOF and run their power cleanup before returning, but the DMA wait has no timeout
or cancellation hook. `display()` returns no status; `partialUpdate()` returns a
pixel-change count, not an error code. The wrapper retains its preflight power-on
check and normal-return publication behavior, not an independently verified
end-to-end refresh result. It does not opt into `coherentFrames()`,
interaction priority or bounded cooperative active-refresh shutdown. Host
coverage protects wrapper ownership and scheduling, not library DMA timing or
physical completion on hardware.

The Cypress controller is an event stream. `getData()` returning zero is not by
itself a release: it can also mean that no event is pending. The touch driver
reads only pending events, retains contact state between them, and serializes
controller reads so a one-shot report cannot be consumed by another observer.

### IT8951 Interactive E-Paper

`waveshare-7.8-interactive` and `reterminal-e1003-interactive` share
`drivers/it8951_epaper_driver.cpp`, selected by `DISPLAY_DRIVER_IT8951`.
`DISPLAY_DRIVER_RETERMINAL_E1003` remains an alias for compatibility.
The Waveshare profile uses FeatherS3[D] reference wiring, the standard HAT protocol, externally supplied
5 V, SPI GPIO36/35/37, CS10, RESET38, HRDY5, and default VCOM -1.53 V. It has no touch.
Its single GPIO14 button has configurable tap/hold actions without defaults.
The board uses landscape rotation 2. See the
[Waveshare profile](interactive-epaper.md#waveshare-78-interactive)
for wiring, startup provenance, and hardware acceptance checks.

The E1003 override sets `IT8951_E1003_PROTOCOL=true` and retains its original
power GPIO11/21, 10 MHz SPI, short reset, mirrored controller coordinates,
reversed upload words, temperature command, and VCOM selector 2 with a -1.4 V default.
The standard HAT uses a 200 ms reset, 24 MHz writes, 1 MHz reads, explicit
packed-mode initialization, direct big-endian uploads, and VCOM selector 1
with readback verification. HAT startup fails explicitly on a VCOM mismatch.
Both profiles consume the boot-only `epaper_vcom_mv` setting; zero selects
their `EPAPER_DEFAULT_VCOM_MV` without replacing the saved zero. Other
interactive drivers may ignore this generic setting. See the
[configuration contract](interactive-epaper.md#configuration-contract).

`reterminal-e1003-interactive` is an always-on IT8951 e-paper Macropad target.
Its buffered driver keeps two 4-bit drawing and presentation framebuffers in
PSRAM (2,628,288 bytes total). It opts into coherent-frame publication and
interaction priority through `EpaperSchedule`, without another frame allocation.
It copies a completed LVGL generation under the framebuffer mutex, then uploads and
refreshes the presentation snapshot outside that mutex so later LVGL flushes
remain queued. Both modes coalesce LVGL flush rectangles into one aligned IT8951
region. B/W uses the boot-selected threshold, Bayer, or blue-noise conversion
and regional DU; grayscale uses regional GC16.
Initial and forced presentations use full-panel GC16, as do scheduled refreshes
in both modes. Regional grayscale quality still needs hardware validation.
Touch uses the existing GT911 driver on the E1003's shared
GPIO19/GPIO20 I2C lines.
Background and manual-full requests retain the configured cadence and uncapped
150 ms settling; unlike Sticky and CrowPanel, continuous background changes can
extend settling beyond 500 ms. Changed interactive generations bypass those
discretionary waits, but not full-refresh selection or controller completion.
Unchanged and reverted frames do not cause extra physical updates or lasting
interaction urgency. Commits and stop requests wake the driver's binary semaphore;
its 20 ms bounded wait also observes OTA.

HRDY gates command transfers, not physical publication. The driver reads
IT8951 `LUTAFSR` (`0x1224`) before loading an image and after display-area
submission. A zero display-engine status confirms completion. The submitted
display command, including all five arguments, and its waveform have one
15-second completion deadline; stop/OTA cannot abandon an accepted submission.
An owned image-load stream closes before cancellation returns. Upload checkpoints
observe stop/OTA every 64 rows, and cancellation is checked before submitting a
new waveform. Failed or cancelled work invalidates the screenshot baseline and
queues full recovery. Newer dirty regions, interaction intent and manual-full
requests survive older completion.

Cooperative shutdown drains owned controller work before ending SPI and freeing
buffers. Reinitialization resets resources and allocation failures release partial
state immediately. Diagnostics correlate frame/request identity, conversion,
eligibility, snapshot, upload, activation, engine completion and publication.
Policy time excludes waiting before the current frame is ready or while older
hardware work owns the controller. These host-verified contracts need separate
physical qualification on both controller-firmware profiles.

### CrowPanel 4.2 A-Revision

`crowpanel-4.2-interactive` selects `DISPLAY_DRIVER_CROWPANEL_42`, a buffered
400 x 300 B/W driver in `src/boards/crowpanel-4.2-interactive/drivers/display/`.
Two 15,000-byte PSRAM buffers separate LVGL writes from
the SPI presentation snapshot. The driver follows Elecrow's V1.2A sample
clear/partial sequence with GC/DU waveforms, applies cadence and no-op coalescing, and stops accepting
requests after a bounded BUSY timeout. It has no touch or backlight control.

CrowPanel opts into coherent-frame publication and interaction priority using
`EpaperSchedule`. The existing drawing/snapshot pair remains sufficient: the
snapshot is immutable during upload and unavailable to screenshot readers until
successful physical completion. Background cadence, 150 ms settling and the
500 ms coalescing cap are unchanged. Commits and stop requests wake a driver-owned
semaphore; its 20 ms bounded wait also observes OTA.

Cancellation is checked before controller activation, after owned SPI transactions
close. Once activated, the worker waits for active-LOW BUSY assertion and release
within the existing 15-second timeout, retaining required full-refresh guard delays.
Stop/OTA after the first clearing waveform prevents the second reset/activation;
cancelled presentations remain invalid and require full recovery. A BUSY timeout
marks the driver unavailable until reinitialization. Shutdown waits for this owned
completion before deleting the task or freeing either buffer. Host coverage does
not qualify BUSY timing, visible latency or image quality on hardware.
Diagnostics correlate frame/request identity with conversion, snapshot, image
upload, activation, BUSY completion and publication. Image-upload bytes/time
exclude the full-refresh white-plane clear, which belongs to controller
preparation; required guard delays remain included in total presentation time.

CrowPanel, Inkplate 6FLICK, and IT8951 expose an optional compact presented-frame
capture through `DisplayDriver`. Drivers copy only a completed presentation
into row-packed 1-bit or 4-bit grayscale pixels, with logical orientation
restored by the driver. Screenshot encoding happens after the driver lock is
released; the API allows one PNG capture/response at a time and checks available
heap before allocating the temporary image.

All three interactive drivers share `drivers/monochrome_render.h`. B/W
conversion and its threshold level are cached at startup. Threshold defaults
to 128; Bayer uses a 4x4 matrix; blue noise uses a fixed 64x64 threshold map.
Patterns use logical screen coordinates, independent of flush rectangle
boundaries. Conversion needs no extra framebuffer and does not change
grayscale conversion or monochrome font rasterization. The helper and map are
guarded by `HAS_LVGL_EPAPER`, as are persistence, API fields, and portal assets.

The standard `button_nav` action is available on every `HAS_DISPLAY` board,
independent of touch, e-paper, or physical inputs. It navigates pad buttons,
rocker zones, and Cancel/Confirm choices, not arbitrary screen controls.
Pads start without a selection; Previous
selects the last actionable target and Next selects the first. Tap and Tap & Hold
require a selection. Screen selection uses custom pads, not a built-in picker.
All LVGL changes are
submitted through the display-job bridge. The action opts out of the caller's
display lock so it cannot hold that lock while waiting for the LVGL task.
See the [CrowPanel profile](interactive-epaper.md#crowpanel-42-profile) for wiring,
default hardware actions, refresh commands, and hardware acceptance checks.

Boards may define `HW_BUTTON_DEFAULTS_JSON` in their overrides using the same
`buttons` array as the hardware-button configuration API. Each positional entry
contains ordinary `tap_actions` and/or `hold_actions` lists. The shared loader
parses these through the action registry without board-specific dispatch logic.
Saved event lists replace defaults; omitted events retain defaults and explicit
empty lists disable them. Without board defaults, events remain unassigned.

### Purpose

The DisplayDriver interface decouples LVGL from specific display libraries, allowing support for TFT_eSPI, LovyanGFX, or custom drivers without changing DisplayManager code.

### Interface Definition

```cpp
// src/app/display_driver.h
class DisplayDriver {
public:
    virtual ~DisplayDriver() = default;

    // How the driver completes a frame:
    // - Direct: LVGL flush pushes pixels straight to the panel
    // - Buffered: LVGL flush writes into a buffer/canvas; DisplayManager calls present()
    enum class RenderMode : uint8_t { Direct = 0, Buffered = 1 };
    
    // Hardware initialization
    virtual void init() = 0;
    
    // Display configuration
    virtual void setRotation(uint8_t rotation) = 0;

    // Active coordinate space dimensions for setAddrWindow()/pushColors().
    // Drivers should report the post-rotation width/height of their address space.
    virtual int width() = 0;
    virtual int height() = 0;
    virtual void setBacklight(bool on) = 0;
    virtual void applyDisplayFixes() = 0;
    
    // Brightness control (optional - only when HAS_BACKLIGHT enabled)
    virtual void setBacklightBrightness(uint8_t brightness_percent) {}  // 0-100%
    virtual uint8_t getBacklightBrightness() { return 100; }
    virtual bool hasBacklightControl() { return false; }
    
    // LVGL flush interface (hot path - called frequently)
    virtual void startWrite() = 0;
    virtual void endWrite() = 0;
    virtual void setAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h) = 0;
    virtual void pushColors(uint16_t* data, uint32_t len, bool swap_bytes = true) = 0;

    // Default: Direct
    virtual RenderMode renderMode() const { return RenderMode::Direct; }

    // Buffered drivers override this to push the accumulated framebuffer/canvas to the panel.
    virtual void present() {}
    
    // Panel sleep/wake (optional — called by screen saver manager)
    // Put the panel controller into low-power mode and wake it back up.
    // Default: no-op (backlight-only sleep for drivers that lack panel sleep).
    virtual void displaySleep() {}
    virtual void displayWake() {}

    // LVGL configuration hook (override for driver-specific behavior)
    // Called during LVGL initialization to allow driver-specific settings
    // such as software rotation, full refresh mode, etc.
    // Default implementation: no special configuration (hardware handles rotation)
    virtual void configureLVGL(lv_display_t* disp, uint8_t rotation) {
        // Override if driver needs software rotation or other LVGL tweaks
    }
};
```

### Arduino Build System Note (Driver Compilation Units)

Arduino only compiles `.cpp` files in the sketch root directory. Shared and
board-local drivers are compiled by including the selected `.cpp` from
dedicated translation units:

- `src/app/display_drivers.cpp`
- `src/app/touch_drivers.cpp`

### LVGL Configuration Hook

The `configureLVGL()` method allows drivers to customize LVGL behavior without modifying DisplayManager code:

**Use Cases:**
- **Software rotation** - When panel hardware doesn't support rotation via registers
- **Full refresh mode** - For e-paper displays that need full-screen updates
- **Direct mode** - For high-FPS applications bypassing buffering
- **Custom DPI** - For panels with non-standard pixel density
- **DMA2D async flush** - Register completion callback for hardware-accelerated framebuffer copy (e.g., ESP32-P4)

The MIPI-DSI base class registers the DMA2D completion callback for partial
rendering and the frame-completion callback for coherent presentation. Panel
subclasses inherit this selection.

**Example: TFT_eSPI Hardware Rotation (Default)**
```cpp
// TFT_eSPI_Driver doesn't override configureLVGL()
// Uses default implementation (no special configuration)
// Hardware rotation via setRotation() is sufficient
```

**DisplayManager Integration:**

Interactive displays store `display_rotation` as a 0-3 quarter-turn offset from
the board's `DISPLAY_ROTATION` default. Config loads before display startup;
DisplayManager applies `(DISPLAY_ROTATION + display_rotation) & 3` before driver
initialization (for drivers that allocate rotation buffers), and again after
initialization (for hardware rotation). TouchManager receives the same effective
rotation. The saved value only takes effect after reboot. E-paper frame mode
uses a separate rotation setting for status screens and overlays.

```cpp
void DisplayManager::initLVGL() {
    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return (uint32_t)millis(); });
    
    display = lv_display_create(driver->width(), driver->height());
    lv_display_set_flush_cb(display, DisplayManager::flushCallback);
    lv_display_set_user_data(display, this);
    
    if (!driver->configureDrawBuffers(display)) {
        // Allocate aligned draw buffers and configure partial rendering.
    }
    
    // Call driver's LVGL configuration hook
    driver->configureLVGL(display, (DISPLAY_ROTATION + config->display_rotation) & 3);
}
```

**Benefits:**
- Driver encapsulates its own LVGL requirements
- No `#if DISPLAY_DRIVER == ...` conditionals in DisplayManager
- Easy to add new drivers with quirky behavior
- Self-documenting (driver implementation shows what's needed)

### Performance Impact

**Measured overhead:** +640 bytes flash (0.046%), negligible runtime cost

The hot path (`pushColors`) is called 24 times per full screen refresh:
- Virtual call overhead: ~0.01 µs
- SPI transfer time: 640-1280 µs (at 40-80 MHz)
- **Total overhead: 0.01%** (completely negligible)

### Backlight Brightness Control

The HAL supports optional PWM-based brightness control via the `HAS_BACKLIGHT` feature flag:

**Enable in board_config.h or board_overrides.h:**
```cpp
#define HAS_BACKLIGHT true
#define TFT_BL 27                    // Backlight GPIO pin
#define TFT_BACKLIGHT_ON HIGH        // Active-high or active-low
```

**Implementation Details:**
- Uses ESP32 LEDC peripheral (PWM at 5kHz, 8-bit resolution)
- Brightness range: 0-100% (user-friendly percentage)
- Automatically handles active-high/low polarity via `TFT_BACKLIGHT_ON`
- Supports both Arduino Core 2.x and 3.x LEDC APIs
- Stored in NVS configuration (persists across reboots)
- Exposed via REST API (`PUT /api/display/brightness`, `GET/POST /api/config`)
- Web UI slider for live adjustment

**Driver Methods:**
```cpp
virtual void setBacklightBrightness(uint8_t brightness_percent);  // 0-100%
virtual uint8_t getBacklightBrightness();                         // Current value
virtual bool hasBacklightControl();                               // Feature detection
```

**Manager API:**
```cpp
void display_manager_set_backlight_brightness(uint8_t brightness_percent);
```

### Screen Saver (Burn-In Prevention)

When `HAS_DISPLAY` is enabled, the firmware includes an inactivity manager with two optional features. Idle Screen temporarily displays a configured pad after inactivity, and Display Sleep turns the panel off at its own timeout. Both timeouts are measured from the last user activity and can run independently; when both are enabled, Idle Screen must occur first.

**Behavior:**
- Idle Screen is configured by `idle_screen_enabled`, `idle_screen_timeout_seconds`, and `idle_screen_pad`. It requires a configured pad and positive timeout. When Display Sleep is also enabled, its timeout must be shorter than `screen_saver_timeout_seconds`.
- Idle Screen navigation is transient: the manager captures the currently active screen, does not push the Idle Screen onto history, and restores the captured screen on wake. Its first wake interaction is suppressed and cannot activate a button on the idle pad.
- Successful screen, back, and pad-sequence actions opt into display wake and inactivity reset. They discard the transient restore target while retaining the original screen as the history source, so a pending wake cannot overwrite the destination. Pad-sequence actions use the original screen as their anchor while an Idle Screen is active. Failed navigation does not wake the display; internal navigation keeps its existing non-waking behavior.
- Idle Screen switches immediately at the current brightness. `screen_saver_fade_out_ms` and `screen_saver_fade_in_ms` apply only when entering or leaving Display Sleep.
- After `screen_saver_timeout_seconds` of inactivity, the backlight fades to 0, even when Idle Screen is active.
- Wake fades back to the configured `backlight_brightness`.
- On touch devices, wake can optionally be triggered by touch (`screen_saver_wake_on_touch`).
- While Idle Screen is active or while dimming/asleep/fading in, touch input is suppressed so wake gestures cannot click through into LVGL UI navigation.
- **Sleep overlay**: When entering `Asleep`, a full-screen black LVGL object is created on `lv_layer_top()` so RGB panels physically drive black pixels (reduces LC stress). The overlay is removed *before* the backlight rises during wake.
- **Pixel shift**: Each sleep cycle advances an offset across a square grid whose radius is the device-wide **Burn-in Pixel Shift Distance** (`pixel_shift_distance_px`, default 4 px, range 0-8 px). On wake and screen switch, `lv_obj_set_style_translate_x/y` is applied to `lv_scr_act()`. A distance of 0 disables movement and removes the matching pad-layout reserve. Pad layouts reserve the same distance on every edge to prevent clipping.
- **Panel sleep**: When entering `Asleep`, the screen saver calls `displaySleep()` on the active `DisplayDriver` to put the panel controller into hardware low-power mode (MIPI-DSI DCS sleep-in, TFT_eSPI command 0x10, Arduino_GFX bus command). On wake, `displayWake()` is called before the backlight fade-in begins. Drivers that do not override these methods fall back to backlight-only sleep.
- **Periodic sleep refresh / active de-bias**: While fully asleep, the screen saver calls `displayRefreshSleep()` on the active driver every `SCREENSAVER_SLEEP_REFRESH_MS` (default 15 min, 0 disables) so drivers can scrub residual state during long idle. `MipiDsiDriver` re-blanks the DPI framebuffer by default. On boards with `DISPLAY_HARD_RESET_ON_SLEEP`, this hook instead performs an **active LC de-bias**: it briefly powers the panel back up and drives `DISPLAY_DEBIAS_CYCLES` (default 3) full-frame white↔black inversion cycles — `DISPLAY_DEBIAS_HOLD_MS` (default 80 ms) per half-cycle — to cancel the DC bias that accumulates in cheap IPS cells (the cause of washed-out colors after multi-hour idle), then re-asserts reset. The backlight is at 0 throughout, so it is invisible, and the panel is left in the same resting state (RST low, framebuffer black) so the wake path is unchanged.
- **LVGL throttle**: While fully asleep, the LVGL task uses `SCREENSAVER_SLEEP_TICK_MS` (default 200 ms, board-overridable), capped at 20 ms when a touch driver is initialized. The touch callback remains the sole physical reader, so this cap keeps quick wake taps from falling between slow sleep polls. `screen->update()` remains gated so widgets stop refreshing, and FPS is reported as 0 during sleep. Devices without initialized touch retain the full sleep delay.

Serial diagnostics report `SAVER: Asleep`, a detected `Touch wake`, wake setup
duration and configured fade duration, and `Awake` with the total wake duration.
The numeric `state` and `from` fields use `ScreenSaverState` values. Existing
touch contact-edge and suppression logs remain event-based. `Touch: Sampling`
summarizes controller read errors and callback gaps over 100 ms, including the
largest gap, longest consecutive-gap sequence, and current suppression state.
Isolated gaps below 250 ms are debug-level. Read errors, gaps of at least 250 ms,
or three consecutive gaps over 100 ms produce warnings. The first anomaly is
reported immediately at its selected level; subsequent summaries occur at most
once every five seconds, only with pending anomalies. Debug summaries respect
the compile-time log level. Normal polling emits no sampling summaries.

**Configuration / APIs:**
- Config fields are exposed via `GET/POST /api/config` (only when `HAS_DISPLAY`).
- Runtime control endpoints:
    - `GET /api/display/sleep` (status)
    - `POST /api/display/sleep` (sleep now)
    - `POST /api/display/wake` (wake now)
    - `POST /api/display/activity` (reset timer; optional `?wake=1`)

**Example Implementation (TFT_eSPI_Driver):**
```cpp
void TFT_eSPI_Driver::setBacklightBrightness(uint8_t brightness_percent) {
    #if HAS_BACKLIGHT
    uint8_t duty = map(brightness_percent, 0, 100, 0, 255);
    if (!TFT_BACKLIGHT_ON) duty = 255 - duty;  // Invert for active-low
    #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(TFT_BL, duty);
    #else
    ledcWrite(BACKLIGHT_CHANNEL, duty);
    #endif
    #endif
}
```

### MIPI-DSI Driver Architecture (ESP32-P4)

ESP32-P4 boards use MIPI-DSI displays via a shared base class (`MipiDsiDriver`) with thin panel-specific subclasses. This replaces per-panel full implementations with a DRY design:

```mermaid
classDiagram
    class MipiDsiDriver {
        &lt;&lt;base class&gt;&gt;
        DSI bus · DBI I/O · DPI panel
        DMA2D flush · backlight PWM
        vendor command sending · ISR callback
    }
    class ST7703_DSI_Driver {
        Waveshare P4
        24 vendor init commands + timing config
    }
    class ST7701_DSI_Driver {
        JC4880P433
        39 vendor init commands + timing config
    }
    class JD9165_DSI_Driver {
        JC1060P470C
        50 vendor init commands + timing config
    }
    class EK79007_DSI_Driver {
        CrowPanel Advanced 9-inch v1.2
        Panel commands and timing config
    }
    MipiDsiDriver <|-- ST7703_DSI_Driver
    MipiDsiDriver <|-- ST7701_DSI_Driver
    MipiDsiDriver <|-- JD9165_DSI_Driver
    MipiDsiDriver <|-- EK79007_DSI_Driver
```

**Base Class (`mipi_dsi_driver.h/cpp`):**
- ESP-IDF direct calls: `esp_lcd_new_dsi_bus`, `esp_lcd_new_panel_io_dbi`, `esp_lcd_new_panel_dpi`
- DMA2D async flush (`use_dma2d=true`) with ISR completion callback (`onColorTransDone`)
- LDO channel 3 (2500 mV) for MIPI PHY power
- Backlight PWM with configurable duty mapping
- Defines `MipiDsiTimingConfig` struct for per-panel timing parameters

The DSI bus configuration leaves `phy_clk_src` zero-initialized so ESP-IDF
selects the clock for the build's supported silicon revision: PLL_F20M before
P4 v3 and XTAL for production P4. The deprecated
`MIPI_DSI_PHY_CLK_SRC_DEFAULT` alias always selects the legacy clock.
Old and production silicon require separate Arduino SDK builds; the
`jc4880p443-v3` and `jc4880p443-v3-sd` targets select `ChipVariant=postv3`
and inherit the existing JC4880 hardware configuration.

`LVGL_DSI_FRAME_SWAP` enables coherent presentation in all configured P4
MIPI-DSI families. At native rotation, LVGL renders dirty areas into the
inactive of two panel-owned PSRAM framebuffers and copies previously changed
regions between them. At other rotations, LVGL renders dirty areas into one
full logical PSRAM framebuffer. After the last dirty area, PPA rotates the
whole logical frame into the inactive panel buffer. The driver checks cache
transitions and waits for PPA completion before submission. This adds one
RGB565 frame in PSRAM for rotated displays and no tile rotation buffer.

After acquiring DMA arbitration, rotated presentation rechecks OTA activity
before cache maintenance or PPA submission. If OTA is active, it releases the
DMA token, cancels the unsubmitted frame without changing scanout ownership,
and queues a full invalidation outside the flush callback. Rendering retries
when the display task resumes after OTA ends.

The driver submits the entire panel framebuffer before reusing the old scanout.
It waits for one frame-complete event when the presenting task is pinned to the
observed DMA interrupt core. The ESP-IDF interrupt remains on its allocation
core, so that ISR cannot overlap submission on the same core. Otherwise,
including unknown affinity or conflicting core observations, it waits for two
events to account for an interrupt that selected the old buffer before
submission. This depends on ESP-IDF 5.5.5 selecting and restarting DMA before
the completion callback; revalidate that ordering after an SDK upgrade. A
timeout aborts rather than reusing an unsafe buffer. Both panel buffers are
blanked during sleep and the full display is invalidated after blanking.
ESP-IDF 5.5.5 does not support PPA SRM with external buffers when flash
encryption is enabled.
Set the flag to `false` in the board override to restore partial rendering
independently of PPA drawing and caching; that path can tear.

**Subclass Override Points:**
```cpp
virtual const mipi_dsi_init_cmd_t* getInitCommands() const = 0;  // Vendor init table
virtual size_t getInitCommandCount() const = 0;                   // Table size
virtual const char* getLogTag() const = 0;                        // Log prefix
virtual MipiDsiTimingConfig getTimingConfig() const = 0;          // Panel timing
```

**Per-Panel Timing Config:**

Key timing parameters that differ between panels:

| Parameter | ST7703 (Waveshare) | ST7701 (JC4880P433) | JD9165 (JC1060P470C) |
|---|---|---|---|
| DPI clock | 38 MHz | 34 MHz | 51.2 MHz |
| Lane bit rate | 480 Mbps | 500 Mbps | 550 Mbps |
| Resolution | 720×720 | 480×800 | 1024×600 |
| `disable_lp` | `true` (continuous HS) | `false` (LP during blanking) | `true` (continuous HS) |

The `disable_lp` flag controls whether the D-PHY drops to low-power signaling during blanking intervals. ST7703 needs continuous high-speed mode (measured at +6 fps there, and it eliminated visible flashes), while ST7701S expects LP signaling during blanking (setting `true` causes horizontal jitter). JD9165 is set to `true` for consistency with ST7703; hardware A/B on jc1060p470c measured it as FPS-neutral (25 fps either way on the benchmark screen) and it does **not** eliminate that panel's intermittent full-screen cyan frames — those are a separate PSRAM-bandwidth / DPI-underrun issue, not an LP↔HS ramp artifact.

The CrowPanel revision 1.2 EK79007 uses a 51 MHz DPI clock and two 900 Mbps
lanes. Its timing and LP blanking setting have been verified on revision 1.2.

### Selecting a Driver

In `board_config.h` or `board_overrides.h`:

```cpp
// Available drivers
#define DISPLAY_DRIVER_TFT_ESPI 1
#define DISPLAY_DRIVER_LOVYANGFX 3
#define DISPLAY_DRIVER_ARDUINO_GFX 4

// Select driver (defaults to TFT_eSPI)
#define DISPLAY_DRIVER DISPLAY_DRIVER_TFT_ESPI
```

## Screen Management

### Screen Base Class

All screens inherit from the `Screen` interface:

```cpp
// src/app/screens/screen.h
class Screen {
public:
    virtual void create() = 0;   // Create LVGL objects
    virtual void destroy() = 0;  // Free LVGL objects
    virtual void show() = 0;     // Load screen (lv_scr_load)
    virtual void hide() = 0;     // Hide screen
    virtual void update() = 0;   // Update dynamic content (called every 5ms)
    virtual ~Screen() = default;
};
```

### Lifecycle

1. **Create** - Called once during `DisplayManager::init()`
   - Allocate LVGL objects
   - Set initial content
   - Position widgets
   
2. **Show** - Called when navigating to screen
   - `lv_scr_load(screen)` to make visible
   
3. **Update** - Called continuously by rendering task (every 5ms)
   - Refresh dynamic data (uptime, WiFi status, etc.)
   - Only update if screen is active
   
4. **Hide** - Called when navigating away
   - LVGL handles screen unloading automatically
   
5. **Destroy** - Called in DisplayManager destructor
   - Free all LVGL objects

Local pad backgrounds use one shared loader slot owned by `pad_background.cpp`,
not one decoded buffer per cached `PadScreen`. Pad navigation detaches the LVGL
image before releasing pixels; consecutive pads with matching image paths,
dimensions, and library-content generation reuse ready or pending loads.
Navigation to a non-pad screen and display teardown release the slot.
Background polling runs on the LVGL task, independently of passive binding
refresh cadence. See [pad background selection and preview](web-portal.md)
for the portal contract.

### Included Screens

**SplashScreen** (`splash_screen.h/cpp`)
- Boot screen with fixed logo, status, and spinner regions; status updates do
  not reflow the layout
- Reads boot font and color preferences before screen creation
- Optional custom RGB565 logo source is attached on the LVGL task and retained
  by the splash for reuse on the setup and info screens, including later visits.
  It is released at display teardown after those screens are destroyed.
  Loading is attempted once after display startup and
  required SD validation, before peripheral initialization and Wi-Fi connection.
  The loader mounts the selected filesystem on demand. This is best-effort:
  initial frames may have no logo, and a missing or invalid logo does not stop boot
- Round-display logo and text margins are handled locally by the splash screen

**InfoScreen** (`info_screen.h/cpp`)
- Connection and configuration guidance, also shown after a fresh device joins Wi-Fi
- Shows the friendly device name, connected Wi-Fi network, and separate HTTP
  URLs for the current IP and active `.local` hostname
- Hides URLs when disconnected or waiting for an IP address
- Reads a synchronized snapshot of the successfully registered mDNS hostname,
  not the Wi-Fi station hostname or a pending device-name setting. The `.local`
  URL is hidden during mDNS restart or if registration fails; the IP URL remains.
- Uses the same font, colors, and logo as the boot and setup screens, configured
  under Display > System Screens in the portal
- Shares centered, wrapping layout and space-dependent logo sizing with setup;
  round screens use narrower content, and overflowing content scrolls vertically
- Preserves tap-to-return and swipe actions; updates changed labels at most twice
  per second rather than continuously invalidating the screen

**WifiSetupScreen** (`wifi_setup_screen.h/cpp`)
- Shown only while the setup AP is active; it is not part of normal screen
  discovery or navigation
- Reads the active AP name, password, and URL from the portal after startup,
  rather than showing pending saved settings
- Reuses the boot appearance font size, text color, and background color.
  Content is centered and round-screen aware; the two-line Stop AP and continue
  offline button uses
  inverted colors so it stays legible on light, dark, and e-paper themes
- Gives compact numbered steps to connect, browse to the active AP URL, and
  configure the device. Reuses
  the built-in or selected boot logo when it fits without crowding instructions.
  The logo is capped at one-sixth of the screen height; contain alignment keeps
  its image object bounds equal to the displayed area, avoiding invisible
  overflow in the centered stack.
  Setup and info borrow the splash-owned logo without loading, decoding, or
  copying the image again. Shared layout helpers live in `system_screen_layout.h`
- Touch builds queue Stop AP and continue offline through the main-loop bridge. That path
  stops AP/Wi-Fi and enters the shared normal-runtime initialization without
  dispatching boot actions
- Pressed styling and a disabled Starting offline button acknowledge the tap
  while startup runs, without resizing the button or re-centering the instructions.
  Busy or update/config-write conflicts show a retry message;
  only the display task changes widgets, with an atomic failure notification
  from the main loop

**TestScreen** (`test_screen.h/cpp`)
- Display calibration and color testing
- RGB and CMY color bars
- Centered grayscale gradient (black to white)
- Resolution info display

**TouchTestScreen** (`touch_test_screen.h/cpp`)
- Touch accuracy and tracking verification (only compiled when `HAS_TOUCH`)
- Red dots at touch points with white connecting lines on LVGL canvas
- Resolution-independent: queries `lv_disp_get_hor/ver_res(NULL)` at create time
- Canvas allocated in PSRAM on `show()`, freed on `hide()` (zero cost while inactive)
- Ghost touch suppression via `touch_manager_suppress_lvgl_input(200)` on show
- Adaptive brush size (~0.8% of smaller display dimension, clamped 2–6 px)

### Native Widget Geometry And Input

`button_content_layout.h` calculates bounded regions for the shared label/icon
group and widget content. The pad builder applies those regions through
`button_content_lvgl.h`. Binding changes can resize the widget region without
rebuilding the button. Widgets keep their own input ownership and data captions.
Rockers default to a full widget region with the shared group centered between
the indicators. Numeric Rocker bounds the group to the computed center zone;
neither layout changes input routing or zone boundaries. The `beside` option
retains the ordinary split layout. Pad JSON stores the choice as
`rocker_group_layout` (`center` by default, or `beside`).

Natural label dimensions are measured from source text when it changes, before
LVGL's ellipsis mode modifies its display buffer. Reflow reuses these dimensions;
wrapped labels are measured again at the assigned width. Binding records retain
the template, last value and content-group label index, not a second label style.

`icon_color` inherits device button defaults and defaults to `auto`, which
follows the button foreground. A static color or binding overrides it for
Material icons; color icons retain their artwork.
`icon_badge_padding` inherits device button defaults and defaults to 0, which
disables the badge. Positive values add padding per side. `icon_badge_color`
accepts `auto` (the default), a static color or a binding. Auto blends 15%
of the resolved Material icon color into the button background, or uses the
button foreground for color icons. It follows changes to either color.
Shared geometry reserves a square
circular-badge footprint using the scaled image's longest side plus twice the
padding. When constrained, the image shrinks to preserve the padding where
possible. The existing icon region draws the circle behind its centered image;
no extra LVGL object or image buffer is needed. Extended image draw bounds
invalidate the whole badge when icon visibility changes.

Sparkline uses shared fill opacity, line width, and current dot size with
optional per-line overrides. The chart height is a centered percentage of its
available height after annotation margins. A chart draw callback renders fills
before child lines and annotations, reusing cached plotted points and their
missing-data sentinels. Each fill extends to zero on its line's effective scale,
clipped to the chart edge when zero is outside the visible range.
Non-overlapping vertical strips avoid translucent tessellation seams;
equal-height columns share rectangles, clipped work is bounded by visible
width, and no additional sample or full-chart buffer is allocated.
Point, zero-baseline, or line-color changes invalidate the filled chart bounds; unchanged
output retains the existing revision/throttle behavior.

`WidgetType.createUI` receives the widget region, configuration, button
configuration, grid rectangle, UI scale and runtime state. It does not receive
shared label or icon objects. Gauge and Bar Chart use the same geometry calculation
for creation and resizing. Unchanged dimensions skip geometry work, and Gauge
repositions existing tick objects rather than recreating them.

Progress uses one passive custom-drawn object. It resolves its source, range,
count, and used color bindings on the LVGL task, and visits secondary binding
resources for subscription discovery. Its traversal and optional animation
arrays use the LVGL allocator, which prefers PSRAM and can fall back to
internal RAM. Count or region changes rebuild the field and snap to the current
value; hiding or destroying it releases animation state. E-paper and disabled
animations do not allocate per-unit motion records.

`HAS_PROGRESS_WIDGET` defaults to `HAS_DISPLAY` and can be disabled in a board
override. The widget manifest gates both the native implementation and portal
editor with this flag.

Progress optionally registers four Material icon overrides through the existing
widget icon metadata/resource visitors, render-key callback, and attach hook.
The portal's normal save preparation, source retention, export/import, and
layout-triggered regeneration handle these assets. PNGs use the available
widget square as an upper bound, avoiding duplicate layout calculations or
regeneration for bound unit counts. The draw callback reuses one cached image
per series and applies series recoloring. Size and Fill clip images at
fractional boundaries. Whole activates each position at 50% combined coverage
and draws it once, using the largest contributor's entire shape/icon and color,
with contributor ties going to the earlier series. Animation retargeting uses
the same nearest-unit threshold. Selection uses the existing animated boundaries
and signed unit ranges without additional allocations. Inactive positions still
use the shared Circle/Block renderer.

Progress stays within the existing fixed per-button configuration and runtime
areas. Only icon-bearing widgets allocate a reference-counted source block
and a runtime image-reference array, both strictly in PSRAM without internal
RAM fallback. On ESP32 these add 112 and 16 bytes respectively, excluding
allocator overhead and the existing icon cache's decoded image buffers.
Traversal uses
2 bytes per unit; animation adds 24 bytes per unit after the first animated
change and retains it while the widget remains visible. Building the order
temporarily adds 12 bytes per unit, released before motion is allocated.
At 366 units this is 9,516 bytes for traversal plus motion,
excluding allocator overhead; at the provisional 1,024-unit limit it is 26,624
bytes. These allocations can fall back to internal RAM per widget, so multiple
large widgets can exceed the available heap. Host timings and compilation do
not establish physical-panel performance.

When a region changes, `touch_manager_cancel_object_input()` cancels only its
captured HID contacts and its active LVGL pointer gesture. Canceled contact IDs
remain reserved until lift; the affected LVGL pointer waits for release. Other
held widget contacts remain active.

A widget with a `WidgetType.cancelInput` hook owns native input unless it sets
`preservesParentInput`.
`widget_owns_input()` suppresses ordinary tap and long-press dispatch for that
widget; `widget_cancel_input()` routes press loss, input reset, blocked overlays,
and gesture cancellation to its hook. Slider registers this hook to discard an
unfinished drag without dispatch. Toggle retains parent-button short clicks.
A widget with a `WidgetType.tap` hook keeps ordinary parent input and must not
own input. After the usual input, dialog, and swipe guards, `PadScreen::tapAt()`
calls the hook instead of the button's tap actions. HA Assist uses it to start
or cancel a conversation.
Template sets `preservesParentInput`: its button nodes have guarded,
non-bubbling hit surfaces. It caches whether the selected authored view contains
buttons; the pad input guard suppresses background pointer activation in those
views. Views without buttons retain ordinary parent input. Visibility and repeat
contents do not change ownership, and view changes invalidate unfinished presses.
Buttons contain either text or one passive row/column layout. Descendants stay
non-clickable, so their labels, decorations, and surrounding padding share the
outer button's input target. Nested buttons and scroll viewports are rejected.
Descendant content/style changes and ancestor or descendant collection changes
invalidate unfinished presses. Explicit child text colors override inherited
pressed text colors.
Its cancellation hook discards unfinished presses without suppressing the
parent's normal action groups. Template nodes resolve event values in their
pad and nested item scopes before dispatch; the shared action runner owns the
event value and originating pad bindings across asynchronous continuations.
Renderer nodes and catalog pointers are never retained by those actions.

### Host-Rendered Widget Previews

Use the production widget renderer through host LVGL to review visual changes
without building or flashing firmware. This catches drawing artifacts and lets
you compare expressions before testing on a device; it is not a browser mockup
or a separately implemented approximation.

The existing [Face fixture](../../tests/test_face_widget.cpp) includes the
production implementation, creates an off-screen 192x160 RGB888 LVGL display,
and captures its flush output. Setting `FACE_WIDGET_PREVIEW_DIR` exports PPM
images. The expression test exports all three styles across all eight emotions;
the sequence test exports 180 frames per style, advancing the animation clock
by 66 ms per frame and changing target emotion every 20 frames through the
eight emotions.

#### Export Face Captures

Run from the repository root, using the normal host-test prerequisites:

```bash
cmake -S . -B build/host-tests
cmake --build build/host-tests --target test_face_widget_0 --parallel
mkdir -p build/face-previews
FACE_WIDGET_PREVIEW_DIR="$PWD/build/face-previews" \
  build/host-tests/tests/test_face_widget_0 \
  --gtest_filter='FaceWidget.EveryStyleAndEmotionProducesADistinctBoundedExpression:FaceWidget.RetargetingSequenceRendersIntermediateExpressions'
```

Use `test_face_widget_0`, the animation-enabled LCD profile. Profile `_1`
disables animations and capture export; `_2` exercises interactive e-paper
animation behavior, rather than simulating a physical panel. The destination
directory must already exist. Output names include `robot_content.ppm`,
`doodle_happy.ppm`, `arcade_sleepy.ppm`, and `robot_frame_0.ppm` through
`robot_frame_179.ppm` (with equivalent `doodle` and `arcade` frames). Outputs
stay under ignored `build/`. Capsule uses a 15x11 sprite grid. Its expression
changes are discrete, and its gaze and blink use the same grid.

#### Make an Expression Sheet and Animation

The following optional conversion requires Pillow in the Python environment;
the LVGL tests and PPM export do not. It produces a labeled PNG contact sheet,
one PNG per expression, and a looping GIF per style. GIF playback uses 70 ms
per frame because its timing is quantized to hundredths of a second.

```bash
python3 - <<'PY'
from pathlib import Path
from PIL import Image, ImageDraw

directory = Path("build/face-previews")
styles = ("robot", "doodle", "arcade")
emotions = "content relaxed happy worried angry sad surprised sleepy".split()
tiles = []
for style in styles:
    for emotion in emotions:
        name = f"{style}_{emotion}"
        with Image.open(directory / f"{name}.ppm") as source:
            image = source.convert("RGB")
        image.save(directory / f"{name}.png")
        tiles.append((name, image))

width, height = tiles[0][1].size
sheet = Image.new("RGB", (len(emotions) * width, len(styles) * (height + 24)), "#102030")
draw = ImageDraw.Draw(sheet)
for index, (name, image) in enumerate(tiles):
    x = index % len(emotions) * width
    y = index // len(emotions) * (height + 24)
    sheet.paste(image, (x, y))
    draw.text((x + 4, y + height + 4), name, fill="white")
sheet.save(directory / "expressions.png")

for style in styles:
    frames = []
    for index in range(180):
        with Image.open(directory / f"{style}_frame_{index}.ppm") as source:
            frames.append(source.convert("RGB"))
    frames[0].save(directory / f"{style}.gif", save_all=True,
                   append_images=frames[1:], duration=70, loop=0)
PY
```

Open `build/face-previews/expressions.png`, `robot.gif`, and `doodle.gif` for
review. After changing Face drawing, rebuild the same target and rerun both
steps. When adding a style or emotion, update the existing fixture's cases and
the conversion lists together. Other widgets should reuse their existing host
fixtures where practical rather than copy the renderer into a preview tool.

These are real LVGL pixels with synthetic time and fixture colors, geometry,
and data. They do not measure device FPS, internal RAM, panel refresh latency,
or e-paper ghosting. The animation profile does not reproduce physical panel
presentation. Keep focused rendering tests and verify relevant behavior on
hardware separately.

### State Icon Widget Contract

`state_icon` is gated by `HAS_STATE_ICON_WIDGET`, defaulting to display builds
with PSRAM. Its reference-counted configuration keeps 1–16 mappings in one
PSRAM-only allocation (<4 KiB at the cap); the cached descriptor array also uses
PSRAM with no internal-RAM fallback. Each mapping has CSV exact matching values
and existing icon metadata. Finite decimal values compare numerically; other
strings ignore ASCII case. Empty, malformed, or overlapping values are rejected.

`WidgetType.visitResources` visits every configured icon for cache/source
retention. `visitIconMetadata` validates saved artifacts, `iconRenderKey` supplies
the layout fingerprint, and `attachIcons` captures cached descriptors after
creation. The LVGL tick resolves the checked binding and switches the source of
one nonclickable image without loading or decoding files. Unavailable/unmatched
values hide the image without collapsing the widget region. Source descriptors
remain borrowed until pad objects are deleted and retired icon buffers collected.
Resize notifications trigger scaling; unchanged matches and colors avoid
redundant LVGL updates. Ordinary button labels and both gestures are unchanged.

### Toggle Switch Widget Contract

`toggle` is opt-in on display builds and registered through the widget manifest.
Its packed configuration and state fit the existing widget buffers without
enlarging every button. It uses `widget_data_binding` for its state source;
blank/ASCII-whitespace-only sources select local mode. A literal nonblank source
is binding-authoritative. Matching uses trimmed, ASCII-case-insensitive strings.

The widget resolves in its existing tick with `binding_template_resolve_checked()`
instead of consuming the poller's lossy combined string. This rejects direct
resolver failures and overflow, including direct pipe fallbacks. Existing widget
resolution and expression semantics are unchanged. Nested expression failure
handling is covered through the production HA/expression resolver host test.

The parent button owns short clicks; its `lv_switch` child is nonclickable and
cannot independently auto-toggle or duplicate dispatch. `tapAt()` routes toggle
requests to the widget and suppresses ordinary tap dispatch, while long presses
are ignored. Local mode changes immediately and resets on `onHide()`. Bound mode
keeps the reported position, arms pending before dispatch, and confirms the
requested category, not the exact action payload. Timeout uses wrap-safe elapsed
ticks (five seconds). Unavailability cancels pending and retains known position.

Both action lists use normal action dispatch. The additive
`action_list_dispatch_result()` reports initial completion/failure/pending;
the existing void wrapper and continuation semantics remain unchanged. Later
asynchronous failures are not a confirmation channel: without a new report the
toggle times out. A temporary LVGL delete guard prevents state access after an
action navigates and destroys the owning pad. Hiding cancels pending without
cancelling an action already submitted to an external service.

Track/knob styling is separate from binding-aware button foreground styling.
The layout reserves top/bottom label rows and any above/below icon space.
Switch width is a percentage of button content width (default 50%), capped by
the remaining height at a 2:1 aspect ratio, independent of center-label length.
A configured center label or left icon anchors the switch to the right; otherwise
it is centered at 100% width, height-capped, ignoring the percentage setting.
The center label uses the remaining width with ellipsis, accounting for font
upscaling. A temporarily empty bound label does not change the layout mode.
Labels and left icons with no horizontal space are hidden without shrinking
the switch; switches narrower than four pixels are hidden. An icon sits left
of the row by default, or above/below it. Sizing and positioning use painted
bounds, including label transforms and image scaling around their pivots.
Unchanged bound reports do not rewrite styles or invalidate the switch.
The widget tick recalculates layout after live label updates.
UI Offset moves the middle group together, while
center label-style offsets remain independent. Explicit offsets or oversized
content remain subject to button clipping.

### Table Widget Payload Contract

The table widget consumes a structured JSON payload, not plain formatted text.

**Binding constraints:**
- Use an exact single-token data binding template such as `[mqtt:devices/table;.]`
- Do not add static prefix or suffix text around the token
- Do not add a format parameter in the binding token

The widget resolves binding data through `binding_template_resolve_single_token()` and expects JSON with this contract:

```json
{
    "header_text_color": "#404070",
    "row_text_color": "#b0b0d0",
    "default_bg": "#12122a",
    "columns": [
        { "key": "metric", "header": "Metric", "width_pct": 42 },
        { "key": "value", "header": "Value", "width_pct": 58 }
    ],
    "rows": [
        {
            "_bg": "#0a2a0a",
            "metric": "CPU",
            "value": { "text": "42%", "color": "#6edc8c" }
        }
    ]
}
```

Contract semantics:
- `columns` defines rendering order and optional width percentages
- `rows` is an array of objects and each object maps by column key
- `_bg` is optional and sets row background color
- a cell may be a primitive value or an object with `text`, `bg`, and `color`
- if `columns` is absent, the widget derives columns from the first non-meta row keys

Local device health uses the typed `[health:metrics]` List source instead.
Its main-loop adapter reads telemetry only while demanded and publishes shared
strict-PSRAM snapshots at approximately two-second intervals. Items contain raw
values, units, and optional severity, not Table payloads or colors. The generic
List reuses row objects when ordered item IDs are unchanged and only updates
changed text/styles; an identical snapshot does not cancel a press.

List-owned configurations, snapshots, row bookkeeping, and text caches use
PSRAM-only storage. List visuals use the shared LVGL allocator, which prefers
PSRAM and falls back to internal RAM on allocation failure. Row geometry is
updated as a batch before recalculating the scrolling layout and indicator.

## Rendering System

### Uploaded TrueType Fonts

`HAS_TTF_FONTS` requires `HAS_DISPLAY && HAS_FILESYSTEM && HAS_PSRAM`.
Runtime PSRAM detection also gates portal navigation and loading. Assets are
static, single-face TrueType files under `/fonts/<id>.ttf`; variable fonts,
collections, CFF/OpenType, WOFF, and WOFF2 are unsupported. The streaming
validator checks identifiers, signatures, required table bounds, the selected
Unicode `cmap` and its glyph indexes, monotonic `loca` offsets, simple glyph
payloads, and composite references. Cyclic composites, nesting beyond 32
levels, conflicting transforms, and point-attached components unsupported by
the renderer are rejected. SFNT offsets must fit the renderer's signed offset
representation. This is not a hardened font parser or a validator for every
optional OpenType table. Upload trusted fonts only.

`font:my-font;font_size:96` selects an uploaded asset. Sizes are positive
`uint16_t` pixel heights. Omitted family and size independently inherit the
boot typography snapshot; `font:@builtin` explicitly selects Montserrat.
Automatic targets are nominal role pixels multiplied by the configured base
and divided by the board's nominal medium role. TTF rounds to whole pixels;
bitmap fallback chooses the nearest compiled 12/14/18/24/32/36 size directly
from the rational target, with ties upward and endpoint clamping. Explicit
sizes remain absolute, including fallback. `font_family`, its aliases, numeric `font:` size
shorthand, decorative generated families, and Montserrat 48 are removed.

Opt-in `font_metrics:bounds` expands ascent/descent to cover the TTF `head`
vertical bounds, with pixel-rounding clearance, without changing glyph scale.
`font_metrics:2` (or another finite multiplier from 1 to 65535) scales existing
ascent/descent instead. Omitted or `1` preserves original metrics. Corrections
with invalid bounds or line heights exceeding the signed 32767px layout limit
use cached bitmap fallback. This corrects font-metric clipping, not button
overflow. Whole-font bounds keep live text stable but may add whitespace.
Size, fallback font, metrics mode/factor, and selected rasterizer all participate
in the instance cache key; distinct settings consume additional cache memory.
Metrics correction does not modify uploaded files or rasterization algorithms.

`HAS_FREETYPE_FONTS` defaults to `HAS_TTF_FONTS && HAS_LVGL_EPAPER`.
Enabled builds select the pinned project-local FreeType 2.13.2 monochrome
auto-hinter for B/W presentation; grayscale and flag-disabled builds retain
LVGL/STB. The driver's actual presentation mode selects the backend, not a new
font setting. See [Interactive E-Paper font rendering](interactive-epaper.md#monochrome-uploaded-fonts)
for the rendering flags, heap-workspace patch, and ownership contract.

Each `PadScreen` owns its source buffers and immutable font instances through
`PadFontCache`. Sources use PSRAM-only allocation; LVGL scratch and glyph
caches retain the existing allocator policy. Explicit uploaded instances are reused within a
pad, including list/table widget text, but never shared between pads. Hiding
a cached pad retains its fonts. Rebuild, eviction, deletion, and teardown
delete referencing LVGL objects before destroying fonts and freeing sources.
Successful store changes increment an atomic generation; the display thread
evicts all cached pads after OTA activity clears. HTTP callbacks never mutate
LVGL. Inherited device-family instances use a separate device-lifetime
`PadFontCache` limited to 32 instances, with bitmap fallback once full and no
eviction while objects reference them. Its loaded source remains immutable
through pad rebuilds, font deletion, or replacement; reboot retries unavailable
assets and loads replacements. This cap is not a glyph-memory budget.

The snapshot comes from `default_font` and `base_text_size` in
`/config/button_defaults.json`, activated under the display lock after storage
initialization. Saving never changes active typography. System screens and the
LVGL theme are initialized then. The earlier boot splash uses its selected
boot font size from built-in LVGL fonts rather than uploaded device typography.
Pad labels, widget text/annotations, dialogs, notifications, and system text
use the resolver. Per-style metrics remain opt-in, and `font_upscale` only
transforms actual bitmap fonts. Icons, symbol-only controls, E-Paper Frame GFX
text, portal typography, and extension-owned canvas text remain independent.
Native extension measure/draw remains bitmap-only because its canvas
requires packed 4-bit glyphs, while both uploaded-font backends produce A8 glyphs.

Cold loads pin their selected file while allocation, chunked reads, and
in-memory validation run outside the font-store mutex. Unrelated store
operations may proceed; deleting a pinned font returns a retryable conflict.
The file is closed before its pin is released, including error paths. Mounting
and directory mutations remain serialized. Load chunks and validation reads
check OTA activity and abandon their own work when an update starts.

Serial diagnostics use the `Fonts` module. Debug logs record cold file loads
and durations, instance creation (asset ID, size, cache-owner address, free heap
and largest blocks), generation invalidation, and nonempty cache teardown.
Uploads and deletions emit info summaries with bytes or the new generation.
Warnings report storage, validation, allocation, framing, and fallback failures.
Missing-font and failed-instance attempts are cached; metadata allocation
warnings are limited to one per cache lifetime between clears. Cache hits, glyph
lookups, successful upload chunks, ordinary list requests, and empty clears
are silent. Use `LOG_LEVEL=4` for the debug breadcrumbs; info and warnings
remain available at their existing lower levels.

#### Accepted Backend OOM Limitation

The grayscale and flag-disabled paths use unpatched LVGL 9.6.0/STB. Allocation
failure inside font cache creation or rasterization can assert forever,
crash, or reboot, even for a valid font. Watchdog recovery is not guaranteed;
a saved font-heavy pad may fail again after reboot. There are no new font
caps, budgets, global caches, allocator changes, or guarantees of graceful
backend OOM fallback. Ordinary upload/storage errors still clean up their
own transaction and report errors. `test_runtime_ttf_oom` characterizes the
known cache-creation limitation rather than proving OOM recovery. With 9.6.0,
the third injected allocation failure causes a segmentation fault instead of
the 9.5.0 assertion timeout. Either known outcome at that allocation index
prints a warning and returns 77, which CTest reports as skipped, not passed.
Baseline rendering and the first two allocation-failure probes still run;
remaining probes do not run after the known limitation. The exception is
limited to these exact versions and outcomes; unexpected failures remain fatal.
This keeps CI running without claiming backend OOM recovery.

Future work, if device stability warrants it: a repository-managed,
version-checked LVGL/STB allocation-error patch covering cache creation,
partial cleanup, kerning, and raster scratch; reproducible local/CI
integration; and allocation-failure plus neighboring-widget tests. That
option needs new approval and must stop for reassessment if it becomes a
substantial renderer rewrite. The monochrome FreeType path checks allocation
failures and recreates its face and library before retrying a glyph; it does
not repair the STB path. Hardware stability, visual quality, cold/warm latency,
and peak PSRAM remain manual acceptance checks.

#### Hardware Acceptance

The automated checks do not establish device stability or rendering quality.
After building `esp32-p4-lcd4b`, upload and monitor the firmware manually:

```bash
./upload.sh esp32-p4-lcd4b
./monitor.sh esp32-p4-lcd4b
```

1. Open **Pads > Fonts** in the device portal and upload a trusted static TTF
    as `my-font`. Confirm duplicate rejection and reboot persistence.
2. Set top, center, and bottom label styles to `font:my-font;font_size:37`,
    `font:my-font;font_size:96`, and `font:my-font;font_size:300`. Also try
    `font:my-font` without a size. Save, reload, and check the device output.
3. Check list and table text that inherits these styles. Use a missing font
    ID and confirm automatic bitmap fallback, not the requested custom size.
4. Navigate away and back within pad-cache residency. Then visit enough pads
    to evict earlier pads and repeatedly edit/rebuild them. Check responsiveness
    and that internal and PSRAM heap use stabilizes after warm-up.
5. Delete `my-font` while a referencing pad is visible, then repeat while it
    is hidden but cached. Confirm safe bitmap fallback on both paths. Re-upload
    the same ID and confirm the referencing pads render it after invalidation.
6. Record cold/warm latency, visual quality, peak internal/PSRAM use, and any
    assertion, crash, or reboot. Backend OOM instability remains an accepted
    limitation, not a successful graceful-fallback test.

### FreeRTOS Task-Based Architecture

DisplayManager creates a dedicated task for LVGL rendering:

```cpp
void DisplayManager::lvglTask(void* pvParameter) {
    while (true) {
        mgr->lock();                        // Acquire mutex
        uint32_t delayMs = lv_timer_handler();  // LVGL rendering (returns suggested delay)
        if (mgr->currentScreen) {
            mgr->currentScreen->update();   // Screen data refresh
        }

        // Signal async present task for Buffered drivers (e.g., QSPI panels).
        // Releases the mutex before the slow panel transfer so touch and animation
        // processing can continue at ~50 Hz instead of ~4 Hz.
        if (mgr->flushPending && mgr->driver->renderMode() == DisplayDriver::RenderMode::Buffered) {
            xSemaphoreGive(mgr->presentSem);  // Wake presentTask
        }
        // Direct-mode drivers handle perf stats inline (present() is a no-op).
        mgr->flushPending = false;
        mgr->unlock();                      // Release mutex

        // Clamp delay to keep UI responsive while avoiding busy looping on static screens.
        if (delayMs < 1) delayMs = 1;
        if (delayMs > 10) delayMs = 10;
        vTaskDelay(pdMS_TO_TICKS(delayMs));
    }
}
```

**Benefits:**
- Continuous LVGL updates (animations, timers work automatically)
- No manual `update()` calls needed in `loop()`
- Works on both single-core and dual-core ESP32
- Thread-safe via mutex protection
- Buffered drivers (QSPI panels) use an **async present task** — the slow panel transfer runs concurrently with LVGL timer/input processing, reducing effective LVGL cycle time from ~225ms to ~20ms

**Core Assignment:**
- **Dual-core:** LVGL + Present tasks pinned to Core 0, Arduino `loop()` on Core 1
- **Single-core:** All tasks time-sliced on Core 0

### Task Stack Placement

Use the named helpers in `rtos_task_utils.h` for new application tasks.
`rtos_create_task_psram_stack()` is for compute, network, decode, and render
work that never invokes flash-backed operations. Tasks that may access
LittleFS, Preferences/NVS, OTA, or other storage affected by SPI-flash cache
disable must use `rtos_create_task_internal_stack()`. The internal helper
allocates with `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT` and verifies that both
ends of the stack are internal RAM before creating the task.

With `HAS_TTF_FONTS && !USE_SD_STORAGE`, the LVGL rendering task uses an
internal stack even when the board requests `LVGL_TASK_USE_PSRAM_STACK`.
Synchronous font loading invokes LittleFS, whose reads can also disable the
SPI-flash cache and assert when the calling stack is in PSRAM. The 16 KiB
rendering stack therefore consumes internal RAM; font source buffers remain
in PSRAM. SD-backed fonts, TTF-disabled builds, and the separate presentation
task retain their existing stack selection.

### Async Present Task (Buffered Render Mode)

For Buffered render-mode drivers (e.g., Arduino_GFX / AXS15231B on jc3248w535), `present()` is decoupled into a separate FreeRTOS task:

```mermaid
sequenceDiagram
    participant LT as lvglTask (~20ms cycle)
    participant PT as presentTask (~200ms transfer)

    LT->>LT: lock mutex
    LT->>LT: lv_timer_handler()
    LT-->>PT: signal presentSem
    LT->>LT: unlock mutex
    LT->>LT: vTaskDelay
    PT->>PT: driver->present()
    PT->>PT: update perf stats
```

This means:
- Touch input is read every ~10-20ms instead of every ~225ms
- LVGL gesture recognition gets far more data points for accurate swipe detection
- Animations compute more intermediate steps between panel refreshes
- The PSRAM framebuffer is shared: `pushColors()` writes while `present()` reads — minor one-frame tears are possible but self-correcting
- Dirty-row tracking (`hasDirtyRows` / `dirtyMaxRow`) is protected by a portMUX spinlock

Direct-mode boards are unaffected — no present task is created (their `present()` is a no-op).

Sticky, CrowPanel and IT8951 opt into `DisplayDriver::coherentFrames()`. The production
`LV_EVENT_REFR_START`/`LV_EVENT_REFR_READY` callbacks bracket all synchronous
flush conversions, independently of diagnostics. Under the framebuffer mutex,
the worker refuses snapshots during a render generation. It copies only a
completed generation into an immutable upload buffer; drawing can then continue
while the panel uses that snapshot. Sticky separately retains its previous
completed frame for controller preparation.
Successful completion alone publishes the screenshot baseline.

Successful focus changes, applied interaction-driven screen changes and dialog
mutations carry request/frame sequences. No-change generations consume intent,
and pending newer work survives older hardware completion. Background policy
waits use a driver-owned binary semaphore, rechecking state after commits and
manual requests; a bounded 20 ms timeout also observes OTA. Shutdown wakes those
waits, cancels at the panel's existing safe checkpoints, and waits for owned
power cleanup before deleting the worker.

On this opted-in path, deferred-slot publication and queued screen work notify
the LVGL task. Notifications survive the unlock-to-sleep race. At the outer
task boundary, after input timers and screen updates, pending interaction
invalidations use `lv_refr_now()` without changing the normal refresh period.
Pending screen switches defer that prompt pass until the new screen is applied.
Sleep/OTA rendering gates, initial bindings, tap/hold semantics and suppressed
tap flashes remain unchanged. Other drivers, including dedicated frame-device
and LCD paths, retain their previous scheduling.

Changed `set_var` actions from user input queue a coalesced binding refresh.
Dispatch carries an explicit interaction flag, defaulting to background;
pending action-list continuations preserve it without changing their execution
order. The variable store remains independent of the display. Under the existing
display lock, the action requests work only after a successful changed write.
At the same safe outer task boundary, the manager resolves the current pad
through `pollLiveData(true)`, then uses the existing interaction/coherent-frame
path. Sleep, OTA and pending screen switches defer this work. Non-pad screens
consume the request without creating future urgency. Unchanged/failed writes,
automated actions and non-opted-in drivers retain their previous behavior.
No-change render generations consume intent without a physical presentation;
the passive polling period and panel waveform remain unchanged.

Explicit Voice Notes loads use the
[loaded-data provider pattern](#explicitly-loaded-provider-data) and request a
binding refresh when their shared snapshot changes state. Cached pads force a
binding poll on show before the next paint, including labels and widgets whose
new value is empty. A widget may
retain or animate from its previous value, and history-based widgets retain
shared stream samples; this poll does not clear widget-owned state. Snapshot
loading and storage reads stay on the main loop, outside the display lock.

List sources also request a coalesced binding refresh when an initial load
publishes ready data or an error. This lets the widget consume the result without
waiting for the next passive e-paper polling boundary. Subsequent source updates
retain passive polling. The notification adds no presentation delay: a loading
message already presented on the panel still requires a later refresh for rows.

With `HAS_DISPLAY_DIAGNOSTICS`, bounded per-interaction/presentation debug logs
carry request/frame sequences and microsecond timestamps for UI-owner entry,
mutation, committed readiness, hardware eligibility, snapshot, waveform trigger,
BUSY completion and successful publication. Preparation and packing/upload are
separate durations. `eligible = max(ready, preceding hardware completion)` splits
time behind an in-flight update from subsequent policy/wakeup time. UI-owner
entry is not raw physical-input recognition; correlate input logs/analyzer/video
when measuring input-to-visible latency. BUSY completion is not visible onset.
The existing aggregate `present_us` is not SPI transfer time.

Sticky also logs per-frame conversion and framebuffer-lock wait, and separates
upload into packing, SPI transaction and deliberate-yield durations. SPI timing
includes transaction/GPIO/software overhead, not only wire time. The correlated
`Display` record reports refresh, render, flush and glyph-miss time; render
includes flush and glyph work, so these fields are not additive. Subtract flush
from render to distinguish LVGL drawing from synchronous conversion, and use
the glyph field to identify font-cache misses. Frames without rendering do not
emit this render record. These diagnostics do not establish physical speedups
or visible-onset latency without a new device capture.

### Thread Safety

All display operations from outside the rendering task must be protected:

```cpp
bool didLock = false;
displayManager->lockIfNeeded(didLock);
// LVGL operations here
displayManager->unlockIfNeeded(didLock);
```

The display mutex is non-recursive. `lockIfNeeded()` skips acquisition inside the
LVGL task or when the calling task already owns the mutex. In those cases,
`didLock` is false and `unlockIfNeeded()` leaves the outer lock held. This permits
alarm hooks and other caller-locked paths to invoke navigation safely.

**Deferred Screen Switching:**

DisplayManager uses a deferred pattern for screen navigation (`showScreen()`, `goBack()`, and `cyclePad()`):

1. Navigation methods briefly protect queue and history updates with `lockIfNeeded()`, set `pendingScreen`, and return without waiting for the screen switch
2. LVGL rendering task checks flag and performs switch on next frame
3. Avoids blocking rendering task during screen transitions (prevents FPS drops)
4. After switching, `lv_indev_reset(NULL, NULL)` is called to flush any in-progress PRESSED state from the previous screen, preventing phantom CLICKED events on the new screen
5. Screens switch within 1 frame (~10ms), imperceptible to users

Direct LVGL operations still require manual locking.

### Explicitly Loaded Provider Data

Use an explicit load action when several bindings need a shared record without
performing I/O in the display task. The
[`LoadedDataSnapshot` and `LoadedDataSlot` API](../../src/app/loaded_data.h)
provides PSRAM-backed storage, request identities and snapshot lifetime management
on `HAS_DISPLAY && HAS_PSRAM` builds. Each provider owns its schema, storage access,
amount of data and loading policy; keep that knowledge out of widgets.

To add another provider, follow the
[Voice Notes adapter](../../src/app/voice_notes_loaded.cpp) and its
[load action](../../src/app/actions/voice_note_load_action.cpp):

1. Validate the ID and call `begin()` under `LoadedDataLock`, saving the returned
   request identity with the provider's pending work. This hides the previous
   snapshot immediately, even for a repeated ID. The action returns
   `ACTION_COMPLETE` when accepted, not when loading finishes; reject invalid
   requests with `ACTION_FAILED`.
2. Build a private snapshot on the Arduino main loop, outside the display lock.
   Keep bulk text, JSON, jobs and read buffers in strict PSRAM. Reuse storage
   leases and OTA/recording checkpoints as appropriate. Check allocation,
   document overflow and I/O failures before publication; the slot does not
   validate provider data.
3. Use a short `LoadedDataLock` scope to `publish()` or `fail()` the saved request.
   Obsolete requests cannot replace newer state. Successful publication consumes
   the producer's reference; on rejection, the producer still owns and must
   release it. Never mutate a published snapshot. Error strings are borrowed,
   so keep their storage valid until the next `begin()`. Request a binding refresh
   after accepting a request or publishing a state change.
4. In binding callbacks, `acquire()` under the lock, then read the immutable
   snapshot and `release()` the retained reference. JSON views and string pointers
   must not outlive that reference. Callbacks read cached data only. Keep scalar
   previews bounded and reject overflow in checked action resolution rather than
   enlarging binding or runtime-variable buffers to carry full text.
5. On the main loop, call `take_unused()` under the lock and release each returned
   retired reference after unlocking. Keep slots alive until reboot; slot
   destruction does not reclaim snapshots.

Voice Notes retains the loaded data until another load or reboot, including
after source edits or deletion. Its full text remains available in the snapshot;
ordinary bindings expose previews. See the
[user workflow](../user/media/voice-notes.md#show-a-loaded-voice-note-on-a-pad).

The generic `text_reader` widget is gated by display and PSRAM, independently
of Voice Notes. A scheme can supply `BindingSchemeSpec::acquire_text` to return
an immutable `BindingTextView` for an exact single-token source. A successful
acquisition carries a retained owner and release callback; the reader detaches
LVGL's static text pointer before releasing it. Unsupported sources and mixed
templates use ordinary bounded scalar resolution, including pipe fallbacks.
The Voice Notes adapter supplies full loaded title, summary, and transcript
strings without copying them or reading files from the LVGL task.

Reader state uses strict PSRAM; it adds no task, display buffer, or global
binding-buffer enlargement. LVGL objects still use the existing PSRAM-first
allocator with internal-RAM fallback. Layout measures text only when content or
viewport size changes. Paged rendering clips a borrowed wrapped label to a
whole-line viewport and moves it in page-height steps. Upper/lower text-half
taps, optional controls, and vertical swipes never dispatch containing-button
actions; drag, cancelled, and outside-release input cannot become a tap.
The reader and List share the non-animated range-bar position indicator,
including the minimum thumb size and narrow right gutter. Reader indicator
colors accept scalar bindings and inherit device button defaults when empty.
Scroll events move the indicator in Scroll mode; Paged mode updates it on page
or layout changes. No external reader navigation action is registered. Hiding
the reader releases its retained source.

## Touch Driver HAL

### Interface Definition

All touch drivers implement the `TouchDriver` interface ([`src/app/touch_driver.h`](../src/app/touch_driver.h)):

```cpp
class TouchDriver {
public:
    virtual void init() = 0;
    virtual bool isTouched() = 0;
    virtual bool getTouch(uint16_t* x, uint16_t* y, uint16_t* pressure = nullptr) = 0;
    virtual TouchSample readSample() {
        TouchSample sample;
        sample.pressed = getTouch(&sample.horizontal, &sample.vertical);
        return sample;
    }
    virtual void setCalibration(uint16_t x_min, uint16_t x_max, 
                                 uint16_t y_min, uint16_t y_max) = 0;
    virtual void setRotation(uint8_t rotation) = 0;
    virtual ~TouchDriver() = default;
};
```

`readSnapshot()` is the TouchManager input contract. Its default adapter calls
`readSample()` once, preserving status and providing contact ID 0 for a single
pressed contact. `contactCapacity()` reports the driver limit (1 by default,
5 for GT911, 2 for AXS15231B on JC3248W535), not a universal controller or panel
limit. Snapshots use fixed five-contact storage.

`TouchSample` contains screen-space
coordinates, a pressed flag, and `TouchReadStatus::Fresh`, `Unchanged`, or
`Error`. The default adapter above treats each `getTouch()` result as a fresh
sample, including `false` as a release. Legacy drivers therefore retain their
existing behavior; they do not distinguish a read failure from a release.
`isTouched()` and `getTouch()` remain available for compatibility and non-LVGL
touch detection.

GT911 overrides `readSnapshot()` with checked I2C reads. A fresh controller report
updates all cached contacts; no new report returns those contacts as `Unchanged`,
preserving a stationary hold. Failed or incomplete transfers return `Error`
without committing partial data. Records use the complete eight-byte stride,
including tracking ID; excessive counts, invalid/duplicate IDs, and failed
acknowledgement never commit a partial snapshot. Calibration and rotation apply
to each contact. `readSample()` retains a first-contact compatibility projection.
Initialization also checks the pending-data
clear and does not report successful initialization if that write fails.

AXS15231B checks the complete command and response before updating contact state
or coordinates. `MAX_AXS15231B_CONTACTS` defaults to 1 (eight-byte response);
JC3248W535 sets it to 2 (14-byte response), following hardware verification of
independent coordinates and stable tracking IDs. Each six-byte record carries
its own event and tracking ID. Snapshots update atomically after checking the
zero gesture header, reserved bits, and unique non-sentinel IDs. Calibration and
rotation apply to each accepted contact. Legacy single-contact access retains
the same primary contact while it remains pressed, even if records reorder.
Idle reads without an interrupt are `Unchanged`;
held contacts are polled so stationary bus failures and missed release interrupts
can be detected. Failed reports are retried without requiring another interrupt.
Zero contacts release the complete set; an up event or omission releases the
corresponding ID. Each ID requires a down event before move events can extend
its lifetime; stale moves after release do not start another press.
A malformed report during an active touch reports `Error` rather than
an immediate release. A valid report within the shared 100 ms error timeout
resumes movement with the previous contacts and coordinates intact. Persistent
malformed reports clear driver contact state and trigger filter cancellation;
subsequent malformed idle reports provide a fresh release so input can rearm.
Contact-set changes log `Contacts=N IDs=0x....` at diagnostic level. The first
malformed active report includes packet bytes for diagnosis, with subsequent
packet diagnostics limited to one every five seconds across error sequences;
the temporary hardware probe's periodic INFO logs are removed.

CST816S polls its five-byte report and distinguishes checked transfer failures
from zero-contact or up-event releases. Calibration and rotation apply only to
valid pressed samples. Initialization checks bus startup and the auto-sleep
configuration write. Either failure leaves touch unavailable until successful
reinitialization, preventing holds on a controller that may stop updating.

XPT2046 retains the last contact as `Unchanged` while the library's sample buffer
is still fresh. Invalid coordinate/pressure samples are `Error`; low pressure
or the library's cleared interrupt-wake state reports release. The SPI library
does not expose transfer errors, so a bus fault resembling valid zero pressure
cannot be distinguished from a physical release.

Inkplate/Cypress remains deferred. Its adapter preserves contacts between
interrupt reports, but the external reader conflates some failures with release
and can wait indefinitely after a short I2C read. It does not provide the checked
error-cancellation guarantee. No installed Inkplate library files are patched.

### Implementations

**XPT2046_Driver** ([`src/app/drivers/xpt2046_driver.h/cpp`](../src/app/drivers/xpt2046_driver.cpp))
- **Library**: `XPT2046_Touchscreen` by Paul Stoffregen (standalone)
- **Hardware**: Resistive touch controller (4-wire/5-wire)
- **Communication**: Separate SPI bus (VSPI on ESP32)
- **Features**:
  - IRQ pin support for power efficiency
  - Pressure sensing (z-axis)
  - Built-in noise filtering (pressure threshold)
  - Automatic SPI bus initialization
  - Calibration via raw coordinate mapping
- **Key Details**:
  - Independent SPI bus — can run on separate SPI from display
  - Pressure filtering — rejects electrical noise (z < 200 threshold)
  - Persistent SPIClass — avoids dangling reference by allocating with `new`
  - Destructor properly deletes SPIClass instance

**AXS15231B_TouchDriver** ([`src/app/drivers/axs15231b_touch_driver.h/cpp`](../src/app/drivers/axs15231b_touch_driver.cpp))
- **Library**: Vendored I2C driver ([`drivers/axs15231b/vendor/`](../src/app/drivers/axs15231b/vendor/))
- **Hardware**: AXS15231B capacitive touch (same chip as QSPI display, different bus)
- **Communication**: I2C (400 kHz), default address 0x3B
- **Protocol**: 11-byte command + 100 µs delay + 8-byte or 14-byte response, selected by `MAX_AXS15231B_CONTACTS`
- **Response layout**:
  - `[0]` gesture, `[1]` num_points
  - `[2]` event(2b):unused(2b):x_h(4b), `[3]` x_l
    - `[4]` tracking_id(4b):y_h(4b), `[5]` y_l
    - Records repeat every six bytes; bytes `[6:7]` and `[12:13]` are not used for coordinates or identity
- **Event field state machine**: Bits 7:6 of each record's first byte encode press(0), lift(1), contact(2), no-event(3). A fresh press is required per tracking ID before accepting moves, preventing stale controller replays from reacquiring a released contact.
- **Features**:
    - Two independently tracked contacts on JC3248W535; other boards retain the one-contact default
  - Optional IRQ pin (polling fallback when INT=-1)
  - Edge clamping to calibration range before coordinate mapping
  - Driver-level rotation (inverse of display pixel transpose)
  - Calibration via `setOffsets()` with real→ideal coordinate mapping

JC3248W535 sets `SCREENSAVER_KEEP_PANEL_AWAKE=true`. Screen saver activation
fades the backlight off using the configured Fade Out duration, while keeping
the combined AXS15231B controller and LVGL active. Wake uses the configured
Fade In duration without sending panel Sleep Out or Display On commands.
Touch wake therefore does not depend on touch detection during panel Sleep In.
The normal screen saver enable setting remains available. This mode uses more
power than full panel sleep. The independent legacy
`SCREENSAVER_BACKLIGHT_ONLY` policy remains reserved for timeout-only targets
with instant lighting transitions.

**Wire_CST816S_TouchDriver** ([`src/app/drivers/wire_cst816s_touch_driver.h/cpp`](../src/app/drivers/wire_cst816s_touch_driver.cpp))
- **Library**: Arduino Wire.h (I2C)
- **Hardware**: CST816S capacitive touch controller
- **Communication**: I2C via Wire.h, address 0x15, 400 kHz
- **Protocol**: Register 0x02, 5 bytes [numPoints, event|xH, xL, touchID|yH, yL]
- **Features**:
  - Auto-sleep disabled on init (reg 0xFE = 0x01) for reliable polling
  - Hardware reset via TOUCH_RST pin
  - Edge clamping to calibration range before coordinate mapping
  - Driver-level rotation
- **Used by**: jc3636w518 (ESP32-S3 + ST77916 QSPI 360×360)

**GT911_TouchDriver** ([`src/app/drivers/gt911_touch_driver.h/cpp`](../src/app/drivers/gt911_touch_driver.cpp))
- **Library**: Vendored I2C driver
- **Hardware**: GT911 multi-touch capacitive controller (up to 5 points, depending on the connected panel)
- **Communication**: I2C (compile-time bus selection via `TOUCH_I2C_BUS`: Wire or Wire1)
- **Optional reset**: Hardware reset via `TOUCH_RST` pin (INT pin selects I2C address)
- **Used by**: ESP32-4848S040 (Guition ESP32-S3, ST7701 RGB 480×480), ESP32-P4-LCD4B (Waveshare, ST7703 DSI 720×720), JC4880P433 (Guition ESP32-P4, ST7701 DSI 480×800)

### Touch Manager

TouchManager ([`src/app/touch_manager.h/cpp`](../src/app/touch_manager.cpp)) handles:
- Driver initialization and configuration
- LVGL input device registration
- Coordinate translation for LVGL events
- Calibration application from board config

For physical LVGL input, `readCallback()` passes `driver->readSample()` through
`TouchSampleFilter`. A read-error episode reaching 100 ms cancels an active
contact via `lv_indev_reset()`, reports release, and blocks further presses
until a fresh released sample arrives. `Unchanged` samples do not end an
error episode; a fresh sample does. This protection requires a driver that
reports `Error`, as GT911, AXS15231B, CST816S, and the noise-aware XPT2046 path do,
rather than the legacy adapter. XPT2046 still has the SPI limitation noted above.

### Touch Event Flow

```mermaid
flowchart TD
    A["1. User touches screen"]
    B["2. Hardware detects<br/>(IRQ pin or polling at LV_DEF_INDEV_READ_PERIOD)"]
    C["3. LVGL timer calls TouchManager::readCallback()<br/>(every ~10ms)"]
    D["4. TouchDriver::readSample() reads I2C/SPI data<br/>and maps coordinates to screen pixels"]
    E["5. Driver returns Fresh, Unchanged, or Error"]
    F["6. TouchSampleFilter preserves contact<br/>or cancels after a 100 ms error episode"]
    G["7. LVGL receives pressed/released state<br/>and coordinates; cancellation resets input"]
    H["8. LVGL dispatches touch events<br/>to the owning button, widget, or screen"]
    I["9. Owner handles its interaction<br/>and allows or consumes normal actions"]
    A --> B --> C --> D --> E --> F --> G --> H --> I
```

**Polling rate**: `LV_DEF_INDEV_READ_PERIOD` is set to 10 ms (default 30) in `lv_conf.h` for responsive touch input.

### Touch Integration Pattern

Screens handle touch via LVGL event callbacks:

```cpp
class InfoScreen : public Screen {
private:
    static void touchEventCallback(lv_event_t* e) {
        InfoScreen* instance = (InfoScreen*)lv_event_get_user_data(e);
        instance->displayMgr->showTest();  // Navigate on tap
    }
    
public:
    void create() override {
        screen = lv_obj_create(NULL);
        
        // Make entire screen clickable
        lv_obj_add_event_cb(screen, touchEventCallback, LV_EVENT_CLICKED, this);
        lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
        
        // Make all child objects click-through
        lv_obj_t* label = lv_label_create(screen);
        lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE);  // Pass-through
    }
};
```

**Critical Details**:
- Use `lv_obj_clear_flag(child, LV_OBJ_FLAG_CLICKABLE)` on **all child objects**
- Without this, clicks on labels/bars won't reach parent screen
- Use `LV_EVENT_CLICKED` for tap events (LVGL handles press/release)
- Pass `this` as user_data to access instance in static callback

## Adding New Display Drivers

### Step 1: Create Driver Class

For a reusable driver, create `src/app/drivers/my_driver.h` and `.cpp` as in
this example. Put a board-exclusive driver under that board's `drivers/`
directory instead.

```cpp
#include "../display_driver.h"
#include <MyDisplayLib.h>

class MyDisplayDriver : public DisplayDriver {
private:
    MyDisplayLib display;
    
public:
    void init() override {
        display.begin();
    }
    
    void setRotation(uint8_t rotation) override {
        display.setRotation(rotation);
    }
    
    void setBacklight(bool on) override {
        // Control backlight on/off
    }
    
    void setBacklightBrightness(uint8_t brightness_percent) override {
        // PWM brightness control (0-100%)
        #if HAS_BACKLIGHT
        uint8_t duty = map(brightness_percent, 0, 100, 0, 255);
        // Apply to PWM channel
        #endif
    }
    
    bool hasBacklightControl() override {
        #if HAS_BACKLIGHT
        return true;
        #else
        return false;
        #endif
    }
    
    void applyDisplayFixes() override {
        // Board-specific fixes (inversion, gamma, etc.)
    }

    void displaySleep() override {
        // Put panel controller into low-power mode (optional)
    }
    void displayWake() override {
        // Wake panel controller from low-power mode (optional)
    }
    
    void configureLVGL(lv_display_t* disp, uint8_t rotation) override {
        // Override to customize LVGL behavior
        // Example: register DMA2D completion callback for async flush
        // Default: hardware handles rotation via setRotation()
    }
    
    void startWrite() override { display.startWrite(); }
    void endWrite() override { display.endWrite(); }
    void setAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h) override {
        display.setWindow(x, y, w, h);
    }
    void pushColors(uint16_t* data, uint32_t len, bool swap_bytes) override {
        display.writePixels(data, len);
    }
};
```

### Step 2: Register Driver

In `board_config.h`:

```cpp
#define DISPLAY_DRIVER_MY_DRIVER 3

#ifndef DISPLAY_DRIVER
#define DISPLAY_DRIVER DISPLAY_DRIVER_MY_DRIVER
#endif
```

### Step 3: Integrate in DisplayManager

In `display_manager.cpp`:

```cpp
#if DISPLAY_DRIVER == DISPLAY_DRIVER_MY_DRIVER
#include "drivers/my_driver.h"
#endif

// In constructor:
#if DISPLAY_DRIVER == DISPLAY_DRIVER_MY_DRIVER
driver = new MyDisplayDriver();
#endif
```

### Step 4: Compile Driver

**IMPORTANT**: Arduino build system only auto-compiles `.cpp` files in the sketch root directory, not subdirectories.

This repo solves that by compiling driver implementations via dedicated “translation unit” files in the sketch root:
- `src/app/display_drivers.cpp` for display backends
- `src/app/touch_drivers.cpp` for touch backends

To add a new display driver implementation (`src/app/drivers/my_driver.cpp`), include it conditionally in `src/app/display_drivers.cpp`:

```cpp
// src/app/display_drivers.cpp
#if DISPLAY_DRIVER == DISPLAY_DRIVER_TFT_ESPI
    #include "drivers/tft_espi_driver.cpp"
#elif DISPLAY_DRIVER == DISPLAY_DRIVER_MY_DRIVER
    #include "drivers/my_driver.cpp"
#else
    #error "Unknown DISPLAY_DRIVER"
#endif
```

**Why this pattern?**
- Keeps `.cpp`-includes out of manager code
- Ensures only the selected driver is compiled
- Avoids duplicate-symbol issues (each driver `.cpp` is included exactly once)

## Adding New Touch Drivers

### Step 1: Create Touch Driver Class

For a reusable driver, create `src/app/drivers/my_touch_driver.h` and `.cpp` as
in this example. Put a board-exclusive driver under that board's `drivers/`
directory instead.

```cpp
#include "../touch_driver.h"
#include <MyTouchLib.h>

class MyTouchDriver : public TouchDriver {
private:
    MyTouchLib touch;
    uint16_t cal_x_min, cal_x_max;
    uint16_t cal_y_min, cal_y_max;
    
public:
    MyTouchDriver(uint8_t sda, uint8_t scl) : touch(sda, scl) {
        cal_x_min = 0;
        cal_x_max = 4095;
        cal_y_min = 0;
        cal_y_max = 4095;
    }
    
    void init() override {
        touch.begin();
    }
    
    bool isTouched() override {
        return touch.touched();
    }
    
    bool getTouch(uint16_t* x, uint16_t* y, uint16_t* pressure) override {
        if (!touch.touched()) return false;
        
        uint16_t raw_x, raw_y;
        touch.readData(&raw_x, &raw_y);
        
        // Map raw coordinates to screen coordinates
        *x = map(raw_x, cal_x_min, cal_x_max, 0, DISPLAY_WIDTH - 1);
        *y = map(raw_y, cal_y_min, cal_y_max, 0, DISPLAY_HEIGHT - 1);
        
        return true;
    }
    
    void setCalibration(uint16_t x_min, uint16_t x_max, 
                        uint16_t y_min, uint16_t y_max) override {
        cal_x_min = x_min;
        cal_x_max = x_max;
        cal_y_min = y_min;
        cal_y_max = y_max;
    }
    
    void setRotation(uint8_t rotation) override {
        touch.setRotation(rotation);
    }
};
```

### Step 2: Add Touch Driver Constant

In `src/app/board_config.h`:

```cpp
#define TOUCH_DRIVER_NONE      0
#define TOUCH_DRIVER_XPT2046   1
#define TOUCH_DRIVER_FT6236    2
#define TOUCH_DRIVER_MY_TOUCH  3  // Add new driver ID
```

### Step 3: Include in Compilation

Touch driver implementations are compiled via `src/app/touch_drivers.cpp` (a sketch-root translation unit).

To add a new touch driver implementation (`src/app/drivers/my_touch_driver.cpp`), include it conditionally in `src/app/touch_drivers.cpp`:

```cpp
// src/app/touch_drivers.cpp
#if HAS_TOUCH
    #if TOUCH_DRIVER == TOUCH_DRIVER_XPT2046
        #include "drivers/xpt2046_driver.cpp"
    #elif TOUCH_DRIVER == TOUCH_DRIVER_MY_TOUCH
        #include "drivers/my_touch_driver.cpp"
    #else
        #error "Unknown TOUCH_DRIVER"
    #endif
#endif
```

### Step 4: Configure in Board Override

In `src/boards/my-board/board_overrides.h`:

```cpp
#define HAS_TOUCH true
#define TOUCH_DRIVER TOUCH_DRIVER_MY_TOUCH

// Touch pins
#define TOUCH_SDA 21
#define TOUCH_SCL 22
#define TOUCH_IRQ 36

// Calibration values (get from calibration sketch)
#define TOUCH_CAL_X_MIN 200
#define TOUCH_CAL_X_MAX 3900
#define TOUCH_CAL_Y_MIN 250
#define TOUCH_CAL_Y_MAX 3700
```

### Step 5: Update TouchManager

In `src/app/touch_manager.cpp`, add initialization:

```cpp
void TouchManager::init() {
    #if TOUCH_DRIVER == TOUCH_DRIVER_XPT2046
        driver = new XPT2046_Driver(TOUCH_CS, TOUCH_IRQ);
    #elif TOUCH_DRIVER == TOUCH_DRIVER_MY_TOUCH
        driver = new MyTouchDriver(TOUCH_SDA, TOUCH_SCL);
    #endif
    
    driver->init();
    driver->setCalibration(TOUCH_CAL_X_MIN, TOUCH_CAL_X_MAX, 
                          TOUCH_CAL_Y_MIN, TOUCH_CAL_Y_MAX);
    // ... rest of init
}
```

## Adding New Screens

### Step 1: Create Screen Files

Create `src/app/screens/my_screen.h`:

```cpp
#ifndef MY_SCREEN_H
#define MY_SCREEN_H

#include "screen.h"
#include <lvgl.h>

class MyScreen : public Screen {
private:
    lv_obj_t* screen;
    lv_obj_t* label;
    
public:
    MyScreen();
    ~MyScreen();
    
    void create() override;
    void destroy() override;
    void show() override;
    void hide() override;
    void update() override;
};

#endif
```

Create `src/app/screens/my_screen.cpp`:

```cpp
#include "my_screen.h"
#include "../board_config.h"

MyScreen::MyScreen() : screen(nullptr), label(nullptr) {}

MyScreen::~MyScreen() {
    destroy();
}

void MyScreen::create() {
    if (screen) return;
    
    screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    
    label = lv_label_create(screen);
    lv_label_set_text(label, "My Screen");
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
}

void MyScreen::destroy() {
    if (screen) {
        lv_obj_del(screen);
        screen = nullptr;
        label = nullptr;
    }
}

void MyScreen::show() {
    if (screen) {
        lv_scr_load(screen);
    }
}

void MyScreen::hide() {
    // LVGL handles screen switching
}

void MyScreen::update() {
    // Update dynamic content here
}
```

### Step 2: Add to DisplayManager

In `display_manager.h`:

```cpp
#include "screens/my_screen.h"

class DisplayManager {
private:
    MyScreen myScreen;
    
public:
    void showMyScreen();
};
```

In `display_manager.cpp`:

```cpp
void DisplayManager::init() {
    myScreen.create();
    // ...
}

void DisplayManager::showMyScreen() {
    // Deferred pattern - just set flag, no mutex needed
    pendingScreen = &myScreen;
    // Actual switch happens in lvglTask on next frame
}
```

### Step 3: Compile Screen

Add to `src/app/screens.cpp`:

```cpp
#include "screens/my_screen.cpp"
```

## Multi-Board Display & Touch Support

### Board-Specific Configuration

Each board can define display and touch settings in `src/boards/[board-name]/board_overrides.h`:

**Display Configuration:**

```cpp
// Enable display
#define HAS_DISPLAY true

// Display driver selection
#define DISPLAY_DRIVER_ILI9341_2  // Variant with inversion support

// Display dimensions
#define DISPLAY_WIDTH  320
#define DISPLAY_HEIGHT 240
#define DISPLAY_ROTATION 1  // 0=portrait, 1=landscape, 2=portrait_flip, 3=landscape_flip

// Pin configuration (HSPI)
#define TFT_MOSI 13
#define TFT_MISO 12
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC   2
#define TFT_RST  -1   // -1 = no reset pin
#define TFT_BL   21
#define TFT_BACKLIGHT_ON HIGH

// Display-specific fixes
#define DISPLAY_INVERSION_ON true
#define DISPLAY_NEEDS_GAMMA_FIX true
#define DISPLAY_COLOR_ORDER_BGR true
#define TFT_SPI_FREQUENCY 55000000  // 55 MHz

// LVGL buffer size (board-specific optimization)
#undef LVGL_BUFFER_SIZE
#define LVGL_BUFFER_SIZE (DISPLAY_WIDTH * 10)
```

**Touch Configuration:**

```cpp
// Enable touch
#define HAS_TOUCH true
#define TOUCH_DRIVER TOUCH_DRIVER_XPT2046

// Touch pins (VSPI - separate from display)
#define TOUCH_CS   33
#define TOUCH_SCLK 25
#define TOUCH_MISO 39
#define TOUCH_MOSI 32
#define TOUCH_IRQ  36

// Calibration values (from calibration sketch)
#define TOUCH_CAL_X_MIN 300
#define TOUCH_CAL_X_MAX 3900
#define TOUCH_CAL_Y_MIN 200
#define TOUCH_CAL_Y_MAX 3700
```

**Conditional Compilation:**

Both display and touch are optional - boards can have:
- ✅ Display + Touch (e.g., JC3248W535)
- ✅ Display only (e.g., dev boards with TFT shields)
- ✅ Neither (headless operation)

```cpp
// Headless board
#define HAS_DISPLAY false
#define HAS_TOUCH false
```

### Round Display Support

All included screens are designed for **240x240 minimum round displays**:

- All text uses `LV_ALIGN_CENTER` for horizontal/vertical centering
- Widgets positioned with Y offsets from center
- Important content kept within ±90px of center
- Full-width elements (gradients, bars) work on rectangular displays too

**Layout Guidelines:**
- Use centered alignment: `lv_obj_align(obj, LV_ALIGN_CENTER, 0, y_offset)`
- Keep critical content within ±90px from center (Y=0)
- Test on both 240x240 round and 320x240 rectangular displays

### Build System Integration

The build system automatically detects board-specific display configurations:

```bash
./build.sh jc3248w535  # Builds with JC3248W535 display config
./build.sh esp32-nodisplay       # Builds without display (HAS_DISPLAY=false)
```

Each board compiles with its own display driver and settings.

## Performance Considerations

### Memory Usage

- **DisplayDriver HAL:** +64 bytes RAM (vtable), +640 bytes flash
- **LVGL buffers:** `DISPLAY_WIDTH * 10 * 2` bytes (e.g., 6.4 KB for 320x240)
- **Per screen:** ~200-500 bytes (depends on widget count)
- **Total:** ~50-60 KB for display subsystem

`LVGL_FAST_MEM_IN_IRAM` maps to `LV_ATTRIBUTE_FAST_MEM` in `lv_conf.h`.
It defaults to true on ESP32-S3 and false on other target families;
`reterminal-sticky-interactive` explicitly selects false for cached flash.
Sticky trades possible rendering overhead for more shared SRAM available to the
internal heap alongside Wi-Fi and BLE. Other S3 boards retain IRAM placement;
other chip families retain their existing flash placement. The selector is
independent of BLE backend, capabilities, and PSRAM allocation policy. It does
not move task stacks, DMA buffers, or ISR code. Compare linked IRAM size, device
internal/DMA heap, navigation rendering times, and OTA behavior before considering
the Sticky experiment validated.

A Sticky A/B build with Arduino core 3.3.12 reduced `.iram0.text` from 167,179
to 106,455 bytes and the shared-SRAM `.dram0.dummy` reservation from 152,064
to 91,136 bytes. Static data/BSS sizes were unchanged. Device boot logs confirmed
the corresponding 60,928-byte internal-heap gain: 182,000 to 242,928 bytes free.
The latest setup completed with 97,484 bytes free internally, a 79,952-byte
minimum through setup, and a 55,284-byte largest internal block.
Navigation and HA live data worked in the supplied capture without allocation
failures. These observations do not establish sustained rendering performance,
MQTT-enabled load, OTA safety, or a completed soak of the final configuration.

Alarm configuration and session actions, timer instances, MQTT binding scratch,
device-level button defaults, and the pad-list cache
use `config_psram_alloc()`. Each block is allocated once when its subsystem
initializes. Button
defaults also allocate on an early getter call. Reinitialization and cache
rebuilds reuse the blocks. The allocator prefers PSRAM and falls back to internal
RAM on boards without PSRAM or when PSRAM allocation fails.

If both allocations fail, timers and alarms stay unavailable, MQTT bindings
resolve as unavailable, and the pad list stays empty. The defaults getter remains non-null by returning
immutable built-in styling from flash; saving defaults fails before writing.
Failed allocations can be retried by initialization or the next relevant call.
Task stacks, synchronization state, and DMA buffers remain in their existing
memory regions.

`device_dialog.cpp` owns one active notification or confirmation. It builds a
hidden replacement completely before retiring the previous dialog, snapshots
the applicable device-wide appearance, and owns a font cache until its LVGL
objects are deleted. Replacement, screen changes, display teardown, and OTA
release waiting confirmation tokens without resuming their suffix. Approval
completes a token once; the continuation manager resumes on its originating task.
Timeouts are checked before accepting input, including queued physical navigation.
Input generation changes and LVGL release suppression prevent stale gestures
from approving a replacement or activating the underlying pad. A fully
transparent overlay remains modal.

Each confirmation starts with no physical-navigation selection or focus
outline, including after replacement. The first Next selects Cancel; Previous
selects Approve; Tap selects Cancel without completing the waiting continuation.
Only a later Tap activates that selection. Direct touch activation is unchanged.

Dialog background patterns reuse `fill_draw.h` and the shared pattern names.
An optional non-interactive background child captures the pattern color and
geometry in dialog-owned state. LVGL layered opacity blends the solid base and
pattern together, leaving the parent border, message, and buttons unaffected.
At 0% background opacity no pattern child is created. Background objects and
their draw callbacks are deleted with the overlay before dialog-owned state
and fonts are released. Runtime templates occupy 84 bytes each (168 bytes for
both, previously 76/152); action payloads remain 256 bytes and `ButtonAction`
remains 272 bytes.

The `m5stack-stopwatch` static-state migration measures as follows in the ELF:

| Internal section | Before (bytes) | After (bytes) |
| --- | ---: | ---: |
| `.dram0.data` | 33,824 | 28,848 |
| `.dram0.bss` | 57,080 | 45,960 |
| Total | 90,904 | 74,808 |

This frees 16,096 bytes of static internal RAM. Confirm the live heap gain with
`/api/health` after flashing and a power-on boot using the same configuration,
uptime, and workload; the ELF delta alone does not establish runtime free heap
or fragmentation. `python3 tests/test_static_state.py` checks allocator fallback,
cache failure/retry, and reuse paths with C++11 production-source harnesses.

Portal startup and OTA do not automatically scan AsyncTCP's stack. Request
`/api/health?task=<name>` explicitly to sample a task's lifetime minimum free
stack after a workload. Supported names are `async_tcp`, `audio`, `img_local`,
`img_fetch`, `ha_stats`, `LVGL`, and `loopTask`; the older `?async_tcp_stack=1` alias remains available.
LVGL samples from inside its own task through the display-job bridge, not an
external task handle that could race with shutdown. The bridge owns the result,
including on timeout. OTA, a busy bridge, or a 250 ms dispatch timeout returns
`503`. The local image worker must already have been created by an image request.
Its stack is 8192 bytes in internal RAM because local storage can use LittleFS.
StopWatch measurements with the previous 12288-byte stack reached 2632 bytes
of observed usage, leaving 5560 bytes against that peak with the smaller stack.
This is not a worst-case guarantee across image formats or boards. Image source
and decoded buffers remain in PSRAM; reducing the stack does not let oversized
decoded images fit in PSRAM.
StopWatch currently enables remote image fetching (`HAS_IMAGE_FETCH`) and disables
the local image library (`HAS_IMAGE_LIBRARY`) for hardware validation. Existing
local-image buttons will not load in this build. Measure the remote worker with
`/api/health?task=img_fetch`; its stack remains 16384 bytes and uses the existing
PSRAM-preferred task helper. Its owner atomically publishes the permanent worker
handle after creation, and missing workers return `503` without initialization.
StopWatch also enables `HAS_HA_HISTORY` for history hydration testing. Query
`/api/health?task=ha_stats` after data-stream initialization and actual HA Recorder
requests. This worker retains its 16384-byte PSRAM-preferred stack; its permanent
handle is atomically published only after successful creation. Missing workers
return `503`; sampling does not initialize the worker or request history.
The scan walks unused stack memory and has timing cost;
do not enable it in ordinary health polling or use it during timing-sensitive
display tests. Reboot resets the watermark.

### Rendering Performance

Display performance snapshots use a shared sampling window protected by the
performance spinlock. FPS is normalized by actual elapsed time and counts LVGL
flush-producing cycles for direct drivers or completed `present()` calls for
buffered drivers, not physical panel scanout. Quiet windows and screen-saver
rendering suspension report zero FPS.

The API-only `display_perf` object reports per-cycle average and peak durations
for `lv_timer_handler()`, data-stream polling, current-screen updates, and the
total display-mutex-held cycle. Buffered presentation is measured separately.
The FPS screen shows average Render, Present, and Cycle times; Cycle excludes
lock wait and task sleep and does not sum concurrent rendering and presentation.

Detailed profiling requires `HAS_DISPLAY_DIAGNOSTICS`, which defaults off on
every board. Disabled builds retain the baseline FPS and average/peak timing
window, but compile out the extra event callback, counters, timestamps, retained
samples, FreeType measurements, IT8951 profiling state, and health serialization.
The rendering optimizations and existing operational logs do not depend on this
flag. There is no runtime or NVS setting. For local opt-in and cleanup, see
[Capturing display performance](web-portal.md#capturing-display-performance).

With diagnostics enabled, active render cycles retain last and
slowest-since-boot snapshots, including
flush calls, pixel counts, synchronous flush duration, display-lock wait,
deferred work, and screen switching. These snapshots survive idle sampling
windows and screen-saver suspension. They are copied under the performance
spinlock; the flush callback accumulates locally on the LVGL task, without
logging or taking the performance spinlock for each flush. Asynchronous drivers
measure callback submission time, not later DMA completion.

`last_navigation_render` independently retains the most recent active cycle
that processed a queued screen switch, so later widget redraws cannot overwrite
the initial navigation measurement. A display event callback timestamps refresh
and render start/ready events only within `lv_timer_handler()`, separating actual
render-event work from refresh setup/cleanup and other LVGL timers. Rendering
still includes synchronous flush time, which is measured separately and
subtracted for `render_other_us`. These wall times are nested, not additive.

The same callback counts invalidation events by display-task phase, without
per-request timers or logs. Cumulative counts include non-flushing cycles;
requests between cycles remain pending until the next completed cycle consumes
them. Per-cycle counts can precede a redraw in the next cycle, and requested
areas can overlap. Counts include LVGL's draw-buffer rounding probes during
rendering, not just widget requests. Phase attribution is not a widget-level call trace.
All callback state is owned under the existing LVGL mutex and only published
snapshots cross into the health API; polling adds no LVGL work.

Monochrome FreeType cache diagnostics count hits, misses, successful evictions,
and failed misses across font instances. Only miss handling is timed, using
wrap-safe microsecond intervals; cache hits have no timestamp calls. Miss work
includes loading/hinting, rasterization, expanded bitmap creation, and replacement,
not all font callback or text blending work. The cache holds up to 96 glyphs per
font instance, avoiding the former 16-glyph residency cliff for ordinary Latin
text. This count is not a byte budget: glyph bitmaps use A8 storage and grow
roughly with pixel size squared. See the
[font memory estimates](interactive-epaper.md#monochrome-uploaded-fonts)
for resident-instance and PSRAM considerations.
Counts and time are retained cumulatively and per active cycle,
with `render_glyph_miss_us` isolating miss work inside render events. Glyph
activity in non-flushing cycles is included in cumulative totals. Updates and
snapshot collection use existing LVGL ownership; the health API only reads the
published performance snapshot. No glyph logs, new allocations, or cache policy
changes are introduced.

IT8951 implements the optional `getPresentationStats()` HAL snapshot using a
separate short-held spinlock. The health API reads it without acquiring LVGL or
framebuffer locks, so polling does not wait for rendering or a panel transfer.
Conversion and deliberate flush-yield durations are cumulative, while
presentation phases retain the last and slowest attempts. No per-pixel timers,
additional tasks, or telemetry buffers are allocated. Routine refresh summaries
retain the existing once-per-minute cadence; explicitly forced and scheduled
cleanup refreshes retain their existing summaries.

Sparkline updates compare generated point coordinates and counts before
invalidating data or reference lines. They also skip unchanged color setters
and marker-label text updates. Stream revisions still trigger evaluation, and
label refreshes still resolve bindings, scales, and colors, but identical visual
output does not request a redraw. Every completed redraw evaluation advances
the label-refresh timestamp, avoiding a duplicate label refresh when widget
`update()` and `tick()` run in the same poll. No geometry cache, additional
allocation, or reduction in data polling is required.

IT8951 and Sticky RGB565 conversion share a 256-byte compile-time table of weighted channel
contributions, preserving the original channel expansion and luminance rounding.
For in-bounds flush rectangles at rotations 0 and 2, IT8951 converts pairs of pixels
into complete packed framebuffer bytes. Only unpaired boundary pixels require
read-modify-write operations, preserving neighboring nibbles. Dithering still
uses logical pixel coordinates; quarter-turn rotations and clipped rectangles
retain the per-pixel path. This changes neither the draw-buffer size nor refresh
settling, yielding, controller transport, or waveform selection.

Use `display_perf.last_render` to distinguish flush overhead from other LVGL
work, and `display_presentation.last` to separate coalescing, framebuffer
comparison/copying, upload, and controller-ready handling. The two tasks overlap;
do not sum their elapsed times. Controller HRDY is not a measured physical
waveform-completion signal. See the
[health API](web-portal.md#health-monitoring) for field definitions and collection.

On LCD boards, `DISPLAY_BINDING_REFRESH_INTERVAL_MS` throttles passive labels,
colors, numeric styles, and local-image path templates independently of button
visibility, widget-value updates, widget ticks, and image-frame handoff. Zero
retains every-cycle passive resolution. The `jc1060p470c-sd` target uses 100 ms;
other LCD targets retain their defaults. Initial/rebuilt pads, pad navigation,
clock synchronization, and configured minute boundaries refresh passive values
immediately. Interactive e-paper passive binding polling retains its existing
all-content coalescing.

Gauge captions reuse their current resolved text to skip unchanged placement.
Fonts and gauge geometry are fixed when the widget is created; configuration
changes rebuild the widget and place captions again. Unchanged captions avoid
layout, trigonometry, and transform/position setters, and caption colors are
applied only when changed.

**Typical metrics (320x240 @ 40 MHz SPI):**
- Full screen refresh: ~30-40ms (24 buffer flushes)
- LVGL task overhead: ~1-2% CPU (5ms interval)
- Virtual call overhead: <0.01% (negligible)

**Optimization tips:**
- Use larger LVGL buffers if RAM allows (reduces flushes)
- Increase SPI speed to 80 MHz if display supports it
- Minimize widget updates in `update()` method
- Use LVGL's dirty rectangle optimization (automatic)

### LVGL Configuration

Key settings in `src/app/lv_conf.h`:

```cpp
#define LV_COLOR_DEPTH 16              // RGB565
#define LV_MEM_SIZE (48 * 1024U)       // 48 KB LVGL heap
#define LV_FONT_MONTSERRAT_14 1        // Enable fonts
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_24 1
#define LV_THEME_DEFAULT_DARK 1        // Dark theme enabled
```

## File Organization

The diagram shows shared driver examples. Board-owned implementations also
live under `src/boards/<board>/drivers/` and use the same compilation units.

```mermaid
graph LR
    App[src/app/] --> DH[display_driver.h]
    App --> DC[display_drivers.cpp]
    App --> DM[display_manager.h/cpp]
    App --> TH[touch_driver.h]
    App --> TC[touch_drivers.cpp]
    App --> TM[touch_manager.h/cpp]
    App --> SC[screens.cpp]
    App --> LV[lv_conf.h]
    App --> Drv[drivers/]
    App --> Scr[screens/]
    Drv --> D1[tft_espi_driver.h/cpp]
    Drv --> D2[arduino_gfx_driver.h/cpp]
    Drv --> D3[arduino_gfx_st77916_driver.h/cpp]
    Drv --> D4[st7701_rgb_driver.h/cpp]
    Drv --> D5[mipi_dsi_driver.h/cpp]
    Drv --> D6[st7703_dsi_driver.h/cpp]
    Drv --> D7[st7701_dsi_driver.h/cpp]
    Drv --> D8[jd9165_dsi_driver.h/cpp]
    Drv --> D9[xpt2046_driver.h/cpp]
    Drv --> D10[axs15231b_touch_driver.h/cpp]
    Drv --> D11[axs15231b/vendor/]
    Drv --> D12[wire_cst816s_touch_driver.h/cpp]
    Drv --> D13[gt911_touch_driver.h/cpp]
    Scr --> S1[screen.h]
    Scr --> S2[splash_screen.h/cpp]
    Scr --> S3[info_screen.h/cpp]
    Scr --> S4[test_screen.h/cpp]
    Scr --> S5[touch_test_screen.h/cpp]
```

## Best Practices

1. **Always use the HAL interface** - Don't access TFT_eSPI directly
2. **Keep screens stateless** - Reload data in `update()`, don't cache
3. **Test on round displays** - Verify 240x240 compatibility
4. **Use LVGL themes** - Leverage default theme for consistent styling
5. **Protect LVGL calls** - Use `lock()`/`unlock()` from outside rendering task
6. **Optimize update()** - Only update changed values, avoid full redraws
7. **Follow naming conventions** - snake_case for files, PascalCase for classes

## Touch Support

### Overview

Touch input is supported through a TouchDriver HAL interface following the same pattern as DisplayDriver. This allows different touch controllers to be used without changing application code.

**Supported Controllers:**
- XPT2046 (resistive touch — via standalone SPI library)
- AXS15231B (capacitive touch — vendored I2C driver)
- CST816S (capacitive touch — via Wire.h I2C)
- GT911 (capacitive touch — vendored I2C driver)

### Touch Driver HAL

```cpp
// src/app/touch_driver.h
class TouchDriver {
public:
    virtual ~TouchDriver() = default;
    
    virtual void init() = 0;
    virtual bool isTouched() = 0;
    virtual bool getTouch(uint16_t* x, uint16_t* y, uint16_t* pressure = nullptr) = 0;
    virtual void setCalibration(uint16_t x_min, uint16_t x_max, uint16_t y_min, uint16_t y_max) = 0;
    virtual void setRotation(uint8_t rotation) = 0;
};
```

### XPT2046 Implementation

The XPT2046_Driver wraps TFT_eSPI's touch extensions:

```cpp
// Uses TFT_eSPI's getTouch() and setTouch() methods
// Calibration values from board configuration
// Automatic rotation handling
```

**XPT2046 Hardware Setup:**
- Touch controller on separate VSPI bus
- 5-pin configuration: IRQ, MOSI, MISO, CLK, CS
- Calibration values: (300-3900, 200-3700) - from macsbug.wordpress.com

### Touch Manager

TouchManager integrates touch hardware with LVGL's input device system:

```cpp
// Initialize touch (after DisplayManager)
touch_manager_init();

// LVGL automatically polls touch via registered input device
// No manual update() calls needed
```

**Key Features:**
- LVGL input device registration
- Calibration from board config
- Rotation matching display
- Thread-safe (called from LVGL task)

### Enabling Touch for a Board

**Step 1: Board Configuration**

In `src/boards/[board-name]/board_overrides.h`:

```cpp
// Enable touch support
#define HAS_TOUCH true
#define TOUCH_DRIVER TOUCH_DRIVER_XPT2046

// TFT_eSPI Touch Controller Pins (required for TFT_eSPI extensions)
#define TOUCH_CS 33
#define TOUCH_SCLK 25
#define TOUCH_MISO 39
#define TOUCH_MOSI 32
#define TOUCH_IRQ 36

// XPT2046 Touch Pins (for documentation)
#define XPT2046_IRQ  36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK  25
#define XPT2046_CS   33

// Calibration values (determine via calibration procedure)
#define TOUCH_CAL_X_MIN 300
#define TOUCH_CAL_X_MAX 3900
#define TOUCH_CAL_Y_MIN 200
#define TOUCH_CAL_Y_MAX 3700
```

**Step 2: Application Integration**

In `app.ino` (after display initialization):

```cpp
#if HAS_TOUCH
#include "touch_manager.h"

void setup() {
    // ... display init ...
    
    #if HAS_TOUCH
    touch_manager_init();  // Initialize after display
    #endif
}
#endif
```

### Adding Touch Events to Screens

LVGL handles touch events automatically once input device is registered. Add interactive widgets:

```cpp
// In screen's create() method:

// Button example
lv_obj_t* btn = lv_button_create(screen);
lv_obj_add_event_cb(btn, button_callback, LV_EVENT_CLICKED, this);

// Slider example
lv_obj_t* slider = lv_slider_create(screen);
lv_obj_add_event_cb(slider, slider_callback, LV_EVENT_VALUE_CHANGED, this);
```

### Pad Button Press Feedback

`LV_USE_BUTTON` is enabled. `PadScreen::buildTiles()` creates `lv_button` objects
for ordinary buttons and the `gauge`, `sparkline`, `bar_chart`, and
`camera_preview` widgets when at least one tap or long-press action is configured
and `DISPLAY_DISABLE_ANIMATIONS` is false. Other buttons retain generic
containers. Explicit styles preserve configured geometry, colors, and shadows;
the native pressed style uses a 30 ms transition with background-aware recoloring
and retains the theme's release transition. Action dispatch still uses
`LV_EVENT_SHORT_CLICKED` and `LV_EVENT_LONG_PRESSED`. Non-input-device activation
pulses the pressed state through the existing feedback timer.

Rocker, numeric-rocker, and gamepad-button overlays use `LV_STATE_USER_1` for
30 ms fade-in and 80 ms fade-out. Their existing trigger and hold behavior stays
unchanged. After the flash hold expires, the timer starts fade-out; its next
callback hides the overlay and restores its full rectangle. Store that rectangle
once at creation, rather than resampling rendered coordinates after a layout
setter: LVGL applies layout changes lazily, so immediate getters can return the
previous zone and cause cumulative drift. Repeated flashes cancel the pending
timer and restore this fixed rectangle before choosing a new zone. Teardown
deletes the timer before deleting the owning objects. List rows remain generic
objects and use configured selected-row styling rather than these press transitions.

### Mousepad And Scrollpad Touch Ownership

Touch registration explicitly sets LVGL's input read timer to
`LV_DEF_INDEV_READ_PERIOD` (10 ms, nominally 100 Hz), independently of display
refresh. LVGL 9.5 otherwise creates the input timer with `LV_DEF_REFR_PERIOD`
(33 ms); defining the input-period macro alone does not change its timer.
Actual fresh coordinate rates remain limited by the touch controller and
LVGL task load.

Mousepad and Scrollpad register lifetime-guarded `MouseSurfaceTouch` metadata
and shared point handlers. The existing `GamepadTouchRouter` routes both
mouse and gamepad surfaces from the single physical snapshot reader; it is
not duplicated. Captured IDs retain ownership outside bounds. Only two mouse
contacts on one surface can be captured; held extra contacts are never promoted.
When an optional Mousepad button zone is held, a newly touching pointer contact
can replace a lifted pointer contact. Existing extra contacts are still never
promoted, and scrolling still requires all contacts to lift before restarting.
Gamepad captures coexist. HID interaction suppresses ordinary navigation until
all raw contacts lift. Global cancellation requires a fresh raw zero-contact
scan, not a filtered or cached release. Synthetic LVGL taps use the same point
handlers, without entering physical capture. Event isolation and press lock
still consume clicks, long presses, and pad swipes. No driver, HID descriptor,
or native Extension ABI changes are needed.

`WidgetConfig::disable_pad_swipes` parses `widget_disable_pad_swipes`, default
false. Mousepad, Scrollpad, Gamepad Joystick, and Gamepad Button support it.
During each button rebuild, `PadScreen` checks all configured widgets and
registers the screen swipe handler only if none enables suppression. Swipe
registration replaces the previous handler, so toggling the setting restores
navigation without duplicate callbacks. Suppression is pad-wide and does not
depend on HID readiness, widget visibility, or where contact begins.

The optional `widget_mousepad_back` setting creates an LVGL child button in
the mousepad's top-left corner. Raw hit testing forwards that child to LVGL
navigation rather than mouse capture. Its handler consumes touch events and
calls existing back navigation on a short stationary tap. Movement over
8 pixels or a long press cancels the tap. Pressing Back clears mouse input,
releases its held button, and stops inertia without changing the HID generation
and invalidating the navigation contact. `widget_mousepad_back_size` sets the
square target's side length in device pixels (integer 1-512, default 44).
The LVGL child is both the visible button and the touch target; it shrinks to
the mousepad's content bounds with 4-pixel margins. The arrow label scales
around its center with the rendered size. Back visibility and pad swipe
suppression default off; empty screen history has no special handling.

`MousepadInput` owns relative baselines, fractional sensitivity remainders,
threshold checks, and time-based acceleration. Its pointer, scrolling, button-held,
and wait-for-release modes share the physical and synthetic point handlers.
Position-only updates synchronize the current scan before second-contact entry
establishes the midpoint baseline or queues pointer movement. One complete
midpoint sample per scan feeds `ScrollpadInput` for fractional steps and release
velocity. Pointer acceleration uses raw finger speed before sensitivity, with
a fixed speed threshold and bounded gain; it does not affect scrolling.
Timing, axis policy, and the contact limit are named internal constants.
The optional bottom 20% button strip assigns left/right hold roles at touchdown
and suppresses scrolling while held. Zone holds use HID owner tokens;
`MouseSurfaceTouch::allow_replacement` permits pointer re-touch only during a
zone hold. Outlines are drawn on the surface, not separate child hit targets,
using dashed lines and corner arcs in the current button text color.
The [Mousepad guide](../pad-editor-guide.md#mousepad) is the reference for gesture
behavior and configuration ranges.

The widget submits deltas, clicks, and owned holds to
`mouse_hid`, never sending USB reports while holding LVGL's display mutex.
The main loop submits mouse reports directly to TinyUSB without waiting for
Arduino's report semaphore. Rejected submissions retain queued input; accepted
submissions are acknowledged once. USB and OTA epochs are checked immediately
before submission; neutral release remains allowed during OTA. Reports already
accepted by TinyUSB cannot be recalled. Keyboard boot protocol does not carry
mouse reports.
`MouseSurfaceTouch` shares event isolation, press setup, generation checks,
lifetime guards, and show/hide cancellation between both widgets. Metadata
discovery scans LVGL event descriptors only for new targets; captured input
resolves the active session by object and lifetime without rescanning. Mouse
generations cover USB/OTA epochs and explicit resets, including taps between
sessions. Hide/delete, pad changes, wake suppression, disconnect, and OTA cancel
stale input and drag ownership. Released inertia is also canceled on hide.

Scrollpad uses the same event isolation, press lock, and lifecycle callbacks.
`ScrollpadInput` tracks the selected axis only and accumulates fractional
wheel steps at one step per 20 device pixels at sensitivity 1. Release/cancel
discards fractions, and a new press establishes a fresh relative baseline.
Vertical coordinates are inverted for finger-up/scroll-up; horizontal pan
uses finger-right/scroll-right. Reverse direction flips either sign.
There is no click recognition or pointer movement. Widget callbacks
queue scroll deltas through `mouse_hid_scroll()`; the main loop emits wheel
and pan in the existing relative mouse report alongside any pointer deltas.
Failed sends retain all four axes, and neutral release precedes scrolling.

`ScrollpadInput` estimates recent axis velocity using a time-based filter.
Release after an 80 ms stationary pause does not coast. With
`widget_scrollpad_inertia` (0-5, default 0/off), release passes velocity to the
shared `MouseHidState`. The main loop snapshots it under the queue lock,
integrates exponential decay outside the critical section, and commits only if
the inertia revision is still current. Touch, reset, and a new coast invalidate
older calculations; unrelated movement and clicks are preserved. Fractional
coast steps are retained. Higher inertia increases the decay
time. Initial speed is capped at 40 steps/second, lifetime at three seconds,
and polling gaps above 100 ms stop coasting. No additional task or LVGL timer
is needed. Touching either mouse surface clears scrolling/coasting without
dropping pointer deltas or queued clicks; a scroll generation prevents stale
acknowledgements from consuming newly queued scroll steps. Hide/destroy,
USB epoch changes, and OTA reset both coasting and pending input.

The Mouse Button action queues the configured Left, Right, or Middle button
mask through the same sender. It has no touch callback or widget lifecycle;
the action-list host decides when to dispatch it. It does not enable pointer
movement or hold-to-drag. The sender stores up to eight clicks in FIFO order
and retries a release to the currently held button mask between each click.
Clicks overlapping an owned button are rejected. Other-button clicks preserve
the owned mask through their release. Reports carry explicit acknowledgement
kinds and revisions: a button-bearing movement report is not a queued click.
The bounded FIFO reserves two entries for hold/release transitions. It snapshots
movement at each ownership transition so a pending tap click, drag press,
drag movement, and release stay ordered across failed sends or a lift before
delivery. Duplicate/stale acknowledgements cannot consume another transition.

### Gamepad Ownership And Touch Safety

`GamepadHidState` keeps complete absolute controller state, up to 64 private
interaction owners, a shared standalone latch per discrete control, and a
128-entry discrete-transition FIFO. Accepted holds reserve room for release.
Axes coalesce to the latest value while discrete press/release edges survive
short interactions and failed submissions. Hat directions compose, opposing
directions cancel, and triggers remain independent. Each stick uses first-owner
capture until release.

`gamepad_hid_loop()` snapshots under the state lock, submits a nonblocking
TinyUSB report outside it, and acknowledges only matching generation/sequence
state. USB and OTA epochs invalidate stale input; neutral recovery precedes
new output. Pad hide/replacement resets standalone and widget holds. A bounded
tap waits for press submission, holds 50 ms, then completes its continuation
only after release submission. Reset fails unconsumed completions.

`GamepadJoystickInput` isolates geometry from LVGL and transport ownership.
`GamepadSurfaceTouch` maps synthetic/single-contact LVGL events to press/move/release/cancel,
captures ownership only at press, consumes ordinary actions/gestures, and handles
both `PRESS_LOST` and `INDEV_RESET`. Lifecycle hooks clear owners and visuals;
destroy removes callbacks before destroying widget state. Widget validators
run independently of MCP. The registry has 16 slots for fully featured boards.

`GamepadTouchRouter` shares the widgets' point handlers with LVGL. Five bounded
slots track IDs, coordinates, and object/lifetime tokens, without a separate
widget registry. Topmost LVGL hit-testing respects overlays and transforms;
direct updates invert transforms before applying joystick geometry. One contact
captures each gamepad widget until lift or cancellation; extras never acquire midway.
Hiding, disabling, replacing, or destroying targets invalidates their captures.
USB generation changes cancel routed interactions as well as LVGL state.

Controller input cancels an existing navigation pointer without clicking and
locks navigation until all contacts lift. Ordinary navigation retains its
primary ID and does not promote already-held secondary fingers. Ordinary LVGL
navigation remains single-pointer; the physical router independently captures
up to two contacts for Mousepad and one for Scrollpad. Synthetic taps use the
existing single-pointer LVGL path only while physically idle, and their owed
release takes precedence.

TouchManager's LVGL callback is the sole physical reader, including during
suppression and screen-saver sleep; auxiliary touch/wake queries read cached
physical state. `TouchSnapshotFilter` tolerates an error episode for 100 ms;
unchanged scans do not end that episode. Expiry explicitly cancels routed owners
and resets LVGL. Errors and suppression require a fresh raw all-released scan
before new interaction. A genuine release observed during suppression clears
the release guard and routed-input block immediately, while LVGL still receives
only released input. Later contact or a read error re-arms the guard, so holding
through wake cannot click through; an unchanged cached release never clears it.
Pad rebuilds/switches and transport invalidation retain
that guard for held contacts or an already-canceled gesture, but idle resets do
not arm a new guard. HID generation changes likewise cancel active owners
without discarding the next navigation press when the router was idle.
OTA cancels input before the display task pauses.

### Touch Calibration

To determine calibration values for a new board:

1. Use TFT_eSPI's calibration sketch
2. Record min/max raw values for X and Y
3. Add to board_overrides.h as TOUCH_CAL_* defines
4. Rebuild and test touch accuracy

**Example calibration values (XPT2046):**
- X range: 300 to 3900
- Y range: 200 to 3700

### File Organization

```mermaid
graph LR
    App[src/app/] --> TH[touch_driver.h]
    App --> TC[touch_drivers.cpp]
    App --> TM[touch_manager.h/cpp]
    App --> Drv[drivers/]
    Drv --> D1[xpt2046_driver.h/cpp]
    Drv --> D2[axs15231b_touch_driver.h/cpp]
    Drv --> D3[axs15231b/vendor/]
    Drv --> D4[wire_cst816s_touch_driver.h/cpp]
    Drv --> D5[gt911_touch_driver.h/cpp]
```

### Architecture Benefits

✅ **Same HAL pattern as display** - Consistent abstraction
✅ **Easy controller swapping** - Change via TOUCH_DRIVER define
✅ **LVGL integration** - Automatic event handling
✅ **Board-specific calibration** - Values in board_overrides.h
✅ **Zero application changes** - Touch works transparently

## Future Enhancements

- LovyanGFX driver implementation
- Touch gestures (swipe, pinch, long-press)
- Buffered touch polling (collect points during QSPI render cycle — see GitHub issue #68)
- Screen navigation with buttons
- Settings screen for WiFi configuration
- Graph widgets for sensor data visualization
- Multi-language support with LVGL's text engine
