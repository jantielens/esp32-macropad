---
title: Native Extensions
description: Developer guide for creating and installing native Extensions on supported ESP32 boards
ms.date: 2026-09-07
ms.topic: how-to
---

## Overview

Extensions are trusted native ELF modules for supported ESP32-P4, ESP32-S3,
and classic ESP32 display boards. P4 packages use RISC-V and execute from
flash. S3 and classic ESP32 packages use Xtensa; their code is relocated into
executable internal RAM and their data is relocated into PSRAM. An Extension source is built into one signed
package per target. An Extension can be installed in one slot and placed on
zero or more pad buttons through the **Extension** widget.

The firmware owns storage, flash mapping, LVGL task ownership, package slots,
and button dispatch. An Extension owns only its UI children and any resources it
allocates through its own code.
Enabling `HAS_NATIVE_EXTENSIONS` also enables LVGL canvas support, including
on boards without touch.

## Slots

P4 and S3 extension partitions contain three fixed slots:

| Slot | Usable ELF capacity |
| --- | ---: |
| Small 1 | 56 KiB |
| Small 2 | 56 KiB |
| Large | 120 KiB |

Waveshare 7.8-inch Interactive E-Paper uses all three slots with
`ota_4mb_16MB_ext`: two 4 MiB OTA firmware slots and 7.625 MiB LittleFS
storage remain available. Install signed `-s3.ext` packages and use
slow-changing widgets on its e-paper panel. See the
[board reference](../../src/boards/waveshare-7.8-interactive/README.md)
for the required full-USB-flash migration from its earlier layout.

Inkplate 6FLICK Interactive retains a 40 KiB raw partition from its existing
layout, but its firmware disables native Extension support and does not expose
an installable slot.

Upload any signed `.ext` package built for the device. Package build tools
produce names such as `<extension-id>@<package-semver>-p4.ext`,
`<extension-id>@<package-semver>-s3.ext`, and
`<extension-id>@<package-semver>-esp32.ext`, but the local filename does not
determine package identity or compatibility. The verified embedded descriptor
provides the Extension ID and version, while its target ABI must match the
device. A package contains an ELF followed by its 64-byte signature. P4 ELFs
are relocation-free. Xtensa ELFs may contain only `R_XTENSA_RELATIVE`
relocations, which the loader applies while creating the in-memory image. The
portal stages the upload on the configured storage backend; the next boot
verifies the target ABI and commits it into the selected extension slot.

The signature is an ECDSA P-256 signature over the exact ELF bytes, stored as
a fixed-width 64-byte `r || s` value. Firmware embeds the project's
first-party public key and rejects unsigned, modified, or untrusted packages
before staging. It verifies the staged ELF again before erasing the executable
slot, which prevents a modified staging file from being installed.

## Catalog Metadata

Every extension published in the GitHub Pages catalog has an adjacent
`metadata.json` file. This catalog-only file does not change the package ABI or
ship to the device.

```json
{
  "summary": "Shows nearby aircraft from ADSB.lol in a live radar widget.",
  "usage": "Set Extension configuration to:\n{\"lat\":50.901389,\"lon\":4.484444,\"range_km\":25,\"max_planes\":20,\"interval\":5}"
}
```

`summary` and `usage` are required non-empty strings. The catalog renders
`usage` as pre-wrapped text. Describe the required Extension configuration or
state that no configuration is required.

### Configuration Conventions

Extension configuration is a JSON object stored per button. Extensions that
render the current time use `time` for their optional `[time:...]` binding.
Clock-only extensions normally expect four digits (`HHMM`); Nixie Clock also
accepts six digits (`HHMMSS`). A visual or game animation `speed` uses a decimal
multiplier, where `1.0` is normal speed. Extensions may retain documented legacy
keys as input aliases, but their metadata and README examples must use the
canonical key.

Each extension must keep its source parser, README, and catalog `usage` example
in agreement. Add focused coverage under `tests/` when changing a configuration
contract; catalog metadata deliberately remains presentation-only and does not
ship to the device.

## Build

```bash
bash tools/build-extension.sh p4 extensions/hello-world/hello_world.cpp \
  build/extensions/hello-world@1.0.0-p4.elf
bash tools/build-extension.sh s3 extensions/hello-world/hello_world.cpp \
  build/extensions/hello-world@1.0.0-s3.elf
bash tools/build-extension.sh esp32 extensions/hello-world/hello_world.cpp \
  build/extensions/hello-world@1.0.0-esp32.elf
```

Release-ready packages require `EXTENSION_SIGNING_KEY` to point at the
first-party P-256 private-key PEM file:

```bash
EXTENSION_SIGNING_KEY="$HOME/.config/esp32-macropad/extension-signing-private.pem" \
  bash tools/build-extension.sh p4 extensions/hello-world/hello_world.cpp \
  build/extensions/hello-world@1.0.0-p4.elf
```

`tools/build-p4-extensions.sh` builds signed P4, S3, and ESP32 packages for
every Extension. Release builds publish all three targets to the GitHub Pages
catalog without filtering by package size. `tools/build-extension.sh` builds a
single package for the chosen target. Set `EXTENSION_SIGNING_KEY` to the
project's signing key to create an uploadable `.ext` package; without it the
command produces only an ELF. The Inkplate firmware build still uses the
`huge_app_ext` partition scheme, installed with
`./tools/install-custom-partitions.sh`, but does not support Extension uploads.
Back up stored data and flash the first firmware with this scheme over serial,
since it reduces filesystem space.

Each build creates a development ELF and its matching upload file, such as
`hello-world@1.0.0-p4.ext`, `hello-world@1.0.0-s3.ext`, or
`hello-world@1.0.0-esp32.ext`. Upload the package matching the device target;
boards with smaller slots reject packages that exceed their slot capacity.
Only generate a new P-256 key pair when establishing
a project key or rotating it:

```bash
bash tools/generate-extension-signing-key.sh "$HOME/.config/esp32-macropad/extension-signing-private.pem"
```

Protect the private key and never commit it. Copy its PEM content to the
repository Actions secret `EXTENSION_SIGNING_PRIVATE_KEY`. The release workflow
is triggered only by a `v*.*.*` tag, while pull request builds use an ephemeral
test key and never access this secret. The public key is compiled into
`native_extension_signature.cpp`; when rotating the key, replace that public key
and ship firmware before uploading extensions signed by the new private key.
Future firmware can add owner-approved third-party public keys using the same
package format and verification path.

The build scripts reject P4 ELF files containing relocations and reject Xtensa
ELF files containing relocations other than `R_XTENSA_RELATIVE`. Rebuild and
upload packages for each target after a firmware update that changes
`NATIVE_EXTENSION_ABI_VERSION`. This is the ABI major version: packages built
for a different major are intentionally unsupported. A descriptor can require
an ABI minor version no newer than the firmware's. A staged package is checked
again before installation, so an incompatible staged package does not replace
the current slot.

Xtensa executable internal RAM is limited. The loader only reserves the executable
code span in internal RAM, while extension constants and writable data use
PSRAM. A package whose executable code cannot fit in the largest available
internal executable block is skipped at boot.

The extension build links a tiny freestanding runtime that provides `memcpy`
and `memset`; it does not link the Arduino or C++ standard-library runtimes.
The builder selects the required target ABI; do not supply your own `-march`,
`-mabi`, target, or linker flags.
P4 uses the ESP32-P4 `ilp32f` floating-point ABI, matching firmware callbacks
that exchange `float` values.

Every package must export this fixed, pointer-free descriptor:

```cpp
extern "C" const NativeExtensionDescriptor native_extension_descriptor = {
  NATIVE_EXTENSION_DESCRIPTOR_MAGIC,
  NATIVE_EXTENSION_ABI_VERSION,
  NATIVE_EXTENSION_TARGET_ABI,
  "example-id",
  "1.0.0",
  "Example Extension",
  NATIVE_EXTENSION_TICK_INTERVAL_DEFAULT_MS,
  0, // Required ABI minor version
};
```

`tick_interval_ms` defines the default host-scheduled cadence for the optional
`tick` callback. It must be between 33 and 1000 ms. Use
`NATIVE_EXTENSION_TICK_INTERVAL_DEFAULT_MS` for ordinary widgets. A button's
External Widget configuration can override this default with
`extension_tick_interval_ms`, allowing the same package to run at an
appropriate cadence for each placement.

Canvas-based Extensions can use the button's `extension_upscale` setting (1 to
4, default 1). The host gives the Extension a root with dimensions divided by
the factor, rounded up, then scales direct child RGB565 canvases to fill the
button. A 2x setting uses approximately one-quarter the canvas memory; 4x uses
approximately one-sixteenth. Rendering becomes coarser, and non-canvas UI is
not scaled. The setting does not change the Extension ABI, so existing packages
can use it without rebuilding. If a host allocation fails during creation, the
button shows a memory-specific message instead of "Extension unavailable".

The loader requires the descriptor and verifies its ID, package version, ABI,
and target ABI against firmware. The upload filename is ignored. Package
semantic versioning is independent from the firmware ABI: use
`flight-radar@1.2.0-p4.elf`, `flight-radar@1.2.0-s3.elf`, or
`flight-radar@1.2.0-esp32.elf`, not an ABI-derived
version, when an ABI rebuild does not itself introduce a major package behavior
change.

## Lifecycle

Export these C functions from every Extension:

```cpp
extern "C" bool native_extension_create_instance(
    const NativeExtensionHostApi* host,
  void* extension_context,
    uint32_t instance_id,
    void* root,
    const char* config_json);

extern "C" void native_extension_destroy_instance(
    const NativeExtensionHostApi* host,
  void* extension_context,
    uint32_t instance_id);

  extern "C" void native_extension_shutdown(
    const NativeExtensionHostApi* host,
    void* extension_context);
```

`create_instance` runs on the LVGL task. `root` is an LVGL object confined to
the button. Create child LVGL objects under it. `destroy_instance` runs before
the host deletes the root and should release only resources owned by the
Extension.

The same Extension can have multiple instances. `instance_id` is stable for a
pad/button placement during its lifetime. The per-button configuration field is
passed as `config_json`; it is a text payload limited to 511 bytes.

`extension_context` is an opaque, loader-owned handle shared by every instance
of a package. Use `context_get_data` and `context_set_data` to associate one
host-allocated service state with the package. This is required for mutable
package state on flash-mapped P4 packages and gives both targets one consistent
place for shared state.

`shutdown` is required. It runs on the Arduino main loop after the
final widget is destroyed and every package worker has returned. Release
package-owned service state here, then clear it with
`host->core->context_set_data(extension_context, nullptr)`. It must not call
LVGL.

## Events

These optional exports receive button events:

```cpp
extern "C" NativeExtensionEventResult native_extension_on_tap(
    const NativeExtensionHostApi* host, void* extension_context, uint32_t instance_id);

extern "C" NativeExtensionEventResult native_extension_on_long_press(
    const NativeExtensionHostApi* host, void* extension_context, uint32_t instance_id);
```

Return `NATIVE_EXTENSION_HANDLED` to suppress the normal button action list, or
`NATIVE_EXTENSION_PASS_THROUGH` to allow it. The advanced sample demonstrates
both policies.

An Extension may also export
`native_extension_tick(host, extension_context, instance_id)`. The
firmware schedules it no more frequently than the descriptor's validated
`tick_interval_ms` value for an active Extension widget. Use it only for
lightweight periodic UI updates; do not perform blocking I/O.

`create_instance`, `destroy_instance`, event callbacks, and `tick` run on the
LVGL task. Only these callbacks may manipulate the LVGL objects supplied by the
host API. An Extension worker task may block and make network requests, but it
must never call an LVGL helper. Copy worker results into fixed state, then read
that state from `tick` to update the UI.

The current ABI permits one host-managed worker per package. When the final widget is
destroyed, firmware requests cancellation and wakes an interruptible worker
wait. Use `host->task->task_cancel_requested(extension_context)` in worker
loops and `host->task->task_wait_or_cancel(extension_context, timeout_ms)` for
delays. The main loop waits up to 20 seconds for return, accommodating the
current 15-second HTTP limit. A worker that misses the deadline is marked as an
error and remains mapped; firmware never force-deletes it or frees its state.
When a pad save immediately recreates the same extension widget, the widget
shows `Extension restarting` and retries automatically after the prior worker
has joined. Keep worker waits cancellation-aware so this transition is prompt.

## Host API

`NativeExtensionHostApi` is the current ABI surface. Extension packages cannot
directly import firmware symbols, so it provides grouped C-style service views:

* `host->core` — time, allocation, math, mutexes, logging, notifications, status
* `host->task` — extension worker creation
* `host->http` — bounded HTTP GET
* `host->ui` — opaque LVGL objects, labels, layout, styling, and events
* `host->canvas` — RGB565 canvas allocation, drawing, sprite blitting, and text
* `host->binding` — on-demand read-only binding-template resolution
* `host->button` — resolved colors and labels of the owning button

These grouped services are the complete extension API. The host and each
service table begin with their size (the host's size follows its major version).
Within an ABI major, new service members are appended, not reordered. Use
`NATIVE_EXTENSION_API_HAS(host->ui, NativeExtensionUiApi, member)` before
accessing an optional member, and set the descriptor's required minor version
when the package cannot operate without a newer service. Older packages can
run on newer firmware with the same major. The portal displays the descriptor
title, target ABI, and package runtime status.

### Interactive controls

`host->ui->button_create` creates a real LVGL button. Set its geometry, colors,
border, and text; `label_set_font_size` selects the default font at a supported
size, `label_set_font` also selects a font by name, and `label_set_wrap` sets a
centered, wrapped label width.
`button_set_press_feedback` enables or disables the pressed color inversion.
Use `display_disables_animations` to respect the firmware's display policy.
Call `tap_feedback` once for an activated control to play the configured
device tap cue; it is silent when audio is unavailable or feedback is disabled.
`interaction_changed` requests interaction-priority presentation after a visible
change where the display supports it; it does not guarantee a refresh deadline.

Use `event_add` with a `NativeExtensionUiEventBinding` to receive the supplied
user data, target, and event code directly, including `PRESS_LOST`. A null
handler indicates failure. The Extension owns the binding and must keep it
alive until the object is deleted or `event_remove` succeeds. Delete controls
or remove callbacks before freeing their bindings in `destroy_instance`.
Callbacks run on the LVGL task. Do not manipulate LVGL in `shutdown`.

### RGB565 Sprite Blitting

`host->canvas->canvas_blit_rgb565(canvas, x, y, pixels, source_width,
source_height, destination_width, destination_height)` copies a source RGB565
sprite into an exact destination rectangle with nearest-neighbor scaling. The
source buffer is caller-owned and must remain readable for the call. The host
clips the destination to the canvas, so callers can draw partially off-screen
sprites without manual clipping.

Use this for frequently redrawn pixel-art sprites. It avoids one canvas API call
per source pixel and is preferable to composing a sprite from many fill
rectangles in a tick callback.

### Binding Resolution

Call `host->binding->resolve(extension_context, instance_id, template, out,
out_size)` from `create`, event callbacks, or `tick` to resolve the current
value of any existing binding template. The resolver uses the widget instance's
own pad context, so `[pad:name]` works as well as `[ha:entity_id]`,
`[health:...]`, `[time:...]`, `[expr:...]`, `[timer:...]`, `[var:...]`, and
`[net:...]`.

Resolution is on demand, not a one-time substitution. Resolve in `tick` at an
extension-chosen cadence, cache the previous result, and update LVGL only when
it changes. The service must never be called from an extension worker; resolve
on the LVGL task and copy values into synchronized extension state when a
worker needs them. A true return means the call context was valid; normal
binding output such as `---` or `ERR:...` is still written to `out`.

The host's HTTP helper supports plain HTTP and HTTPS. HTTPS currently calls
`setInsecure()` and does not verify certificates. Use it only for trusted,
low-risk integrations until certificate validation is added.

The exposed LVGL surface matches the controls enabled by the firmware build.
When an Extension needs a feature not in these tables, add an append-only host
wrapper and advance the ABI minor version.

Canvas buffers are owned by the Extension and must use RGB565. Allocate them
with `host->core->alloc(host->canvas->canvas_buffer_size(width, height))`, then
release them with `host->core->free`. Use
`host->canvas->canvas_draw_text()` to rasterize a font directly into a canvas.
Empty font names and `default` inherit Device Typography; `@builtin` selects
bundled Montserrat. All other names select uploaded TTF assets, with Montserrat
fallback if unavailable. Former bundled names such as `bebas`, `doto`, and
`dseg7` now require an uploaded font with that name.

`canvas_fill_rect` fills an axis-aligned RGB rectangle efficiently and is the
preferred primitive for block-based animations. Use `canvas_set_pixel` only for
individual pixels and `canvas_draw_line` or `canvas_draw_circle` for vector
visuals.

`canvas_invalidate_rect` schedules only a clipped canvas region for LVGL redraw.
Use it after direct buffer writes when an Extension repaints selected dynamic
regions. `canvas_clear` still invalidates the full canvas for simple Extensions.
High-frame-rate Extensions should preserve static pixels in their buffer, repaint
only changed scene regions, and call `canvas_invalidate_rect` for the old and
new bounds of every moving object.

`canvas_measure_text(text, font_name, size)` returns the rendered advance width
in pixels. Use it with `canvas_draw_text()` when a layout must fit proportional
text into a defined region. The two functions resolve the same font and size:
TTFs use the requested pixel size; Montserrat uses the nearest compiled size.
Size zero uses the device's automatic sizing. Candidate measurements reuse the
bounded typography cache; Tiny TTF rasterizes glyphs only when drawn, while the
monochrome FreeType backend also rasterizes during measurement. Drawing uses
the glyph's resolved font, bitmap format, row stride, and baseline metrics,
clips to the canvas, and releases cached glyph data after use. The existing
TTF allocation-failure limitations still apply.

### Animation Performance Lessons

The following practices were established while validating animated Extension
canvases on the ESP32-P4:

* Design for the real button size and aspect ratio. An RGB565 canvas requires
  `width * height * 2` bytes, so a full canvas is not a free abstraction.
* Use `canvas_clear` for static or infrequent updates only. It repaints and
  invalidates the full canvas.
* Preserve static pixels for continuous motion. Repaint only the regions
  affected by the previous and new positions, then invalidate those bounds.
* Include both old and new bounds in damage tracking. Omitting the old bounds
  leaves stale pixels visible as motion trails.
* Match the descriptor tick interval to visible motion. Higher rates increase
  canvas work and display flushing even when no scene state changed.
* Cache binding results, button colors, and label text. Update labels and
  invalidate canvas regions only when their visible values change.
* Prefer a small number of large RGB forms and bounded fills over dense
  per-pixel drawing. `canvas_fill_rect` is the efficient primitive for
  axis-aligned color regions.
* Keep performance diagnostics opt-in. Timing, logging, and counters affect
  the workload being measured.

### Button Snapshot

`host->button->get(extension_context, instance_id, &snapshot)` returns a
read-only snapshot of the owning button's resolved appearance and visible label
text. It is available only from Extension lifecycle, event, and tick callbacks.

```cpp
NativeExtensionButtonSnapshot snapshot = {};
if (host->button->get(extension_context, instance_id, &snapshot)) {
  // snapshot.background_rgb
  // snapshot.foreground_rgb
  // snapshot.label_top / label_center / label_bottom
}
```

Use button background and foreground colors for Extension styling. The labels
are the current resolved display text, including bindings. Extension JSON should
remain limited to Extension-specific behavior rather than duplicate button
appearance or label configuration.

Extension-owned, pure C/C++ source dependencies may be compiled into a package
alongside its entry source, provided the final ELF has no relocations and fits a
slot. Do not link directly to firmware-owned platform libraries such as LVGL,
Wi-Fi, HTTPClient, ArduinoJson, or ESP-IDF services; use the host API instead.

Use the LVGL host API only from lifecycle and event callbacks. Do not retain
host function pointers or LVGL object pointers across firmware updates.
Extensions run as trusted native code: a bad pointer or blocking operation can
still crash the device.

## Tips

* Keep extensions small and use the small slots whenever possible.
* Do not use relocations, dynamic linking, exceptions, RTTI, or standard-library
  helpers that introduce unresolved runtime symbols.
* Treat string literals as read-only data. Use stack buffers for transient
  formatted text.
* Do not make extension-created objects clickable unless the Extension also
  deliberately handles LVGL input. The host button receives the normal tap and
  long-press dispatch.
* Use `host->log_info` while developing. The firmware logs instance creation and
  event disposition under the `Extensions` tag.

## Samples

`extensions/hello-world` is the minimum create/destroy implementation.
`extensions/advanced-sample` demonstrates lifecycle logging, a visible
handled-tap notification, pass-through long press, and on-demand
`[health:cpu]` resolution in `tick` to display live device CPU usage.
`extensions/nixie-clock` demonstrates palette-RLE RGB565 artwork embedded in
the package, per-instance PSRAM sprite decode buffers, a dark aspect-fit canvas
layout, and a timezone-aware `time` binding that supports either four or six
clock digits.
`extensions/brick-breaker-clock` demonstrates a self-playing canvas game with
embedded RGB565 arcade sprites, a timezone-aware `time` binding, and a
responsive time-brick layout that scales to the owning button.
`extensions/dial-mosaic-clock` demonstrates animated canvas dials, time bindings,
and stationary rendering on displays that disable animations.
`extensions/word-clock` demonstrates a responsive letter-matrix clock with
rounded, minute-dots, and accurate phrase modes, bundled font selection, and
button-color integration.
Phrase logging is disabled by default. Add the numeric option `"log_phrases":1`
to a widget's JSON configuration for phrase diagnostics. Host log records
include the package and widget instance IDs; worker records use instance 0.
`extensions/flight-radar` is a stateful example: it shares one fixed-buffer
ADSB.lol polling worker across active widgets, uses `config_json` for location
and range, and renders a radar canvas plus labels. `interval` is an optional
refresh period in seconds (1-3600, default 10). Its HTTPS requests are insecure
under the current ABI policy.
Radar failures report scan index, HTTP result, truncation, elapsed time, and
attempt count on the first failure and at most once per minute thereafter.
A successful refresh reports recovery when earlier attempts failed.

The radar worker supports up to four distinct scan configurations at once. A
widget attaches to a scan slot by its complete normalized configuration; widgets
with identical values share a snapshot, while different values receive separate
snapshots. Due scans are fetched sequentially by the one package worker. The
configuration must be valid JSON: use commas between every property, not
semicolon-delimited settings.

```json
{"lat":50.901389,"lon":4.484444,"range_km":25,"max_planes":20,"interval":5}
```

For example, a second widget can independently scan Brussels:

```json
{"lat":50.9014,"lon":4.4844,"range_km":15,"max_planes":20,"interval":2}
```