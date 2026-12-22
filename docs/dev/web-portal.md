---
title: Web Configuration Portal
description: Developer reference for the ESP32 Macropad web portal architecture, pages, and REST APIs
---

The ESP32 template includes a full-featured web portal for device configuration, monitoring, and firmware updates. The portal uses an async web server with captive portal support for initial setup.

## Local Device-Free Development

Use `tools/portal-dev-server.py` to iterate on portal UI without a connected
device or firmware build. It serves the production portal shell, CSS,
feature-selected JavaScript bundle, and rendered fragments from `src/app`, while
replacing device API requests with deterministic in-memory fixtures.

```bash
python3 tools/portal-dev-server.py --port 8765 --profile esp32-p4-lcd4b
```

Open the P4 pad editor:

```text
http://localhost:8765/?profile=esp32-p4-lcd4b&fragment=pad-editor
```

Its fixtures cover empty and populated pads, spanning buttons, action lists,
widgets, template inheritance, a dense grid, and input controls. Save, reload,
delete, defaults, icon uploads, pad-editor previews, and Show on Device run
against memory-backed APIs. Show on Device records the chosen screen without
rendering or executing actions on hardware.
The mock import preflight checks the pad request envelope and basic defaults
typography only. It does not run the firmware's complete validators.

The existing E-Paper Frame image workflow remains available at:

```text
http://localhost:8765/?profile=reterminal-e1003-frame&fragment=epaper-image
```

Changes to served HTML, CSS, and JavaScript are applied on the next browser
reload. Restart the server after changing `tools/portal-dev-server.py`. Mock
configuration writes remain in memory for the server process and never reach a
physical device. The server binds to localhost. Pad-editor previews keep raw
bindings abbreviated; they do not resolve or simulate values.

See the [script reference](scripts.md#toolsportal-dev-serverpy) for reset
commands, failure scenarios, and focused regression tests. Interactive profiles
share the pad fixtures but expose profile-specific action catalogs; the mock does
not replace hardware verification.

## Overview

The web portal provides:
- WiFi configuration via captive portal
- Real-time device health monitoring
- Over-the-air (OTA) firmware updates
- REST API for programmatic access
- Optional HTTP Basic Authentication (Full Mode only)
- Responsive web interface (desktop & mobile)

### Browser Request Concurrency

`portal_core.js` shares a two-transfer queue across the tab's `window.fetch`
callers. A slot remains occupied until the full response body downloads, not
just until headers arrive. The wrapper drains a response clone before returning
the original, unread native `Response`; network errors, body errors, and aborts
release the slot. Callers receive the response only after downloading completes.

This reduces overlapping transfers but does not guarantee DMA-memory headroom.
Native script, stylesheet, and image requests bypass the queue, as do other
tabs and clients. The limiter is not a device-wide admission control.
When enabled, live listening loads its gated script before the shared portal
bundle and captures the native fetch for its ongoing stream. The stream bypasses
the queue, and the feature limits capture to one listener.

### Microphone API

`HAS_AUDIO_INPUT` enables **Audio > Microphone**, the
`microphone_gain_db` and `microphone_reduce_rumble` configuration fields, and
the current runtime fields `current_microphone_gain_db` and
`current_microphone_reduce_rumble` in `GET /api/config`.
`PUT /api/component/microphone/settings` accepts a JSON object with either or
both settings, validates them, and applies them without writing NVS.
Gain accepts integer values or strict integer strings from -12 to +24;
rumble reduction must be a boolean. Request bodies are limited to 256 bytes,
assembled in PSRAM, and parsed with a bounded PSRAM allocator.
Runtime changes remain active after leaving the fragment; reboot restores the
saved defaults. `POST /api/config?no_reboot=1` persists explicitly supplied
microphone settings and applies them. Saving unrelated settings does not
replace the current microphone settings with their saved defaults.

`GET /api/component/microphone/levels` requires the
`X-Microphone-Test` header, renews a short meter lease, and returns a no-store
JSON object with `available`, `ota`, `in_use`, `fresh`, `sampled`, `rms`, `peak`,
`input_full_scale`, and `gain_clipped`. RMS and peak are unsigned post-processing
PCM amplitudes from 0 to 32768; they are valid only when `fresh` is true.
Clipping flags retain recent events. Microphone endpoints require portal
authentication and are unavailable in recovery mode.
Runtime updates are rejected during OTA.

The fragment presents one Test microphone switch. Its optional Hear microphone
checkbox controls streaming within that test; stopping the test stops both
polling and streaming. Live slider/checkbox adjustments update runtime settings;
Save settings persists them, and Revert to saved reapplies the saved settings.
Reset to factory values applies 0 dB and disables the low-cut filter without
persisting. The API field remains `microphone_reduce_rumble`.

`GET /api/component/microphone/stream` requires the `X-Microphone-Stream`
request header and is included when `HAS_MICROPHONE_STREAMING` is enabled. A single
listener receives an `application/octet-stream` response. The first
12 bytes contain `LM`, protocol version `1`, status (`1` streaming, `2` busy
or unable to start, `3` unavailable), a little-endian 32-bit sample rate, channel count, sample
width in bits, and two reserved bytes. The rest is interleaved little-endian
signed 16-bit PCM. The stream ends on disconnect, capture failure, or OTA.
Audio and HTTP Basic Auth are unencrypted on the device's HTTP portal.
The session allocates one second of native PCM, capture scratch, and the send
buffer in PSRAM. Its capture worker also uses a PSRAM stack; a failed PSRAM
allocation rejects the session rather than consuming internal RAM.

### Remote Logs

`HAS_REMOTE_LOG` defaults to `false`. Board overrides enable it for all
configured ESP32-P4 boards and ESP32-S3 boards with more than 5 MB flash.
Disabling it removes capture code, startup reset/firmware identity diagnostics,
retrieval routes, navigation, and Logs HTML/CSS/JavaScript from the firmware.
Disabled retrieval routes are absent rather than returning a disabled response.
Ordinary serial logging remains available. SDK coredump capture and reserved
coredump partition space are independent of this guard.

Enabled builds default to `REMOTE_LOG_BUFFER_RECORDS=256` and
`REMOTE_LOG_BOOT_RECORDS=128`. Both capacities must be positive and can be
overridden per board; they no longer select feature inclusion. Storage still
requires PSRAM. Crash injection additionally requires `DEBUG_CRASH_API_ENABLED`.
Capture starts at
`log_init()` and preserves up to the configured startup capacity until setup
finishes, separately from the rolling buffer. Boot capacity
overflow is reported; neither buffer survives reboot or deep sleep.

The logger stores complete 288-byte formatted records, with the existing
serial truncation and suppression behavior. Disconnected USB CDC does not
prevent capture and does not update serial repetition state. Hardware USB CDC
serial output uses a zero write timeout and skips a log line when its TX buffer
has insufficient space, including when a connected computer has no serial
reader. Portal capture still receives that line, subject to its normal capture
limits. UART and native USB CDC behavior is unchanged. Direct serial writes,
ROM/bootloader logs, and ISR logging are outside this feature.

One startup allocation reserves approximately 127 KiB of PSRAM for records,
a 32-record response snapshot, and a fixed JSON serialization arena. There
is no bulk-storage fallback to internal SRAM. Allocation failure leaves
capture unavailable, but a later explicit initialization call may retry; the
logging path does not allocate or retry automatically. Capture
uses a statically allocated, zero-timeout mutex with interrupts enabled;
contention and OTA cause capture drops rather than additional serial waits.
Readers copy metadata and at most 32 records under one zero-timeout capture
lock, never acquire the serial mutex, and network transmission owns an
immutable snapshot. Serial and HTTP transport retain their normal memory
and synchronization requirements.

Log responses use 6 KiB of the snapshot arena for JSON construction and 2 KiB
for a cached header or record segment. Each segment is serialized once for
length calculation and once for transmission, regardless of network chunk size.

`GET /api/logs?source=recent&after=123&limit=32&boot_id=456` requires Full Mode,
and follows the device's HTTP Basic Authentication setting through the standard
portal auth gate. With authentication disabled, credentials are not required;
with authentication enabled, valid credentials are required. AP mode returns
`403`; missing or invalid credentials return `401` when authentication is enabled. Responses use
`Cache-Control: no-store`. Use `source=boot` for retained startup records;
omit `after` to start at the oldest retained record. Limits must be positive
and are capped at 32. Cursors are unsigned 32-bit sequences, including zero.

Successful responses contain `available`, `boot_id`, `capacity`, `oldest`,
`newest`, `next`, `missed`, `dropped`, `reset`, `has_more`, `boot_complete`,
`boot_truncated`, and `records` containing `sequence` and `line`. Continue
with `after=next`, not `newest`. Supply the last `boot_id` so reboot resets
the cursor. Sequence comparisons use unsigned arithmetic; cursors more than
half the sequence space away are treated as reset. `missed` reports overwritten
records for this read; `dropped` is the cumulative capture-drop count.

Disabled or allocation-failure builds return `available:false` with a reason.
Only one log response may be active; overlapping reads return `429`, OTA
defers new reads with `503`, and invalid parameters return `400`. A response
owns the snapshot until destruction, including disconnect/error paths;
its source expires after ten seconds and is invalidated during OTA.
JSON serialization uses fixed PSRAM storage, not the shared allocator's
internal-heap fallback. Polling does not emit routine logs.

The Device **Logs** fragment presents one combined view. It drains `source=boot`
first, then requests `source=recent` with the last boot cursor to avoid duplicates.
It inserts inline history-gap markers for missed records or ambiguous cursor
resets, and restarts at boot history when `boot_id` changes. The next bounded
batch follows after 250 ms while boot/recent history remains, displaying
**Catching up**. Once caught up, it polls every
three seconds; errors also use this normal retry interval. It keeps one request
in flight, stops when hidden/inactive or paused, and retains at most 10,000
browser lines. Clear only removes browser history and retains the cursor.
Copy uses the shared `copyTextToClipboard()` helper, including its HTTP-compatible
textarea fallback; downloads contain the combined history and gap markers.

Status counters distinguish device buffer capacity (records), latest captured
record ID, browser history entries (including gap markers), records missed
before retrieval, and records dropped during capture. Browser history can exceed
the device buffer capacity; the latest record ID is a sequence, not a timestamp.

#### Retained Crash Diagnostics

Startup application logs include the reset reason (name and ESP-IDF enum value),
SDK version, and current firmware ELF SHA256. These are application-generated
diagnostics, not a replay of the ROM banner. A software reset alone does not
indicate a panic.

`GET /api/logs/crash` uses the same Full Mode and configured authentication policy
as `/api/logs`. It checks the SDK flash coredump for integrity and bounds before
returning `available`, `size`, and `partition_size`. ELF-format dumps may also
provide `panic_reason`, `task`, `pc` (hexadecimal address), and `elf_sha256` from
the crashed firmware. Valid dumps also return `current_reset_reason` (the
ESP-IDF enum for the current boot) and `current_elf_sha256`, separately from the
crashed firmware identity. Architecture-specific optional fields include:

* `architecture`: `riscv` or `xtensa`
* `exception_cause`: Numeric `MCAUSE` or `EXCCAUSE`
* `trap_value`: Hexadecimal RISC-V `MTVAL`, which is not always a memory address
* `fault_address`: Hexadecimal Xtensa `EXCVADDR`
* `registers`: SDK-saved register names mapped to hexadecimal strings

Firmware identity uses the legacy ELF-hash API on IDF 4 builds, including
Inkplate. `panic_reason` requires IDF 5.5 or newer; older SDKs can still return
the crashed task, firmware identity, exception details, and saved registers.

The portal decodes known exception causes and preserves numeric codes for
unknown causes. It labels `pc` as **Exception PC**, distinct from the faulting
address or trap value. RISC-V summaries expose `MEPC`, `RA`, `SP`, `MSTATUS`,
`MTVEC`, `MCAUSE`, `MTVAL`, and `A0` through `A7`. Xtensa summaries expose `PC`,
`EXCCAUSE`, `EXCVADDR`, `A0` through `A15`, and available `EPC` registers. These
are the SDK summary's subset, not the complete serial register dump. The portal
shows key values directly and the remaining saved registers in an expandable
section. It marks crash age unknown and displays current-boot diagnostics
separately. **Copy crash summary** uses the shared clipboard helper and includes
both firmware hashes, reset reason, exception details, and saved registers.

Unavailable responses contain `available:false` and a
`reason`: `disabled`, `no_partition`, `not_found`, or `invalid_dump`. OTA or an
unavailable summary workspace returns `503`.

The summary borrows the existing log snapshot's PSRAM arena temporarily. It
reserves 2 KiB for the SDK summary and 6 KiB for ArduinoJson, without an internal
SRAM workspace fallback. SDK parsing and the small HTTP response retain their
normal allocation requirements. Serialized summary output is bounded by a
2 KiB stack buffer. The arena lease lasts through JSON document destruction.
The portal loads the summary once per device boot or fragment initialization.
Transient errors retry with delays of 3, 6, 12, 24, then at most 30 seconds;
attempts share the log poll's 10-second timeout. Normal log polling continues
during backoff. A new boot resets backoff, and pause, hidden tabs, and navigation
cancel pending requests without disabling later refreshes. Summary strings are
rendered as text, never HTML.

`GET /api/logs/crash/download` returns the validated raw dump as
`application/octet-stream`, with an attachment filename of
`device-coredump.bin`, its content length, and `Cache-Control: no-store`.
It streams directly from the flash partition in reads capped at 1,024 bytes,
without loading the dump into RAM. Only one download may be active (`429` for
overlap); response destruction releases ownership. Downloads expire after
30 seconds and stop during OTA. Missing or disabled dumps return `404`; invalid
dumps return `409`. The browser pauses log polling during download and aborts
the request when hidden or when leaving the fragment. No API erases the dump.

The P4 Arduino SDK currently enables ELF coredumps to flash, with CRC checking,
a 1,792-byte dedicated stack, up to 64 tasks, and overwrite enabled. Its native
extension partition layout reserves 64 KiB for a coredump. These settings are
SDK/board-dependent; a partition alone does not enable capture. The partition
must fit the captured task stacks, which requires hardware validation.

A retained dump can survive successful boots and firmware updates that preserve
the partition. It is not necessarily from the immediately preceding boot, and
the next crash can overwrite it. Decode the downloaded raw file with Espressif's
`esp-coredump` tool and the exact matching firmware ELF, identified by the dump's
ELF SHA256. Ordinary PSRAM contents, including the remote log ring, are not
included. Power loss, early startup failure, or panic-handler failure can leave
no valid dump. Crash dumps may contain sensitive stack data; enable portal
authentication and treat downloads accordingly.
The local development server exposes the fragment and incremental API
shape at `/?fragment=logs`; fixtures are not hardware or security tests.
Focused coverage lives in `test_remote_log`, `test_remote_log_runtime`, and
`test_portal_logs`, alongside the existing logger regression tests.

### Camera Motion Sensing

Camera-enabled boards add a **Motion sensing** navigation item under the Camera
category. It is disabled by default, so it does not retain motion-analysis
buffers or request camera frames until enabled. The controls configure local
RAW10 analysis and optional motion-triggered actions:

* Enable or disable camera motion sensing
* Select whether to analyze every 1st through 4th captured frame
* Set Sensitivity from 1 to 10, where higher values detect smaller changes
* Set the motion-derived presence hold time from 10 to 600 seconds
* Configure up to three ordered actions that run when Camera Presence changes
  from off to on
* Keep the display awake while confirmed motion samples continue

Verify Camera Presence through the Sensor Data fragment. Sensing continues while the display sleeps,
pauses during OTA, and avoids RGB565 preview conversion and JPEG encoding when
it is the only camera client.

The Camera capture rate controls the shared RAW10 capture cadence. Motion
analysis consumes every configured Nth captured frame, while preview and MJPEG
conversion only run when their live consumers need a new output frame.

Camera presence is motion-derived rather than occupancy detection. A stationary
person does not refresh the hold time and presence turns off when the configured
period expires.

Motion actions run once per presence episode, not for every analyzed frame. The
available action catalog includes **Wake display**, which exits the Idle Screen
or wakes Display Sleep and then lets the normal screen saver timeout resume.

When **Keep display awake while motion is detected** is enabled, every confirmed
motion sample wakes the display and resets the inactivity timer. This is distinct
from the one-shot motion actions. After movement stops, the configured screen
saver timeout resumes; the presence hold time does not extend it.

Camera logs report motion state transitions, capture failures, first-frame
baseline initialization, and rejected global lighting changes. Per-frame
diagnostics are intentionally omitted to avoid overloading the ESP32-P4 USB CDC
serial path.

## Configuration Identifier Limits

`CONFIG_*_MAX_LEN` capacities in `pad_config.h` include the terminating NUL
byte. Action and widget type buffers are 16 bytes, so their identifiers must
fit in 15 bytes. Limits count UTF-8 bytes, not displayed characters.

Widget registration macros check the stringified prefix at compile time.
`DEFINE_AND_REGISTER_ACTION_TYPE` checks the actual persisted type literal,
not the C++ variable name. These checks also protect board-specific modules
when they are compiled, without changing runtime parsing or registry behavior.

`test_config_identifier_guards` compiles every widget macro variant with MCP
enabled and disabled, plus action registrations. It accepts 14- and 15-byte
names and requires the intended assertion for 16-byte names, including the
former `gamepad_joystick` identifier. Runtime host tests copy fitting names
through `WidgetConfig::type` and `ButtonAction::type` before registry lookup.

Other configuration strings retain their existing validation and truncation
behavior. This registration guard does not introduce a general oversized-input
rejection policy or increase any buffer capacity.

## Portal Modes

### Core Mode (AP with Captive Portal)

**When it runs:**
- WiFi credentials not configured
- Configuration reset
- WiFi connection failed
- An enabled Set access point action requests direct device access; this uses Full Mode
  rather than the restricted recovery wizard below.

**Access:**
- SSID: `ESP32-XXXXXX` (where XXXXXX is chip ID)
- IP: `http://192.168.4.1`
- Captive portal auto-redirects to configuration page

**Features:**
- One-page setup wizard (`setup` component, fragment `setup.fragment.html`) that handles WiFi SSID + password (required), friendly name, optional portal basic auth, and optional static IP. The wizard is the only Device-category nav item visible in recovery AP mode and is selected automatically via the `recovery_ap` + `primary.fragment` fields on `/api/portal/nav`.
- WiFi SSID and password setup
- Device name configuration
- Fixed IP settings (optional)

Boot-time provisioning, fallback, and Restart into AP retain this restricted
portal. The AP owner's purpose distinguishes recovery from an action-enabled
AP; the Wi-Fi transport alone does not determine portal navigation or login.
Device info reports `ap_active`; navigation's `ap_mode` remains a transport
indicator. Both expose `recovery_ap` for access policy and setup routing.

### Full Mode (WiFi Connected)

**When it runs:**
- Device successfully connected to WiFi network
- An interactive device explicitly enabled its AP through `ap_enable`

**Access:**
- Device IP address (displayed in serial monitor)
- mDNS hostname: `http://<device-name>.local`
- For an action-enabled AP, join its network and use `http://192.168.4.1`.
  It retains the existing AP password (empty permits an open AP) and the normal
  configured Basic Authentication policy.

**Features:**
- All Core Mode features
- Real-time health monitoring
- OTA firmware updates
- Device reboot

**Optional Authentication:**
- If HTTP Basic Auth is enabled in configuration, the portal UI pages and all REST API endpoints require credentials.
- Authentication is only enforced in Full Mode.

## Device Discovery

When connected to WiFi, devices can be discovered using multiple methods:

### WiFi Hostname (DHCP)

The device sets its WiFi hostname using `WiFi.setHostname()` before connecting. This hostname appears in:
- Router DHCP client lists
- Network scanning tools (Fing, WiFiMan, etc.)
- DHCP server logs

**Format:** Sanitized device name (e.g., "ESP32 1234" → `esp32-1234`)

### mDNS (Bonjour)

The device advertises itself via mDNS with enhanced service records:

**Access:** `http://<hostname>.local` (e.g., `http://esp32-1234.local`)

**Platforms:**
- ✅ macOS (native support)
- ✅ Linux (requires `avahi-daemon`)
- ✅ iOS/iPadOS (native support)
- ✅ Android (native support in modern versions)
- ⚠️ Windows (requires Bonjour service)

**Service TXT Records:**
- `version` - Firmware version
- `model` - Chip model (ESP32/ESP32-C3/etc)
- `mac` - Last 4 hex digits of MAC address
- `ty` - Device type ("iot-device")
- `mf` - Manufacturer ("ESP32-Tmpl")
- `features` - Capabilities ("wifi,http,api")
- `note` - Description ("WiFi Portal Device")
- `url` - Configuration URL ("http://hostname.local")

**Discovery Example:**
```bash
# macOS/Linux
avahi-browse -rt _http._tcp

# Output includes TXT records:
# esp32-1234._http._tcp
#   hostname = [esp32-1234.local]
#   txt = ["version=0.0.1" "model=ESP32-C3" "mac=1234" "ty=iot-device" 
#          "mf=ESP32-Tmpl" "features=wifi,http,api" "note=WiFi Portal Device" 
#          "url=http://esp32-1234.local"]
```

### Router Discovery

Most routers display connected devices with their hostnames:
- Check router web interface → DHCP clients
- Look for device name (e.g., "esp32-1234")
- Note the assigned IP address

### Network Scanning Apps

Recommended apps for finding devices:
- **Fing** (iOS/Android) - Shows hostname and MAC
- **WiFiMan** (iOS/Android) - Network scanner
- **Angry IP Scanner** (Desktop) - Fast network scanner
- **nmap** (Linux/macOS) - Command-line scanner

## User Interface

### Shell and Fragment Presentation

The portal serves one shell with category navigation and hash-selected fragments.
Legacy Home, Network, and Firmware URLs redirect into the shell. AP mode selects
the setup fragment and exposes only the Device category. Mobile navigation
collapses behind the header's navigation control.

Navigation categories start collapsed unless the URL selects a visible fragment.
Only one category can be expanded at a time; clicking it again collapses it
without changing the content. Fragment navigation, including browser back and
forward, reveals only the selected fragment's category.

Each fragment title contains a decorative Material Symbol with `aria-hidden="true"`.
Navigation category icons are mapped by category ID in `portalCategoryIcon()`;
the API's legacy emoji metadata remains unchanged. Child navigation links stay
text-only. The shell starts the shared `portalEnsureMaterialSymbols()` loader for
portal chrome. Button icons are rasterized to position-specific PNGs from
retained source artwork, independently of this portal font.

Material Symbols remain Google-hosted. Decorative icons are hidden until the
stylesheet and font load successfully. A failed request, missing font API, or
four-second timeout leaves text-only titles and navigation. Theme and reboot
buttons have visible text fallbacks. Font loading never blocks fragment startup.
There is no requirement for Internet access in AP mode.

Every fragment view has at least one content section. A single section may omit
a redundant heading; multiple sibling sections have descriptive headings.
Existing `.card` containers and `.portal-section` use shared theme-aware surfaces,
8px corners, and consistent spacing. Light mode uses neutral tinted sections with
white inputs; dark mode keeps distinct darker surfaces. `.portal-list-section`
uses flat repeated rows rather than nesting framed cards. Editors, charts, and
previews retain their functional layouts.

Shared typography follows the compact navigation: standard fragment text,
buttons, form controls, and custom dropdowns use `0.835rem`; section headings share the
navigation category's `0.88rem` size and semibold weight. Fragment titles use
`1.1rem`. Sections and card bodies use 14px padding, while tables inherit the
section background. The same text scale applies across viewport sizes.
Shared selectors consolidate navigation, section, and form presentation rules,
including dropdown input surfaces and focus states. Pad inspector controls reuse
these rules rather than maintaining a separate large-input style.

Action slots use `.action-list-slot` for their tinted background, accent border,
corners, and body spacing in every host, including Boot Actions and the pad/button
inspector. Indentation follows nesting rather than controlling the action colors.

### Header Identity and Badges

The header uses the configured device hostname as its title and updates the
browser title to match. Until device information loads, it shows the firmware's
device-class name. A device-class badge follows the firmware badge, then the
portal displays 7 real-time capability and status badges with optimized loading
states:

| Badge | Color | Placeholder | Example | Description |
|-------|-------|-------------|---------|-------------|
| Firmware | Purple | `Firmware v-.-.-` | `Firmware v0.0.1` | Firmware version |
| Device class | Blue | `Device` | `Macropad` | Firmware device class |
| Chip | Orange | `--- rev -` | `ESP32-C3 rev 4` | Chip model and revision |
| Cores | Green | `- Core` | `1 Core` / `2 Cores` | Number of CPU cores |
| Frequency | Yellow | `--- MHz` | `160 MHz` | CPU frequency |
| Flash | Cyan | `-- MB Flash` | `4 MB Flash` | Flash memory size |
| PSRAM | Teal | `No PSRAM` | `No PSRAM` / `2 MB PSRAM` | PSRAM status |
| Health | Orange (distinct) | `● CPU --` | `● CPU 45% ⋮` | Real-time CPU usage (click to expand) |

**Loading Optimization:**
- Badges show format placeholders on initial load (e.g., `--- MHz` instead of `Loading...`)
- Fixed widths prevent layout shift when data loads
- Minimal visual changes when actual data arrives

Navigation owns shell startup: it loads the header information and starts health
polling once. Header consumers share cached device information; concurrent health
consumers share one in-flight request, and subsequent polls request fresh data.
The portal retains its two-request fetch concurrency limit for device memory safety.

The pad editor requests pad data and button defaults together and waits for the
defaults before rendering the grid. Sound files, building blocks, and native
extensions load afterward. Sound and extension selectors remain disabled while
their catalogs load, preserving saved filenames and extension IDs when options
arrive. Building blocks show a loading state until their catalog is available.

The widget manifest, `src/app/widgets/manifest.json`, owns explicit firmware and
portal asset paths, firmware compile gates, selector labels, and order.
`gates` requires every listed flag; optional `any_gates` additionally requires
at least one listed flag. HID input widgets require display/touch and either
`HAS_USB_HID` or `HAS_BLE_HID`.
`{{WIDGET_OPTIONS}}` and `{{WIDGET_EDITORS}}` in `pad-editor.fragment.html`
expand through `tools/_render_html_template.py`. The firmware asset pipeline and
local mock server use the same manifest loader and renderer. Keep manifest order
stable because workspace disclosure restoration follows DOM order. Gamepad
Button's partial retains the host for generated controls; capability checks and
runtime handlers remain in JavaScript. Restart the mock server after changing
Python tools, then reload the browser; manifest or partial edits need only reload.

Mousepad, Scrollpad, Gamepad Joystick, Gamepad Button, Camera Preview, and
Extension retain one native `editor-group` disclosure each in Content. Mousepad
uses Pointer, Scrolling, and Buttons & navigation headings inside its frame.
Scrollpad pairs Axis/Sensitivity; Joystick pairs Stick/Center mode and axis
inversion; Extension keeps selection/configuration full width and pairs Tick
interval/Upscale. Gamepad Button's inspector-scoped grid styles the existing
held-control builder, including its conditional selector, without changing the
ordinary Gamepad action editor. Camera Preview retains its separate Image scale
control. All controls stay inside their section bodies, and Back button size
remains visible when Back is off to preserve existing validation. Input navigation
remains in Layout; input-widget action suppression is declared by each owner.
Extension declares that it replaces shared labels, icons, and images.

Widget editors register explicitly through
`portal_widget_editor.js`. Their `portal_widget_*.js` modules precede the dialog
through the bundle's `@widgets` marker; markup remains in the existing partials. Mousepad,
Scrollpad, and Gamepad Joystick share the input-family owner module.

Artwork-bearing widgets declare `icons.size` and `icons.renderKey` on their
registered editor. The shared `padButtonIconUses()` enumerates positional widget
icon fields and icon-bearing array rows, including inactive mappings and
unsupported configuration retained during import/export. `padPreparePageSave()`
owns source retention, template/dependent geometry, artifact comparisons and
uploads; sizing hooks receive the shared widget-region bounds. State icon uses
an array of `{values, icon}` rows rather than fixed option fields. All its editor
assets and selector markup follow `HAS_DISPLAY && HAS_STATE_ICON_WIDGET`.

To add a widget:

1. Create its firmware implementation and local `REGISTER_WIDGET_*` registration.
2. Create its editor JS with `padRegisterWidgetEditor()` and an HTML partial;
   add owned CSS only when needed. Keep specialized behavior with the owner.
3. Add one manifest entry, using the same type as both local registrations:

```json
{
  "type": "example",
  "source": "widgets/example_widget.cpp",
  "gates": ["HAS_DISPLAY"],
  "portal": {
    "label": "Example",
    "html": "_widget_example.html",
    "js": "portal_widget_example.js"
  }
}
```

`source` is relative to `src/app`; portal paths are relative to `src/app/web`.
`portal.css` is optional, and firmware-only widgets omit `portal` entirely.
Use optional `portal.gates` for compile-time removal of an editor's JavaScript,
CSS, selector option, and HTML controls. These gates must also appear in the
widget's firmware `gates`. Face declares `"gates": ["HAS_FACE_WIDGET"]` inside
its `portal` object so disabling the feature removes both native and portal code.
The `face` widget uses `HAS_FACE_WIDGET`, enabled by default on interactive
e-paper displays and non-e-paper displays with animations enabled. Interactive
e-paper profiles retain `DISPLAY_DISABLE_ANIMATIONS` for other UI elements; Face
alone permits motion and emotion interpolation, with a 1000 ms closed-eye hold.
Existing binding polling and presentation still determine visible frame cadence;
there is no presentation-aware scheduler or guarantee that every pose is shown.
Its owner editor exposes style (`robot` or
`doodle`), emotion, and liveliness (`still`, `calm`, `normal`, or `lively`).
`still` disables autonomous blinking and gaze movement while preserving emotion
transitions. Its gaze stays centered, and a settled face causes no animation redraws.
`widget_data_binding` supplies an emotion name or a binding returning `content`,
`relaxed`, `happy`, `worried`, `angry`, `sad`, `surprised`, or `sleepy`.
It uses the shared widget resolution/update path, including HA dependency
discovery and pad bindings. Empty or unrecognized results transition to `content`
and log once until a recognized value returns. Standard explicit pipe fallbacks
remain available. Repeated targets do not restart transitions. Without a source,
`widget_face_emotion` supplies a fixed emotion, default `content`; the editor
loads this form and saves it through `widget_data_binding`.
Style defaults to `robot`, liveliness to `normal`. The selector is available only
when the compiled widget catalog includes `face`.

Features inherit the button's `fg_color`; negative space inherits its `bg_color`.
Top and bottom labels retain their space; the face replaces the icon and center
label. Rendering uses procedural shapes without a per-button framebuffer.
Gaze and blinking invalidate only the old/new eye regions; emotion transitions
also invalidate changed eyebrows and mouth regions. Dirty bounds include mask
extents and antialiasing margins, leaving surrounding empty space untouched.
Idle animation stops while hidden, and an explicitly enabled face renders statically
when `DISPLAY_DISABLE_ANIMATIONS` is set on a non-e-paper display.
See the [Face user guide](../user/widgets/README.md#face)
for configuration and a numeric-to-emotion example.

Shared assets are included once, at their first manifest position. Put dependencies
before consumers. Both bundles expand `@widgets` in their `HAS_DISPLAY` chunk.
Portal predicates inherit the widget's native `gates` and `any_gates`, including
touch, HID, camera, extension, and device-class requirements. A narrower portal
gate list requires a nonempty `portal.gate_exception` explaining intentional
cross-board authoring. Shared assets must declare identical predicates in every
owner. JavaScript, CSS, selector options, and editor HTML use the same compiler
selection. Each bundle produces one combined gzip stream for the current build,
without enumerating variants. The device-free server selects widgets using its
mock profile capabilities; direct template rendering includes all editors unless
flags or exact widget types are supplied.
The selector ID is `pad-edit-<type>-widget-option`, not an owner descriptor field.
Do not edit bundle lists, template mappings, selector markup, or generic
orchestration to add a widget.

`build.sh` generates ignored `src/app/widget_modules.h` before compilation;
`widgets.cpp` consumes its guarded includes. Host CMake generates the same include
in its binary directory, without requiring a prior firmware build. Run
`python3 tools/widget_manifest.py --firmware <output-path>` for direct compilation
workflows outside `build.sh`. Invalid types, duplicate entries, missing files,
and unknown gates fail generation. Compiled symbol checks verify C++ registration
prefixes; asset generation executes JS owners to verify exact manifest parity.
Waveform's owned portal editor is included through the manifest and available
only when the device's `widget_catalog` contains `waveform`. Its firmware
implementation remains gated by `HAS_DISPLAY` and `IS_SHUTTER_TESTER`. Portal
owners without explicit portal gates inherit their complete native predicates;
runtime availability alone is not a JavaScript size gate. No persisted JSON, firmware interaction, or
native ABI changes are part of this wiring.

Shared layout and ordinary field helpers stay shared. Use `.widget-row` for
two-column controls and `.widget-caption-row` for a flexible caption plus a
compact color picker. Specialized source, history, pattern, and held-control
styling stays widget-owned. Gauge needs no separate stylesheet. Do not add
widget-name branches to orchestration or introduce filename auto-discovery.

Each registration declares its persisted type, section roles, fields, and
action policy. Fields identify an input, flat JSON key, default, and conversion
kind. Shared mechanics reuse native numeric bounds and existing binding, color,
and label helpers. Gauge and Bar Chart own their repeated sources, palette
defaults, track hosts, and icon-export scales. Owners declare pattern and preview
contributions where needed. Specialized `init` and `load` callbacks are used
only where needed: Gamepad Button generates and loads its existing held-control
editor. Its action policy builds the first tap action with operation `down`,
hides ordinary tap/long-press lists, and keeps the held-control section in
Content. The firmware still owns release behavior.

Toggle switch owns its state field, matching values, static palette, read-only,
and switch width. It relabels `actions[]` and `lp_actions[]` as
Turn-on and Turn-off actions without changing either action list's payload.
Its State source uses the shared binding header, builder shortcut, and reference
action. It uses the same catalog symbol and label rendering as other widgets;
the pad editor does not simulate a switch. The width field
retains `widget_toggle_width_pct`, expressing a percentage of the assigned widget
region width with a default of 50%, capped by available height.

The shared cell renderer shows button styling and labels, with a subdued
Material Symbol representing widget content in a separate region from the
labels and configured icon. Centered Rocker and Numeric Rocker previews instead
show directional markers around the shared content group. The marker positions
are approximate and do not simulate device tap-zone dimensions. Other symbols
come from catalog metadata, including axis variants and the unknown-widget
fallback. A fit warning uses
estimated font metrics and button dimensions rather than simulating LVGL.
There are no per-widget drawing hooks,
sample values, binding resolution requests, or action dispatch in grid rendering.
Bindings are abbreviated for display, with their full text retained in tooltips
and accessible descriptions. Valid edits update the grid immediately; invalid
input leaves the last valid layout in place. The `test_portal_pad_preview`
regression covers ordinary and template buttons.

`PAD_CELL_PREVIEW_PROPERTIES` lives beside the cell renderer and declares the
model properties it consumes. Preview comparisons also include the computed
widget catalog metadata. Centered rocker markers also depend on axis and step
fields. Keep this dependency declaration synchronized when
changing the renderer. Valid edits compare the previous and new button models:
nonvisual changes leave the preview untouched, visual changes update only that
button, and geometry changes rebuild the grid. Creating a unit-size button in
an empty position replaces only that position's preview; new spanning buttons
and positions without an empty preview use the full layout renderer. Targeted updates
retain the existing icon element when its artwork and foreground color match.
Selection changes update styling and the inspector without rebuilding the grid.
Pad background changes update the existing grid background in place.

Pad Appearance includes an optional static `bg_image_path`, selected from the
local image library. The editor uses the device's active coordinate dimensions
for its size hint and previews the file through authenticated
`GET /api/files/images/file?path=...`, with centered CSS `cover`. Pad copy/paste and
exports preserve the path; image file contents remain separate.
Firmware uses one shared local-loader slot, keyed by path, active dimensions,
and library-content generation. Pad switches detach the LVGL image before
releasing its buffer; matching destinations reuse ready or pending loads.
Non-pad navigation releases the slot. Slideshow cursor changes do not
invalidate static backgrounds.

The image-library list is cached for the mounted editor, with concurrent loads
sharing one request. Explicit Refresh bypasses settled cached data; failures
remain retryable, and disposal clears the cache. The combined Binding editor
owns device tests through `POST /api/pad/resolve`; neither the button
inspector nor named binding rows resolve values automatically. Local validation
continues while typing. Complete value/known-attribute selections and committed
formatting/fallback changes schedule a test after a short settling delay,
except guided HA selections with cached details. Those use `bindingSourceSample()`
locally and label the result **Lookup sample**, without subscribing or resolving.
Explicit refresh still tests against live data. A new lookup sample cancels an
obsolete in-flight test; generation checks reject its late response.
Only the latest eligible draft is queued behind an in-flight request; typing
invalidates queued work. Unchanged tested drafts are not retested automatically,
including failed tests. The refresh icon explicitly retests the current draft.
Tests reject stale draft/context responses and never retry automatically.
Applying changes the originating field only. Source selection shares the Button
Builder's provider picker without opening another modal. Unsupported guided syntax
remains intact in complete-field syntax editing. One shared draft parser gates the return to
guided editing; switching modes preserves exact draft text until another edit.
Inline error slots reserve space near controls and associate errors through
`aria-describedby` and `aria-invalid`.

Fresh numeric selections use `bindingSourceSelection()` defaults; automatic
formatting follows value changes until the user edits it. The compact value list
uses explicit buttons with samples rather than native browser autocomplete.
It opens by default, uses two columns on desktop and one on mobile, and shares
the surrounding pane's scrolling. The custom-path input stays collapsed unless
the selected path is absent from the list.
HA path changes use the provider's `selectField()` to recalculate value type and
format modes. Climate temperature attributes use `attributes.temperature_unit`;
unrelated attributes do not inherit the entity's unit.
Source changes retain supported edited formatting and fallback options. Units survive
only for the same value or compatible known source units; resets are explained.
Reopening an HA binding uses the existing provider details lookup to restore its
name and attribute suggestions, never `/api/pad/resolve`. The dialog caches those
details, cancels obsolete lookups, rejects late responses, and offers an explicit
retry on failure. Metadata arrival does not replace in-progress field edits.
Other providers are not probed automatically when reopening a binding.

The workspace owns raw drafts, dirty tracking, tab/error presentation, and
fragment disposal. A successful save reloads canonical configuration while
restoring the selected button's tab, disclosure states, and inspector scroll
position, without replaying pre-save field values.

Long-running portal actions can use `portalOperation.run({ title }, async operation => { ... })`
from `portal_core.js`. Its native modal dialog reuses the reboot panel styles,
blocks background interaction and fragment navigation immediately, and appears
after 200 ms to avoid flashing on fast operations. `operation.stage(message)`
shows indeterminate progress; `operation.stage(message, completed, total)` shows
real item counts. Use `await operation.yield()` between CPU-heavy preparation
items so the browser can render updates. The controller guards browser unload,
keeps keyboard focus in the dialog, and restores focus and busy state on exit.
Thrown errors remain visible until Close; writes are not automatically retried.
Pad saving reports artwork preparation, source and button-image uploads,
configuration persistence, and editor refresh. Success is announced only after
refresh and inspector restoration; failures after persistence identify that the
pad was saved. The reboot overlay retains its separate reconnection lifecycle.

An owner's `init(onSettled)` may notify the host when its
asynchronous state changes. Extension uses this callback after catalog success
or failure, retaining its stale-mount guards. It does not inspect workspace
selection, errors, or dirty revisions; the host decides whether to revalidate
the selected editor without marking another edit.
Disclosure policy stays widget-owned. Mark essential groups `open` in their
HTML; other groups initially open only for non-default settings. Shared code
associates registered field descriptors with their containing groups using the
declared input IDs, rather than scanning arbitrary controls or duplicating
field-key lists. Owners declare `disclosureSettings` for custom or moved controls:
each entry provides `group` (the group ID), `key`, `kind`, and `default` using the
same comparison contract as ordinary fields. These descriptors affect disclosure
only, not loading, validation, or serialization. Bar Chart declares its patterns
and moved track settings; Gauge declares its shared track outline; Sparkline
declares history and sampling settings. Keep those keys and defaults in owners,
never in widget-specific branches in shared code.
On load, shared code opens a group if a relevant value is nonempty and differs
from its field default, including dynamic firmware defaults.
Numeric defaults compare numerically and literal color case is ignored. Explicit
default values do not open a group; zero or false still count when they differ
from the default. Essential groups and ancestors of open groups start open.
Draft and post-save disclosure
restoration override these initial choices; refresh never reapplies the rule.
Gauge, Bar Chart, and Sparkline source color fields declare optional `preview(resolved)`
callbacks. Shared loading and local field changes invoke these callbacks;
owners choose the source group and use `padWidgetSetGroupColor()` to set
`--pad-source-color`. Literal edits update immediately. Binding colors use
the source's firmware palette default rather than requesting live values.
Bar Chart uses its base color, not its pattern color.
The accent remains visible when collapsed and does not change disclosure state.
Gauge does not hide dependent fields or
reset settings when a feature is off. Only the selected supported editor builds
and validates its fields, including collapsed groups and inactive tabs.
Invalid explicit numbers block saving rather than being clamped; optional
blanks may use defaults. Saving reveals and focuses the invalid field without
enabling its feature. Registry-held DOM references are cleared on disposal.
Capability-unavailable Gamepad Button settings are omitted on save, not deleted
from configuration on load. The flat firmware JSON contract is unchanged.

Action builders report validation failures through an error with `fieldIds`;
the Screen action does not inspect pad workspace state or present error messages.
The pad workspace owns its tab/group/focus handling. Non-pad action hosts catch
build failures inside their save boundary and call `actionEditorHandleError()`
to open containing groups, mark and focus the field, and show the message before
any write. Unstructured network errors retain each host's existing handling.

This interface is a limited ownership contract, not a general widget framework.
Widgets using existing capabilities need owned implementations/assets, local
registrations, and one manifest entry. Shared firmware still has widget-specific
layout, event, and swipe routing in `pad_tile_builder.cpp`, `pad_screen_events.cpp`,
and `widget_registry.h`; new runtime capabilities need separate design review.
Portal ownership does not imply firmware interaction independence or complete
MCP field discovery. Waveform's firmware registration currently lacks detailed
`describeSchema` metadata.

Keep one current editor contract, without legacy aliases, dual readers/writers,
or migration machinery. Flat keys and persisted type strings remain unchanged,
but existing device configurations are not guaranteed to round-trip and may need
manual reconfiguration. Save the supported editor's configuration; unavailable
widget settings may be omitted on edit, not proactively deleted on load.

Rocker owns directional action labels. Numeric Rocker declares its adjustment
section in Actions, provides signed `[event:step]` to dynamic arguments, and
serializes tap plus optional adjustment, without long-press actions. Input editors declare their
action suppression and navigation policy. List labels its tap actions Select;
Camera Preview owns its capability gate and image scale.

`padRefreshWidgetEditor()` delegates only to the selected owner's optional
`refresh()` callback. Chart groups remain manually collapsible; configured-value
disclosure runs only on load, not while typing. Turning off a feature retains
editable styling, including validation. Shared track-node movement follows the
owner's declared host in `padFillRefreshVisibility()`.

Sparkline owns duration conversion, derived sampling, history validation, and
warnings in `portal_widget_sparkline.js`. Time range accepts 10 seconds through
30 days and converts to whole seconds. Requested intervals must be at least
100 ms; the owner derives 2..1024 points and displays the actual interval without
correcting the inputs. Blank bounds remain automatic and blank label colors
follow the line. A nonempty history entity enables backfill and requires that
line's live binding; clearing it omits the entity/statistic on save. No separate
enable checkbox or persisted boolean exists. Unsupported history settings are
hidden and omitted from edited serialization, not deleted on load.

HA backfill uses a single worker and the stream's wall-clock bucket grid.
The shared Sampling setting `widget_sparkline_raw_hours` applies to all lines
and accepts whole hours from 0 to 720. Zero or omission requests the full
chart window; a positive value caps the raw request to the recent suffix.
The cap participates in stream identity so edits trigger fresh hydration.
Recorder's initial state's original timestamp is bounded to the requested
suffix before sampling; it cannot extend raw coverage into the statistics prefix.
Raw state changes hold until their next change; explicit unavailable states
clear that carry-forward. Older statistical means cover only their returned
five-minute or hourly periods, without interpolation across missing periods
or indefinite carry-forward. The statistics request starts at the source period
overlapping the first output bucket and ends at the raw prefix boundary.
Only wholly older output buckets receive statistics, so raw gaps win at the join.
The bounded statistics workspace accepts up to 722 periods for a 30-day window,
with a 128 KiB PSRAM-only JSON allocation budget.

A transiently failed required source leaves hydration incomplete, even if the
other source succeeds or returns empty. Usable partial data is delivered while
the existing backoff and three-attempt stream budget bound retries.
The registry tracks trailing live slots separately from the occupied ring count:
backfilled slots and their gaps can be repaired on retry, even when the ring is
full, but live samples collected during a fetch remain authoritative. A later
successful empty or unavailable response can clear old backfill rather than
leaving stale finite values at the beginning of the chart.
History-only rings advance with unknown slots until live sampling starts.
OTA/config cancellation releases the attempt as before; successful empty results
and permanent failures do not start continuous polling.

Extension owns its mounted asynchronous catalog in `portal_widget_extension.js`.
Loading and failure block an edited Extension draft, but not untouched buttons
or unrelated edits. A successful catalog offers only installed, enabled packages;
missing IDs have no synthetic option. Pending selections survive until success,
and late responses cannot overwrite newer configuration or a disposed mount.
The workspace revalidates errored drafts on reopening after dependencies settle
without marking another edit. Configuration is trimmed opaque text, limited to
511 characters by the portal. Blank tick interval omits the override; explicit
values must be whole milliseconds from 33 through 1000. `dispose()` clears owner
state before remounting. Prefer this explicit owner code over descriptor workflows.

Device information reads friendly pad names from the immutable RAM config cache,
not from pad files. Names retain their full stored length. Successful saves and
renames replace the cached config before the generation counter advances; deletes
remove it, and boot loading and cache rebuilds populate it. Imports and MCP saves
use the same persistence paths. The browser refreshes its device-info cache after
pad saves and imports, so no separate name-cache expiration is needed.

### Fragment Layout Convention

Every fragment begins with a `section-header` containing its title and a short
description. A single-purpose fragment uses one card. Fragments with independent
settings groups use a titled card for each group; action buttons remain in a
shared `save-bar` after the relevant group. Dynamic UI such as extension slots
uses the shared theme-aware component classes rather than inline colors, borders,
or spacing.

**Health Badge Features:**
- Green breathing dot (pulses on updates every 10 seconds)
- Current CPU usage percentage
- Click badge or `⋮` icon to expand full health overlay
- Orange background for visibility against blue header

### Health Monitoring

Real-time device health monitoring integrated as a header badge with expandable overlay:

**Header Badge (Always Visible):**
- Green breathing dot (pulses on updates)
- Current CPU usage percentage
- Orange background for visibility
- Click to expand full health overlay
- Poll interval is configurable by firmware (see `GET /api/info`)

**Expanded Overlay:**
- Appears top-right when badge clicked
- **Uptime**: Device runtime
- **Reset Reason**: Why device last restarted
- **CPU Usage**: Percentage based on IDLE task (nullable when runtime stats unavailable)
- **CPU Cores**: Current Core 0 and Core 1 usage when per-core runtime stats are available
- **Core Temp**: Internal temperature sensor (ESP32-C3/S2/S3/C2/C6/H2)
- **Internal Heap**: Free/min/largest block + fragmentation. On MIPI-DSI boards, the largest-block value is sampled at most every 30 seconds.
- **PSRAM**: Free/minimum values (when present). MIPI-DSI boards intentionally omit the largest-block measurement because a PSRAM heap walk can interrupt framebuffer scan-out.
- **Flash Usage**: Used firmware space
- **Filesystem**: FFat presence/mounted/usage (nullable when no partition present)
- Display update FPS when a display is present; detailed timings are API-only
- **RSSI / IP Address**: Network signal and IP (when connected)
- Click `✕` to close
- Same polling cadence as configured by firmware

**Sparklines (Optional):**
- If the firmware exposes device-side history, the portal fetches it from `GET /api/health/history` (only while the overlay is expanded).
- If device-side history is unavailable, the overlay shows point-in-time metrics only (no sparklines).

### Primary Category (Board Variants)

Board-specific firmware variants can promote a custom nav category to first position in the sidebar. This gives feature-specific content (e.g., a darkroom timer or coffee scale UI) top-level prominence instead of burying it inside a generic category like Actions or Sensors.

**How it works:**

1. Define four `PORTAL_PRIMARY_*` flags in the board's `board_overrides.h`:

   ```c
   #define PORTAL_PRIMARY_FRAGMENT "darkroom"       // Startup fragment ID
   #define PORTAL_PRIMARY_CATEGORY "darkroom"       // Custom category ID
   #define PORTAL_PRIMARY_LABEL    "Darkroom"       // Sidebar display name
   #define PORTAL_PRIMARY_ICON     "\xf0\x9f\x94\xb4"  // UTF-8 emoji (🔴)
   ```

2. Set each component's `.category` to match `PORTAL_PRIMARY_CATEGORY` (e.g., `"darkroom"`).

**Behavior when configured:**

- `GET /api/portal/nav` includes a `primary` object and injects the custom category as the first entry in `categories[]`.
- The SPA navigates to `#<primary_fragment>` on startup instead of `#welcome`.
- The welcome page renders a hero card linking to the primary fragment.
- The primary category section is expanded by default in the nav sidebar.

**Validation rules:**

- `PORTAL_PRIMARY_CATEGORY` must not collide with any hardcoded category ID (`device`, `display`, `camera`, `pads`, `actions`, `connectivity`, `audio`, `sensors`, `firmware`). If it does, the primary configuration is ignored.
- `PORTAL_PRIMARY_FRAGMENT` must resolve to an item inside `PORTAL_PRIMARY_CATEGORY`. If it doesn't, the entire primary configuration is ignored.
- In AP mode, the primary category and `primary` object are suppressed entirely.

### Component Categories

For a normal portal component, use one of the category IDs emitted by
`kNavCategories` in `web_portal_component_api.cpp`: `device`, `display`,
`camera`, `pads`, `actions`, `connectivity`, `audio`, `sensors`, or `firmware`.

The component registry accepts any category string, but `/api/portal/nav` emits
only those fixed categories. A component assigned to an unknown category
registers successfully yet is silently absent from portal navigation. Use a
different category only for a board-specific `PORTAL_PRIMARY_CATEGORY` and set
every component in that custom section to the same category ID.

**When not configured (default):** all four flags default to `""` and the portal behaves exactly as before — no hero card, `#welcome` on startup, no extra nav category.

**Startup routing fallback chain:** URL hash (if present and item exists in nav) → primary fragment → `#welcome` → first visible item.

### Configuration Pages

#### Home Page (`/` or `/home.html`)

**Available In:** Full Mode only (redirects to Network page in AP mode)

**Sections:**
- **⚡ Operating Mode**: Mode selection, duty-cycle wake interval, Wi-Fi backoff cap, and the recovery-portal auto-sleep.
  `operating_mode` accepts `offline` on interactive firmware; Always-On remains
  the default. Offline skips early Wi-Fi initialization and connection/fallback
  routing but preserves normal runtime and supported BLE. Empty SSID is valid
  for saved Offline configuration. Image-frame firmware retains its specialized
  mode ownership and rejects Offline. Saving the mode requires reboot; manual
  network commands never rewrite it.
- **Power Savings** (`HAS_AUTO_SHUTDOWN`): Battery-only inactivity shutdown with one timeout field. Its fragment and standalone script are excluded from disabled builds. The enabled shell loads the script globally so deliberate interaction in any portal section counts without adding another combined-bundle variant flag.
- **BLE Advertising**: Sensor burst count and advertising interval
  selection (only shown in Duty-Cycle BLE mode when firmware enables BLE).
  Defaults are three repeats and 100 ms. Shared transmit power lives under
  Connectivity > Bluetooth. Normal BLE wakes skip early Wi-Fi initialization;
  config/recovery modes retain it.
- **Sensor & Display settings**: Thresholds, brightness, on-demand screen preview,
  and screen saver configuration. Interactive display builds expose screen
  rotation as a separate Rotation component under Display; changes take effect
  after reboot.
  - Boards with `HAS_LVGL_EPAPER` additionally expose persisted e-paper presentation settings: boot-only panel mode, shared passive binding and minimum presentation intervals, optional clock refreshes at minute boundaries, and the scheduled full-refresh threshold. A zero threshold disables scheduled full refreshes and can cause ghosting.
  - `epaper_supported_render_modes` is a read-only array in `GET /api/config`.
    The portal disables unavailable modes; CrowPanel 4.2 supports only `bw`.

  - All `HAS_DISPLAY` boards expose the standard `button_nav` action in shared
    action editors with Previous, Next, Tap, and Tap & Hold commands, including
    confirmation-dialog navigation. No physical buttons or e-paper panel are
    required. Screen selection uses screen actions on a custom pad.

**Layout:** Sections use 2-column grids on desktop (≥768px), stacked on mobile

**Purpose:** Device-level settings (operating mode, sensors, display)

#### Pads Page (`/pads.html`)

**Available In:** Full Mode only (redirects to Network page in AP mode)

**Sections:**
- **🎛️ Pad Editor** (only shown when firmware has display): Visual grid editor for pad pages
  - Pad selection and naming: Left rail for up to 16 pads with optional custom names (max 31 chars). Labels retain the `Pad X: Name` format whether selected or not; no legacy selection dropdown is needed.
  - **Grid preview**: Configuration overview with consistent widget type markers for local and inherited buttons. Unlabeled widgets show larger symbols and names when space allows; directional symbols follow widget axis settings. Click a button to open its editor
  - **Main and Overlay layers**: The segmented selector edits one layer through the shared grid and inspector. Overlay previews Main dimmed, permits matching coordinates, and keeps selections, drafts, and validation errors layer-qualified. Shared pad settings are read-only in Overlay. Both layers share the grid and the device-reported `max_pad_buttons` limit.
  - Button inspector: Content, Actions, and Appearance tabs retain the complete label, widget, icon, image, confirmation, and appearance forms. Actions and Appearance expose controls without duplicate same-named accordions. Compact action summaries expand into registry-driven editors. The Pad Bindings tab has no duplicate inner heading; each binding groups its name, expression, Binding tools, and delete control inside one bordered row.
  - Bar-chart Content: Data sources groups each bar's binding, caption, and color/fill. Scale and Layout & style (including Animation) follow, then optional Gridlines and Target groups. Optional bars use fixed collapsed defaults, including when configured or paired. Disabled gridlines and empty targets retain editable styling and validation. Drafts preserve manual disclosure; field IDs and persisted configuration keys are unchanged.
  - Gauge Content: Data sources groups each ring's binding, label, and color, followed by pair controls with rings 2/4 explicitly identified as negative. Scale and Arc & track (including Animation and the existing shared outline controls) precede Needle, Tick marks, and Target. Core groups and ring 1 open on load; optional rings and feature groups start collapsed regardless of configured values. Needle off, tick count 0, and an empty target retain editable styling and validation. Drafts preserve manual disclosure. Angular units, limits, defaults, IDs, and load/build mappings remain unchanged.
  - Background image: One collapsible frame contains unframed Local Image and Camera Feed or Remote Image disclosures plus their shared Scale control. Source visibility follows image-library and remote-fetch capabilities; the frame opens when an image source or letterbox setting is configured.
    The remote URL field uses the shared binding tools and validator. Save/load
    preserves literal and mixed templates without resolving them in the browser.
    Binding-based URLs reject configured authentication; changing from a fixed
    URL to a template drops the saved-password preservation marker.
    Runtime URL evaluation uses the existing binding-source collection and pad
    refresh lifecycle. A PSRAM-only template copy is allocated only for dynamic
    sources. The existing image slot stores the latest resolved URL; generations
    invalidate stale success and failure results, including slot reuse. Source
    changes reset connection state and fetch-once scheduling without allocating
    another image slot. Clearing detaches the LVGL source before freeing buffers;
    replacements retain the displayed frame until successful decode. The single
    worker retains round-robin scheduling, visibility/screen-saver gates, and OTA
    checkpoints. See [button images](../user/media/images.md#follow-a-changing-url)
    for source, failure, authentication, and refresh semantics.
  - Patterned fills: Button backgrounds, four independent bar-series slots, and the shared bar track support five patterns plus None (`none`, default; unknown names normalize to None), with separate bindable colors and shared static spacing/stroke.
    Supported color pickers use Base Color and Pattern sections, staging both colors and the pattern until Apply. Base Color opens for unpatterned fills; Pattern opens for existing patterns. Both sections offer used pad colors, the literal palette, and named colors in that order, followed by the color/expression input. Literal-only fields hide named colors and binding tools. Badges preview the combined fill using representative bound colors and a binding indicator.
    Appearance starts with always-visible Background/Text, Button Shadow, UI Offset, and bindable Button State. Borders & Geometry opens by default, with border color/width together and button radius/padding next. Patterns follows, initially open only when an applicable pattern is active; active-pattern transitions update it, routine refreshes preserve manual toggles, and loading another button resets its default.
    Spacing and stroke stay inside Patterns, with unused stroke disabled. The Patterns note explains shared spacing, stroke thickness/dot diameter, and the disabled state for None and Checkerboard.
    Bar/gauge track outlines have static width and bindable color in Content beside their track settings, reusing one outline input group when the widget type changes. Bars also have static `widget_bar_track_radius` there (0-64, default 4), clamped to half the smaller track dimension, with square dual baseline joins.
    Controls preserve base colors. Save to inspect complete widgets and outlines on-device; no grid styling preview or monochrome simulation is provided. Gauge patterns and image compositing are deferred.
  - **Sparkline data sources**: Each line keeps its live binding, color, and optional Home Assistant history source together. Time ranges up to 30 days and the desired interval per point accept human units; the editor calculates up to 1024 points and reports the effective interval
    Enabled Home Assistant history fetches raw entity states first and uses
    Recorder `mean` statistics only for an older uncovered prefix. Raw-covered
    gaps remain gaps; there is no per-line statistic selector.
    Data sources, Scale, Sampling, Line style, Markers, Current-value annotations, and Reference lines each use the shared `editor-group` frame, initially open, matching Bar Chart. Per-line disclosures remain inside Data sources.
  - **Button action confirmation**: Optional per-button modal protects both normal tap and long-press action lists, supports custom prompt text, and auto-cancels after 10 seconds
  - **Delay action**: Timer-category action accepts a required whole-number `duration_ms` from 1 to 55,000. It pauses its current ordered action list and resumes remaining actions on the dispatch owner task without blocking the portal, main loop, or display task. The firmware catalog supplies the board's maximum concurrent pausable-action count (three by default)
  - **Table Content controls**: Data Binding, Font Style Override, and Scroll share an initially open **Table Binding & Styling** disclosure, using the standard `editor-group` framing without an outer Settings disclosure. The table-schema binding remains an exact single token; the generic client validator does not reject valid tokens surrounded by static text, but the Table renderer does
  - **Camera Preview widget**: Available only on camera-enabled boards. It displays the shared camera feed with Cover, Letterbox, or Center crop scaling.
  - **Numeric rocker tap areas**: The numeric rocker settings include a per-button Tap Area Scale control from 50% to 150%. It scales both fine and coarse zones while the firmware reserves a center action area.
  - **Appearance defaults**: Pads has separate **Pad defaults** (background, button spacing, burn-in pixel shift, edge insets, and the live layout diagram) and **Button defaults** (surface, labels/icons, and shadows) fragments. Typography lives under **Display > Fonts and typography**. Each section saves only its owned fields into `/config/button_defaults.json` on the selected storage backend; clearing an owned field restores inheritance without resetting another section. A pad without an explicit background inherits the device default. Pixel shift distance 0 disables shifting and its layout reserve. Shadows can be backing plates or LVGL drop shadows, with fixed or darkened-background color, offsets, and blur.
  - **Named colors**: Pads has a device-wide palette editor. The shared picker stores `[color:name]` references in existing bindable color fields, not expanded hex snapshots. Definitions are literal colors; absent names resolve to magenta. See the [named colors API](#named-colors-api).
  - **Template Pad**: Dropdown to inherit source Main buttons into empty destination Main positions. Source Overlay buttons are not inherited, and local Overlay buttons do not suppress Main inheritance. Template buttons appear as ghost overlays in the editor. Merge includes bindings (target wins on conflict, no chaining) and rejects combined-capacity overflow.
  - Board appearance defaults: `GET /api/component/button-defaults/config` returns saved device overrides plus a read-only `firmware_defaults` object containing the board-selected pad, button, layout, shadow, and widget palette defaults. Each section's `POST` replaces only its owned device overrides. The portal uses the firmware defaults for controls, widget colors, previews, and appearance resets; unchanged inherited values are omitted from device-default saves. Device exports exclude `firmware_defaults`. E-paper interactive boards use high-contrast defaults and pixel shift distance 0; other boards retain their existing defaults.
  - **Building Blocks**: Pre-configured button groups available in the More ▾ menu under "━━ Blocks ━━". Select a block to enter placement mode; green/red ghost outlines show valid/invalid positions. Placement checks occupancy in the selected layer and enforces combined button capacity. Uses extensible registration API (`pad_block_register()`) so feature branches add blocks independently. Catalog served by `GET /api/pad/blocks`.
  - **Button copy/paste**: Copy button settings from one position and paste into another in the selected layer; position-independent.
  - **Pad actions via "More ▾" menu**: Fill Pad operates on the selected layer. Copy/Paste Pad and Export/Import Pad preserve both layers and shared settings. Clear Pad clears the whole draft.
  - **Device config export**: Exports portable settings, appearance defaults, named colors, saved pads, and retained icon sources to JSON for reference. Device configuration import is not available.
- **Recipes** (display boards): Partial recipes install into Main without changing existing buttons, Overlay, or pad settings. Full recipes replace one or more complete pads using declared grids and explicit destination mappings; they do not use placement or adaptive packing. Partial adaptive recipes use ordered row or column flow and select spans from actual rendered button dimensions. Partial placement offers grid growth or confirmed **Clear Main Buttons** when needed. Both modes enforce combined layer capacity and use existing layer-qualified icon preparation/persistence. Completion exposes **Show Pad** and **Navigate to Pad Editor**, with an installed-pad selector for full recipes. The **Recipe Catalog** page edits the device-persisted catalog served by `GET/POST /api/recipes/catalog`; a missing catalog is an empty valid envelope. See [recipe authoring](../user/pads/recipe-authoring.md) for both formats and [repository samples](../samples/recipe-catalog.json).
- **Unsaved-changes protection**: Confirm dialog on page/pad switch and `beforeunload` event when edits are pending
- Pad save controls: A workspace toolbar labels the pad list with Pads and provides pending-edit or saving status, Save Pad, Show on Device, and More. Clean drafts have no status label. The current pad is highlighted in the list, which shares navigation row styles with the shell. The Pad inspector scope opens pad settings. Clicking a selected button again deselects it without discarding its draft. The canvas has no dimensions toolbar or footer. Pad and button action slots share the same accented group styles. Save Pad is also available in the mobile inspector header.
- Pad numeric inputs: Spinner buttons are hidden consistently within the editor. A delegated, non-passive wheel listener prevents native number stepping and scrolls the nearest available scroll container, including dynamically rendered action and widget fields. Input focus and values remain unchanged; browser zoom gestures retain their native behavior.
- Pad workspace layout: The outer frame matches the shared section corner radius (12px). Its height is measured from the content pane, workspace offset, and bottom padding rather than a fixed viewport allowance. The resize observer watches both the canvas and content pane; short screens retain the existing minimum heights and scrolling.

Desktop uses a pad rail, persistent aspect-correct canvas, and contextual
inspector. Tablet moves the rail above the canvas and inspector. Mobile uses a
full-screen inspector with Return to pad; returning retains edits. The layer
selector remains above the canvas, and switching to a layer with no remembered
button selection returns to the grid. Pad scope contains Layout, Appearance,
Bindings, and Actions tabs; shared controls are read-only in Overlay.

`portal_pad_workspace.js` owns one active pad draft's form snapshots, pending
validation errors, selection, tabs, resize observer, and cancellable event
listeners. Button form and error keys include the layer so matching coordinates
retain separate drafts. Valid edits immediately replace the selected layer's
draft model; invalid inputs retain the last valid model and their raw form
values. Save blocks on pending errors, layer-local overlap, combined-capacity
overflow, or out-of-bounds buttons. Copy and inherited-button selection do not
mutate the draft. Only an actual edit creates an override.

Validation alerts overlay the action row (the inspector's top button row on
mobile), leaving field layout unchanged. Dismissal hides only the alert and
restores access to the covered controls; pending errors still block saving.
Each failed validation shows the alert again, with no persisted dismissal state.
Pre-save validation uses this alert only; persistence failures retain their toast.
Field-specific failures carry `fieldIds` through the workspace error map so
reopening a button restores its highlights. Numeric validity and binding errors
share the same error color and `aria-invalid` state. Dismissal leaves field
highlights intact; successful validation clears them.

Save uses the existing serialized persistence queue and icon-upload path.
Revision and root guards prevent completed saves or asynchronous catalogs and
previews from replacing newer edits or a different pad. Successful canonical
reload restores the selected inspector; failures retain the draft. No local
storage, multi-pad drafts, undo history, or new continuous polling is added.
The guarded pad switch and fragment departure use a native dialog with Keep
Editing and Discard and Switch. Disposal clears listeners, observers, preview
callbacks, and editor-only state. Clear Pad and pad-file import edit the draft;
device defaults remain a separate write.

##### Workspace Acceptance Checklist

Use the production fragment and local P4 fixtures for these checks. Mock tests
do not verify on-device rendering, input dispatch, or physical device behavior.

| Surface | Acceptance requirement |
|---------|------------------------|
| Draft lifecycle | Direct edits; button/tab changes retain incomplete fields; errors block save; failed save retains the draft; retry succeeds |
| Persistence | No pad writes before Save Pad; one current-pad save; canonical reload retains selection; edits during save remain dirty |
| Navigation | Keep Editing preserves the draft; discard loads the destination; fragment/hash navigation and beforeunload are guarded; revisits have no stale listeners |
| Layered buttons | Main and Overlay drafts remain independent at equal coordinates; preview composition, per-layer occupancy, shared capacity, and both-array save/reload/import/export are correct |
| Canvas | Device aspect ratio, spacing and insets; spans, inherited ghosts, empty positions; native selection, drag/drop and resize synchronize inspector coordinates |
| Button content | All labels and styles, spans, icons and positioning, local/remote images and credentials, capability-gated camera controls |
| Widgets | Bar chart, gauge, sparkline, table, rocker, numeric rocker, list, camera preview, HID input widgets, and native extension configuration |
| Button actions | Ordered tap/long-press lists, add/remove/reorder, all registry types and bindings, confirmation, numeric-rocker adjustment |
| Pad scope | Name, dimensions, wake screen, template, background, shadow inheritance, bindings, and full-screen actions |
| Inheritance | Selecting or copying a ghost creates no override; editing does; clearing the override restores the inherited button |
| Operations | Copy/paste button, fill, copy/paste pad, pad import/export, draft-only clear, blocks and cancellation; no unintended persistence |
| Separate writes | Defaults save independently; Show on Device does not save |
| Responsive layout | Desktop/tablet canvas stays mounted; mobile inspector has save/return; no horizontal overflow or overlapping persistent controls |

Run the focused Node portal tests through CTest, including the dev server,
dialog transaction, dirty state, import, preview, action picker/list, and
startup tests. Run the asset variant/cache checks and production asset
generator. Portal-only changes do not require a firmware build.

Hardware validation remains separate from these host and browser checks. Verify
real touch inside and around enabled, disabled, hidden, and no-action Overlay
buttons; change visibility during a held contact; confirm physical navigation
skips covered Main buttons while Overlay widgets remain reachable; and inspect
layer stacking, shadows, focus, tap feedback, and dialogs on the display. Do not
claim the memory gate passed until internal and PSRAM free heap, minimum free
heap, and largest blocks are measured separately during steady state,
construction, visibility changes, navigation, and repeated load/eviction. Compare
equal button counts with all buttons in Main and split across both layers, then
measure the added-content cost of one warning button.

The verified firmware build used `esp32-p4-lcd4b` with `HAS_DISPLAY`,
`HAS_TOUCH`, `HAS_MCP`, `HAS_NATIVE_EXTENSIONS`, `HAS_USB_HID`, and
`HAS_AUDIO`. Its aggregate global-data report was 130,968 bytes; that is not a
feature delta or a runtime heap measurement. P4 ELF layout reports
`sizeof(PadConfig) = 4904`, `sizeof(ButtonTile) = 6376`,
`sizeof(PadScreen) = 376`, and `sizeof(ScreenButtonConfig) = 6700` bytes. The
Main boundary occupies existing `PadConfig` tail padding, and `ButtonTile` has
no net stride increase. The additional `PadScreen` fields are estimated at
about 8 bytes per instance, or 128 bytes across 16 instances. One active
Overlay pad creates one LVGL hit-test shield (`lv_obj_t` is 56 bytes and its
event descriptor is 12 bytes); its auxiliary style allocations and transient
peak have not been measured.

Pad config and LVGL allocations request PSRAM first and retain the existing
internal-heap fallback. A `ScreenButtonConfig` record is 6,700 bytes, so a
resize that falls back internally can exceed the 1 KiB review threshold. No
runtime evidence establishes that this happens on the P4, or that shield
construction and teardown stay below the threshold. Record the board, enabled
flags, Main and Overlay counts, internal/PSRAM free heap, minimum free heap, and
largest blocks for an 8-button Main baseline, an equivalent 7-Main/1-Overlay
pad, and a 7-Main pad with one warning button added in Overlay. The memory gate
remains unverified until those measurements are collected and the existing
internal fallback risk is reviewed.

#### Network Page (`/network.html`)

**Available In:** Both Core Mode and Full Mode

**Sections:**
- **📶 WiFi Settings**: SSID, password
  - SSID required (max 31 characters)
  - Password optional (max 63 characters, leave empty for open networks)
- **🔧 Device Settings**: Device name, mDNS hostname
  - Device name required (max 31 characters, can include spaces)
  - mDNS name auto-generated and displayed (sanitized, lowercase, hyphens)
- **🌐 Network Configuration (Optional)**: Static IP settings
  - Fixed IP Address (optional, leave empty for DHCP)
  - Subnet Mask (required if fixed IP set)
  - Gateway (required if fixed IP set)
  - DNS Server 1 (optional, defaults to gateway)
  - DNS Server 2 (optional)
- **🔒 Security (Optional)**: HTTP Basic Authentication
  - Configure in Full Mode only (hidden/locked in Core Mode)
  - Enable, set username, and set/update password
**Layout:** 
- WiFi + Device Settings side-by-side on desktop
- Network Configuration full-width on all screens

#### Firmware Page (`/firmware.html`)

**Available In:** Full Mode only (redirects to Network page in AP mode)

**Sections:**
- **🌐 Online Update (GitHub Pages)**: Opens the GitHub Pages updater in a new tab and passes the device URL via querystring.
  - The Pages site reads `device` and calls the device API to start the update.
  - Repo owner/name comes from build-time git remote detection (auto-generated into `src/app/repo_slug_config.h`).
- **📦 Manual Update (Upload)**: Upload .bin firmware file
  - Select .bin file from build directory
  - Upload progress bar
  - Automatic reboot and reconnection
- **🔄 Factory Reset**: Full wipe of NVS partition + filesystem (pads, icons, sounds, indexed stores, BLE pairings)
  - Confirmation required
  - Device reboots in AP mode after reset

### Configuration Form Behavior

**Partial Updates:**
The portal implements intelligent partial configuration updates:
- Each page only sends fields present on that page
- Backend only updates fields included in the request
- Prevents accidental clearing of settings from other pages
- Example: Saving on Home page doesn't affect Network page settings

**Validation:**
- Required fields checked before submission
- Fixed IP validation (subnet/gateway required if IP set)
- Visual feedback for errors

**Floating Action Footer:**
All pages include a fixed bottom footer with action buttons:
- **Save and Reboot**: Saves configuration and reboots device (applies WiFi changes)
- **Save**: Saves configuration without rebooting (settings applied on next reboot)
- **Reboot**: Reboots device without saving changes
- Footer stays attached to bottom, spans full page width (max 900px)
- Always visible while scrolling

**Header Reboot Button:**
The portal header also carries a Material restart icon next to the dark/light
theme toggle, available in every fragment (including fragments without the
Save/Reboot footer). It falls back to a Reboot label if the font is unavailable.
Clicking it prompts for confirmation, calls `POST /api/reboot`, and shows the
standard reboot dialog. It does not save first.

## Automatic Reconnection After Reboot

When the device reboots (after saving settings, firmware update, or manual reboot), the portal automatically attempts to reconnect and redirect you to the device.

### Reconnection Behavior

**Unified Dialog:**
All reboot scenarios (save config, OTA update, manual reboot) use a single dialog that:
- Shows current operation status
- Displays best-effort automatic reconnection messages
- Provides manual fallback address immediately
- Updates with real-time connection attempts

**Polling Strategy:**
- **Initial delay:** 2 seconds (device starts rebooting)
- **Polling interval:** 3 seconds between connection checks
- **Total timeout:** 122 seconds (2s initial + 40 attempts × 3s)
- **Endpoint used:** `/api/info` (lightweight health check)

**Progress Display:**
```
Checking connection (attempt 5/40, 17s elapsed)...
```

### Scenarios

#### Config Save / Manual Reboot
1. Dialog shows: *"Configuration saved. Device is rebooting..."*
2. Displays: *"Attempting automatic reconnection..."*
3. Shows manual fallback: *"If this fails, manually navigate to: http://device-name.local"*
4. Polls both new hostname (if device name changed) and current location
5. On success: Redirects automatically
6. On timeout: Provides clickable manual link with troubleshooting hints

#### OTA Firmware Update
1. Progress bar shows upload (0-100%)
2. At 95%+: *"Installing firmware & rebooting..."*
3. Transitions to reconnection polling after 2s delay
4. Same polling behavior as config save
5. Redirects to same location (firmware update doesn't change hostname)

#### Factory Reset
1. Dialog shows: *"Configuration reset. Device restarting in AP mode..."*
2. Message: *"You must manually reconnect to the WiFi access point"*
3. **No automatic polling** (user must manually reconnect to AP)
4. Dialog remains visible with instructions

### Timeout Handling

If reconnection fails after 122 seconds:

```
Automatic reconnection failed

Could not reconnect after 122 seconds.

Please manually navigate to:
http://device-name.local

Possible issues: WiFi connection failed, incorrect credentials, 
or device taking longer to boot.
```

### Best Practices

**For Users:**
- Keep the browser tab open during reboot (don't close immediately)
- If automatic reconnection fails, use the provided manual link
- For device name changes, bookmark the new address
- On AP mode reset, reconnect to the WiFi access point before accessing portal

**For Developers:**
- Automatic reconnection is best-effort (network conditions vary)
- Always provide manual fallback addresses
- DNS propagation for hostname changes may take additional time
- Some networks/browsers block cross-origin polling

## Server Timing Diagnostics

Firmware portal responses expose request-local measurements in the `Server-Timing`
HTTP header. Select a request in browser DevTools and open **Timing** to inspect
the metrics, or inspect the response header directly. The local Python portal
mock does not measure firmware handlers.

```http
Server-Timing: auth;dur=0.010, system;dur=0.250, wifi;dur=12.000, total;dur=12.400
```

Durations are milliseconds with three decimal places. Named phases measure time
since the preceding phase marker; `total` measures handler work up to header
attachment. It overlaps the phase measurements and must not be added to them.
Shared response helpers use `response_total` when the caller has not supplied a
handler timer; that metric covers only response preparation, not the earlier
handler work.

| Response | Measured work |
|----------|---------------|
| `/api/info` and `/api/info?catalog=1` | Authentication, system and WiFi metadata, capability metadata, optional action and widget catalog construction and JSON writing, display metadata, cached pad-name reads, and response setup |
| `/api/health` and available `/api/health/history` | Authentication, telemetry or history collection, and response preparation |
| `/api/portal/nav` | Authentication, navigation construction, and response preparation |
| `/api/config` | Authentication, configuration projection, and response preparation |
| `/api/pad?page=N` | Authentication, pad lookup, storage reads, parsing, secret redaction, and response preparation |
| `/api/pad/blocks`, `/api/files/{provider}/entries`, `/api/extensions`, and button-default configuration | Catalog or configuration collection and response preparation |
| Shell, fragments, and bundled static assets | Handler phases where supplied, otherwise response preparation; fragments include asset lookup |
| Other shared JSON response callers | JSON sizing and response setup, or error-response setup |

For catalog requests, `actions_build` and `widgets_build` cover document allocation
and metadata construction. `actions_json` and `widgets_json` cover JSON sizing,
temporary buffer allocation, serialization, and response-stream writing. Catalogs
are generated per request to preserve live availability checks; they are not cached.
The temporary buffers prefer PSRAM, fall back to internal memory, and are freed
after a bulk write. If allocation fails, serialization uses the original direct
stream path. An incomplete catalog write returns an error rather than sending
truncated JSON. `pad_names` includes screen enumeration and cached-name output,
without pad-file existence checks, reads, or JSON parsing.

Measurements stop before asynchronous response delivery. They do not include
browser-side queueing, DNS, TCP connection establishment, request queueing before
the handler starts, asynchronous body serialization, or network transmission.
If browser waiting/TTFB is high but `total` is low, investigate scheduling or
transport latency rather than attributing the entire wait to handler execution.
Compare repeated requests because device load and network conditions vary.

`WebPortalTiming` uses a fixed 384-byte formatting buffer per timer and reserves
space for a total metric when additional phases no longer fit. It has no global
request state, persistent storage, per-request logging, or external telemetry.
Timer reads are inexpensive, but phase formatting, temporary stack use, response
header allocation, and additional transmitted header bytes are not free. Keep
phase names short and mark meaningful work boundaries instead of individual
fields or loop iterations. JSON response bodies and cache policies are unchanged;
not every authentication failure, redirect, or early error response is instrumented.

## REST API Reference

### External data inspection

`GET /api/external-data?source=<name>&path=<path>&offset=<offset>` inspects
cached external JSON when `HAS_EXTERNAL_DATA` is enabled. Portal authentication
applies. `source` is required; `path` defaults to the root (`.`) and `offset`
defaults to zero. Paths follow the external binding rules and offsets are
integers from 0 to 16384.

The response includes the source state, availability, age when available,
and the selected value's type. Objects and arrays return up to eight children,
each with a key, type, value or size, and a `bindable` flag. Bindable paths
include `path`; long strings and keys may be marked truncated. `next_offset`
indicates another page. Each request reads the current cached snapshot, which
can change between pages. An unavailable source returns `available: false`;
invalid parameters or paths return `400`, an unknown source returns `404`,
and a busy or unavailable inspector returns `503`.

### Device Power Control

| Method | Path | Description |
|--------|------|-------------|
| `POST` | `/api/reboot` | Reboots without saving configuration. |
| `POST` | `/api/reboot/ota` | Requests a one-shot reboot with Bluetooth disabled. |
| `POST` | `/api/sleep?seconds=N` | Requests one timed deep sleep, without saving configuration or changing the stored mode or cadence. |
| `POST` | `/api/component/power-savings/activity` | Authenticated user-activity notification; `204`, available only with `HAS_AUTO_SHUTDOWN`. |

These routes use portal authentication. Sleep requires an ASCII decimal integer
from 1 to 65535 seconds. It returns `400` for a missing or invalid duration,
`409` when an update, configuration upload/write, or network transition prevents
sleep, and `503` when main-loop dispatch cannot confirm admission.

The OTA-mode reboot returns `409` if an update, configuration write, or network
transition is active. The next software boot disables Bluetooth without
changing settings, using saved Wi-Fi or the setup network. If saved Wi-Fi fails,
OTA mode starts the setup network even when the saved failure policy is offline.
The request is consumed at boot; the following reboot returns to the saved
operating mode. `/api/info` reports the mode in `ota_mode`. Manual firmware
upload pauses health polling in the uploading portal tab and resumes it on failure.

An accepted request returns `200 {"success":true,"message":"Entering deep sleep"}`.
The main loop reserves the shared network transition before confirming sleep;
new OTA/configuration writes cannot start afterward. A 500 ms grace period lets
the response leave before deep sleep, but does not guarantee delivery. Automatic
recovery idle sleep uses the same reservation without a response grace period.
Neither path delays normal duty-cycle timer wakes.

The Operating Mode fragment exposes this as **Sleep now** on every device that
offers that fragment, including Always-On devices. Its duration defaults to the
saved Wake Interval and is not a configuration field. It does not implicitly
save, show a reboot dialog, or start reconnection polling; success stops this
tab's health polling. See the
[user workflow](../user/device/updates-and-recovery.md#put-the-device-to-sleep-after-configuration).

With `HAS_AUTO_SHUTDOWN`, `GET /api/config` exposes
`auto_shutdown_timeout_seconds`, and `POST /api/config?no_reboot=1` saves and
applies it live. Accept an integer or decimal integer string from 0 to 65535;
0 disables the policy. Unsupported firmware omits the field, navigation,
fragment, activity route, and script. `set_config` exposes the same live setting
through MCP when available.

The policy uses fresh shared battery external-power readings and runs only in
Always-On or Offline mode. Physical input, authenticated mutation requests, MCP
tool calls, and trusted portal events reset it; ordinary GET polling does not.
OTA/configuration-write ownership and action continuations defer admission.
Upload handlers rely on the shared authenticated-request activity reset, not
upload-lifetime reservations. Shutdown can interrupt a stalled upload or file
write after inactivity expires; uploads are not guaranteed to finish.
Board shutdown drivers recheck physical external power before removing power,
and the Sticky driver waits for active e-paper presentation to drain.
E-Paper Frame firmware cannot enable this policy.

### Pad Configuration

| Method | Path | Description |
|--------|------|-------------|
| `GET` | `/api/pad?page=N` | Returns one pad's stored JSON. `bg_image_password` is redacted in both button arrays and reported through `bg_image_password_set`. |
| `GET` | `/api/pad/icon_context?page=N` | Returns local layout context for pads directly referencing template pad N, without fetching their complete configurations. |
| `POST` | `/api/pad?page=N` | Validates and saves one complete pad object. `buttons` is Main; optional `overlay_buttons` is Overlay. Both share grid settings and `max_pad_buttons`. Action-bearing pads require `action_format_version: 1` and operation envelopes; incompatible actions are rejected before writing. |
| `DELETE` | `/api/pad?page=N` | Deletes the pad configuration. |

Button backgrounds use `bg_image_fit`: `fill-center` (default when omitted),
`fill-top`, `fill-bottom`, `fill-left`, `fill-right`, or `letterbox`.
Fill preserves proportions and crops at the selected position; Letterbox
preserves the entire image with button-color bars. This setting applies to
both local images and remote feeds. It replaces `bg_image_letterbox`; the old
boolean is not read or migrated.

Button positions are local to their layer. Grid coordinates may overlap between
layers, but button rectangles may not overlap within one layer. The shared
validator rejects malformed collections and combined-capacity overflow before
the portal or MCP authoring tools save a pad.

Pad-owned composition shares template occupancy and binding precedence rules
with runtime loading. Widget contextual validators receive the composed button
and binding views rather than independently reconstructing inheritance. A
collection-valued widget declares that capability separately from validation.
The portal passes display geometry to the save path, which validates its parsed
document and reuses one streamed template document for contextual checks,
inherited icons, and the runtime merge. MCP still validates before queueing a
save; the save path rechecks context under the pad mutation guard.

`GET /api/pad/icon_context?page=N` returns `{"dependents":[]}` when no saved pad
directly references N. Otherwise, each dependent has its zero-based `page`,
`cols`, `rows`, optional `column_widths_px` and `row_heights_px`, local Main
`buttons` containing only `col`, `row`, `col_span`, and `row_span` when present,
and `button_count` counting local Main plus Overlay buttons before inheritance.
Overlay geometry does not suppress Main inheritance and is not returned.

The authenticated handler discovers relationships from cached configurations,
then reads only matching saved pads, one at a time, with a JSON field filter.
It buffers the serialized projections, not an aggregate of parsed pad documents.
It uses saved local geometry because cached buttons already include inheritance.
Invalid pad parameters return `400`; dependency read, parse, or allocation
failures return `503`. Save preparation makes one context request for an
icon-bearing template and reuses its draft buttons to select and render inherited
icons. Firmware save validation still rejects stale or missing artifacts if
another client changes a dependent during preparation.

### Development Crash Injection

`POST /api/debug/crash?mode=abort&confirm=crash` intentionally crashes the
device to test flash coredump capture. There is no web UI or MCP tool.
`DEBUG_CRASH_API_ENABLED` defaults to `0` on every board. For an isolated
dev/test build, explicitly set it to `1` in a local board override or compiler
flags. Never enable it in distributed or production firmware. When disabled,
both the handler and route are compiled out.

| Mode | Behavior |
| --- | --- |
| `abort` | Calls `abort()` from a dedicated task |
| `assert` | Fails an assertion; returns `501` without scheduling if `NDEBUG` disables assertions |
| `invalid_write` | Writes to address zero through a volatile pointer; falls back to `abort()` if the write returns |

The endpoint follows configured portal authentication and requires Full Mode
outside AP/setup mode. Query parameters `mode` and `confirm=crash` are required
(`400` otherwise). OTA returns `503`; a pending request returns `409`; task
allocation failure returns `503`. Accepted requests return
`202 {"scheduled":true,"delay_ms":500}` with `Cache-Control: no-store`.
The task rechecks OTA after the delay and cancels if an update has started.
The delay gives the HTTP response time to leave, but delivery is not guaranteed.

```bash
curl -X POST 'http://esp32-macropad.local/api/debug/crash?mode=abort&confirm=crash'
```

Use your configured hostname or IP address; add `--user YOUR_USERNAME` when
Basic Auth is enabled (curl prompts for the password). Replace `mode=abort`
with `mode=assert` or `mode=invalid_write` for the other tests.

> [!WARNING]
> This API intentionally interrupts device operation and may overwrite an
> existing retained dump. Download that dump first, keep the exact crashing
> build's ELF, and use only on a trusted development network. After testing,
> remove the dev/test opt-in, rebuild, and flash firmware with
> `DEBUG_CRASH_API_ENABLED=0`. No runtime setting disables this compile-time feature.

After reboot, inspect `/api/logs/crash` and download
`/api/logs/crash/download`, or use the existing Device Logs viewer. Coredump
capture still depends on the SDK, partition capacity, and panic handler;
an injected crash does not guarantee a valid dump.

### Recipe Catalog

Display builds expose a user-managed recipe catalog at `/config/recipes.json`.
The file is absent until the user first saves it; the read endpoint then returns
an empty valid catalog envelope. Catalog writes are limited to 64 KiB, require
valid JSON, and publish atomically on both LittleFS and SD storage.
The native parser accepts up to 16 nested containers to accommodate full pads
with dynamic action arguments. Excessive nesting returns HTTP 400 with a
specific nesting-limit error; allocation failure returns HTTP 503 rather than
being reported as invalid JSON.

| Method | Path | Description |
| --- | --- | --- |
| `GET` | `/api/recipes/catalog` | Returns the persisted catalog or an empty valid catalog when it has not been saved |
| `POST` | `/api/recipes/catalog` | Validates and atomically saves a complete catalog document |

The portal applies the complete Recipe schema before saving. See the
[recipe catalog sample](../samples/recipe-catalog.json) for Pomodoro and Home
Energy definitions, and an Alarm Clock with Schedule and Behavior follow-up links.

### Template Widget Catalog

Display, PSRAM, and filesystem builds expose the Template widget catalog at
`/config/templates.json`. `GET /api/templates` returns the saved validated
document; before the first save it returns the empty schema-2 envelope. Schema
1 catalogs are rejected without migration. An invalid or unreadable catalog
without a valid recovery copy is an error, not an empty success.
`POST /api/templates` validates and replaces the complete document without
rebooting.

| Method | Path              | Description                                                     |
|--------|-------------------|-----------------------------------------------------------------|
| `GET`  | `/api/templates`  | Return the saved catalog, or the empty envelope before first save |
| `POST` | `/api/templates`  | Validate and replace the complete catalog without rebooting     |

The catalog body is limited to 128 KiB (131,072 bytes), including whitespace.
It can contain 512 authored nodes across all views. Each catalog generation
reserves PSRAM for this limit, and a save can temporarily retain both the old
and new generations.
The portal displays readable JSON but measures and posts compact UTF-8 JSON.
Its draft checks summarize syntax/schema, upload bytes, and total authored
nodes, with an expandable per-view breakdown; only firmware performs full
catalog validation. Invalid JSON or schema returns `400`,
oversized input returns `413`, conflicting save or storage activity returns
`409`, unavailable memory/resources returns `503`, and unreadable/storage
failures return `500`. Successful saves return a generation; backup cleanup
pending is reported as a successful save with a warning. Pad JSON stores only
`widget_type: "template"` and `widget_template_id`. Pad export/import preserves
that ID but does not include the catalog; download and restore the catalog
separately through **Pads > Widget Templates**. Uploaded font assets also
remain separate.

On supported builds, `/api/health` includes a `template_renderer` snapshot
after a Template widget has run. It reports update and layout durations in
microseconds, current and peak expanded resources, collection-state counts,
heap free/minimum values, and the last error with its template, node,
binding/property, and nested item context. Reading the snapshot does not
access LVGL.

### Extensions

The button editor's Extension widget stores `extension_upscale` (integer 1 to
4, default 1) in the pad JSON. The host scales direct child RGB565 canvases
from the reduced Extension root back to the full button size.

ESP32-P4 and supported 16 MB ESP32-S3 display builds support trusted native
Extensions in two 56 KiB slots and one 120 KiB slot. Inkplate 6FLICK
Interactive provides one 32 KiB slot. Build signed packages with names such as
`<extension-id>@<version>-p4.ext`, `<extension-id>@<version>-s3.ext`, or
`<extension-id>@<version>-esp32.ext` for the matching device. The upload
accepts any local filename; its signed descriptor determines the Extension
identity and target compatibility. A package contains a native ELF followed
by its fixed 64-byte ECDSA P-256 signature. It stages on the configured
storage backend and installs into the selected executable flash slot during
the next boot.

| Method | Path | Description |
| --- | --- | --- |
| `GET` | `/api/extensions` | Returns all slot metadata and runtime load status |
| `POST` | `/api/extensions/upload?slot=N` | Verifies and stages a signed Extension package for installation at next boot |
| `POST` | `/api/extensions/enabled?slot=N&enabled=true|false` | Enables or disables an installed extension for the next boot |
| `DELETE` | `/api/extensions?slot=N` | Erases an extension slot |

The endpoint accepts signed package bytes regardless of their local filename
and uses the normal portal authentication gate. Firmware verifies the embedded
ELF format and signature before staging, before installation, and before
executable mapping. The Pad editor's **Extension** widget selects an enabled
installed extension and passes its per-button configuration text to the
native instance.

Supported P4 and S3 boards use an `_ext` partition scheme, which reserves a
256 KiB raw `extensions` partition. Inkplate 6FLICK Interactive retains its
`huge_app_ext` 40 KiB partition for layout compatibility, but its firmware
disables native Extensions and does not expose portal uploads. Back up stored
data and flash the first firmware using the new scheme over serial.

### Music Library

On sound-player builds, Music uses the
[shared file API](#shared-file-manager-api) with provider `music`, rooted at
`/media`. Listings enumerate all eligible MP3 filenames rather than the bounded
playback catalog. Uploads are root-only; browsing supports nested folders.
There are no file-manager playback or track-selection controls.

Uploads and deletes return `409` while Music (including paused or interrupted intent), an MP3 Alert, or another Music
storage mutation is active. Paths must be canonical `/media` descendants with
a case-insensitive `.mp3` final extension.

The shared sound-alert editor offers Tone Alert, MP3 Alert on sound-player builds,
Stop alerts (`stop`), and Stop all audio (`stop_all`). Alarm audio owns the primary
source ahead of ordinary alerts and Music; tap feedback is independent. Music
bindings report `interrupted` while Playing intent waits for an alert or scheduled
ringing session to release ownership. Restart begins at the remembered track's
start, not its former elapsed position.

Successful uploads and deletes rebuild the published playback catalog before the API
response is sent. A committed change whose reload fails returns a warning.
The catalog publishes the lexicographically first 32 paths when more tracks
exist and reports `overflow`, `total_found`, and `skipped`; uploads remain
available while overflow is present so storage capacity, rather than catalog
size, is the limit.

ID3 metadata and fast duration estimates remain owned by the playback catalog
and Music bindings; listing files does not parse tags.

### Image Library

Display builds with `HAS_IMAGE_LIBRARY` provide the Image Library component for
local JPEG and PNG backgrounds plus shared slideshow configuration. The image library
uses `/images` and allows files directly in that root or one immediate child
directory. It does not recurse into nested directories.

The `images` provider uses the [shared file API](#shared-file-manager-api),
including authenticated inline file reads for pad previews. Uploads are root-only.
Lists are paged independently of the 128-image runtime slideshow catalog.

All paths are decoded then validated as canonical `/images` paths. Traversal,
empty path segments, nested albums, control characters, and non-JPEG/PNG
extensions are rejected. Existing destinations return `409`; uploads and
deletes also return `409` while an image mutation is in progress. Upload state
transfers to the finalization worker on completion; partial uploads are removed
on failure or cancellation before publication. PNGs are
decoded at their full source resolution before scaling, so they are limited to
2 million pixels to preserve enough PSRAM for the active display and source
buffers.

All endpoints return JSON responses with proper HTTP status codes.

**Authentication (Optional):**
- If HTTP Basic Auth is enabled (Full Mode only), requests must include an `Authorization: Basic ...` header.
- Example: `curl -u username:password http://<device-ip>/api/info`
- In Core Mode (AP + captive portal), endpoints are intentionally unauthenticated to allow initial setup.

### Binding Schema

#### `GET /api/bindings`

Returns the live registry of binding schemes used by the portal validator and
the MCP capability manifest. Each entry contains `name`, `min_params`,
`max_params`, `widget_max_params`, `format_param`, `validation_mode`, and
`free_form`. Free-form schemes may include `first_param_pattern` to share a
literal first-parameter validation rule with portal authoring. Finite schemes
also include their current `keys` array.

Schemes with saved named definitions expose `authoring.definitions`, even
without `docs=1`. For `pad`, this contains `max_count` (16), `name_max_bytes`
(31), `template_max_bytes` (191), `name_pattern`
(`^[A-Za-z][A-Za-z0-9_]*$`), `context` (`same_pad`), and
`composition_supported` (`true`), `max_chain_depth` (2),
`max_evaluations_per_lookup` (64), `max_expression_depth` (5), and
`dependencies_validated_on_save` (`false`). Composition means using a `[pad:...]`
reference inside another named binding's saved value. Chain depth counts named
bindings including the starting name, not a surrounding field expression.
Active-template tracking stops direct and indirect cycles on first re-entry.
Runtime budgets stop excessive depth/work; save validation does not
perform dependency-graph analysis. Missing references and exhausted budgets
resolve as unavailable, with the usual explicit fallback behavior.
Local definitions still override inherited template names, including for device
previews, which copy the immutable effective pad bindings.
The byte limits measure UTF-8 input after
JSON decoding, excluding the terminating NUL. They are not resolved-output or
destination-field capacities. Ordinary scalar token resolution has a 127-byte
payload buffer; destination fields and individual resolvers may impose
additional limits. These constraints also appear in full and scheme-filtered
MCP capabilities, from the same registration metadata.

Binding expression parsing keeps the common 12-level ceiling, in addition to
the five-active-expression limit. On ESP32, the dispatcher checks current stack
headroom before entering a resolver. The bounded evaluator checks before its
large entry frame, parser recursion and date/duration formatting. These checks
use the current stack pointer and the calling task's stack base, not its
historical high-water mark. Insufficient headroom returns unavailable and
preserves normal fallback handling; it does not allocate PSRAM or enlarge task
stacks. Ceilings can therefore be reached earlier on smaller task stacks.
HA entity state references reuse the same named/expression traversal
guards and effective pad context. HA visits direct tokens before delegating
structural traversal, so its token scanner cannot multiply alias nesting depth.
All registered resolvers also share a ceiling of ten active callbacks and
256 evaluations per root lookup. This covers schemes that resolve templates
internally, such as `brew:instruction`, as well as future registered schemes.
Contextual item
validation scans each referenced alias once, without recursion across aliases,
to preserve item-scope restrictions; it does not reject dependency cycles.
History expansion follows raw pad aliases into one template. Formatted/fallback
pad references remain runtime-only; missing references, limit failures and
expanded templates exceeding the destination capacity return an explicit
unavailable status instead of registering a partial or context-dependent stream.

The response is board-aware: device-class and feature-gated schemes appear
only when registered by the running firmware. Clients should fetch this endpoint
instead of maintaining a static binding scheme or key list.

The Pad editor uses the response for scheme-specific validation and authoring
assistance. If the endpoint is temporarily unavailable, it remains usable and
checks only generic token structure, required values, parameter counts, and
format syntax. The device validates saved configurations authoritatively.

The MCP `get_capabilities` manifest serializes its binding-scheme list from the
same registry, so portal and MCP clients receive equivalent metadata.
Passing `binding_scheme` to `get_capabilities` returns only that registered
scheme under `bindings.schemes`; unknown names return a parameter error.
Passing `widget` returns only that registered widget under `widgets`, plus
`widget_common`. Use one filter at a time; unknown names are parameter errors.
Omitting both arguments returns the full manifest.

The full manifest includes button background-image discovery under
`button.image_fields`: field types, defaults, saved-input byte limits, binding
support, fit choices, and per-field availability. `button.background_images`
reports `has_image_fetch` and `has_image_library`, matching `/api/info`, plus
widget compatibility and authentication restrictions. These flags describe
firmware support, not network reachability or the presence of a local file.
The Extension widget (`external`) replaces button content; the portal continues
to hide its image controls without clearing configured values or adding a notice.
Remote URL bindings cannot use authentication, including
`bg_image_password_set=true` from a retained portal password. This indicator is
not an MCP password-retention mechanism.

Display builds with local sensors register `[sensor:key;format]`. Its keys
and descriptions come from the sensor registrations, including board-specific
providers. For example, `[sensor:temperature;%.1f|N/A]` reads the shared cache
without hardware I/O. Providers that share measurement names can use
`instance_id` to generate distinct `<instance_id>_<measurement>` keys. API,
bindings, and ESPHome entities use the same sampled values; ESPHome publishes
only fields with a compatible key and unit mapping.
Adapters default to two-second sampling and may declare a different interval;
Home Assistant/BLE duty-cycle wakes sample once before reporting. An omitted
field leaves its cached value unchanged; explicit null or invalid values clear
it. Fields with no successful sample are unavailable.
Boolean bindings resolve as `0` or `1`, while APIs retain native JSON booleans.
ESPHome reporting intervals and per-field change thresholds do not affect
sampling, API values or local bindings.
See the [sensor registration contract](sensors.md#sampling-contract).

Battery providers use the separate `[battery:key;format]` scheme, compiled only
with `HAS_BATTERY_INFO`. Its canonical keys validate on battery-enabled builds;
unsupported or unavailable
measurements use fallbacks. Key-doc groups identify board support, and provider
notes explain measurement/averaging and calibration limits. Text status and
numeric values carry explicit authoring types. Battery readings share the sensor
manager's scheduling and lock, but use a typed cache with bounded freshness
rather than generic fields, which retain omitted values indefinitely and clear
explicitly invalid samples.
Disabled builds omit battery metadata from the portal and MCP reference and
resolve battery tokens as `ERR:unknown`, even with a fallback. The portal uses
generic binding assets; there are no separate battery assets to include.
See the [shared battery contract](sensors.md#shared-battery-contract).

`GET /api/bindings?docs=1` adds the user-facing reference that each scheme
registers next to its resolver (`BindingSchemeDoc`): `category`, `summary`,
`params` (`name`, `desc`, `required`, optional `default`), `key_docs` (`key`,
`desc`, optional `group`), `examples` (`code`, `desc`), an optional `reference`
table (`title`, `formats`, `rows`), an optional `note`, and an optional
`status` when the scheme cannot resolve yet. Static local values also include
`authoring.keys` metadata:
`key`, `kind`, optional `unit` and `example_value`, `formats`, optional
`integer_format`, `capabilities`, and `read_only`. Samples, value kinds, and units
are declared next to each resolver, including device-class values. An empty
unit means known unitless output; an omitted unit means unknown. Reference
format rows with samples also declare `kind` and `unit`, so duration strings
and activity ages do not inherit the raw value's type or unit.
Key docs and authoring entries may be patterns:
`#` matches digits and `*` matches an id segment.
Finite schemes expand authoring patterns against registered keys, copying
provider-generated key strings. Structural schemes retain declared patterns;
the guided picker uses concrete example keys for their search results.
The Binding reference dialog fetches this once when opened; the validator
keeps using the smaller response without docs.

Runtime variables use one lazily allocated, bounded table. On PSRAM builds,
the table uses PSRAM exclusively; allocation failure does not fall back to
internal RAM. Non-PSRAM builds allocate the table from the heap on first use.
The store is compiled only with display or button support. One recursive mutex
serializes both individual store operations and complete resolve-and-set
transactions; acquire the display lock first when present. Existing binding
polling observes changes without a separate generation counter.

The binding and button builders share `bindingSourcePickerHTML`, the picker
session lifecycle, compact attribute-list rendering, and formatting continuity
through `bindingSourceChangeFormatting`. Automatic defaults follow the source;
edited precision and fallbacks survive changes, while incompatible units and
formats reset with a notice. On-device bindings and HA
search after three characters. HA defaults to state and permits attribute or
custom-path selection. External Data lists configured sources and accepts JSON
paths or source statistics without evaluating them while typing. The Binding
editor evaluates completed selections and committed display options, never search
or path keystrokes; custom paths can be tested with its refresh icon.
The Button Builder presents visible formatting controls and a desktop
workspace/inspector layout that stacks on mobile. Its inspector shows selected
display tokens, byte budgets, and lookup or illustrative samples without adding
device tests. Inline validation identifies invalid controls. **Back to button
draft** aborts pending source work and restores the unchanged design; committing
a selection still uses the existing scenario builders and raw widget bindings.

HA resolution registers temporary entity references with the live HA worker,
not the metadata lookup client. The worker reconciles additions and removals
through per-entity `subscribe_entities` and `unsubscribe_events` commands on
its existing socket. Subscription changes do not advance the configuration
revision, reconnect the socket, or clear unrelated saved snapshots. Preview-only
references expire after 60 seconds; saved references retain ownership.
The authenticated socket can remain open when the entity count reaches zero.

One subscription command awaits acknowledgement at a time, with a 15-second
timeout. IDs strictly increase for the connection lifetime; unsubscribe commands
have their own IDs and identify the original subscription separately. Retiring
slots remain tracked until acknowledgement, and events are matched against both
the subscription ID and the current entry lifetime before reading or publishing
a snapshot. Late results and retired events cannot populate reused entries.
Configuration, Wi-Fi, and OTA transitions still close the owned socket.
Transport failures, acknowledgement timeouts, and transient HA server errors
use the existing 2-to-60-second exponential retry backoff. Authentication
rejection and terminal protocol/frame/JSON errors wait for configuration to be
reapplied; preview churn does not clear that block. Entity capacity and
per-entity snapshot limits remain unchanged.

The Button Builder acquires
one cached sample on **Use value**, through `/api/pad/resolve`, to retain numeric
scenario eligibility without fetching the external source.
Its provider is loaded from the `HAS_EXTERNAL_DATA`-gated component asset.
Display options travel with the selected candidate; button scenarios apply them
to labels, never to raw numeric widget inputs.
Only missing required catalog parameters interrupt direct selection.
The Binding editor supports exact syntax editing for other catalog parameters,
including named pad bindings.
Guided device selection uses declared `example_value` or reference-row samples,
without calling `/api/pad/resolve`. Samples carry `sampleIsExample` and are shown
as **Sample value (example)**, never as current readings. Numeric scenarios
require explicit capability metadata plus a complete, finite, non-truncated
sample; a declared example can supply that sample but cannot grant capabilities.
Both editors default numeric display to `number`, or `integer` for
integer-only resolvers, when those modes are declared; other values start as
received. An empty `integer_format` means the resolver
already emits whole numbers and receives no formatting parameter. Raw-only
numeric values retain their native output; duration syntax is not printf syntax.
Explicit display choices are preserved. Authoring kinds are `integer`, `number`,
and `text`. Local sensors declare `number` formatting because their resolver
passes a double to printf; their units remain outside the token because the
sensor format accepts a single floating-point conversion without a suffix.
Illustrative values remain transient and never replace runtime readings.
Completeness is enforced across the core and device-class host profiles.
HA lookup values, computed expressions, named pad bindings, and arbitrary
custom free-form formats do not have fixed local samples.

Each bindable field's Binding tools menu opens one native modal Binding editor
(`portal_expression_builder.js`). It embeds the shared picker from
`portal_binding_builder.js` and `portal_button_builder.js`, then offers simple
formatting, expression authoring, or complete-field syntax. The exact generated
field, UTF-8 byte budget, and **Test on device** refresh icon remain together.
Mixed text and unsupported guided formats open intact in syntax mode.
Widget targets restrict display options. **Apply** changes only the originating
field; **Cancel** leaves it untouched. Close disposes the picker and pending
acquisition work before restoring focus.

The separate Binding Reference dialog (`portal_binding_help.js`, markup in `_binding_help.html`) lists
guides and the registered schemes by category, searches scheme names, keys,
descriptions, examples, and format codes, and offers Copy and Insert actions.
It also loads the shared, cached `/api/info?catalog=1` response and lists each
`list_sources` entry under Collections. Collection pages and search results use
the source descriptors for tokens and item field types, optionality, and
descriptions, with `[item:field]` actions kept separate from scalar scheme metadata.
The Binding editor's On-device bindings search also uses these descriptors
to offer collection-qualified item fields through the existing catalog picker.
These results generate `[item:field]`, not collection source tokens, and are
labelled for List rows and item actions only.
Insert targets the text field next to the `fx` hint or `?` button that opened
the dialog, inserting at the cursor when that field had focus and appending
otherwise. Host profile tests require every registered scheme to document all
parameters and keys and validate every example; the portal dev server serves
`tools/mock-data/binding-docs.json`, generated from the full host profile and
checked by `test_binding_docs_fixture`. The field's Binding tools menu opens this
reference, and the Binding editor can temporarily open it before returning to
the draft. The reference contains no builder navigation or builder-launch actions.

On `HAS_USB_HID` builds, the health key list includes `usb_status` for
`[health:usb_status]`: `disabled`, `ready`, `connected`, `suspended`, or `error`.
`connected` requires host enumeration and an awake USB session; USB power alone
is insufficient. This is a binding key, not an additional `/api/health` field.

### Device Information

#### `GET /api/info`

Returns comprehensive device information.

**Response:**
```json
{
  "version": "0.0.1",
  "ap_active": false,
  "build_date": "Nov 25 2025",
  "build_time": "14:30:00",
  "board_name": "esp32-nodisplay",
  "chip_model": "ESP32-C3",
  "chip_revision": 4,
  "chip_cores": 1,
  "cpu_freq": 160,
  "flash_chip_size": 4194304,
  "psram_size": 0,
  "icon_max_dimension": 720,
  "icon_max_png_size": 524288,
  "icon_max_source_json_size": 720896,
  "health_poll_interval_ms": 5000,
  "health_history_seconds": 300,
  "health_history_available": true,
  "health_history_period_ms": 5000,
  "health_history_samples": 60,
  "display_coord_width": 320,
  "display_coord_height": 240,
  "free_heap": 250000,
  "sketch_size": 1048576,
  "free_sketch_space": 2097152,
  "mac_address": "AA:BB:CC:DD:EE:FF",
  "device_name": "Living Room Macropad",
  "wifi_hostname": "esp32-1234",
  "mdns_name": "esp32-1234.local",
  "hostname": "esp32-1234",
  "has_display": true,
  "has_audio": true,
  "has_sound_player": true,
  "has_alarm": true,
  "has_camera": false,
  "has_usb_hid": false,
  "has_image_fetch": true,
  "has_image_library": true,
  "catalog": [
    {
      "type": "timer",
      "group": "Timer",
      "label": "Timer",
      "alarm_hook_allowed": true,
      "pausable": false,
      "operations": [
        {"id": "timer.start_up", "label": "Start count-up timer",
         "execution": "sync", "pausable": false, "alarm_hook_allowed": true,
         "arguments": [
           {"name": "timer", "label": "Timer", "type": "integer",
            "dynamic": true, "example": "[var:timer]", "control": "timers",
            "min": 1, "max": 3}
         ]}
      ]
    }
  ],
  "max_pads": 16,
  "configured_pads": [0, 1],
  "max_pad_buttons": 64,
  "max_grid_cols": 8,
  "max_grid_rows": 8,
  "display_coord_width": 480,
  "display_coord_height": 480,
  "available_screens": [
    {"id": "info", "name": "Info Screen"},
    {"id": "pad_0", "name": "Pad 1: Living Room"},
    {"id": "pad_1", "name": "Pad 2"}
  ],
  "current_screen": "pad_0"
}
```

**Discovery Fields:**
- `mac_address`: Device MAC address
- `device_name`: Configured user-facing device name, used by the portal header and browser title
- `wifi_hostname`: WiFi/DHCP hostname
- `mdns_name`: Full mDNS name (hostname + `.local`)
- `hostname`: Short hostname
- `max_pad_buttons`: Combined Main and Overlay button capacity per pad.

**Portal Mode Field:**
- `ap_active`: `true` when the device is running in AP / captive-portal mode, `false` in full STA mode. Portal JS derives `portalMode` (`"core"` vs `"full"`) from this flag. (Replaces the removed `GET /api/mode` endpoint.)

**Button Image Capabilities:**
- `has_image_fetch`: Enables remote image and camera-feed backgrounds in the pad editor.
- `has_image_library`: Enables local image backgrounds in the pad editor.
- `has_camera`: Enables the separate Camera Preview widget for an attached camera.

**Mouse Capability:**
- `has_usb_hid` and `has_ble_hid` report compiled HID support, not host readiness.
  The pad editor offers Mousepad, Scrollpad, Gamepad Joystick, and Gamepad Button
  when `has_touch` and either HID capability are true. The action catalog
  exposes Mouse Button and Gamepad with either backend, without requiring touch.
  All HID output follows the selected `keyboard_transport`, without fallback.

**Action Catalog:**
- Add `?catalog=1` to request the optional `catalog` array. The bare `/api/info` response omits it to keep startup and polling responses small.
- Display builds with PSRAM also return `list_sources` for catalog requests.
  Each source has a `token`, `title`, and `fields` array describing field
  names, types, descriptions, and whether they are optional. The List editor
  uses this metadata to offer sources available on that device.
  Field types are `string`, `number`, `boolean`, or `scalar` for mixed scalar
  values. `[health:metrics]` supplies raw health values and optional severity
  through this collection metadata, not the scalar health-key catalog.
- The catalog is generated by enumerating registered `ActionTypeDef` descriptors.
  An owner's `describe()` supplies group and label, and `available()` controls
  support. Each operation describes its ID, execution policy, and typed arguments.
- `bthome` is available with `HAS_BLE || HAS_BLE_HID`
  and keyboard transport. **Connectivity > Send BTHome event** uses
  `{"op":"bthome.send","args":{"button":4,"event":"long_press"}}`. `button` is an
  integer from 1 to 10; `event` is `press`, `double_press`, or `long_press`.
  Both selectors use registry-authored generic
  editor metadata shared with MCP. The main-loop-owned `bthome_events.cpp`
  sends unencrypted BTHome v2 advertisements with all ten button positions,
  a per-activation packet ID, and device-wide configurable bursts (defaults:
  350 ms at 100 ms intervals, +9 dBm). It
  initializes the core BLE backend lazily; the opt-in NimBLE-Arduino
  [broadcast profile](build-and-release-process.md#ble-backend-and-broadcast-profile) prepares the host
  before Wi-Fi in Always-On and Offline modes (or when normal runtime starts after setup).
  The core backend pauses/restores HID advertising without disconnecting
  its host, and uses nonconnectable NimBLE GAP advertising even when GATT
  connection slots are full. Its four-entry waiting FIFO rejects newest on
  overflow; queue admission is synchronous, not remote completion. OTA activity
  and epoch changes cancel pending work.
- MCP's `system_command` maps `wifi_connect`, `wifi_disconnect`, `wifi_off`,
  `ap_enable`, and `ap_disable` to the typed Wi-Fi operations registered by
  `system_action.cpp`. It does not provide a `wifi_reconnect` alias. Admission
  holds the existing network-transition guard, excluding OTA/config writes;
  duplicates are no-ops and conflicts fail without cancelling the current work.
  The main-loop Wi-Fi owner starts one transient FreeRTOS worker for radio
  transitions, using a 6 KiB internal stack because initialization can touch
  flash/NVS. A manual Connect retains that worker until association completes or
  times out, permitting teardown without another allocation. The main loop owns
  readiness and the ten-second association deadline, which starts after radio
  initialization, any host-side scan, and `WiFi.begin()`. The worker reuses the boot
  strongest-AP selector and directed BSSID/channel connection, falling back to
  SDK selection if scanning cannot select an AP. On ESP32-P4, the coprocessor
  scans all channels and prefers the strongest matching AP during association,
  without a host-side scan or BSSID pinning. There is no synchronous scan or blocking
  association wait on the main loop.
  Worker resources are released after task deletion; normal online boot still
  uses its optimized early initialization and strongest-AP selection.
  Offline uses normal automatic recovery without outage reboot.
  Portal initialization explicitly initializes the software TCP/IP stack before
  opening the AsyncTCP listener, including on Wi-Fi-free Offline boots. This
  creates software networking resources but does not enable the Wi-Fi radio;
  those resources remain available for later Connect or Enable AP commands.
  Live AP operation neither replaces the pad nor changes power/portal-idle mode.
  `wifi_off` shuts down either station or AP access, including captive DNS and
  mDNS, suppresses reconnection, and leaves BLE and the saved operating mode
  unchanged. The transport-specific Disconnect and Disable AP commands remain.
  Health bindings consume a bounded synchronized network snapshot at their
  existing two-second cadence. The network owner refreshes station SSID/IP on
  connection transitions and every two seconds, formatting IPv4 without
  temporary strings; lifecycle states still update on each loop. The snapshot
  hostname is initialized from boot configuration before portal tasks start
  and remains unchanged until reboot, avoiding reads of mutable configuration
  during polling. `health:wifi_state` covers OFF, STARTING,
  CONNECTING, CONNECTED, RECONNECTING, AP, STOPPING, and ERROR. ERROR means radio
  shutdown failed, not an ordinary connection failure followed by successful
  shutdown. `wifi_ssid` and `wifi_ip` expose the active network or AP, while
  `wifi_rssi` is available only for a network connection. `wifi_hostname` is the
  configured hostname; `wifi_ap_active` and `wifi_ap_purpose` expose AP activity
  and INTERACTIVE/RECOVERY purpose. `wifi_last_error` retains network, AP, and
  radio failures until successful connection, AP startup, or reboot.
  Unavailable details return the standard binding fallback. Retired keys
  `wifi_status`, `ap_active`, `ap_ssid`, `ap_ip`, `rssi`, `ip`, and `hostname`
  have no health-binding aliases; HTTP telemetry field names are unchanged.
  AP passwords are not included. Builder titles stay short; value semantics
  live in the generated reference's Wi-Fi states and details section.
- Actions register typed operation and argument descriptors with their owner.
  The shared parser, validator, portal picker, and MCP catalog use those
  descriptors. Fixed arguments are literal; eligible dynamic arguments contain
  a `$template` expression that is resolved and checked before dispatch.
- Slider release actions use the normal three-action list and expose
  `[event:value]`; Numeric Rocker adjustment actions expose signed
  `[event:step]`. Event and item context is retained for delayed or confirmed
  suffixes. Home Assistant data is validated as a JSON object after resolution.
- StopWatch builds add the **M5Stack StopWatch** group: `power.charging.set_mode` (`mode`: `off`, `low`, `high`), `device.status_led.set` (`mode`: `on`, `off`), `device.vibrate` (`pattern`: comma-separated vibrate/pause durations such as `20,100,20`, 1-15 positive steps with an odd count and total at most 5000 ms; standalone `0` stops), and `device.shutdown` (no arguments). Vibration has one text field; `duration_ms` is not supported. Charging and LED overrides reset at boot; vibration does not pause the action list, and shutdown never resumes its remaining actions. Shutdown excludes OTA but does not save unsaved edits or flush uploads. The board-local `BOARD_ACTION_SOURCE` module supplies catalog metadata and validation; no board-specific JS, HTML, or configuration API fields are included in other firmware variants.

**Action Editor Ownership:**

The shared `portal_action_editor.js` owns operation discovery, typed argument
rendering and validation, dynamic input, and action-list slots. Catalog
controls provide resource selectors such as screens and sounds. Ordinary new
operations are authored by registering descriptors, not by adding an editor
extension. Unsupported or incompatible action documents are rejected rather
than translated. The Pad Editor makes one exception for opening and importing
older pads: `padResetOlderActions()` removes all action fields from the draft
and stamps `PAD_ACTION_FORMAT_VERSION` before normal validation and the
merge-on-save snapshot. If action fields were removed, the editor shows a
notification and keeps the draft unsaved. Current-format validation failures
and newer or invalid versions remain blocked, except for unavailable operations:
`padPrepareLoaded()` clears each affected list in the draft as a
whole, including its supported operations, matching firmware runtime loading.
Independent lists and non-action settings remain intact; a standalone widget
action is treated as a one-item list. Recovery warnings use bulleted toasts
that stay visible until clicked or navigation to another fragment is accepted.
All toasts can be dismissed by clicking them; other notifications still close
after five seconds. The editor stays dirty until Save Pad. A missing catalog is an error,
not evidence that operations were removed. Malformed envelopes and invalid supported-operation arguments still
block loading; save validation remains strict. Recovery never writes a file
until the user saves.

The same preparation mirrors `pad_reset_unavailable_content()`: an unregistered
widget type or an unregistered collection required by its widget becomes a normal button.
Reset widget fields, extension settings, and the button's whole tap and
long-press action lists; retain grid geometry, common labels, and button
appearance. The same warning, dirty-draft, and explicit-save rules apply.
The `widget_catalog` from `/api/info?catalog=1` includes every registered native
widget, even without preview metadata; `collection_required` marks widgets
whose `widget_data_binding` must identify a registered `list_sources` entry.
Recovery includes the immediate saved template before composed validation.
Whole action lists targeting removed Lists are disabled, including across the
template boundary; dynamic targets and navigation to retained Lists remain.
Newly authored input stays strict: write paths recover only saved dependency
copies, using the child's read-only context for template selection. Saving a
child does not rewrite its template. Missing or failed catalogs block recovery;
an uninitialized empty source registry returns HTTP 503 rather than cacheable
metadata. A missing portal editor is not evidence of an unavailable native
widget, and empty or offline collection data
does not cause a reset. Malformed collection tokens remain errors, and raw
write/API validation remains strict.

The action configuration hosts (swipes, boot actions, hardware buttons, timer
expiry, camera motion, shutter session hooks, and darkroom relay
slots) recover unsupported saved documents in their firmware loaders.
After successful JSON decoding, a configuration
validation failure clears the whole host configuration in memory without
writing storage. Hardware button identities
still come from the board. Allocation, storage, and JSON decoding failures
remain errors. GET responses include read-only `config_reset` metadata; when
true, the portal shows a bubble notification and permits editing and saving.
A successful save clears the flag. POST validation stays strict; omit this
read-only flag from submitted configuration.
Alarm snapshots use the same warning-and-save recovery with generation-aware
selection; see the [persistent alarm component](#persistent-alarm-component).
Camera motion GET includes `config_reset` alongside its actions; when actions
are unreadable or cannot be allocated, `actions_error` keeps their editors
unavailable while permitting saves of motion settings without actions.

Action selectors opt into the shared dropdown's searchable mode with
`data-search-placeholder`. The original select remains the source of truth
for loading, validation, and change events. Search only filters the visible
choices; it does not change action values or become part of a pad draft.

Run the action picker, action-list, cycle, timer, and startup host regressions after
action editor changes, followed by asset minification and desktop/mobile checks. The
picker guards the ownership boundary and exercises payload round-trips against
the production catalog.

**Display Fields** (only when `has_display` is `true`):
- `widget_catalog`: Present only with `?catalog=1`. Array of registered widget
  preview descriptors with `type`, `name`, and `icon` (Material Symbol name).
  Optional fields are `second_icon`, `axis_field`, `horizontal_icon`,
  `vertical_icon`, and `default_axis`. This metadata is independent of MCP.
- `display_coord_width` / `display_coord_height`: Display resolution
- `icon_max_dimension`: Largest accepted PNG width or height. The Pad editor
  rasterizes larger icons at this limit and the device scales them to fit.
- `icon_max_png_size`: Maximum generated or retained local PNG size in bytes.
- `icon_max_source_json_size`: Maximum portable source-record JSON size in bytes for browser import/export. Local PNG upload/storage is binary; catalog SVG JSON uploads have a separate 64 KiB limit.
- `available_screens`: Array of `{id, name}` objects; pad screens include custom names from config
- `configured_pads`: Zero-based pad IDs with saved configuration files. Unlike `available_screens`, this excludes unsaved slots. Fetch fresh device info before regenerating all saved icons; ordinary save dependency discovery uses `/api/pad/icon_context` instead.
- `current_screen`: ID of the currently displayed screen

Each widget module defines a `static const WidgetPreview <type>_preview` before
its `REGISTER_WIDGET*` invocation. The registration macros attach it to
`WidgetType`; `widget_preview_catalog_emit()` enumerates the registry for the
portal. The generic grid renderer reads `deviceInfoCache.widget_catalog`, so
adding a widget does not require another JavaScript type-to-icon list. Unknown
types or missing catalogs use a generic extension symbol.

Widget markers use Material Symbols Outlined from the shared Google Fonts
request. They stay hidden until `portalEnsureMaterialSymbols()` confirms font
availability and adds `portal-icons-ready`. Offline, failed, or timed-out
requests leave decorative markers hidden rather than displaying ligature text
or a fallback icon. Configured button labels and images remain visible.
There is no embedded preview font or per-widget font subset to maintain.
`tests/test_portal_pad_preview.js` checks catalog coverage, generic axis handling,
configured content preservation, inherited rendering, and absence of embedded
font payloads. `tests/test_portal_startup.js` covers font-loading success,
failure, and timeout. The `WidgetPreview.CatalogIsAvailableWithoutMcp` host test verifies
native serialization with MCP disabled.

**Health Widget Fields:**
- `health_poll_interval_ms`: Poll interval used by the portal health overlay
- `health_history_seconds`: History window length used by the portal sparklines

**Health History Capability Fields:**
- `health_history_available`: `true` when the device exposes `GET /api/health/history`
- `health_history_period_ms`: Sampling cadence for device-side history
- `health_history_samples`: Configured sample capacity for device-side history

**Display Fields (when `HAS_DISPLAY` enabled):**
- `display_coord_width`, `display_coord_height`: Display driver coordinate space dimensions

### Health Monitoring

#### `GET /api/health`

Returns real-time device health statistics.

The optional `?task=<name>` query adds `task_stack` with
`task`, `minimum_free_bytes`, and `configured_bytes` when the size is known.
Supported case-sensitive names are `audio`, `async_tcp`, `img_local`, `img_fetch`,
`ha_stats`, `LVGL`, and `loopTask`; arbitrary task lookup is not performed.
AsyncTCP samples the request's own task. Audio, local images, remote images,
and HA statistics sample atomically published handles
through their owners; these workers are never deleted during normal operation.
Arduino owns the permanent loop task and provides its configured stack size.
LVGL samples itself through the shutdown-aware display-job bridge, which owns
the result until it is copied back to the request. Existing authentication applies.

An empty `task` returns `400`; unsupported names, including `audio_stack`,
return `404`. A disabled or uninitialized worker returns `503`. The local image
worker is created on demand; requesting its report does not initialize it.
The remote image report uses the existing `img_fetch` worker and its unchanged
16384-byte stack; requesting a report does not initialize it. StopWatch enables
remote images and disables the local image library for hardware validation,
so `?task=img_local` returns `503` on that build.
The `ha_stats` report requires `HAS_HA_HISTORY` and successful data-stream
subsystem initialization. StopWatch enables this feature for hardware validation.
The worker retains its 16384-byte PSRAM-preferred stack and waits for history
hydration requests; the diagnostic query does not initialize it or trigger HA
network requests. Measure after actual Recorder history hydration, including
HTTPS and large responses, rather than relying on the idle post-boot watermark.
LVGL also returns `503` during OTA or when the bridge is busy or cannot complete
within 250 ms. The query does not bypass rendering suspension or shutdown.
`?async_tcp_stack=1` remains a compatibility alias with its original
`async_tcp_stack` response field. An explicit `task` takes precedence when
both parameters are present.

Optional field example:

```json
{
  "task_stack": {
    "task": "audio",
    "minimum_free_bytes": 21704,
    "configured_bytes": 24576
  }
}
```

All sizes are bytes. Peak observed usage is configured bytes minus minimum
free bytes; the watermark covers the task's lifetime and resets at reboot.
This scans unused stack memory only when explicitly requested and can affect
timing. Normal health polling, portal startup, and OTA do not trigger these
health-query scans. Do not poll this diagnostic continuously. LVGL queries are
unavailable during OTA; other task samples during OTA do not cover later
finalization or a subsequent reboot.

**Response:**
```json
{
  "uptime_seconds": 3600,
  "reset_reason": "Power On",
  "cpu_usage": 15,
  "cpu_usage_core_0": 22,
  "cpu_usage_core_1": 8,
  "cpu_freq": 160,
  "cpu_temperature": 42,
  "heap_internal_free": 200000,
  "heap_internal_min": 190000,
  "heap_internal_largest": 110000,
  "heap_dma_internal_free": 48000,
  "heap_dma_internal_min": 32000,
  "heap_dma_internal_largest": 24000,
  "heap_fragmentation": 5,
  "psram_free": 8388608,
  "psram_min": 8350000,
  "flash_used": 1048576,
  "flash_total": 3145728,
  "fs_mounted": true,
  "fs_used_bytes": 123456,
  "fs_total_bytes": 987654,
  "display_fps": 30,
  "display_perf": {
    "lv_timer_us": 250,
    "present_us": 1200,
    "data_stream_us": 50,
    "screen_update_us": 100,
    "cycle_us": 450,
    "lv_timer_peak_us": 500,
    "present_peak_us": 2000,
    "data_stream_peak_us": 100,
    "screen_update_peak_us": 200,
    "cycle_peak_us": 900
  },

  "runtime": {
    "main_phase": "portal",
    "main_age_ms": 4,
    "lvgl_phase": "sleep",
    "lvgl_age_ms": 50,
    "lvgl_extension": null,
    "extension_tick_age_ms": 0,
    "extension_tick_last_duration_ms": 3,
    "extension_tick_max_duration_ms": 8,
    "extension_tick_slow_count": 0,
    "display_lock_held": false,
    "display_lock_owner": "none",
    "display_lock_held_ms": 0,
    "display_lock_waiting": false,
    "display_lock_wait_age_ms": 0,
    "sleep_refresh_attempts": 3,
    "sleep_refresh_attempt_age_ms": 240000,
    "sleep_refresh_complete_age_ms": 240000,
    "async_flush_in_flight": false,
    "async_flush_started_age_ms": 0,
    "async_flush_complete_age_ms": 25,
    "async_flush_errors": 0
  },

  "sensors": {
    "temperature": 21.7,
    "humidity": 39.6,
    "pressure": 995.4
  },

  "heap_internal_free_min_window": 195000,
  "heap_internal_free_max_window": 205000,
  "heap_fragmentation_max_window": 8,
  "psram_free_min_window": 8300000,
  "psram_free_max_window": 8388608,

  "wifi_rssi": -45,
  "wifi_channel": 6,
  "wifi_bssid": "AA:BB:CC:DD:EE:FF",
  "wifi_disconnect_reason": 4,
  "wifi_retry_count": 0,
  "wifi_associated_at_ms": 123000,
  "wifi_last_recovery_ms": 4200,
  "ip_address": "192.168.1.100",
  "hostname": "esp32-1234"
}
```

On MIPI-DSI boards, `heap_internal_largest`,
`heap_dma_internal_largest`, and `heap_fragmentation` use timer-cached
internal-heap measurements that can be up to 30 seconds old. The endpoint does
not report a PSRAM largest-block value on those boards.

**Notes:**
- `display_fps`: update activity per second, normalized by actual elapsed time.
  Direct drivers count LVGL cycles producing flush data; buffered drivers count
  completed `present()` calls. This is not the panel scanout frequency. Quiet
  sampling windows report zero rather than retaining the last active FPS.
- `display_perf`: timing snapshot in microseconds, published approximately once
  per second. `lv_timer_us`, `data_stream_us`, `screen_update_us`, and `cycle_us`
  are averages per LVGL cycle; `present_us` is the average per buffered
  presentation call. Corresponding `*_peak_us` fields are window maxima.
  `cycle_us` measures work while holding the display mutex, excluding lock wait
  and task sleep. Asynchronous presentation overlaps rendering, so its duration
  must not be added to cycle time. Both display fields are API-only, are `null`
  before stats are available or without a display, and report zeros during
  screen-saver rendering suspension.
  When `HAS_DISPLAY_DIAGNOSTICS` is enabled, render samples also include
  `flush_wait_calls`, `flush_wait_us`, `flush_wait_peak_us`,
  `render_flush_wait_us`, and `render_non_flush_us`. Flush and wait timing can
  include driver synchronization and is not necessarily pure CPU rendering.
  Detailed diagnostics are off on every configured board.
- `ble_status`: compact user-facing BLE status with values `disabled`, `ready`, `pairing`, `connected`, or `error`
- `ble_state`: detailed BLE status with values `disabled`, `idle`, `advertising`, `pairing`, `connecting`, `claimed`, `secured`, or `error`
- `ble_name`: configured device name plus ` BLE`; present when the BLE keyboard is initialized
- `keyboard_transport`: active `usb` or `ble` backend, or `none` when Off; present when keyboard support is compiled in. Unlike `/api/config`, this health field reports the running backend, not the saved preference
- `keyboard_status`: `disabled` when Off, otherwise `ready`, `busy`, `disconnected`, or `unavailable`; keyboard reports require a mounted, awake USB host or a secured BLE link
- `cpu_usage`: `null` when FreeRTOS runtime stats are unavailable/disabled
- `cpu_usage_core_0` / `cpu_usage_core_1`: optional current per-core percentages, returned only when runtime statistics are available on a multicore target
- `cpu_temperature`: `null` on chips without an internal temperature sensor
- `fs_mounted`: `null` when no filesystem partition is present; `false` when present but not mounted
- `wifi_rssi`, `wifi_channel`, `wifi_bssid`, and `ip_address`: `null` when not
  connected. They are captured at association time, so health polling does not
  issue ESP-Hosted Wi-Fi queries.
- `wifi_disconnect_reason`: numeric reason supplied by the most recent Wi-Fi
  disconnect event; `null` until one occurs
- `wifi_retry_count`: active reconnect attempts in the current or most recent
  outage; `null` when not connected
- `wifi_associated_at_ms`: `millis()` timestamp for the cached association
  snapshot; `null` when not connected
- `wifi_last_recovery_ms`: duration of the most recent recovered outage;
  `null` when not connected
- `*_min_window` / `*_max_window`: sampled continuously by firmware and returned as a multi-client-safe snapshot (captures short-lived dips/spikes)
- `sensors`: object containing optional sensor values (empty object when no sensors are available)
  and supported battery readings. Battery numeric values expire after three
  sampling intervals without success, excluding observed OTA pauses.
  `battery_status` is text; `external_power_present` is a JSON boolean.
  Invalid/inapplicable status and runtime estimates become `null` immediately.
  Unsupported battery fields are omitted. See the
  [shared battery contract](sensors.md#shared-battery-contract) for units and
  provider-specific sampling.
- `runtime`: last checkpoints from the Arduino main loop and LVGL task, plus
  display-lock ownership and wait state. A growing `*_age_ms` identifies the
  task or lock wait that stopped making progress. `lvgl_extension` identifies
  an active native extension timer callback; otherwise it is `null`.
- `extension_tick_*`: duration telemetry for native extension callbacks. A
  nonzero `lvgl_extension` with a growing `extension_tick_age_ms` identifies
  a callback that did not return. Ticks are skipped while Tier 2 screen saver
  sleep is active.
- `sleep_refresh_*`: periodic screen-saver refresh attempts and completion.
  An attempt without a later completion indicates the main loop blocked while
  refreshing the sleeping display.
- `async_flush_*`: MIPI-DSI legacy partial-rendering DMA2D flush state.
  Synchronous coherent framebuffer presentation does not contribute to these
  counters. A growing
  `async_flush_started_age_ms` while `async_flush_in_flight` is `true`
  indicates a completion callback did not arrive. Detailed diagnostics also add
  completed-count, total, last, and peak transfer durations in microseconds.

#### `GET /api/health/history`

Returns device-side health history arrays for the portal sparklines.

**Notes:**
- Arrays are ordered oldest → newest.
- `uptime_ms` values are monotonic `millis()` at sample time (wraps after ~49.7 days).
- `cpu_usage` entries may be `null` when unavailable.

**Response (example):**
```json
{
  "available": true,
  "period_ms": 5000,
  "seconds": 300,
  "samples": 60,
  "count": 60,
  "capacity": 60,

  "uptime_ms": [120000, 125000, 130000],
  "cpu_usage": [12, 14, 18],
  "heap_internal_free": [190000, 189500, 189000],
  "heap_internal_free_min_window": [188000, 188000, 188500],
  "heap_internal_free_max_window": [195000, 194500, 194000],
  "psram_free": [8300000, 8299000, 8298000],
  "psram_free_min_window": [8298000, 8297000, 8296000],
  "psram_free_max_window": [8301000, 8300000, 8299000]
}
```

History intentionally excludes largest-free-block measurements. Those require
an allocator pool walk, which can interrupt continuous MIPI-DSI scan-out.
`GET /api/health` retains its cached internal largest-block values.

### Persistent Alarm Component

`ALARM_ENABLED` defaults to `HAS_DISPLAY` and can be overridden by a board with
the action framework enabled. It gates the runtime, `alarm` action and binding,
component, assets, and MCP tools. Shared timezone and NTP services are ungated.
The Alarm fragment uses the shared action editor with strict
`alarm_hook_allowed` catalog filtering. Its standalone `/portal_alarms.js` asset
is authenticated and gated with the component.
Hash routing loads only the selected component's advertised assets and waits
before fragment initialization, including on direct links. Home visits do not
fetch the alarm script. Incompatible persisted action formats or hook actions
load disabled defaults with empty hooks and read-only `config_reset: true`
metadata. Both fragments show a warning and keep Save enabled. Saving either
section replaces the incompatible configuration, using defaults for the other
section. Allocation failures still make configuration unavailable.

Synchronous dispatch uses `ActionTypeDef.display_lock_required` to protect UI
work; its conservative default is `true`. Home Assistant service dispatch sets
it to `false` so blocking HTTP requests do not hold the display mutex. Binding
resolution acquires and releases the display lock separately before dispatch.
The alarm manager does not hold a display lock around its hook list.

| Method | Endpoint | Contract |
|--------|----------|----------|
| GET | `/api/component/alarms/config` | Device-wide lateness setting, normalized ID-keyed definition, and read-only `config_reset` |
| POST | `/api/component/alarms/config` | Validated, durable full replacement; maximum 8192 bytes |
| GET | `/api/component/alarms/status` | Configuration values, state/readiness/failures, one-shot target, next occurrence/countdowns, queue acknowledgement |
| POST | `/api/component/alarms/snooze` | Queue snooze for a ringing session |
| POST | `/api/component/alarms/cancel` | Queue cancellation without disabling the schedule |

Phase 3 accepts exactly slot `1` and a device-wide lateness setting:

GET also returns boolean `config_reset` metadata. Full replacements may omit
it; a supplied boolean is ignored and cannot request a reset.

```json
{
  "action_format_version": 1,
  "lateness_minutes": 360,
  "1": {
    "enabled": false,
    "hour": 7,
    "minute": 30,
    "weekdays": 62,
    "snooze_minutes": 9,
    "auto_dismiss_minutes": 30,
    "on_ring": [],
    "on_stop": []
  }
}
```

Weekdays use Sunday bit 0 through Saturday bit 6. Nonzero masks repeat weekly;
zero means one-shot at the next valid local occurrence, usually today or tomorrow.
The portal updates its once/weekly summary as settings change. Status includes
`enabled`, `once_epoch` (zero if unresolved or absent), and `once_local` (device-local
`YYYY-MM-DD HH:MM`, empty without a target). Status refreshes only on load/save.
Hours are 0-23, minutes 0-59, and both durations are 1-1440 minutes. Hook arrays
use the existing three-action limit. Every write path rejects unavailable,
unknown, pausable, or invalid actions; oversized string payloads are not silently
truncated. Other action lists retain their continuation behavior.

`alarm_manager` owns runtime transitions on the main loop. REST and MCP writes
cross the main-loop bridge, controls enter a bounded command queue, and readers
copy mutex-protected snapshots. Ring/stop hooks are snapshotted per session and
dispatched outside the manager lock, with display locking when available.
Synchronous hook failures do not prevent attempts of subsequent hooks. Alarm
Home Assistant hooks execute bounded HTTP requests directly; ordinary button
actions retain queued delivery.

Alarm operations include setting and adjusting time, enabling, disabling,
toggling, and weekday controls. Their typed arguments appear in the shared
operation picker; a Numeric Rocker can provide `[event:step]` dynamically for
an adjustment. MCP uses the same command validation and queue. Config
commands default to ID 1; ID 0 is reserved for active-session controls.
Queued mutations serialize the current definition, alter only the selected
fields, and use shared validation/apply logic with portal edits. The four-entry
queue processes one command per loop without coalescing adjustments. Settings
apply live, then save once after 10 seconds without a substantive change, using
monotonic time. No-ops do not slide the deadline. Failed delayed saves retain live
settings and retry after 10 seconds; OTA defers writes. Explicit
`alarm_config_save_raw` calls remain durable before applying, including flushing
an identical-to-live dirty definition without disturbing the session. Scheduler
occurrence checkpoints persist immediately and clear pending settings when
successful, avoiding a redundant delayed write. Ordinary scheduler ticks do not
write. Dispatch only acknowledges acceptance; status exposes `pending_commands`
and `completed_commands` for queue-wide processing, and `save_state` for delayed
durability (`pending`, `saved`, or `failed`). `command_error` and `command_message`
also report delayed save failures. Reboot or power loss before verification can
lose pending settings.
Queue-full submissions are rejected and reported through command failure status.

Forecasts are cached by wall-clock minute and relevant state changes, not
computed by binding resolution. Status exposes `next_epoch`, `next_local`,
`next_seconds`, `snooze_seconds`, `dismiss_seconds`, and `next_ring_seconds`.
The combined countdown is the earlier schedule/snooze deadline, zero while
ringing. Numeric absent values are zero in JSON; `next_available`,
`snooze_available`, and `next_ring_available` disambiguate them. Binding dates,
epochs, and countdowns are empty when absent, with explicit `ON`/`OFF`
availability flags. See the [pad binding reference](../pad-editor-guide.md#alarm-binding)
for every key. This adds no dedicated screen/pad and does not expose duration or
hook editing on the device.

The shared time service requires current-boot SNTP synchronization. Local-time
conversion and explicit binding timezone overrides share a mutex around `TZ`.
The alarm configuration root requires device-wide `lateness_minutes` (0-10080
whole minutes, default 360), alongside slot `"1"`. The setting is stored with
alarm snapshots, not NVS, and exposed by the portal, component-config REST/MCP
paths, and alarm status. Zero permits only on-time scheduled delivery.
Startup retains the saved eligibility fence and reconciles after current-boot
synchronization. Enabling and substantive edits establish a next-full-minute
fence, or a pending fence when time is unavailable. The resolved fence is saved
when synchronization arrives. Snapshot timezone mismatches and runtime timezone
changes establish a new fence. A lateness-only edit preserves the fence and
session. Only the newest eligible occurrence within the inclusive configured
window is considered, across startup, clock corrections, and live delays.
Calendar lookup covers the bounded seven-day window, stopping at the latest
valid occurrence; it does not replay a backlog. The first DST fold is used,
gaps are skipped, and handled history survives edits and backward clock changes.
Snooze and auto-dismiss use monotonic time; each ring start resets its timeout.
An overdue snooze beyond five minutes expires rather than ringing late; this
session rule is separate from scheduled-occurrence recovery.

Persistence uses `Storage` and alternating `/config/alarm_a.json` and
`/config/alarm_b.json` snapshots. Each bounded envelope includes schema version,
generation, config, handled epoch, one-shot epoch, eligibility fence, timezone,
and CRC32. Schema 3 has no
migration from earlier development snapshots. The inactive file is written,
flushed, closed, and re-read before becoming active. A failed config save does
not apply changes. An invalid newer snapshot falls back to the valid older one
and reports degraded storage; two invalid snapshots leave the default disabled.
If the newest checksum-valid snapshot has incompatible actions, defaults are
applied in memory without changing either file. Its generation and active slot
are retained so an explicit save, even of unchanged defaults, writes a newer
verified replacement to the other slot. Older incompatible snapshots do not
invalidate a newer compatible replacement on reboot. `config_reset` clears
only after successful persistence and is not stored in the snapshot.

One-shots persist a fixed epoch when enabled settings are saved. Without synced
time they persist an unresolved target and resolve it once time is ready and OTA
is inactive. Identical saves keep the target; substantive edits choose a new
one. Reboot and timezone changes retain the instant. A target before the arming
fence or outside the grace is disabled, not rolled forward. Initial triggering
atomically records history, clears the target, and disables the definition
before dispatch; snooze uses the retained session and does not consume again.
Consumption-write failures do not suppress ringing: the target is consumed in
RAM and the failed snapshot is retried after ten seconds. Unresolved one-shot
targets also remain scheduled in RAM if their initial checkpoint fails.

Weekly handled-occurrence history is saved before ring dispatch. If that save
fails, the alarm still rings with RAM deduplication and degraded-storage status.
Failed occurrence records share the ten-second persistence retry path, not
per-tick writes. Exactly-once external effects cannot be guaranteed: a crash
after a successful history save but before dispatch can lose a ring, while a
failed weekly or one-shot history save followed by reboot can duplicate one. Filesystem loss is
not recovered from NVS or another medium.

OTA defers hooks and persistent writes. Interrupted hook lists retain their
remaining suffix, while cancel, edits, and replacement invalidate stale pending
rings. Cleanup runs before a replacement ring, and lateness remains bounded.
Alarm audio work carries session-generation and OTA-epoch guards so canceled
or stale queued work cannot later resume. Already-started external effects are
cooperatively stopped where supported, not rolled back.

Serial diagnostics use the `Time` and `Alarm` tags. INFO logs report timezone,
NTP startup/synchronization, loaded or saved settings, readiness, ring starts,
controls, and hook dispatch/results. WARN logs identify rejected saves, expired
pending rings, and empty ring action lists. With `LOG_LEVEL=4`, enabled alarms
also emit a DEBUG scheduling snapshot at most once per minute, plus snapshots
after configuration, readiness, or OTA changes. Its `blocked` field explains
readiness, weekday, arming, handled-history, cleanup, and grace-window guards;
the snapshot includes local time, Sunday-based weekday index, and epoch values.
Hook payloads are not logged. Capture both tags from boot through the expected
trigger when investigating an alarm that does not ring.

### Timezone Settings

The ungated `timezone` component owns the dedicated Device fragment. Its city
options reuse the time service's 61-entry Olson-to-POSIX catalog rather than
embedding another table in portal assets. Geographical optgroups expose city
names; only Custom exposes a raw rule. Selection previews without saving,
and Save writes `timezone` through `/api/config?no_reboot=1`.

| Method | Endpoint | Purpose |
| --- | --- | --- |
| GET | `/api/component/timezone/catalog` | Return `cities` entries with `name` and `posix` |
| GET | `/api/component/timezone/preview?timezone=<encoded-rule>` | Return `epoch`, `local_time`, `utc_offset`, and `ready` |

Both routes use component authentication. Preview validates the supplied rule,
formats one device epoch under the shared timezone mutex, and restores the
authoritative timezone without changing its generation or alarm state. Invalid
input returns `400`; formatting failure returns `503`. The browser discards stale
preview responses and does not poll.

The Alarm fragment displays readiness and storage/action warnings on load and
after saves, without recurring polling, live Ringing/Snoozed indicators, or
Snooze/Cancel buttons. REST and MCP alarm controls remain available. The shared
action editor advertises Alarm Control, Loop Tone, and Loop MP3 in Alarm while
regular sound playback remains in Audio. Catalog-driven MP3 fields reuse the
sound library and retain missing saved file names.

### Coffee Scale brew history

`POST /api/scale/tare` and `POST /api/scale/calibrate` return HTTP 202 with
`accepted: true` and an `operation_id` when admitted. Calibration accepts
`known_weight_g` in a JSON body. Busy, unavailable, or persistence-pending
requests return HTTP 409. `GET /api/scale?operation_id=<id>` returns the
correlated `pending`, `sampling`, `persisting`, `succeeded`, or `failed`
state and an error string. Unknown or expired IDs return HTTP 404. Success
includes persistence; a newer update to the measured field can supersede an
operation. The Scale fragment polls its own ID until a terminal state.

`GET /api/brews` returns summary records with `count` equal to the number
emitted and `skipped` for unreadable or invalid records. Series remain available
from `GET /api/brews?id=<id>`. `POST /api/brews/import` returns `imported`,
`invalid`, and `failed` counts. A partial import returns HTTP 207 with
`ok: false`; a complete import returns HTTP 200 with `ok: true`. Each record
reserves its ID before publishing its verified file; a failed commit may leave
an ID gap but does not publish an incomplete record. Retry only failed records.
Retention cleanup failure does not undo a successfully saved brew.

Template uploads use guarded atomic replacement and a synchronized registry
swap. Deletion removes the file before publishing the replacement registry.
Neither operation resets a running brew; it retains its original snapshot.
A storage or cleanup failure returns an error and leaves the current registry
unchanged. If only backup cleanup failed after replacement, the saved change
can appear after restart; retry the operation after repairing storage.

### Configuration Management

#### `GET /api/config`

Returns current device configuration (passwords excluded).

When `HAS_EXTERNAL_DATA` is enabled, `external_data` contains each source's
`name`, `url`, `refresh_seconds`, `state`, optional `age_seconds`, and
sanitized `error`. URLs are visible in the portal and configuration API; avoid
including sensitive tokens or API keys.
POST accepts an `external_data` array of source objects with `name`, a nonempty
`url`, and `refresh_seconds` from 1 to 86400 seconds. An empty array deletes all sources. Omitting the array leaves it
unchanged. Validated source changes apply after successful persistence without
reboot when `no_reboot=1` is used.

External HTTPS uses the Arduino ESP32 built-in CA bundle on core 3. Older cores
use a legacy-format snapshot of the Arduino ESP32 3.3.12 trust anchors, compiled
only when external data is enabled. Keep that snapshot current when updating
the project's supported trust anchors; it adds approximately 67 KiB of flash.
The worker checks a 30-second fetch deadline and OTA/configuration changes
between network operations and while reading. DNS, connection, TLS, and write
calls can delay those checks, so the deadline and cancellation are best effort.

`backlight_brightness` and `audio_volume` are the saved levels. When their
capabilities are available, `current_backlight_brightness` and
`current_audio_volume` report the selected runtime levels. Brightness excludes
the screen-saver fade or temporary sleep level.

`PUT /api/component/display/brightness` accepts `{"brightness": 0-100}` and
`PUT /api/component/volume/level` accepts `{"volume": 0-100}`. Both change
the current level without saving. The brightness endpoint also permits zero for
temporary blanking. A configuration POST can set `save_current_brightness` or
`save_current_volume` to `true` to persist the corresponding current level;
the brightness must meet the configured user minimum. Other omitted level
fields retain their saved values. The `save_brightness` and `save_volume`
actions persist only their respective current level.

The `timezone` field defaults to `UTC0`. `POST /api/config?no_reboot=1` accepts
supported Olson names or validated POSIX TZ rules, including explicit transition
rules for DST. Successful changes apply live and dismiss/rearm an active alarm;
unqualified time bindings use the same setting. Failed saves retain the previous
timezone and alarm session.

**Response:**
```json
{
  "wifi_ssid": "MyNetwork",
  "wifi_password": "",
  "wifi_password_set": true,
  "device_name": "esp32-device",
  "device_name_sanitized": "esp32-device",
  "fixed_ip": "",
  "subnet_mask": "",
  "gateway": "",
  "dns1": "",
  "dns2": "",

  "power_mode": "always_on",
  "duty_cycle_wake_seconds": 120,
  "portal_idle_timeout_seconds": 120,
  "wifi_backoff_max_seconds": 900,
  "ble_burst_count": 3,
  "ble_adv_interval_ms": 100,
  "bluetooth_tx_power_dbm": 9,
  "bluetooth_active_tx_power_dbm": 9,
  "bthome_event_burst_ms": 350,
  "bthome_event_adv_interval_ms": 100,

  "basic_auth_enabled": false,
  "basic_auth_username": "",
  "basic_auth_password_set": false,

  "mcp_enabled": false,
  "mcp_control_enabled": false,
  "mcp_token_set": false,

  "backlight_brightness": 100,
  "display_rotation": 0,
  "screen_saver_backlight_only": false,
  "epaper_render_mode": "grayscale",
  "epaper_bw_conversion": "threshold",
  "epaper_bw_threshold": 128,
  "epaper_binding_refresh_interval_ms": 1000,
  "epaper_min_refresh_interval_ms": 250,
  "epaper_refresh_clock_on_minute_boundary": true,
  "epaper_full_refresh_threshold": 10,

  "screen_saver_enabled": false,
  "screen_saver_timeout_seconds": 300,
  "screen_saver_fade_out_ms": 800,
  "screen_saver_fade_in_ms": 400,
  "screen_saver_wake_on_touch": true,

  "audio_volume": 50,
  "audio_idle_mute": true,
  "audio_wake_delay_ms": 120,
  "tap_beep": "",
  "lp_beep": "",

  "ha_url": "",
  "ha_token": "",
  "ha_token_set": false

}
```

**Notes:**
- Some fields are build-time gated.
  - Display-related fields (backlight + screen saver) are present when `HAS_DISPLAY` is enabled.
  - `screen_saver_backlight_only` is true on legacy timeout-only targets,
    such as Inkplate6flick-interactive, with instant lighting transitions. Their
    portal moves the timeout and wake binding into Brightness and omits
    the Screen Saver navigation component. On these targets,
    `screen_saver_enabled` is always reported as true; set the timeout to `0`
    to disable automatic backlight shutdown.
  - `screen_saver_keeps_panel_awake` is a read-only build capability derived
    from `SCREENSAVER_KEEP_PANEL_AWAKE`. It keeps the panel controller and
    rendering active while the screen saver turns off the lighting, and skips
    panel sleep/wake commands. On JC3248W535 it is true independently of the
    legacy policy: Screen Saver retains its enable checkbox, configured
    Fade In/Fade Out durations, idle pad, and wake controls. The portal changes
    only the display-sleep wording to backlight-off wording.
  - Audio-related fields (`audio_volume`, `audio_idle_mute`,
    `audio_wake_delay_ms`, `tap_beep`, `lp_beep`) are present when `HAS_AUDIO`
    is enabled. `caps.audio_amplifier_mute` reports whether the selected driver
    has a board mute callback, including expander-based controls. The Volume
    fragment shows its Amplifier section only when this capability is true.
    `GET /api/info` exposes the same support as `has_audio_amplifier_mute`.
  - Other feature-specific fields may be present depending on firmware configuration.
  - Every credential represented in `GET /api/config` is returned as an empty
  string. Its companion `*_set` or `*_configured` boolean states whether a
  value is stored, allowing the portal to show `Saved` without retrieving the
  secret. This includes WiFi, Home Assistant, and Basic Auth credentials.
  The e-paper service endpoint follows the same write-only pattern with
  `epaper_service_token_set`.
- `ha_url` and `ha_token` support entity lookup and chart history. Voice
  replies need the URL without a token. Live bindings and button actions use
  ESPHome; URL/token access is not a fallback. The token is never returned by
  `GET /api/config`. The URL supports 127 characters and the token supports
  183. The URL and token are persisted as separate NVS strings, so a failed
  flash write can leave one updated. If a config save fails, the config API
  restores the prior in-memory URL/token pair.
- With `HAS_HOME_ASSISTANT`, `GET /api/config` returns `ha_api_status` for this
  boot, `ha_api_key_set` for the saved key, and an empty `ha_api_key`. MCP
  `get_config` reports only `ha_api_key_set` for the connection.
- The native ESPHome API starts without a saved key. In that state, mDNS
  advertises zero-PSK provisioning and the API accepts unencrypted ESPHome
  connections. Home Assistant 2026.9 or later provisions a key over an
  encrypted connection using the all-zero setup key. The device restarts after
  saving it; subsequent connections require the saved key. The portal can
  create a key manually for older Home Assistant versions or failed discovery.
  Duty-cycle wakes skip the native API while unpaired and reject key changes;
  pairing requires Always-On or Config mode.
- `POST /api/ha/key`, with `X-Portal-Key: reveal`, returns `{"key":"<base64>"}`.
  This explicit Reveal/Copy operation uses the portal authentication gate and
  returns `Cache-Control: no-store`; it is unavailable without native support.
  A missing key returns 503. It does not disclose the HA token. Portal access
  without a password, including recovery access, also permits key retrieval.
  Setting or clearing a key through `POST /api/config` takes effect after
  restart. The portal's **Reset pairing** control clears the key and marks
  restart pending; deleting an automatically paired device in Home Assistant
  also clears its provisioned key.
- With `HAS_HA_VOICE`, `GET /api/config` also returns `ha_satellite_status`.
  Builds with `HAS_SOUND_PLAYER` additionally return the saved
  `ha_satellite_allow_start_conversation` and boot-latched
  `ha_satellite_allow_start_conversation_active` booleans.
- `ble_burst_count` and `ble_adv_interval_ms` are present only when `HAS_BLE`
  is enabled. These timings remain sensor-only, stored in NVS and also
  exposed by MCP `get_config`.
- `bluetooth_tx_power_dbm` is the shared saved power in signed dBm, exposed
  by the API and MCP `get_config` on supported backends. The API also returns
  `bluetooth_active_tx_power_dbm`, the boot-latched selection, so pending-reboot
  feedback survives fragment reloads. `caps.bluetooth_tx_power` reports support;
  hosted HCI omits the power fields and shows a co-processor-control notice.
- `bthome_event_burst_ms` and
  `bthome_event_adv_interval_ms` are present with `HAS_BLE || HAS_BLE_HID`,
  also exposed by MCP `get_config`. `caps.bthome_events` reports this
  capability independently of keyboard transport. The `bluetooth` nav component
  registers under Connectivity and serves `bluetooth.fragment.html` through
  the normal section API; the component and HTML asset share that gate.
- MCP fields (`mcp_enabled`, `mcp_control_enabled`, `mcp_token_set`) are present when `HAS_MCP` is enabled. The MCP bearer token itself is never returned — only `mcp_token_set` (boolean) indicates whether one has been generated. A `caps.mcp` flag in the capability map reflects the build flag so the portal can hide the MCP card when compiled out.

Keyboard builds expose `keyboard_transport` (saved preference),
`keyboard_active_transport` (running backend), and `keyboard_status`.
`keyboard_layout` is the saved host layout ID: `us`, `us-intl`, `gb`, `fr`,
`be`, `de`, `es`, `it`, `pt`, `br`, `se`, `fi`, `no`, `dk`, `ch-de`, `ch-fr`,
`pl`, `cz`, `tr`, or `hu`.
`keyboard_active_layout` reports the running layout. Layout defaults to US,
is persisted in NVS, and applies after reboot to both USB and BLE. Changing it
does not migrate macros or add compatibility warnings.
Names, IDs, and character mappings share one read-only catalog in
`keyboard_layout.cpp`. All layouts use the same bounded one/two-stroke lookup
and inherit verified US-equivalent ASCII entries. Mapping tables require no
heap allocations. References use the corresponding XKB basic PC variants,
except `us-intl` uses `us(intl)`, `br` uses `br(abnt2)`, `fi` uses `fi(classic)`,
`ch-de` uses `ch(basic)`, and `ch-fr` uses `ch(fr)`. Dead-key recipes use
the XKB `C.UTF-8` compose reference. The built-in catalog has no custom-layout
configuration path.
`caps.usb_hid` and `caps.ble_hid` describe compiled support, not host connection.
All keyboard builds default to Off (`none`) and persist selection. The selector
offers Off plus compiled transports, including on single-backend boards.
Explicitly saved USB/BLE choices remain unchanged; devices without a saved
choice become Off after updating. With neither backend compiled, keyboard
fields, navigation, and the key action are absent. The `hid` fragment displays
**Keyboard, Mouse & Gamepad** in both navigation and the fragment heading. The transport
note explains that USB or BLE enables keyboard, mouse, and gamepad control,
and Off disables all HID output. Its active connection section follows the
running backend, not the selector. Save is disabled for an unchanged preference; a saved preference
that differs from the active backend displays a pending-reboot message.
USB-only builds omit the BLE pairing and bond-detail markup from the embedded
HID fragment; BLE-capable builds include it through the `HID_BLE` partial.

`POST /api/config` accepts `keyboard_transport: "none" | "usb" | "ble"` when
keyboard support is compiled; USB/BLE choices require their compiled backend.
Invalid or unsupported values return 400; a transport change
while busy returns 409, before configuration mutation. Saving does not switch
the running stack: fragment saves use `no_reboot=1` and the existing reboot hint.
The old `ble_enabled` toggle is removed; no migration is provided.

`POST /api/config` validates `keyboard_layout` before configuration mutation;
invalid or unsupported values return 400. The existing HID fragment saves
transport and layout together.

The health response
includes `keyboard_layout`, `keyboard_output_status`, `keyboard_completed_bytes`,
and `keyboard_total_bytes`. Output states are `idle`, `running`, `completed`,
`cancelled`, `disconnected`, `ota`, `timeout`, and `report_failed`.
Counters describe executed source bytes, not host insertion confirmation.

`keyboard_hid.cpp` owns a single atomically published request and polls the
shared `key_sequence_executor.cpp` from the main loop. USB and BLE only deliver
checked raw reports. Lifecycle epochs prevent replay or delivery to a new
session; cancellation, failed reports, OTA, and the continuation deadline fail
the action suffix. There is no fallback, broadcast, or live transport switching.
Neutral recovery sends at most one report per loop pass. USB keyboard report
lock and completion waits each use a 5 ms timeout. Mouse reports use nonblocking
TinyUSB submission after validating their connection and OTA epochs, so Arduino's
semaphore wait cannot delay a stale mouse snapshot until a later session.
Unaccepted reports remain queued; accepted reports are acknowledged once.
Neutral mouse release is permitted during OTA. Already-submitted reports cannot
be recalled, and keyboard boot protocol does not carry mouse reports.

Mouse and gamepad state layers share the keyboard backend's readiness and
connection epoch. Their generations also reset on transport identity changes,
even when the two backend epochs match. BLE uses dedicated encrypted/bonded-owner
GATT input reports (mouse ID 3, gamepad ID 4), with signed 8-bit pointer/wheel/pan
deltas and the same 13-byte gamepad payload as USB. BLE submission validates
connection/OTA epochs and gamepad generation, permits neutral OTA recovery,
and acknowledges only accepted notifications. Reconnect clears cached pointer
reports and restores report protocol. Hosts must forget and re-pair after the
report map changes; no old-descriptor compatibility path is retained.

The shared macro workspace is allocated on the first accepted request, not at
boot or connection time. PSRAM workspaces are retained for reuse until reboot;
internal-only workspaces are freed when the request completes or aborts, before
request ownership is released. The workspace holds the
executor's single owned source and parsed macro steps; only active
request metadata remains in static internal RAM. Boards with PSRAM allocate the
workspace there; boards without PSRAM use internal RAM. Allocation failure
rejects the request without leaving the keyboard busy, and does not fall back
to internal RAM when PSRAM is present. Off allocates no macro workspace.
Source and parsed steps are cleared after completion or rejection, even when
the allocation is retained. `keyboard.type` snapshots and prevalidates at most
2,048 UTF-8 bytes, then emits at most two strokes per character incrementally.
It does not build a per-character report array. Its stroke-count-derived
deadline also overrides that request's continuation watchdog, retaining a
five-minute ceiling. `keyboard.send` keeps its 255-byte limit and 60-second
deadline. Both validate supported quoted/literal text before output.
`keyboard.cancel` requests cancellation through an atomic epoch;
the loop owns release reports and continuation completion.
See the [HID user guide](../user/integrations/keyboard-mouse-gamepad.md) for
layout variants, character support, controls, and caller-managed chunking.

Native USB requires `HAS_USB_HID`, `USBMode=default`, and `CDCOnBoot=default`.
Arduino `Serial` provides UART0 logging at 115200 baud; no explicit CDC instance
is registered. Configuration loads before `usb_hid_init(device_name, enable_hid)`
starts USB, and the function returns without starting USB when HID is disabled.
The USB product name is the
friendly name plus ` USB`; BLE advertises the friendly name plus ` BLE`.
The saved device name is unchanged. USB manufacturer follows branding, and
serial is stable chip-derived identity.
Name changes require reboot. HID objects are constructed only when USB is
selected, before enumeration: USB mode exposes keyboard, consumer HID, relative
mouse, and gamepad. BLE and Off modes do not start native USB. On dual-USB-C P4
boards, native USB/OTG serves HID and the USB-UART connector serves flashing and
diagnostics; see the [user connector guide](../web-portal-guide.md#keyboard).
Off skips BLE keyboard initialization,
rejects key actions, and reports `keyboard_status: "disabled"`. Independent BLE
telemetry and BTHome button events remain available. Ending HID reports cannot remove its descriptors,
so this change also requires reboot. Windows may retain disconnected entries.
USB is compiled for `jc1060p470c`, `jc1060p470c-sd`, `jc4880p433`,
`jc4880p433-sd`, `jc3248w535`, `jc3636w518`, `jc3636w518-sd-usb`,
`esp32-p4-lcd4b`, and `esp32-p4-lcd4b-sd`.
JC3248W535 disables BLE HID and uses native TinyUSB without a CDC console;
serial diagnostics use UART0 at 115200 baud. Native USB flashing requires
download mode when no runtime serial port is available.
JC3636W518's internal-storage target remains USB-only. The SD targets select
no HID, USB, or BLE; all disable independent
`HAS_BLE` telemetry. The BLE variant uses the core backend, and all retain the
same native TinyUSB FQBN with no runtime CDC console.
The other JC4880 variants and LCD4B Voice
explicitly disable inherited USB HID support and keep their existing serial
build options. Only `jc1060p470c-sd` has hardware validation so far; the other
targets still require connector/power checks and host testing. Compiled USB
support retains TinyUSB's static internal RAM even when keyboard
output is Off, but does not start the USB runtime. Review the core VID/PID distribution policy before release;
no custom IDs are assigned.

The Mousepad widget is registered only with `HAS_DISPLAY && HAS_TOUCH &&
(HAS_USB_HID || HAS_BLE_HID)`. Its `widget_mousepad_sensitivity` JSON field accepts finite
values from 0.1 to 5, defaulting to 1. `widget_mousepad_acceleration` accepts
finite values from 0 to 5, defaulting to 0/off; it amplifies fast movement
independently of sensitivity. `widget_mousepad_movement_threshold` accepts
finite values from 0-12 device pixels, defaulting to 3 when missing.
Movement beyond this distance starts pointer movement, including during a button-zone hold;
midpoint travel uses the same threshold for two-finger scrolling. Zero removes
the dead zone. `widget_mousepad_reverse` is boolean (default false), and
`widget_mousepad_inertia` is 0-5 (default 0/off), following Scrollpad direction
and coasting conventions. Sensitivity applies to pointer and scroll travel;
acceleration applies only to pointer movement. `widget_mousepad_buttons` is
boolean (default false), enabling left/right hold zones in the bottom 20%.
The zones use unfilled rounded dashed text-color outlines; a held zone has a
thicker outline. `widget_mousepad_back` is boolean (default false), adding
a top-left Back button that consumes its touches without mouse output and
uses existing screen history, with no fallback when history is empty.
`widget_mousepad_back_size` accepts an integer from 1 to 512 device pixels
(default 44) for its side length. The visible button and touch target shrink
to fit the mousepad's content area; the centered arrow scales proportionally.
The editor exposes this as **Back button size (px)** beside **Show Back button**.
Pad storage and import/export preserve these fields through the existing raw JSON path. The editor
loads/saves these fields and bounds numeric inputs. Shared widget validation
rejects invalid types, non-finite/out-of-range numbers, and non-boolean toggle
values independently of MCP. Parsing still supplies defaults and bounds values.

Mousepad supports pointer movement, taps, button-zone dragging, and two-finger scrolling.
See the [Mousepad guide](../pad-editor-guide.md#mousepad) for gesture timing,
contact ownership, cancellation, and single-contact behavior.
The editor consumes ordinary
button actions for this widget and hides their controls. MCP advertises its
schema through the widget registry without a separate mouse control tool.

Mousepad, Scrollpad, Gamepad Joystick, and Gamepad Button share
`widget_disable_pad_swipes` (boolean, default false). The editor exposes
**Disable pad swipe actions (entire pad)** only for those widgets; authoring
validation rejects the field on other types. If any configured input widget
enables it, the pad registers no swipe handler, regardless of touch position
or HID readiness. Rebuilding the pad reapplies the aggregate setting.
MCP includes the shared field in each supported widget's capability metadata.

Gamepad Joystick and Gamepad Button use the same display/touch/HID gates and
existing keyboard transport setting, with no new NVS toggle. USB registers
a custom generic-HID gamepad descriptor before startup alongside keyboard,
consumer control, and mouse. Its packed report is 13 bytes: four signed 16-bit
stick axes, two unsigned 8-bit triggers, an 8-bit null-state hat, and 16 button
bits. BLE exposes the same controller over GATT. BLE and Off leave native USB
stopped after reboot; UART logging remains available.

USB HID interface and configuration strings reference the product string,
which uses the configured device name plus ` USB`. Arduino supplies hardcoded
TinyUSB interface labels, so firmware disconnects after descriptor construction,
updates only these string indices, and reconnects before normal operation.
The report descriptors, endpoints, CDC interface strings, and serial identity
are unchanged. Windows can cache earlier device labels.

`gamepad_stick` uses flat `widget_gamepad_stick` (`left`/`right`),
`widget_gamepad_center` (`fixed`/`floating`), `widget_gamepad_dead_zone`
(0-0.9, default 0.1), and boolean `widget_gamepad_invert_x`/`_invert_y` fields.
`gamepad_button` stores exactly one `gamepad` action with `operation:"down"`
in `actions`, with automatic release and no long-press/legacy actions.
Accepted holds notify the pad through `LV_EVENT_VALUE_CHANGED` with a press,
release, or cancellation event code. The pad keeps its existing tap overlay
visible during the hold, reuses the 100 ms release flash, and clears feedback on
cancellation without dispatching ordinary actions. `DISPLAY_DISABLE_ANIMATIONS`
still suppresses the overlay.
Shared pad validation invokes an optional widget validation callback even
when MCP is disabled. The editor hides ordinary action lists for both widgets
and provides a dedicated held-control selector. The shared action editor
emits only the selected control family's target fields. See the
[Gamepad guide](../user/widgets/gamepad.md) for controls and ownership semantics.
`get_capabilities` advertises action/widget schemas plus
`device_config.gamepad` ranges, readiness, the driver `touch_contacts` limit,
and `controller_multitouch` support. `/api/info` exposes
`touch_contact_capacity` (0 without initialized touch, 1 for single-contact
drivers, up to 5 for GT911) and `has_controller_multitouch` independently of
`has_usb_hid`. These fields report software capacity, not verified panel capacity
or current HID readiness. No persisted action/widget fields or settings change.
Gamepad contacts are captured by stable ID; ordinary navigation is canceled
and blocked until all fingers lift. Synthetic taps remain idle-only.
The lean gamepad action catalog also exposes `button_count`; the shared action
editor uses it for button choices and validation. Descriptor dimensions,
native validation, catalog metadata, and MCP capabilities share the constants
in `gamepad_hid_state.h`.

Scrollpad has the same display/touch/USB gates and lifecycle. Its flat widget
fields are `widget_scrollpad_axis` (`vertical` by default, or `horizontal`),
`widget_scrollpad_sensitivity` (0.1-5, default 1),
`widget_scrollpad_reverse` (boolean, default false), and
`widget_scrollpad_inertia` (0-5, default 0/off). An unrecognized axis
defaults to vertical; non-finite sensitivity defaults to 1. The pad editor
loads/saves all four fields and hides/omits ordinary action lists. MCP
describes them through the widget registry. It submits vertical wheel or
horizontal pan steps, not pointer movement or clicks, with a fractional
accumulator at one step per 20 device pixels at sensitivity 1. Reverse flips
the sign; normally finger up scrolls up and finger right scrolls right.

Inertia starts from recent release velocity and decays in the shared main-loop
mouse sender. Higher values coast longer. Touch on either mouse surface, pad
hide/destroy, USB disconnect/reconnect, and OTA stop coasting. Missing or
non-finite acceleration/inertia defaults to 0, and finite values are clamped
to 0-5. Neither feature adds an enable toggle or changes USB descriptors.

The self-registering `mouse_button` action module is available with
`HAS_USB_HID || HAS_BLE_HID` and uses
`{"op":"mouse.click","args":{"button":"right"}}`.
The `button` argument accepts `left`, `right`, or `middle`, either as a fixed
selection or a dynamic value. Validation rejects invalid values. Its catalog
metadata drives the shared portal
selector and MCP action schema. Dispatch returns complete when a click is
accepted by the queue, or failed if unavailable, disconnected, full, in OTA,
or overlapping a drag-owned button. Other-button click releases preserve drag
ownership. No separate transport setting or gesture-enable toggle is added.
It requires neither touch nor a dedicated widget and uses its host's gesture
rules. It does not wait for delivery before the next action in a list.

`mouse_hid_loop()` follows keyboard polling in the main loop and sends at
most one bounded mouse report per pass. Pending pointer and wheel/pan movement
is coalesced and split into signed 8-bit deltas; failed sends retain pending data. Click
button masks are stored in an eight-entry FIFO, with a release between clicks.
Release is retried before subsequent pointer or scroll movement, and connection-epoch changes,
pad hide, or OTA clear queued input and request a neutral report.

Routine macro completions and BLE protocol/control/LED reports log at DEBUG.
Startup and connection/pairing events remain at INFO; aborted macros and
delivery failures remain warnings. There are no periodic keyboard diagnostic
counters. Media keys and extended sleep/reconnect reliability still require
hardware validation.

BLE HID uses bonded Legacy Just Works pairing with LE Secure Connections disabled,
no MITM requirement, and no input/output capability. A usable HID connection
requires both encryption and bonding. Outside the 60-second pairing window,
connection admission requires the recorded owner identity and a stored local
LTK; fresh repeat-pairing requests are rejected. Authentication has a ten-second
timeout, and rejected connections cannot become ready through a late callback.

Legacy pairing avoids the confirmed P4 TinyCrypt DHKey defect in the stock
Arduino ESP32 3.3.12 SDK. It does not protect against a passive observer capturing
the initial pairing and deriving its encryption key. The project keeps the stock
SDK without version-specific pairing behavior; restoration of Secure Connections
after a fixed stable Arduino release is tracked in
[issue #139](https://github.com/jantielens/esp32-macropad/issues/139).

The status-bearing NimBLE authentication callback records failures, and a GAP
listener logs disconnect reasons and pairing completion status without key
material. Ordinary failures preserve the owner and stored bonds. The Arduino
BLE stack handles confirmed missing-key failures by deleting only the affected
peer's stale bond. The HID module permits one reconnect retry within the
current pairing window, never opens a window automatically, and closes it on a
second missing-key failure. **Pair New Device** explicitly clears bonds and
resets recovery. See [BLE pairing](../user/integrations/keyboard-mouse-gamepad.md#pair-ble)
for the host-side recovery procedure.

#### `POST /api/config`

Save new configuration. Device reboots after successful save.

**Request Body:**
```json
{
  "wifi_ssid": "NewNetwork",
  "wifi_password": "password123",
  "device_name": "my-esp32",
  "fixed_ip": "192.168.1.100",
  "subnet_mask": "255.255.255.0",
  "gateway": "192.168.1.1",
  "dns1": "8.8.8.8",
  "dns2": "8.8.4.4",

  "power_mode": "duty_cycle",
  "duty_cycle_wake_seconds": 120,
  "portal_idle_timeout_seconds": 120,
  "wifi_backoff_max_seconds": 900,

  "basic_auth_enabled": true,
  "basic_auth_username": "admin",
  "basic_auth_password": "change-me",

  "mcp_enabled": true,
  "mcp_control_enabled": false,
  "mcp_generate_token": true,

  "backlight_brightness": 70,
  "display_rotation": 1,
  "epaper_render_mode": "bw",
  "epaper_bw_conversion": "blue_noise",
  "epaper_bw_threshold": 128,
  "epaper_binding_refresh_interval_ms": 1000,
  "epaper_min_refresh_interval_ms": 250,
  "epaper_refresh_clock_on_minute_boundary": true,
  "epaper_full_refresh_threshold": 10,

  "screen_saver_enabled": true,
  "screen_saver_timeout_seconds": 300,
  "screen_saver_fade_out_ms": 800,
  "screen_saver_fade_in_ms": 400,
  "screen_saver_wake_on_touch": true,

  "audio_volume": 50,
  "audio_idle_mute": true,
  "audio_wake_delay_ms": 120,
  "tap_beep": "800:80",
  "lp_beep": "600:40 40 600:40",

  "ha_url": "http://192.168.1.50:8123",
  "ha_token": "eyJhbGciOi..."
}
```

**Response:**
```json
{
  "success": true,
  "message": "Configuration saved"
}
```

**Notes:**
- Only fields present in request are updated
- Coffee Scale `scale_cal_factor` and `scale_offset` are strings shorter than
  32 bytes. The factor must be finite and nonzero; the offset must be a signed
  32-bit integer. `scale_smoothing` accepts an integer or single-digit string
  from 0 to 2. Invalid values return HTTP 400 before configuration is changed.
- `audio_idle_mute` defaults to true and keeps the amplifier quiet between
  sounds. False keeps it enabled for lower feedback latency, but idle hiss may
  return. `audio_wake_delay_ms` accepts an integer or integer string from 0 to
  1000 (default 120); invalid values return HTTP 400 before configuration is
  changed. Both settings persist in NVS and apply live through the audio worker.
  The Volume fragment uses its existing Save button with `?no_reboot=1` and
  disables the delay input while idle muting is off, preserving its saved value.
  The delay applies on actual wake transitions, including startup and recovery
  after OTA, not to every sound. Zero skips the wait and can clip short tones.
  Forced muting for OTA and hardware failures is unaffected. The buffer-drain
  and 100 ms idle grace timing remain internal.
- `bluetooth_tx_power_dbm` accepts an integer or decimal integer string:
  `-12`, `-9`, `-6`,
  `-3`, `0`, `3`, `6`, or `9`. Unsupported values return HTTP 400 before any
  configuration fields are updated. Omission leaves the setting unchanged.
  It defaults to +9 and takes effect at shared BLE initialization after reboot.
  Power applies to BTHome button events, HID, and sensor telemetry, not just
  advertising. Hosted-HCI power writes return HTTP 400. Use `?no_reboot=1`
  to save without immediately restarting, as the portal does.
- BTHome event settings accept integer JSON values or decimal integer strings.
  Burst duration
  accepts 100-1000 ms (default 350); interval accepts 20-300 ms (default 100).
  The merged duration must be at least three intervals. Partial updates retain
  omitted fields; booleans, null, fractions, junk, overflow, unsupported
  capabilities, or an invalid merged tuple return HTTP 400 before mutation.
  Shared power and event timing persist together as one five-byte NVS value
  (`bt_settings`), so a failed write cannot persist timing without power.
  Missing records use +9 dBm and 350/100 ms; corrupt records log a warning
  and reset all three values to those defaults. This greenfield format does
  not import the earlier separate power or timing keys.
  Failed Bluetooth writes preserve the prior persisted Bluetooth record,
  event config, and runtime snapshot.
  Successful saves stage a coherent snapshot for the main task without
  initializing BLE. Each queued event captures the latest snapshot at burst
  start; an active burst keeps its original timing. Each Bluetooth card saves
  only its own fields with `?no_reboot=1`. Event timing includes the collapsed
  Advanced interval and requires no reboot; power saves mark reboot pending
  when the saved choice differs from the boot-latched value. Event bursts do
  not override radio power. Sensor timing and HID transport are unchanged.
- Write-only credentials use the same preservation rule: an empty string keeps
  the existing value, while a non-empty value replaces it. `POST /api/config`
  cannot clear a stored credential unless the API documents a clear field.
- `ha_url` is always updated when present.
- With `HAS_HOME_ASSISTANT`, `POST /api/config` accepts `ha_api_key` (32 bytes
  as padded standard base64; empty keeps the saved key) or
  `ha_api_key_clear: true` to remove it. A replacement and removal in one
  request return HTTP 400. Saved changes take effect after restart. The portal
  uses this clear field for **Reset pairing** and retains manual key creation
  for Home Assistant versions before 2026.9.
- With `HAS_HA_VOICE` and `HAS_SOUND_PLAYER`, `POST /api/config` also accepts
  the boolean `ha_satellite_allow_start_conversation` (default `true`). Invalid values
  return HTTP 400 without changing settings. Permission changes take effect
  after restart; the portal marks a reboot pending. Text-only satellite builds
  reject this field.
  Disabling the permission does not disable plain announcements.
- Basic Auth password is never returned by `GET /api/config`.
- `mcp_enabled` / `mcp_control_enabled` are applied live (no reboot needed). Sending `mcp_generate_token: true` mints a new bearer token server-side (hardware RNG); the plaintext token is returned **once** in this POST response as `mcp_token` and never again. Post with `?no_reboot=1` (the portal does) so toggling MCP does not reboot the device.
- In Core Mode (AP mode), Basic Auth settings cannot be changed via `POST /api/config`.
- Interactive E-Paper fields are available only when `HAS_LVGL_EPAPER` is enabled. `epaper_render_mode` is read at boot and requires a restart. The shared intervals, minute-boundary setting, and full-refresh threshold apply live. Binding intervals must be 100 to 60,000 ms and refresh intervals must be 250 to 60,000 ms. An `epaper_full_refresh_threshold` of `0` disables scheduled full refreshes and can increase ghosting. Inkplate grayscale always refreshes the full panel and does not use the threshold.
- `GET /api/config` returns `epaper_supported_render_modes` for Interactive
  E-Paper. CrowPanel returns `["bw"]`; grayscale-capable profiles return
  `["bw", "grayscale"]`. Unsupported `epaper_render_mode` writes return HTTP 400.
- E-paper Presentation exposes `epaper_bw_conversion` (`threshold`, `bayer4x4`,
  or `blue_noise`) and `epaper_bw_threshold` (an integer from 1 to 255, default
  128). Both require restart and are present only with `HAS_LVGL_EPAPER`.
  The threshold level affects only `threshold` conversion. Invalid conversion
  names or threshold levels return HTTP 400 without changing the e-paper
  presentation settings. The portal disables B/W controls for grayscale and
  hides the level for dithering. These fields do not change the font backend
  or E-Paper Frame image rendering.
- Device automatically reboots after successful save
- Web portal automatically polls for reconnection (see [Automatic Reconnection](#automatic-reconnection-after-reboot))

#### `DELETE /api/config`

Reset configuration to factory defaults. Device reboots after reset.

**Response:**
```json
{
  "success": true,
  "message": "Configuration reset"
}
```

**Notes:**
- Device reboots into AP mode after reset
- **No automatic reconnection** - user must manually reconnect to WiFi access point

### Portal Navigation

#### `GET /api/portal/nav`

Returns the navigation tree used by the SPA sidebar. Categories contain sorted component items.

Builds with `HAS_HOME_ASSISTANT` expose the `home-assistant` category with
`ha-overview` and `ha-connection` (Overview and Connections). `ha-voice`
requires `HAS_HA_VOICE`; `ha-camera` requires `HAS_CAMERA`. These nav-only
registrations share the `ha_discovery_component.cpp` aggregation path, with the
same gates as their portal assets.

Configuration loads discard responses from fragments that have been left before
updating shared state or inputs. Overview and Connections share URL/sign-in
and save handling. HA sign-in callbacks return to Overview. Its single setup
card moves from sign-in to device pairing and completion without persisted
wizard progress. Builds without API-dependent features omit long-lived token
creation. Completion requires saved access settings and an observed ESPHome
connection, not a device-side API reachability test. Connections retains manual
key and API settings.

The Sign in, Add device, and Connected indicator marks completed steps and
exposes the current step to assistive technology. Operation dialogs clone the
same indicator; reconnecting remains part of Add device. The wizard validates
the URL on submission, not while typing, and shows the action-permission tip
only after connection.

Both fragments reuse their initial settings response, then poll `/api/config`
without reloading editable fields. They poll while mounted, including in a background tab,
so existing portal activity keeps a battery setup session awake
while the user pairs in Home Assistant. Fragment leave aborts the request and
clears timers; window focus refreshes status immediately. During an active
pairing attempt, loss of device access opens the existing operation dialog.
The dialog closes when the device returns; setup completes when HA connects.
Pairing waits offer retry after two minutes. Neither observing the reboot nor
leaving the browser tab in the foreground is required for completion.
This does not disable idle sleep, change recovery, or
guarantee keep-alive when the browser suspends the tab or the network disconnects.

**Response:**
```json
{
  "categories": [
    {
      "id": "device",
      "display_name": "Device",
      "icon": "⚙️",
      "items": [
        { "id": "wifi", "display_name": "WiFi" },
        { "id": "device-name", "display_name": "Device Name" }
      ]
    }
  ]
}
```

When a board defines `PORTAL_PRIMARY_CATEGORY` (non-empty), the response includes an additional `primary` object and the custom category appears first in `categories[]`:

```json
{
  "primary": {
    "fragment": "darkroom",
    "category": "darkroom",
    "label": "Darkroom",
    "icon": "🔴"
  },
  "categories": [ ... ]
}
```

**Notes:**
- Recovery AP mode emits only the `device` setup entry and sets `primary.fragment` to `setup`.
- Empty categories are skipped.
- Items within each category are sorted by `nav_order`.

### Portal Mode

Portal mode is exposed via the `ap_active` field on [`GET /api/info`](#get-apiinfo). The standalone `GET /api/mode` endpoint was removed to reduce HTTP request count during portal boot (see [Concurrent Request Throttling](#concurrent-request-throttling)).

### System Control
- `width`/`height` must match the device's display coordinate-space resolution (see `GET /api/info` fields `display_coord_width`/`display_coord_height`)

Reboot the device without saving configuration changes.

**Response:**
```json
{
  "success": true,
  "message": "Rebooting device..."
}
```

**Notes:**
- Web portal automatically polls for reconnection (see [Automatic Reconnection](#automatic-reconnection-after-reboot))

### OTA Firmware Update

#### `POST /api/update`

Upload new firmware binary for over-the-air update.

**Request:**
- Content-Type: `multipart/form-data`
- File field: firmware `.bin` file

**Response (Success):**
```json
{
  "success": true,
  "message": "Update successful! Rebooting..."
}
```

**Response (Error):**
```json
{
  "success": false,
  "message": "Error description"
}
```

**Notes:**
- Only `.bin` files accepted
- File size must fit in OTA partition
- Device automatically reboots after successful update
- Progress logged to serial monitor
- Web portal shows upload progress bar, then automatically polls for reconnection (see [Automatic Reconnection](#automatic-reconnection-after-reboot))

### GitHub Pages Online Update

The GitHub Pages updater initiates OTA by POSTing a firmware URL to the device. The device downloads the firmware directly (app-only `.bin`) and flashes it.

#### `POST /api/firmware/update`

Start a background download+flash task using a provided URL.

**Request Body:**
```json
{
  "url": "https://<owner>.github.io/<repo>/firmware/<board>/app.bin",
  "version": "0.0.2",
  "sha256": "<optional>",
  "size": 1215439
}
```

**Response (Success):**
```json
{
  "success": true,
  "update_started": true,
  "version": "0.0.2"
}
```

#### `GET /api/firmware/update/status`

Get current progress/state of the online update task.

**Response (Example):**
```json
{
  "in_progress": true,
  "state": "writing",
  "progress": 262144,
  "total": 1215439,
  "version": "0.0.2",
  "error": ""
}
```

### OTA Background Work Coordination

`POST /api/update` and `POST /api/firmware/update` share one race-safe OTA
activity lifecycle. Only one path can own the firmware writer at a time; a
competing update receives `409 Conflict`.

Manual uploads associate ownership with the admitted HTTP request. Its
disconnect callback aborts an unfinished update before releasing the activity
gate, allowing a pending reboot or another update to proceed. Rejected requests
and stale disconnect callbacks cannot cancel another upload. A successfully
finalized upload retains activity ownership through reboot; disconnecting after
success does not abort it or release the gate.

While the lifecycle is active, the firmware cooperatively defers new
nonessential work at subsystem-owned safe points:

* Image fetch network reads and image decoding
* LVGL timers, data polling, screen updates, and new display presents
* Home Assistant history backfill requests
* Native-extension host HTTP requests

Work already running is allowed to finish or abort at the safe point it owns;
the OTA transport does not wait indefinitely for all work to become idle. WiFi,
AsyncTCP, portal responses and status polling, OTA transfer, reboot processing,
touch, BLE, audio, and safety-critical device-class loops remain operational.

The screen saver owns an independent image-fetch suspension. OTA activity never
re-enables image fetching while the screen saver still holds that suspension.
Targets using `SCREENSAVER_BACKLIGHT_ONLY` do not suspend image fetching because
their display continues rendering while the backlight is off.

**CORS:**
- The device responds with `Access-Control-Allow-Origin: https://<owner>.github.io`.
- Allowed headers: `Authorization`, `Content-Type`.

### Display Control (HAS_DISPLAY enabled)

These endpoints are only available when the firmware is compiled with `HAS_DISPLAY`.

#### `PUT /api/display/brightness`

Set backlight brightness immediately (does not persist to NVS). Accepts 0–100. Brightness 0 is allowed for programmatic blanking (e.g., the pad editor's blank-on-save sequence on MIPI-DSI boards); the `MIN_USER_BRIGHTNESS` floor is not enforced on this transient endpoint. Routes through the screen saver manager so the screensaver's internal brightness tracking stays consistent — the device wakes to this brightness after a sleep cycle. If the screensaver is active, this triggers a wake to the new level.

**Request Body:**
```json
{ "brightness": 80 }
```

#### `GET /api/display/sleep`

Get screen saver status.

**Response:**
```json
{
  "enabled": true,
  "state": 0,
  "current_brightness": 100,
  "target_brightness": 100,
  "seconds_until_sleep": 42
}
```

`state` values:
- `0` = Awake
- `1` = FadingOut
- `2` = Asleep
- `3` = FadingIn

#### `POST /api/display/sleep`

Force Display Sleep now (fade backlight to 0). This bypasses the optional Idle Screen.
On `SCREENSAVER_BACKLIGHT_ONLY` targets, it turns off only the backlight and
leaves rendering active.

#### `POST /api/display/wake`

Force wake now (fade backlight back to configured brightness). On
`SCREENSAVER_BACKLIGHT_ONLY` targets, the change is immediate.

#### `POST /api/display/activity`

Reset the idle timer; optionally request wake.

- `POST /api/display/activity` (just resets timer)
- `POST /api/display/activity?wake=1` (resets timer + wake)

#### `POST /api/component/epaper-refresh/full-refresh`

Queue a full waveform presentation of the current framebuffer. Available only
when `HAS_LVGL_EPAPER` is enabled. The response returns after queuing;
it does not wait for the physical waveform to complete.

**Response:** `202 Accepted`

```json
{ "success": true, "message": "Full refresh queued" }
```

The same operation is available to pad actions, MCP, and automation through
the `display_refresh` action with `{ "mode": "full" }`.

#### `PUT /api/display/screen`

Switch the active runtime screen (no persistence).

**Request Body:**
```json
{ "screen": "info" }
```

**Notes:**
- Screen-affecting actions count as user activity and reset both the Idle Screen and Display Sleep timers.
- Idle Screen is configured through `idle_screen_enabled`, `idle_screen_timeout_seconds`, and `idle_screen_pad` in `GET`/`POST /api/config`. It can run with or without Display Sleep, and is transient: waking restores the screen active before it appeared, without altering navigation history.
- When Idle Screen is active or Display Sleep is dimming/asleep/fading in, touch input is intentionally suppressed to avoid wake gestures clicking through into the UI. A second tap may be required after wake.



---

### Camera API

The **Camera** category is available only when `HAS_CAMERA` is enabled. It
contains **Camera settings**, which captures one color JPEG on demand for a
diagnostic preview. When `HAS_STORAGE_BROWSER` is also enabled, **Snapshots**
displays saved camera-action images. The API also provides one cached JPEG
MJPEG stream. All camera and storage endpoints require portal authentication
when HTTP Basic Auth is enabled.

#### `GET /api/component/camera/config`

Returns camera availability, the verified RAW10 sensor mode, active JPEG,
rotation, shared-feed target rate, manual exposure, and white-balance settings,
and their bounded values.

#### `POST /api/component/camera/config`

Persists JPEG encoder, rotation, shared-feed target rate, manual exposure, and
white-balance configuration. The request must use advertised ranges and output
dimensions from `GET`.

```json
{
  "jpeg_quality": 60,
  "feed_target_fps": 4,
  "rotation": 0,
  "output_width": 640,
  "output_height": 360,
  "exposure_lines": 512,
  "white_balance_red_q8": 256,
  "white_balance_blue_q8": 256
}
```

#### `POST /api/component/camera-motion/config`

Persists motion-derived presence sensing independently of the image-output
settings. The request must include all fields below. `motion_analyze_every_nth_frame`
is bounded from 1 through 4. It selects how often motion examines a shared RAW10
frame; the effective motion rate is the camera capture rate divided by this
value. On display-enabled boards, `motion_keep_display_awake` controls whether
every confirmed motion sample wakes the display and resets its inactivity timer.
`actions` contains up to three `ButtonAction` objects, validated against the
device's action catalog. The array runs once when Camera Presence changes from
off to on.

```json
{
  "action_format_version": 1,
  "motion_enabled": true,
  "motion_analyze_every_nth_frame": 2,
  "motion_sensitivity": 5,
  "presence_hold_seconds": 60,
  "motion_keep_display_awake": false,
  "actions": [
    {"op": "display.wake", "args": {}}
  ]
}
```

`GET /api/component/camera-motion/config` returns these active values along
with `capture_fps`, the advertised ranges, current presence state, and the last
motion timestamp. `capture_fps` is an alias of the Camera settings response's
canonical `feed_target_fps`, named for the shared capture cadence in this
motion-specific response.

#### `GET /api/camera/snapshot.jpg`

Captures and streams one color JPEG using the active settings. The response
has `Content-Type: image/jpeg` and includes `X-Camera-Width`,
`X-Camera-Height`, and `X-Camera-Color-Mode: color` headers.

#### `GET /api/camera/snapshot.raw`

Captures and streams one raw sensor frame as `application/octet-stream`. The
response includes `X-Camera-Width`, `X-Camera-Height`, and
`X-Camera-Pixel-Format: RAW10` headers. This diagnostic endpoint does not
perform demosaicing or JPEG encoding.

#### `GET /api/camera/stream`

Streams the newest cached JPEG frames as
`multipart/x-mixed-replace; boundary=esp32-macropad`. The stream never captures
directly from the request task. It activates JPEG demand in the shared camera
feed and ends that demand when the client disconnects. The compile-time
`CAMERA_MJPEG_MAX_CLIENTS` board setting limits authenticated stream clients;
additional requests receive `429 Too Many Requests`. The `jc4880p433` and
`jc1060p470c` boards permit three clients.

`feed_target_fps` controls the common capture rate for this stream, Camera
Preview widgets, and enabled motion sensing. It defaults to 4 FPS and is
bounded to 1-5 FPS. Lower it, for example to 2 FPS, when a complex pad needs
more CPU time; this reduces camera work but increases live-image update latency.

`rotation` accepts `0`, `90`, `180`, or `270` degrees clockwise. Rotation is
performed while converting RAW10 to RGB565, so test captures, Camera Preview
widgets, and MJPEG frames use the same orientation without an additional frame
buffer.

### Home Assistant MJPEG Camera

Add the [MJPEG IP Camera](https://www.home-assistant.io/integrations/mjpeg/)
integration manually with these URLs, replacing `<device-ip>` with the device
address:

```text
MJPEG URL: http://<device-ip>/api/camera/stream
Still image URL: http://<device-ip>/api/camera/snapshot.jpg
```

When portal Basic Authentication is enabled, configure the same credentials in
Home Assistant. Do not enable stream preloading because it consumes a limited
MJPEG client slot.

---

### Storage API

The Storage page uses the [shared file manager API](#shared-file-manager-api).
Storage status remains a generic component operation.
All endpoints require portal authentication when HTTP Basic Auth is enabled.

#### `GET /api/component/storage/status`

Returns the selected persistent-storage backend and cached usage information.

```json
{
  "backend": "littlefs",
  "mounted": true,
  "card_type": "not_applicable",
  "used_bytes": 4096,
  "total_bytes": 1572864,
  "free_bytes": 1568768
}
```

`backend` is `littlefs`, `sdmmc`, or `sd_spi`. SD card types are `none`, `sd`,
`sdhc`, or `unknown`; LittleFS reports `not_applicable`.

### Shared file manager API

All six file screens and their internal selectors use `/api/files/{provider}`.
Disabled or unavailable
providers return `404`; unsupported operations return `405`.
Every route uses normal portal authentication and CORS preflight handling.

The shared browser serves Music, Images, Fonts, Sounds, Snapshots, and Storage.
Reuse it for these file workflows rather than adding separate file browsers or
per-feature file routes. Keep specialized indexed-record workflows and their
APIs with their domain owners; raw Storage is unmanaged and does not maintain
those records.

Implementation entry points:

* [portal_file_manager_ui.js](../../src/app/web/portal_file_manager_ui.js)
  exports `portalFileManagerMount` for capability-driven browsers.
* [portal_file_manager_client.js](../../src/app/web/portal_file_manager_client.js)
  provides the shared transport; small selectors can use `listAll()` to follow
  every page. For example, [portal_fonts.js](../../src/app/web/portal_fonts.js)
  mounts a browser, while [portal_action_editor.js](../../src/app/web/portal_action_editor.js)
  lists sounds for a selector.
* [web_portal_file_manager.cpp](../../src/app/web_portal_file_manager.cpp)
  handles authenticated API routes. [file_manager.cpp](../../src/app/file_manager.cpp)
  defines providers and file operations; [file_manager_worker.cpp](../../src/app/file_manager_worker.cpp)
  owns asynchronous work and reclamation.
* [test_file_manager.cpp](../../tests/test_file_manager.cpp),
  [test_file_manager_routes.cpp](../../tests/test_file_manager_routes.cpp), and
  [test_portal_file_manager.js](../../tests/test_portal_file_manager.js) cover
  the firmware, routes, and portal client.

| Method | Suffix | Purpose |
| --- | --- | --- |
| `GET` | `/capabilities` | Page-lifetime provider descriptor: root, naming rules, upload limits, supported sorts, and operations |
| `GET` | `/entries?path=...` | One sorted page of direct children with effective directory operations |
| `GET` | `/file?path=...` | Stream one file; add `download=1` for an attachment |
| `POST` | `/file?path=...` | Stream one new file as raw `application/octet-stream` with known Content-Length |
| `DELETE` | `/file?path=...` | Delete one file |
| `POST` | `/directory?path=...` | Create one directory with an existing parent, Storage only |
| `DELETE` | `/directory?path=...&recursive=1` | Recursively delete a directory where supported |

| Provider | Root | Folders | Upload | Folder deletion |
| --- | --- | --- | --- | --- |
| `music` | `/media` | Nested | Root-only MP3 | No |
| `images` | `/images` | One album level | Root-only JPEG/PNG | No |
| `fonts` | `/fonts` | No | Named static TTF | No |
| `sounds` | `/sounds` | No | Named MP3 | No |
| `snapshots` | `/camera` | Dated folders | No | Dated folders |
| `storage` | `/` | Nested | Any file | Yes |

Paths are canonical absolute paths with a 191-byte payload limit. Provider roots
cannot be deleted. Images permits one album level and root-only JPEG/PNG uploads,
retaining its 4 MiB and PNG pixel limits. Managed image mutations reload the
runtime catalog; raw Storage mutations never repair indexes or reload features.

Listings accept `sort=name|modified`, `order=asc|desc`, and an optional opaque
`cursor`. One firmware constant selects 100 entries per page; there is no
request `limit`. Follow `next_cursor` until null. Folders precede files in both
directions, missing times appear last, and ties use deterministic names/paths.
Changing path or sort resets paging. Cursors are stateless and bound to the
request identity; listings are not snapshots of concurrent mutations.
When the shared worker is occupied, listing admission returns HTTP 409 with
`code: "worker_busy"`. The portal retries that response until its listing
deadline or cancellation; other listing errors are not retried.

Each entry includes `path`, `name`, `type`, nullable `size_bytes`, and nullable
Unix-seconds `modified_at`. Responses include `operations`, `total_entries`,
`total_files`, `skipped_entries`, and `warnings`. Totals describe eligible direct
children from the current scan, not recursive contents or a playback catalog.
Catalog limits are in provider capabilities, not listing warnings. The Music and
Image Library views explain their respective playback limits.
Fonts and sounds include `asset_id`, separate from the filename and extension.
Small selectors use the shared `listAll()` helper; image selectors also visit
the permitted album level. Configured unavailable selections are preserved.
Inline responses use the supported media MIME type and `Cache-Control: no-store`;
downloads stream without constructing a whole-file browser Blob.

Uploads reject duplicates, permit empty Storage files, and publish staged files
only after validation. The existing activity gate reserves publication briefly
for the sole admitted writer, covering the final existence check and rename on
both SD and internal flash. Contention returns busy; it is not retried.
Transfer progress, finalizing, and best-effort cancellation share the existing
operation dialog, also used by recipe font installation.
A committed library mutation with a failed reload returns
success with a warning instead of falsely reporting that the file change failed.

One transient worker owns scans, recursive deletion, and upload finalization,
including cleanup after disconnect. Bounded page/upload state uses PSRAM where
available, without large internal-heap fallback. Flash-capable worker stacks
remain in internal RAM; the polling owner reclaims stack/TCB only after the task
has stopped. Transfer inactivity is limited to 60 seconds and worker safe-point
deadlines to 120 seconds. These are not guarantees about backend I/O latency.

The replaced per-feature file routes are not retained as compatibility aliases.
Sound playback, storage status, typography/slideshow configuration, MCP storage
helpers, and specialized indexed-record APIs keep their existing owners.

### Voice Notes API

The `voice-notes` component and its fragment and script require
`HAS_VOICE_NOTES`. The normal portal authentication applies.

* `GET /api/component/voice-notes/list` returns indexed note metadata,
  `has_transcript`, `has_enrichment`, `title`, and `enrichment_error`, without
  transcript or summary text. Ready-catalog requests use cached metadata only;
  they never load or rebuild the index or probe artifact files. Preparation,
  recovery, or a busy catalog returns a retryable `503`. The fragment shares
  in-flight list requests and retries failures at five-second intervals.
* `GET /api/component/voice-notes/status` returns recording and service attempt
  snapshots, setup status, backend, cached total/free capacity, and a
  `processing` object. Its `state` is `idle`, `waiting`, `running`, or
  `blocked`; its `reason` is `none`, `offline`, `recording`, `update`,
  `retry`, `configuration`, or `retries_exhausted`; `service` identifies the
  affected service. Transcription and enrichment snapshots include
  `retry_status`: empty, `Retry 1 of 3`, `Retry 2 of 3`, `Retry 3 of 3`, or
  `Retries halted`. These describe per-service cycles, not per-note attempts.
* `GET /api/component/voice-notes/detail?id=<id>` returns note metadata and its
  saved transcript and enrichment, or `null` for missing results. An
  `enrichment_error` reports an unreadable saved enrichment.
  An enrichment summary may be an empty string; the title remains nonblank.
  Detail loading runs on a dedicated internal-stack storage worker, not
  AsyncTCP. Only one detail request is admitted at a time, including its
  response lifetime. Additional requests, interrupted loads, or a load exceeding
  30 seconds return retryable `503` errors. Response polling does not wait on
  catalog locks or perform storage I/O. Disconnecting cancels the worker's own
  operation at its next safe checkpoint and releases its note reader.
* `POST /api/component/voice-notes/process?id=<id>` accepts missing work with
  HTTP `202`, or returns `200` with `unchanged` if both results exist.
  `retranscribe` replaces only a transcript and `regenerate` replaces only a
  title and summary. Poll status for completion or failure; an applicable
  service cooldown returns `429`.
* `GET /api/component/voice-notes/file?id=<id>` streams an indexed WAV.
  Add `download=1` for an attachment. A single closed, open-ended, or suffix
  byte range returns `206` with `Content-Range`; an invalid or unsatisfiable
  range returns `416`. Responses advertise `Accept-Ranges: bytes`.
* `DELETE /api/component/voice-notes/delete?id=<id>` removes the recording and
  its results. An active reader returns `409`; missing notes return `404`.

IDs are 16 lowercase hexadecimal characters. Generic Storage and MCP access
can browse the directory and read its files. Generic Storage deletion does not
coordinate with the recorder or update its index. Manual firmware upload and
factory reset return a retryable `409` while recorder cancellation is pending,
or `503` if it cannot stop safely.

The recorder worker prepares and, when needed, reconciles the existing
`FsIndexedStore` after normal runtime initialization. Artifact saves persist a
dirty schema marker before changing files, update indexed artifact availability
and title metadata, then mark the index clean. Interrupted saves are reconciled
before cached metadata becomes available again. Automatic discovery uses the
cached index on catalog/configuration changes, not periodic artifact probes.

Feature-gated `/api/config` fields are `voice_notes_auto_process` and, for each
of `transcription` and `llm`, `voice_notes_<service>_endpoint`,
`voice_notes_<service>_deployment`, and write-only
`voice_notes_<service>_api_key`. GET returns empty keys and separate
`voice_notes_<service>_api_key_set` indicators. An omitted or empty key preserves
that service's saved secret. Settings changes apply without rebooting; automatic
processing includes existing notes with missing results.

Automatic failures allow three retries after 30 seconds, 1 minute, and 5
minutes, then pause the affected service. A newly saved recording resets both
ordinary retry budgets; accepted manual processing resets requested runnable
services; changed service settings reset that service. None bypass provider
cooldowns. New recordings do not clear setup blocks. Reboot resets in-memory
retry history. Independent eligible services can continue while another is
paused.

An owned pass remains `running` during the fixed two-second gap after an
operation; `processing.service` is `none` while the worker waits. Completed
service attempt snapshots retain their terminal state during the gap.

---

### MCP Server API

Requires `HAS_MCP` (default on). Off by default; enabled and tokened from the portal's **MCP** card. STA-mode only. See [AI assistant setup](../user/integrations/ai-assistants.md) for client setup.

#### `POST /mcp`

Single Model Context Protocol endpoint — JSON-RPC 2.0 over the MCP **Streamable HTTP** transport (protocol `2025-06-18`, JSON-only responses, stateless). Methods: `initialize`, `tools/list`, `tools/call`, `ping`; JSON-RPC notifications return `202`.

- **Auth:** every request must carry `Authorization: Bearer <token>`. Fails closed: when `mcp_enabled` is true but no token has been generated, all requests are refused (`401`). Independent of portal Basic Auth.
- **Availability:** returns `404` when `mcp_enabled` is false or the device is in AP/setup mode. Performs Origin validation (any browser `Origin` → `403`; native clients send none) and does not alter the global CORS allow-list.
- **Tools:** control and authoring tools are hidden and refused unless their respective permissions are enabled. Some read tools, including cached external data inspection, require authoring permission. Display tools are absent on `!HAS_DISPLAY` boards. Control tools run on the main loop, never on the async web task.
- **Body cap:** 8 KB normally, or 48 KB when pad authoring is enabled and PSRAM is available. Larger request bodies are rejected with JSON-RPC `-32600`.
- **Implementation note:** served by a custom `AsyncWebHandler` (not `server->on`) because MCP clients send `Accept: application/json, text/event-stream`, which the stock callback handler rejects via `isHTTP()`. `GET`/`DELETE /mcp` return `405` (no SSE stream offered) so client transport negotiation succeeds.

When `HAS_EXTERNAL_DATA` is enabled, MCP `get_config` lists source names,
intervals, and states without URLs. `set_external_data_source` requires control
permission and a matching device identity, and updates one source after validation and persistence; its URL
argument can contain sensitive data. `inspect_external_data` requires authoring
permission and returns bounded pages from the cached snapshot, including source
state and age, without fetching. Paths follow the same rules as external
bindings. The cache may change between pages.

#### Complete pad replacement

`replace_pad(screen, pad)` requires authoring permission and the normal protected
write identity check. It resolves the target, copies the supplied object into a
fresh PSRAM-preferred JSON document, and calls `commit_pad` in
`src/app/mcp_tools_pads.cpp`. It does not load or merge the previous pad.
Grid layouts require `cols` and `rows`; omitted `layout` means `grid`.
Omitted optional fields follow the existing parser's defaults/inheritance.
Omitted Main/Overlay arrays, bindings, and pad actions are locally empty.
Actions require `action_format_version: 1`. In contrast, `set_pad` merges selected
pad settings and `set_buttons` edits selected positions within one layer.

The complete candidate passes `pad_validate_with_template`, including geometry,
both layers, combined capacity, template composition, bindings, and actions.
The existing deferred main-loop callback calls `pad_config_save_raw`, which
refreshes the changed pad and its template dependents, then refreshes dependent state. It does not redundantly rebuild unrelated pad caches.
Save-time validation and storage/OTA guards remain in that shared path.
Candidate JSON and serialized buffers prefer PSRAM; allocation failures are
returned as errors.

`get_pad` and `GET /api/pad` share image-password redaction and expose
`bg_image_password_set` instead. Replacement rejects a true or non-boolean
marker and removes a false marker. Passwords must be supplied explicitly;
omission clears them. Portal coordinate-based password retention is unchanged
and is not used by replacement.

Validation rejection occurs before writing and leaves the stored/active pad
unchanged. Persistence uses the existing storage replacement helper, without
introducing a new crash-safe transaction or rollback guarantee after I/O failure.
The existing four-second dispatch timeout can return an error while the queued
save later executes. `MCPPad` timing logs separate queue delay, save/cache work,
and subscription refresh; the shared save path also logs its internal stages.
Concurrent portal/MCP saves remain last-write-wins.

**Example (`initialize`):**
```bash
curl -X POST http://<device-ip>/mcp \
  -H "Content-Type: application/json" \
  -H "Authorization: Bearer <token>" \
  -d '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}'
```



---

### Screenshot API

Requires `HAS_DISPLAY`. Gated by Basic Auth when enabled.

#### `GET /api/screenshot`

Capture the current display contents as an image. ESP32-P4 boards default to a
hardware-encoded high-fidelity JPEG; other boards retain the 24-bit BMP default.

- **Query parameters:** `format=bmp|jpg|png` overrides the format. Presented-frame PNG is supported by the CrowPanel 4.2, Inkplate 6FLICK, and IT8951 drivers. It preserves the displayed B/W or grayscale levels. `quality=1..100` controls JPEG quality and defaults to `85`. On ESP32-P4, `subsample=420|422|444` controls JPEG chroma subsampling and defaults to `444`.
- **Response:** `image/jpeg` for JPEG, `image/bmp` for a 24-bit uncompressed BMP (RGB888, bottom-up row order), or `image/png` for a lossless 1-bit B/W or 4-bit grayscale presentation snapshot.
- **Mechanism:** Uses LVGL `lv_snapshot_take()` to render the active screen to a temporary RGB565 buffer. On ESP32-P4, the hardware JPEG encoder consumes RGB565 directly with YUV444 subsampling by default. The BMP path converts RGB565 to BGR888 and streams the result as a chunked HTTP response.
- **Memory:** Per-request snapshot, conversion, and JPEG buffers are released as soon as the final response chunk is produced. Interrupted responses release any remaining buffers when their response context is destroyed. Presented-frame PNG permits one capture/response at a time and requires a conservative free-heap reserve before allocating its packed staging image and encoder buffers; insufficient headroom returns `503`. On ESP32-P4, the lazily initialized JPEG encoder and its synchronization primitive remain allocated after first use.
- **Thread safety:** The AsyncTCP handler synchronously dispatches capture work through a fixed 64-byte single slot to the LVGL task, which runs it under the existing LVGL mutex. A request that reaches its 3-second deadline keeps the slot occupied until the LVGL task finishes; its captured payload is then reclaimed on that task. Returns `503 Screenshot service busy` for a concurrent capture, `503 Screenshot service unavailable` before display dispatch is ready, and `504 Screenshot capture timed out` when the LVGL task has not completed by the deadline.
- **Fallback:** If hardware JPEG encoding fails, the endpoint transparently returns BMP with `Content-Type: image/bmp`. Requesting `format=jpg` on a non-P4 board returns `400`.

For supported e-paper drivers, `format=png` copies the last completed
presentation through the optional display-driver capture contract and restores
logical display orientation. It does not render LVGL again or trigger a panel
refresh. Pending updates and frames being refreshed are not included. A
bounded-memory encoder writes the compact packed pixels as PNG with stored
DEFLATE blocks, avoiding a second full-image compression workspace. The encoded
buffer and single-capture slot are released after streaming or on disconnect.
PNG responses use `Cache-Control: no-store`. A missing completed frame or
insufficient memory returns retryable `503`; an encoding failure returns `500`.
Requesting PNG on an unsupported driver returns `400`.
The Inkplate library does not report errors from its waveform commands, so that
driver can only reject a refresh when its power-up check fails.

Compare this PNG with a panel photo to distinguish monochrome rasterization
from physical refresh artifacts. The existing BMP capture retains LVGL's
pre-threshold antialiasing and can differ from the presented PNG.

**Example:**

```bash
# Default on ESP32-P4
curl -u user:pass http://<device-ip>/api/screenshot -o screenshot.jpg

# Default on non-P4 display boards
curl -u user:pass http://<device-ip>/api/screenshot -o screenshot.bmp

# Explicit format and JPEG quality
curl -u user:pass 'http://<device-ip>/api/screenshot?format=bmp' -o screenshot.bmp
curl -u user:pass 'http://<device-ip>/api/screenshot?format=jpg&quality=70' -o screenshot.jpg

# Smaller JPEG for photo-like screens, with reduced color detail
curl -u user:pass 'http://<device-ip>/api/screenshot?format=jpg&quality=85&subsample=420' -o screenshot.jpg

# Presented e-paper pixels, at the panel's supported B/W or grayscale depth
curl -u user:pass 'http://<device-ip>/api/screenshot?format=png' -o panel.png
```

**Notes:**

- Image dimensions match the device's display resolution.
- BMP is uncompressed, so BMP files range from ~253 KB (360×360) to ~1.2 MB (1024×600) depending on the board.
- YUV444 retains thin colored lines and text better than YUV420, but creates larger JPEG files. Use YUV420 when transfer size matters more than UI fidelity.
- The portal exposes this endpoint under **Display > Screen Preview**. Opening the fragment does not capture an image; **Capture Preview** and **Refresh Preview** request a fresh framebuffer.

#### `POST /api/screen/tap?x=<x>&y=<y>`

Queues one normal LVGL pointer tap at zero-based active display coordinates. This
development API requires both `HAS_DISPLAY` and `HAS_TOUCH`, and uses the same
Basic Auth and CORS policy as the screenshot endpoint.

- **Parameters:** `x` and `y` are strict base-10 integers. A single leading `-`
  is accepted so shared range validation can reject negative coordinates; `+`,
  whitespace, decimal values, exponents, and trailing characters are rejected.
- **Response:** `202` with `{"success":true,"message":"Tap queued"}` when
  accepted into the one-slot synthetic pointer queue. `400` means malformed or
  out-of-bounds coordinates, `409` means a tap is already pending or owes LVGL a
  release, and `503` means the runtime touch/display manager is unavailable.
- **Semantics:** `202` means queued, not delivered. The active UI can change
  before LVGL consumes the point, and delivery can wait for physical release or
  the screen saver to finish waking. The API supports one normal tap only; drag,
  swipe, long press, multi-touch, completion polling, and screen-bound
  transactions are excluded.

The portal makes a captured preview interactive only on touch-capable boards. A
tap maps through the rendered image's contained rectangle, ignores letterboxed
space, queues the request, then captures one refreshed preview after 500 ms.
Changing **Current Screen** hides the existing preview until a new manual
capture, because screenshots are best-effort snapshots rather than screen-bound
objects.

---

### Swipe Actions API

All swipe endpoints require `HAS_DISPLAY` and are gated by Basic Auth when enabled.

#### `GET /api/swipe-actions`

Returns the current swipe action configuration.

- **Response:** JSON object with `action_format_version: 1`, `config_reset`, and `swipe_left`,
  `swipe_right`, `swipe_up`, and `swipe_down` keys. Each direction contains a
  typed operation envelope or an empty object.
- Default: `swipe_right` is `{"op":"screen.back","args":{}}`; all others are empty.

#### `POST /api/swipe-actions`

Save swipe action configuration to the selected storage backend.

- **Body:** JSON object with the same structure as the GET response, omitting
  read-only `config_reset`.
- **Response:** `{"success": true}` on success; JSON error on failure.
- Actions are applied immediately without reboot.

#### Navigate Pad Sequence action contract

`pad.cycle` uses the same typed operation shape as other action surfaces:

```json
{
  "op": "pad.cycle",
  "args": {"direction": "next", "wrap": true, "excluded_pads": "1,5"}
}
```

`direction` accepts `next` or `previous`; `wrap` is a boolean.
`excluded_pads` is an empty string or a comma-separated list of 1-based pad
numbers. Malformed or out-of-range entries fail validation.

Cycle eligibility comes from an atomic 32-bit snapshot owned by `pad_config`.
Each bit reflects a successfully parsed cache entry with a post-template
`button_count` greater than zero or one or more local `pad_actions`. Cache
replacement publishes that entry's bit before the configuration generation
changes. Dispatch reads only this snapshot; it does not scan cache pointers,
copy pad configurations, or access persistent storage from the display task.

#### Full-screen pad actions

Pad JSON can include a local `pad_actions` array containing up to three typed
operation envelopes. The portal exposes these below Pad Bindings as
**Full-Screen Tap Actions**, using the shared action editor. A nonempty list
creates a transparent full-pad input layer above Main and Overlay buttons:
normal taps dispatch the ordered list instead of button or widget actions,
swipes retain their configured behavior, and long-presses do not dispatch the
list. The field is deliberately excluded from `template_pad` inheritance.

The save API preserves an omitted `pad_actions` field. An empty array explicitly
clears the list. Pad validation rejects non-array values, more than three
entries, missing or unavailable operations, and malformed arguments. Action-bearing
pads require `action_format_version: 1`; legacy action shapes are rejected.

The built-in delay uses `{"op":"delay.wait","args":{"duration_ms":3000}}`.
`duration_ms` must be a whole number from 1 to 55,000. It pauses the current
ordered action list and resumes remaining actions after the duration elapses.
Up to three pausable actions can be pending device-wide at a time by default.
The board may override `ACTION_CONTINUATION_SLOTS`; the portal reads the active
limit from the action catalog.

---

### Boot Actions API

All boot-actions endpoints require `HAS_DISPLAY` and are gated by Basic Auth when enabled. Boot actions are stored on the selected storage backend at `/config/boot_actions.json` and dispatched once after the first screen is shown during boot.

#### `GET /api/boot-actions`

Returns the current boot action configuration.

- **Response:** JSON object with `action_format_version: 1`, `config_reset`, and an `actions`
  array containing up to three typed operation envelopes.
- Default (no file saved): `{"action_format_version":1,"config_reset":false,"actions":[]}`.

#### `POST /api/boot-actions`

Save boot action configuration to the selected storage backend.

- **Body:** JSON object with `action_format_version: 1` and an `actions` array
  of typed operation envelopes.
- **Response:** `{"ok": true}` on success; JSON error on failure.
- Changes take effect on next boot.

---

### Home Assistant Actions API

Available with `HAS_HOME_ASSISTANT && (HAS_DISPLAY || HAS_BUTTON)`, under
**Actions > Home Assistant Actions**. The component and its fragment use
`ha-remote-actions`. Both endpoints use portal authentication when enabled.
Configuration is stored through `Storage` at `/config/ha_remote_actions.json`.

`GET /api/component/ha-remote-actions/config` returns
`action_format_version: 1`, `config_reset`, and exactly three positional
`buttons`, each containing an `actions` array. The arrays are empty by default.
An unavailable or malformed saved document returns HTTP 409 instead of an
empty success response.

`POST /api/component/ha-remote-actions/config` replaces all three lists.
The maximum body size is 12,288 bytes. Each list accepts up to
`MAX_BUTTON_ACTIONS` typed operations, using the existing action validator:

```json
{
  "action_format_version": 1,
  "buttons": [
    {"actions": [{"op": "screen.open", "args": {"target": "pad_0"}}]},
    {"actions": []},
    {"actions": []}
  ]
}
```

The standard component save response is `{"success":true}` on success;
validation, storage, and admission failures return a JSON error.
Saves atomically replace the file before updating the cache, take effect
without rebooting, and do not alter an in-flight action snapshot. A committed
replacement updates the cache even if backup cleanup fails. If an interrupted
replacement leaves the primary file missing, startup loads the validated
backup and the next save restores the primary before replacing it. On load,
an unavailable operation clears only its containing list in memory and sets
`config_reset`; explicit Save replaces the stored configuration. Malformed
actions and unsupported document versions remain errors.

The three ESPHome buttons always exist on supported builds, regardless of
whether their lists are configured. Presses queue work for the main loop;
they never dispatch actions on the native API task. The slot stays busy until
its final continuation finishes or is released. Same-slot repeated presses
are rejected with a device warning, while different slots are independent.
Lists have no active-pad or List-item context and do not implicitly wake the
display. OTA-time requests are rejected and queued work is discarded after an
OTA epoch change. See [incoming remote actions](home-assistant-native-api.md#incoming-remote-actions).

---

### Hardware Buttons API

Available when the board declares physical buttons. The board's `board_overrides.h` must set `HAS_BUTTON true` explicitly (it defaults to `false` and is not auto-derived) and define `NUM_HW_BUTTONS` plus the `HW_BUTTON_DEFS[]` table. Independent of `HAS_DISPLAY` — works on headless boards. Gated by Basic Auth when enabled. Per-button tap/hold action lists are stored on the `Storage` facade at `/config/hw_buttons.json` and applied immediately without reboot.

#### `GET /api/component/hw-buttons/config`

Returns the declared buttons and their configured action lists.

- **Response:** JSON object with `action_format_version: 1`, `config_reset`, and a `buttons` array, one entry per declared button (in `HW_BUTTON_DEFS[]` order), each containing `label` (string), `pin` (GPIO number), `tap_actions` (array of up to 3 typed operations), and `hold_actions` (array of up to 3 typed operations).
- Default (no file saved): each button reports empty `tap_actions` and `hold_actions`.

#### `POST /api/component/hw-buttons/config`

Save hardware button action configuration.

- **Body:** JSON object with `action_format_version: 1` and a `buttons` array
  of `{ tap_actions, hold_actions }` objects, positional by button index.
- **Response:** standard component save response on success; JSON error on failure.
- Unavailable operations are rejected during validation.

---

---

### Pad and Button Defaults API

All pad-and-button-defaults endpoints require `HAS_DISPLAY` and are gated by Basic Auth when enabled. These defaults are stored on the selected storage backend at `/config/button_defaults.json`.

#### `GET /api/component/button-defaults/config`

Returns saved device-level pad and button overrides and the board-selected firmware defaults.

- **Response:** JSON object with explicitly saved fields and a read-only `firmware_defaults` object. Possible override fields: `default_pad_bg_color`, `button_spacing_px`, `pixel_shift_distance_px`, `pad_inset_top_px`, `pad_inset_right_px`, `pad_inset_bottom_px`, `pad_inset_left_px`, `bg_color`, `bg_opacity`, `fg_color`, `icon_color`, `icon_badge_padding`, `icon_badge_color`, `border_color`, `border_width`, `corner_radius`, `content_pad`, `label_top_style`, `label_center_style`, `label_bottom_style`, `button_shadow_enabled`, `button_shadow_type`, `button_shadow_color_mode`, `button_shadow_color`, `button_shadow_darken_pct`, `button_shadow_offset_x_px`, `button_shadow_offset_y_px`, and `button_shadow_drop_blur_px`.
- `firmware_defaults` contains the board's appearance, layout, and shadow defaults plus widget palette fields: `widget_series_color` (and `_2`, `_3`, `_4`), `widget_track_color`, `widget_track_outline_width`, `widget_track_outline_color`, `widget_option_selected_fg_color`, `widget_option_selected_bg_color`, `widget_indicator_color`, `widget_tick_color`, `widget_zone_color`, `widget_reference_color`, `widget_table_bg_color`, `widget_table_fg_color`, and `widget_table_header_color`. The Home Assistant button builder uses `ha_on_color`, `ha_off_color`, and `ha_unavailable_color`.
- Typography overrides are `default_font` (`@builtin` or a valid uploaded ID) and `base_text_size` (`0` for Automatic, or an integer from 1 to 65535). Defaults are `@builtin` and `0`. Unavailable IDs remain saved and fall back to bitmap text.
- Read-only `typography_status` contains `active_font`, `active_base_text_size`, `board_medium_size`, `ttf_supported`, and `reboot_required`. It describes the boot snapshot, not whether every requested font instance loaded successfully.
- With no saved file, the response contains `firmware_defaults` and `typography_status`. Missing overrides inherit firmware defaults; explicit values including `0` and `false` remain authoritative.

#### `POST /api/component/button-defaults/config`

Replace only saved button surface, label/icon, and shadow overrides on the selected storage backend.

- **Body:** JSON object with the endpoint's owned override fields. Omitted owned fields are cleared; `{}` clears only button defaults. Fields owned by other sections are preserved.
- **Response:** `{"success":true}` on success; JSON error on failure.
- `GET/POST /api/component/pad-defaults/config` owns `default_pad_bg_color`, `button_spacing_px`, `pixel_shift_distance_px`, and `pad_inset_{top,right,bottom,left}_px`.
- `GET/POST /api/component/fonts/config` owns `default_font` and `base_text_size`.
- All three GET routes return the combined saved overrides, `firmware_defaults`, and `typography_status`.
- Appearance changes rebuild pad caches immediately. Typography changes require reboot and retain the current active font owner until then. **Display > Fonts and typography** preserves unavailable-font selections.

### Named colors API

`GET/POST /api/component/named-colors/config` requires `HAS_DISPLAY` and uses the
normal portal authentication. GET returns a name-to-color JSON object; POST
replaces it, and `{}` clears the palette:

```json
{"media-bg":"#263238","warning":"#EF4444"}
```

Names contain 1-24 lowercase ASCII letters, digits, `_`, or `-`. Up to 32 entries
are accepted, each with a literal `#RRGGBB` value; aliases and dynamic definitions
are not supported. POST accepts at most 4096 bytes and returns
`{"success":true}` or an explicit error. Definitions persist atomically at
`/config/named_colors.json` through `StorageMutationGuard`.

The `[color:name]` binding resolves against a bounded PSRAM table (33 bytes per
entry, at most 1056 bytes). Lookup copies one value under a short spinlock;
publication swaps the table under the same lock and frees the old table outside
it. No filesystem access, allocation, or background task is added to rendering.
Request bodies, bounded JSON pools, and runtime entries use strict PSRAM
allocations with no internal-heap fallback. Small request/control objects still
use the portal's normal allocation path. Resource failures leave the previous
palette intact.

Saved pad caches keep references. Existing button/pad color polling and widget
ticks pick up edits during their normal refresh, including on other cached pads
when shown. Missing names resolve to `#FF00FF`; deletion needs no consumer scan.
Portal pickers show a warning for missing names, keep local literals/bindings and
reset behavior, and disable references longer than the destination field allows.
Literal-only widget fields are unchanged. Device exports include `named_colors`;
pad exports/imports preserve only their reference strings.

---

### Timer Config API

Device-level timer configuration. Compile-time gated by `HAS_DISPLAY`.

#### `GET /api/component/timers/config`

Returns the current timer configuration for all 3 timers.

- **Response:** JSON object with `action_format_version`, `config_reset`, and keys `"1"`, `"2"`,
  `"3"`. Each timer object contains an `expire_actions` array with zero
  through three typed operations.

```json
{
  "action_format_version": 1,
  "config_reset": false,
  "1": { "expire_actions": [{ "op": "audio.alert.mp3", "args": { "file": "alarm.mp3", "volume": 0 } }] },
  "2": { "expire_actions": [] },
  "3": { "expire_actions": [{ "op": "audio.alert.tone", "args": { "pattern": "1000:500", "volume": 0 } }] }
}
```

The MP3 operation requires a sound player. Volume `0` uses the device volume.

#### `POST /api/component/timers/config`

Save timer configuration to the selected storage backend and apply immediately.

- **Body:** Same JSON format as GET response, omitting read-only `config_reset`.
- **Response:** `{"ok": true}` on success; JSON error on failure.
- Unknown timer keys, slot fields, malformed actions, and lists over three actions reject the complete write.
- Saving replaces the persistent source for future countdown starts. Active runs keep their existing expiry snapshot; stop and start a running countdown to apply the saved list.

---

### Icon Store API

All icon endpoints require `HAS_DISPLAY` and are gated by Basic Auth when enabled.

#### `POST /api/icons/install?id=<key>&source_id=<id>&kind=<0|1>&render_key=<hex>`

Upload a generated PNG for a positional button key.

- **Query Parameters:** `id` (`pad_<page>_<main|overlay>_<col>_<row>`), `source_id` (`s_` plus 24 lowercase hexadecimal digits), `kind` (`0`=color, `1`=mono), and `render_key` (eight lowercase hexadecimal digits, nonzero), all required
- **Body:** Raw PNG bytes (`Content-Type: image/png`)
- **Max size:** `ICON_MAX_PNG_SIZE` (512 KiB); each dimension is limited by `ICON_MAX_DIMENSION` (720 pixels)
- **Response:** `{"success": true}` on success; JSON error on failure
- The PNG and metadata are stored using verified replacement. Metadata associates it with the retained source, explicit rendering kind, dimensions, and render key.
- The render key records the pad and button inputs used for generation: grid and track sizes, position, spans, icon scale, top/bottom label presence, border width, content padding, and widget type. The portal's `padIconRenderKey()` and firmware's `pad_icon_render_key()` use the same NUL-delimited FNV-1a encoding; zero maps to one.
- Raw REST and MCP pad saves reject mismatched render keys, including inherited template icons and affected template dependents. Prepare PNGs for the intended layout before saving; use the portal save pipeline rather than changing icon geometry through a raw JSON write.

#### `POST /api/icons/source`

Retain source artwork separately from pad JSON and generated PNGs.

- Catalog bodies use `Content-Type: application/json` and contain exactly `catalog_id`, `kind`, `media_type`, and `data`. `media_type` is `image/svg+xml`; `catalog_id` uses the `material-symbols:` or `noto:` prefix and must match `kind` (`mono` or `color`). The JSON limit is 64 KiB.
- Local image bodies use `Content-Type: image/png` with normalized, static PNG bytes, at most 512 KiB and 720 pixels per side. They are implicitly `color` sources without a catalog ID. Base64 PNG JSON is not accepted by this endpoint.
- Successful uploads return `201` with `{"id":"s_..."}`.

Catalog records are stored at `/icon_sources/<id>.json`. Local PNG uploads stream
to a request-owned `/icon_sources/<id>.png.tmp`, then publish as
`/icon_sources/<id>.png` after checking the byte count, signature, dimensions,
and chunk boundaries through the final IEND chunk. Interrupted, invalid, or failed
uploads remove their temporary file; startup recovery removes abandoned temporary
files. Upload chunks and validation check OTA activity and stop their own work
when an update starts.

Source and generated-icon uploads remain unavailable until initial icon preload
and boot cleanup finish, even though the portal may already be listening.

Boot still validates and loads icons for every pad before displaying the initial
pad. Source metadata is read in buffered chunks and validation is reused within
the preload pass while the icon file mutex prevents replacements. Each generated
PNG is read once; its header and dimensions are checked against its metadata
before decoding. Cleanup uses one retained pad-reference snapshot for source
and generated-file checks, and is skipped if that snapshot is unavailable. Pad
saves, deletes, and cache rebuilds wait until snapshot-based cleanup completes.
Recovery and cleanup iterate names without opening every entry; cleanup opens
an unreferenced file only when it needs its size before deletion. Unsupported
directory entry types are skipped using the filesystem's regular iterator.

The `IconStore` boot log reports `Preload timing` in milliseconds: `source`,
`metadata`, `read`, and `decode` break down loading; `load` includes the reference
snapshot and cache work. `source_cleanup` and `artifact_cleanup` measure the
two cleanup phases, and `total` covers the complete preload operation. Use these
timings to distinguish filesystem overhead from PNG decoding on the device.
Separate recovery and cleanup scan lines report directory passes, entries,
successful recovery or cleanup actions, and time spent opening directories,
advancing entries, checking references, deleting or recovering files, and
retiring cached buffers. Totals include other scan work. These are diagnostic
wall-clock measurements; per-operation millisecond rounding and other tasks can
affect them.

The browser still packages local PNG sources in export JSON as
`{"kind":"color","media_type":"image/png","data":"<canonical base64>"}`.
`ICON_MAX_SOURCE_JSON_SIZE` (704 KiB) bounds that portable representation, not
the binary upload. This keeps large PNG strings out of ArduinoJson on the device.

#### `GET /api/icons/source?id=<source_id>`

Return catalog records as `application/json` or local artwork as `image/png`.
The browser converts PNG responses into portable source records for export and
uses them for offline regeneration. The ID must match the exact device-local
source grammar; a valid but missing ID returns `404`.

#### `DELETE /api/icons/page?page=<N>`

Delete all generated icon files for a pad. Use only for explicit pad deletion or
reset, not as the first step of a save.

- **Query Parameters:** `page` (required, `0` through `MAX_PADS - 1`)
- **Response:** `{"success": true}`

#### `GET /api/icons/installed`

List all installed positional icon IDs (from the `/icons/` directory).

**Response:**
```json
{ "icons": ["pad_0_main_0_0", "pad_0_overlay_1_2"], "cache_count": 2 }
```

With `?pages=0,1`, return artifact metadata only for the requested zero-based pad
IDs instead of the global ID list. `pages` is a nonempty comma-separated list of
IDs in `0..MAX_PADS-1`, at most `MAX_PADS * 4` characters; invalid values return
`400`. Each entry requires readable metadata and a PNG header whose dimensions
match it. Missing, invalid, or busy artifacts are omitted and will be regenerated.
The handler reads one artifact at a time and buffers only the serialized response.

```json
{
  "artifacts": {
    "pad_0_main_0_0": {
      "source_id": "s_000000000000000000000001",
      "kind": 1,
      "width": 90,
      "height": 90,
      "render_key": "4c31e060"
    }
  },
  "cache_count": 2
}
```

With `?keys=pad_0_main_0_0,pad_1_main_0_0`, return metadata for up to four
explicit positional keys without scanning the icon directory. Invalid keys,
empty lists, and requests combining `keys` with `pages` return `400`.

Save preparation requests metadata for the required keys one at a time.
It skips PNG rendering and upload only when source ID, numeric kind,
render key, and both calculated PNG dimensions match. Dimensions are compared
separately because device defaults can change sizing without changing the render
key. New or imported sources still generate new artifacts. Saving pad JSON and
firmware validation still run when all generated icons are reused.
On devices with PSRAM, these requests also cache validated source and artifact
metadata for the final save; icon-store installs and deletions invalidate affected
entries. Cache allocation never falls back to internal RAM. If caching is
unavailable, the save rechecks files synchronously.

After a successful save and dependent-cache refresh, firmware retires obsolete
decoded buffers until the owning screen releases them. It keeps main and overlay
icon positions, including inherited template buttons. Generated files left by
saves and unused source artwork are retained until the next normal-runtime
startup. Pad deletion removes matching generated files without a fixed
file-count limit.

Initial normal-runtime startup sweeps unreferenced sources and generated files,
including leftovers from failed saves and interrupted browser sessions.
The boot sweep skips deletion if a saved pad configuration cannot be read.
Cleanup stops for OTA activity and logs reclaimed file counts and bytes. There is no
periodic global sweep or upload rollback, so completed but abandoned uploads can
remain until the next normal-runtime startup. Generated files at referenced
positions are retained conservatively rather than deleted for metadata mismatch.

#### `GET /api/icons/files`

List all files in `/icons/` with names and sizes (debug endpoint).

**Response:**
```json
{ "files": [{"name": "pad_0_main_0_0.png", "size": 4096}] }
```

#### `GET /api/icons/cache`

Dump in-memory cache entries with dimensions and data sizes (debug endpoint).

**Response:**
```json
{ "entries": [{"id": "pad_0_main_0_0", "kind": 0, "w": 128, "h": 128, "data_size": 65536}], "count": 1 }
```

#### `GET /api/icons/file?name=<filename>`

Download a raw icon file from `/icons/`. Returns `image/png` for `.png` files.

- **Query Parameters:** `name` (required, no path separators or `..`)

#### `DELETE /api/icons/file?name=<filename>`

Delete a specific icon file from `/icons/`.

- **Query Parameters:** `name` (required, no path separators or `..`)
- **Response:** `{"success": true}`

---

### Font File API

The `fonts` component belongs to category `display`. Its **Fonts and typography**
fragment and scoped typography config API require `HAS_DISPLAY`; font library
controls, `portal_fonts.js`, and file API routes require `HAS_TTF_FONTS`.
Detected runtime PSRAM also controls font-file availability. The component is
aggregated in `portal_components.cpp`, and the fragment is served through the
generated asset registry. Configured portal
authentication and OPTIONS registration apply to all routes.

The fragment combines device typography selection and its own Save changes
button with a shared font file manager. Provider `fonts` uses the
[common file API](#shared-file-manager-api), including raw upload to
`/file?path=/fonts/<id>.ttf`. Uploading refreshes the selection list without
selecting the uploaded font. Selectors consume every page.

IDs contain 1-31 lowercase ASCII letters, digits, `_`, or `-`, without `.ttf`.
Assets persist through `Storage` at `/fonts/<id>.ttf`. One upload transaction is
active at a time, with owned state and a temporary file. Worker completion
validates through file-backed read-at access, without allocating a font-sized
validation buffer, and publishes the file. Disconnects and failures remove the transaction's
temporary data. Lists never include incomplete uploads. Storage changes publish
health usage and an atomic generation; the display thread rebuilds cached pads
at a safe point without HTTP callbacks touching LVGL.

Invalid IDs and unsupported files return 400; missing assets return 404;
duplicates, competing uploads, and deletion of a font being loaded return 409;
retry a load conflict shortly. Unavailable runtime PSRAM returns
503; storage or resource failures return 507. Delete first to replace an ID.
Deletion is permitted even when pads reference the font, once any cold load
finishes. There is no fixed
upload-byte cap, font-instance cap, or font-memory budget.

See the [Fonts workflow](../user/media/fonts.md),
[label styles](../user/pads/appearance.md#use-label-style-syntax), and
[accepted backend OOM limitation](display-touch-architecture.md#accepted-backend-oom-limitation).

### Sound File API

Sound file management requires `HAS_SOUND_PLAYER` and uses provider `sounds`
through the [common file API](#shared-file-manager-api). Files are stored through
`Storage` at `/sounds/<name>.mp3`, with case-sensitive logical IDs containing
1-31 ASCII letters, digits, underscores, or hyphens.
Uploads stream to temporary storage, reject duplicates, retain the 512 KiB limit,
and validate the existing MP3 frame-sync or ID3v2 header. Whole uploads are not
accumulated in RAM. Playback remains feature-owned:

#### `POST /api/sounds/play?name=<name>`

Play a sound file immediately (for testing).

- **Query Parameters:** `name` (required)
- **Response:** `{"status": "ok"}` on success; `404` if not found

---

#### `GET /api/pad/button_sizes?cols=<N>&rows=<N>`

Compute button dimensions for a given grid layout. Used to render correctly
sized icons.

* **Query parameters**: `cols` and `rows`, each from `1` to `8`
* **Response**:

```json
{
  "display_w": 720,
  "display_h": 720,
  "button_w": 234,
  "button_h": 234,
  "gap": 4,
  "padding": 4,
  "pixel_shift_margin": 4,
  "font_small_h": 16
}
```

#### `GET /api/pad/blocks`

Return the building block catalog, currently including System Info. Each block contains positional button definitions (relative offsets), minimum grid requirements, and optional pad-level bindings.

- **Response:**
```json
[
  {
    "id": "system_info",
    "name": "System Info",
    "desc": "Device health and network status",
    "icon": "info",
    "min_cols": 3,
    "min_rows": 2,
    "min_free": 6,
    "buttons": [
      {
        "col_offset": 0, "row_offset": 0, "col_span": 1, "row_span": 1,
        "label_center": "H",
        "widget_type": "rocker"
      }
    ],
    "bindings": {
      "timer1": "[timer:1]",
      "timer2": "[timer:2]",
      "timer3": "[timer:3]"
    }
  }
]
```

Each button's `col_offset` / `row_offset` is relative to the placement anchor cell. The editor adds the anchor position to compute absolute grid coordinates.

Recipes may instead use adaptive flow layouts as described in the Recipes entry in
the Pads page section above.

#### Recipe Provisioning

Recipes may declare a `provision` object for configuration that accompanies their
buttons. `${parameter}` templates expand recursively throughout this object.
For partial recipes, the reserved `${target_pad}` value resolves to the selected pad's screen ID,
such as `pad_6`; it cannot be declared as a user parameter. Optional `requires`
values are `display`, `audio`, `alarm`, `sound_player`, and `ttf_fonts`. Alarm support
uses `/api/info`'s `has_alarm`, derived from `ALARM_ENABLED`.
Optional `device_classes` restricts either recipe mode to a nonempty allowlist
of `/api/info`'s existing `device_class_slug` values; the shared installer contains
no device-class-specific branches.

An omitted `mode` or `mode: "partial"` retains the existing `layout.buttons`
contract. `mode: "full"` instead requires a nonempty `pads` array of
`{"id":"details","config":{...}}` entries and prohibits `layout` and
`provision.pad`. Configs are complete native grid-pad payloads, including Main
and Overlay, not destination patches. Local IDs use lowercase letters, digits,
and underscores, beginning with a letter. `${pad_details}` resolves to that
entry's selected screen ID throughout the recipe. Full recipes reserve all
`pad_*` parameter IDs and require distinct destinations. Normal pad action
validation and icon preparation/persistence remain authoritative; there is no
new pad-saving endpoint or firmware ABI.
Destination selectors initially map declaration order to Pad 1 onward, leaving
entries beyond the device's pad limit unselected. Users can change the mapping;
the complete replacement confirmation is still required.

An optional recipe-level `fonts` array declares downloadable static TrueType
fonts. Each entry needs a unique lowercase `name` (1-31 letters, digits,
underscores, or hyphens) and a direct HTTPS `url`. Buttons reference that name
with the existing text style syntax, such as `font:dseg7-classic;font_size:96`.

```json
{
  "fonts": [
    {
      "name": "dseg7-classic",
      "url": "https://cdn.jsdelivr.net/npm/dseg@0.46.0/fonts/DSEG7-Classic/DSEG7Classic-Regular.ttf"
    }
  ]
}
```

Recipes declaring fonts automatically require `/api/info`'s `has_ttf_fonts`.
Before changing icons or saving the pad, the browser lists installed fonts,
skips existing names, and downloads and uploads missing fonts through
`POST /api/files/fonts/file?path=/fonts/<name>.ttf`. URLs must permit browser cross-origin
fetches and return static TTF bytes, not ZIP, WOFF2, or variable fonts. External
downloads omit credentials. The device's existing font validation remains in
effect. Font names are assumed to identify stable content: recipes do not
compare hashes or replace installed fonts. A font failure stops installation
before pad or component changes; fonts uploaded before a later failure remain
available for retry. In full mode fonts precede shared components and pad saves.
Use trusted sources and observe each font's license.
After a successful partial or full installation, a font upload or a change to
the `fonts` component's `default_font` or `base_text_size` raises the existing
pending-reboot banner. Reusing an installed font with unchanged typography does
not raise it. Only the user's reboot action restarts the device.

An optional nonempty `confirmation` string prompts before installation. Optional
`post_install` metadata contains a nonempty `message` and a `links` array of
`{"label":"Open alarm schedule","fragment":"alarm-schedule"}` objects.
Fragments must be internal IDs containing lowercase letters, numbers, hyphens,
or underscores, starting with a letter or number. Messages and labels render as
text, not HTML; links are internal hash navigation. Follow-up instructions appear
only after the entire installation succeeds.

```json
{
  "provision": {
    "pad": {
      "bindings": {
        "grid": "${grid_power}",
        "solar": "${solar_power}",
        "home": "[expr:${grid_power} + ${solar_power}]"
      }
    },
    "components": {
      "timers": {
        "1": {
          "expire_actions": []
        }
      }
    }
  }
}
```

The portal reads each component's existing configuration, then recursively merges
the declared object. Arrays are replaced by the recipe value. Partial pad provisioning is
intentionally limited to named bindings: a missing name is added, an identical
name/value pair is accepted, and an existing name with a different value rejects
the installation. This prevents a recipe from silently changing data sources used
by existing buttons.

`provision.components["named-colors"]` uses the existing palette endpoint. The
merged palette preserves unrelated entries and must fit the normal 32-entry
limit. Conflicting definitions are listed before confirmation; accepted recipe
values replace the shared definitions without automatic renaming.

For partial recipes, icons and the pad are saved before any component configuration is written. Each
component is then read, merged, and saved in sequence. Installation is not atomic
across the pad and components: a later failure can leave the pad and earlier
components installed. The portal reports incomplete setup and refreshes the pad
instead of displaying successful-installation instructions.

Full recipes preflight destination mappings, grids, layer occupancy, combined
button limits, operation envelopes, and component availability. They confirm
complete-pad replacement, install fonts, write merged shared components, and
prepare/save pads sequentially in declaration order. Failures report the step
and retain completed changes. Reapplication with the same destinations replaces
pads rather than appending. No transaction, rollback, journal, or recipe-wide OTA
lock is added; existing per-write storage/OTA protections remain in effect.

The Alarm Clock sample replaces Alarm 1's `on_ring` and `on_stop` arrays after
confirmation and sets `enabled` to `false`. It preserves the time, weekdays,
snooze, auto-dismiss, and maximum lateness. Its ring actions repeat a tone and
show `${target_pad}`. Its post-install links open Alarm Schedule and Behavior.
The clock uses the downloadable DSEG7 Classic segment font from the DSEG npm
package via jsDelivr, distributed under the
[SIL Open Font License](https://github.com/keshikan/DSEG/blob/master/DSEG-LICENSE.txt).


#### `POST /api/pad/resolve`

Resolve `[scheme:params]` binding tokens against the device's **live** data and return the resolved text. The pad editor's **Preview live values** button uses this to show what a binding renders to without saving. Resolution runs through the existing LVGL display dispatcher, matching rendering's task and stack budget while preserving its binding context. It resolves **values** only, not pixels. Nothing is persisted. Requires the same portal auth as the other `/api/pad*` routes. Gated `HAS_DISPLAY`. Shares one resolver with the MCP `resolve_bindings` tool.

- **Request:**
```json
{
  "screen": "pad_0",
  "bindings": ["[time:%H:%M]", "[health:heap_free]"],
  "button": { "label_center": "[ha:sensor.solar_power;;%.0f]W", "fg_color": "[expr:[net:any]?\"#22c55e\":\"#334155\"]" }
}
```
  `screen` (optional) supplies that pad's `[pad:name]` context. At least one of `bindings` / `button` is required; a `button` object resolves its bindable `label_*` / `*_color` / `btn_state` / `widget_data_binding[_2..4]` fields.

- **Response:**
```json
{
  "resolved": [ { "input": "[time:%H:%M]", "value": "14:32" }, { "input": "[health:heap_free]", "value": "182 KB" } ],
  "button": { "label_center": "1240W", "fg_color": "#22c55e" }
}
```
  Errors: `400` (bad params / invalid JSON), `503` (busy: another display job is in flight, retry; or out of memory), and `500` (display dispatch timed out or another internal failure occurred). The resolver copies its input before queuing it, so a timed-out request remains safe while the LVGL task finishes and releases its owned data. The two-second timeout is unchanged.

> **Pad save validation.** `POST /api/pad` validates the submitted pad through the shared `pad_validate()` (the same validator the MCP write tools use): grid bounds, span overflow, widget types/config caps, colors, action arrays, binding tokens (unknown scheme, bad health key, …), and named-binding input limits (not dependency-graph validation). Grid pads may include `column_widths_px` and `row_heights_px` integer arrays, one value per track, with `0` representing Auto. Each configured axis must retain at least one Auto track, and fixed sizes must fit the active display after spacing and insets while leaving at least one pixel for every Auto track. Buttons that fall outside a shrunken grid are tolerated (hidden, and reappear when the grid grows).

> **Button background opacity.** Both `buttons` (Main) and `overlay_buttons`
> (Overlay) accept an optional static integer `bg_opacity`, 0-100 percent.
> Omit both `bg_color` and `bg_opacity` to inherit the device background from
> `GET/POST /api/component/button-defaults/config`; firmware opacity is 100.
> A background override contains both fields. A color supplied without opacity
> is opaque; opacity without a color is rejected.
> Explicit 0 is fully transparent. `bg_color` requires a normal color or binding,
> not the literal `transparent`. Invalid color binding results restore the fallback
> color without changing opacity. Only the base background color fill changes,
> not input blocking, content, patterns, shadows, images, or widget fills.
> The Background picker stages color and opacity together, shows alpha over a
> checkerboard in its preview and badge, and preserves overrides through
> save/import/export. Its opacity slider has a read-only percentage.
> Resetting Background clears both overrides.
> On load and import, unsupported saved button background overrides clear both
> fields from the draft, with a notification. Loading marks the cleanup unsaved;
> only Save Pad persists it. Bindings remain intact for runtime resolution.

> **Image credentials.** `GET /api/pad` never returns a button's
> `bg_image_password`. It supplies `bg_image_password_set` instead. On a later
> save, the portal retains a password marked as stored unless the user enters a
> replacement value. The editor shows an orange pending-save state while a
> replacement is entered and restores the stored state when the field is empty.


## Implementation Details

### Architecture

**Backend (C++):**
- `web_portal.cpp/h` - ESPAsyncWebServer with REST endpoints
- `web_portal_icons.cpp/h` - Icon store REST API (upload, delete, list, debug endpoints)
- `config_manager.cpp/h` - NVS (Non-Volatile Storage) for configuration
- `web_assets.h` - PROGMEM embedded HTML/CSS/JS (gzip compressed) (auto-generated)
- `project_branding.h` - `PROJECT_NAME` / `PROJECT_DISPLAY_NAME` defines (auto-generated)
- `log_manager.cpp/h` - Print-compatible logging with nested blocks (serial output only)

**Frontend (HTML/CSS/JS):**
- `web/home.html` - Home page (custom settings)
- `web/network.html` - Network configuration page
- `web/firmware.html` - Firmware update and factory reset page
- `web/bootstrap.min.css` - Bootstrap CSS framework (vendor, bundled into `portal-all.css`)
- `web/portal-custom.css` - Custom portal styles and responsive overrides (bundled into `portal-all.css`)
- `web/portal.js.bundle` - Bundle manifest listing all JS modules in concatenation order
- `web/portal.js` - Entry point (last in the shared bundle)
- `web/portal_*.js` - Feature modules and fragments (see [Asset Bundle System](#asset-bundle-system))
- `web/portal_<feature>.js.bundle` - Optional standalone component-script bundle
- `web/portal_<feature>.css` - Optional standalone component stylesheet
- `web/portal-all.css` - Primary CSS file (bundle target) — served at `/portal-all.css`
- `web/portal-all.css.bundle` - CSS bundle manifest (see [CSS Bundle](#css-bundle))
- `web/_portal_*.css` - Feature CSS fragments (bundled into primary CSS at build time)
- `web/_*.html` (e.g. `_binding_help.html`, `_widget_*.html`, `_style_help.html`,
  `_health_widget.html`, `_reboot_overlay.html`) - Shared HTML partials inlined
  into pages and fragments by `tools/_render_html_template.py`

**Asset Compression:**
- All web assets are automatically minified and gzip compressed during build
- Reduces flash storage and bandwidth by ~80%
- Assets served with `Content-Encoding: gzip` header
- Browser automatically decompresses (transparent to user)
- Shell and fragment HTML use `Cache-Control: no-store`, so a portal reload always discovers the firmware's current asset URLs.
- JavaScript and CSS asset URLs include a timestamp-based build ID, for example `/portal.js?v=1795298400123456789`. The asset generator creates one ID per invocation and shares it between the rendered shell and component URLs emitted by `/api/portal/nav`. Component definitions supply paths without query strings.
- Requests carrying the current build ID use `Cache-Control: public, max-age=31536000, immutable`, including optional scripts. Repeat visits can reuse cached assets without contacting the device. Every rebuild changes the URLs, even when the release version and source are unchanged. Unversioned or stale-ID asset requests still receive the current content, but use `no-store` to avoid caching it under the wrong key.
- The local portal development server keeps `no-cache` and its fixed `dev-mock` identifier. Reloading retrieves current source assets without a firmware build.

### Concurrent Request Throttling

The portal is served by ESPAsyncWebServer / AsyncTCP, whose TX buffers come from DMA-internal SRAM. On boards using ESP-Hosted SDIO (ESP32-P4 + ESP32-C6 co-processor) this pool is small and fragments easily — a parallel storm of large HTTP responses can cause a `copy_buff` NULL assert (`transport_drv_sta_tx`).

To keep concurrent in-flight HTTP requests bounded, the frontend applies several measures:

1. **`window.fetch` cap of 2** — `portal_core.js` wraps the native `fetch` with a small queue (`MAX_INFLIGHT = 2`). Excess calls wait until an in-flight request completes.
2. **`getDeviceInfo()` session cache** — `portal_core.js` exposes `getDeviceInfo(forceRefresh)` that issues at most one `GET /api/info` per page session and caches the result in `deviceInfoCache`. Concurrent first-time callers share a single in-flight promise. Pass `forceRefresh = true` after writes that change reported fields (e.g., saving a pad changes `available_screens`).
3. **`fetchHealthOnce()` shared snapshot** — `portal_health.js` keeps the most recent `/api/health` response in `latestHealth` (updated by every widget poll) and exposes `fetchHealthOnce()` for other fragments. The welcome and version-info fragments call it instead of issuing their own `/api/health` request: if a snapshot exists they get it immediately, otherwise concurrent first-time callers share a single in-flight promise. The widget's periodic poll loop is unchanged and continues to issue `GET /api/health` at the configured interval.
4. **Single CSS asset** — `bootstrap.min.css` + `portal-custom.css` are concatenated into `/portal-all.css` at build time (see [CSS Bundle](#css-bundle)), saving one request and ~1.5 KB through shared gzip dictionary.
5. **Inline favicon** — `shell.html` sets `<link rel="icon" href="data:,">` to suppress the browser's automatic `/favicon.ico` lookup (no extra request, no 404).
6. **`/api/mode` folded into `/api/info`** — the legacy mode endpoint was removed; portal JS derives `portalMode` from `ap_active` on the cached `/api/info` response.
7. **Chunked static asset streaming** — the gzipped PROGMEM asset handler in `web_portal_pages.cpp` (shell HTML, `portal-all.css`, `portal.js`, component assets, fragment HTML) uses a length-aware `AwsResponseFiller` callback with `HTTP_STREAM_CHUNK_SIZE = 4 KB` instead of `beginResponse_P()`. AsyncTCP only calls the filler when LWIP TX buffer space is available, so the response is paced segment by segment and the DMA-internal pbuf pool recycles between chunks. This matters because the browser issues `/portal-all.css` (~38 KB gz) and `/portal.js` (~53 KB gz) **in parallel** as `<link>` / `<script>` tags — those requests are not subject to the `window.fetch` cap and would otherwise queue the full ~90 KB of payload into the DMA-internal pool at once.

The result of these measures is that a fresh portal load on the `release/1.16.0` baseline issues approximately: `GET /`, `GET /portal-all.css`, `GET /portal.js`, `GET /api/info`, `GET /api/health`, `GET /api/portal/nav`, `GET /api/section/welcome` — plus the periodic `GET /api/health` poll. With the fetch cap, at most two are in flight at any moment.

### CPU Usage Calculation

CPU usage is calculated using FreeRTOS IDLE task monitoring:

```cpp
TaskStatus_t task_stats[16];
uint32_t total_runtime;
int task_count = uxTaskGetSystemState(task_stats, 16, &total_runtime);

uint32_t idle_runtime = 0;
for (int i = 0; i < task_count; i++) {
    if (strstr(task_stats[i].pcTaskName, "IDLE") != nullptr) {
        idle_runtime += task_stats[i].ulRunTimeCounter;
    }
}

float cpu_percent = 100.0 - ((float)idle_runtime / total_runtime) * 100.0;
```

### Temperature Sensor

Internal temperature sensor is available on newer ESP32 variants:
- ESP32-C3, ESP32-S2, ESP32-S3, ESP32-C2, ESP32-C6, ESP32-H2

Code uses compile-time detection:
```cpp
#if SOC_TEMP_SENSOR_SUPPORTED
    // Use driver/temperature_sensor.h
#else
    // Return null for original ESP32
#endif
```

### Configuration Storage

Device configuration is stored in NVS (Non-Volatile Storage):
- Namespace: `device_config`
- Survives reboots and power cycles
- Factory reset available via REST API or button (if implemented)

### Captive Portal

DNS server redirects all requests to device IP in AP mode:
- Listens on port 53
- Wildcard DNS: `*` → `192.168.4.1`
- Works with most mobile OS captive portal detection

## Development Workflow

### Modifying the Web Interface

1. Edit files in one of the web asset roots:
  - Shared portal assets: `src/app/web/`
  - Device-class assets: `src/app/device_classes/<class>/web/`

  The bundler scans both locations. Use `src/app/web/` for shared, cross-board
  portal behavior. Use `src/app/device_classes/<class>/web/` for feature files
  that only make sense for one device class (for example, the e-paper page,
  its fragment init, and any device-class-specific JS state management).

  Under `src/app/web/`:
   - Shared HTML partials (inlined by `tools/_render_html_template.py`):
     - `_binding_help.html`, `_widget_*.html`, `_style_help.html`,
       `_health_widget.html`, `_reboot_overlay.html`
   - Page files:
     - `home.html` - Home page structure
     - `network.html` - Network configuration
     - `firmware.html` - Firmware update and reset
   - Styling and logic:
     - `bootstrap.min.css` - Bootstrap CSS framework (vendor, bundled)
     - `portal-custom.css` - Custom portal styles and overrides (bundled)
     - `portal-all.css` - Primary CSS file served by the device (bundle output)
     - `portal-all.css.bundle` - CSS bundle manifest
     - `_portal_*.css` - Feature CSS fragments (bundled into primary CSS)
     - `portal.js.bundle` - Bundle manifest (module load order)
     - `portal_*.js` - JS feature modules and fragments
     - `portal.js` - Entry point (must be last in bundle)

    The e-paper Image Sources fragment uses an explicit source-mode discriminator.
    Register its field names in `epaper_init.js` and include them in the
    page-specific `saveImageConfig()` field list. The Service token is
    write-oriented: the config GET hook returns `epaper_service_token_set`, never
    the token value. Service controls are exposed only when
    `epaper_service_supported` is true; current firmware sets that capability only
    for the reTerminal E1003. `epaper_frame_offline_refreshes_between_syncs`
    is additionally gated by Service mode, SD-cache capability, and enabled SD
    caching. It accepts only `0..16`; the UI supplies an interval-based cadence
    hint and explains that longer offline runs delay new server content and
    status updates.

    The e-paper Image & Schedule fragment also contains a client-only Battery
    Horizon estimator. Its battery capacity, new-photo, and manual-refresh
    sliders are deliberately not registered configuration fields and are never
    posted to `/api/config`. The estimator uses the current unsaved form values
    to show a precise day estimate on a compressed timeline, an approximate
    daily energy budget, detailed assumptions, and context-sensitive
    battery-saving tips. Its Battery Horizon hero remains visible as a compact
    sticky section above the estimator controls; the hero color adapts to the
    estimate. On narrow screens, the estimate remains visible while the wide
    timeline is hidden to prevent horizontal scrolling. Each configured new
    photo adds estimated fetch and cache-invalidation work without becoming a
    persisted config field. The calculation follows the active source mode:
    direct image URLs can use CRC32 sidecars to skip unchanged panel updates,
    while Next API Service mode relies on its `Keep` response. When Service
    batching is enabled, every queued image is budgeted as a panel refresh and
    only queued SD-cache misses add payload work to the preceding online sync.
    On the reTerminal E1003, **Record wake diagnostics** persists an append-only
    CSV file at `/epaper-wake-log.csv` in internal storage. The Image & Schedule
    fragment exposes authenticated download and clear actions. Each completed
    wake records its outcome, battery reading, timing breakdown, and batch
    cache/download aggregates, including failed transfer counts and partial
    bytes. `recorded_at_unix` is blank until the clock is valid, and
    `sidecar_http_status` is blank in Service mode. `pre_delivery_ms` ends
    before CSV logging and status reporting; `selected_image_fetch_ms` covers only the
    selected image's cache read or download, not all batch requests.
    `batch_manifest_result` is `not_attempted` if no manifest request was
    made. `batch_http_ms` sums manifest and batch-image HTTP setup and transfer
    times (including failed attempts, excluding cache reads, parsing, SD writes,
    drawing, and `/next` fallback). `batch_slowest_request_ms` is the maximum
    of those requests; `fallback_used` is 1 when a batch refresh invokes
    `/next`. `batch_manifest_http_ms` measures the manifest HTTP setup and
    transfer alone; `batch_manifest_http_code` is the GET result (positive
    response status, negative HTTPClient error, or 0 if no GET completed).
    `fallback_elapsed_ms` includes the whole `/next` client call, including
    cache access; `fallback_http_code` reports its last GET, including a
    redirected content GET if applicable. Both are 0 when no fallback ran.
    `previous_sleep_requested` distinguishes a valid zero-second sleep request
    from no retained request; `previous_requested_sleep_s` belongs to the
    preceding wake and is the value supplied to the sleep hook, not a measured
    sleep duration. Compare it to the next row's `wake_reason` and timestamps
    when investigating unexpectedly short intervals. Storage failures only
    emit a serial warning and never interrupt the refresh or sleep path. Clear
    any earlier wake CSV before collecting rows with these new columns; no
    in-place schema migration is performed.

2. Rebuild to embed assets:
   ```bash
   ./build.sh <board>
   ```
   
   This automatically:
  - Replaces `{{HEADER}}`, `{{NAV}}`, `{{FOOTER}}`, `{{BINDING_HELP}}` placeholders in HTML pages
   - Minifies HTML (removes comments, collapses whitespace)
   - Minifies CSS using `csscompressor`
  - Concatenates JS modules per `portal.js.bundle` chunk, then minifies using pinned Terser
   - Concatenates CSS fragments per `*.css.bundle` manifests (if present), then minifies using `csscompressor`
   - Gzip compresses all assets (level 9)
  - Generates `build/<board>/web-assets/web_assets.h` with selected embedded byte arrays
  - Generates `project_branding.h` and `repo_slug_config.h` in that output directory
   
   The build script shows compression statistics:
   ```
   Portal assets: one bundle per configuration, <total> gzip bytes
     portal_js_gz: <javascript> bytes
     portal_all_css_gz: <stylesheet> bytes
   ```

3. Upload and test:
   ```bash
   ./upload.sh
   ./monitor.sh
   ```

### Asset Bundle System

JavaScript minification requires Node.js 18 or newer and npm. Run
`npm ci --prefix tools` to install the locked build dependency before an offline
build; otherwise the generator installs it when missing. Top-level function names
and property names remain intact for inline HTML and dynamically loaded scripts.

The shared bundle excludes binding-editor modules when `HAS_DISPLAY` is false
and extension-manager code when `HAS_NATIVE_EXTENSIONS` is false. Fragment arrays
and their lookup entries use the same feature conditions as the owning components,
including MCP, music, recipes, hardware buttons, and camera motion. Each board
embeds one selected gzip stream per bundle, with no generated variant matrix.

The minifier supports `.bundle` manifests for both JavaScript and CSS. A bundle manifest lists source files that should be concatenated into a single asset at build time, reducing HTTP requests, route handlers, and flash usage on the ESP32.

Manifest parsing trims leading and trailing whitespace without interpreting
shell quoting or escapes. Comments may contain apostrophes and quotation marks.

`tools/portal_assets.py` shares discovery, predicate resolution, filtering, and
compression for JavaScript and CSS. Duplicate basenames across asset roots are
errors rather than implicit shadowing.

#### Feature Ownership And Selection

`build.sh` supplies the fully expanded Arduino compiler recipe after applying
board and profile flags. The asset builder preprocesses `board_config.h` with
that recipe, including inherited board overrides and target/PSRAM defines.
It does not infer feature values from board names or regex-parsed defines.
Outputs live in `build/<board>/web-assets/`; compile-time guards reject stale
headers whose feature selection differs from the firmware.

Use these ownership mechanisms:

- Bundle modules inherit the current `# [chunk:NAME EXPRESSION]` predicate.
  Expressions support C-preprocessor `&&`, `||`, `!`, and parentheses. Keep
  providers and shared helpers before consumers.
- Standalone scripts, styles, and fragments require an explicit entry in
  `tools/portal_assets.py`'s `OWNERS` map, matching their native route/component
  condition. Adding an unowned standalone asset fails generation.
- Widget assets inherit native predicates from the
  [widget manifest](../../src/app/widgets/manifest.json). Keep runtime availability checks for
  capabilities that can also disappear after compilation.
- Mixed shared modules use balanced `// @portal-if EXPRESSION` and
  `// @portal-endif` lines. Nested blocks are supported. Filtering occurs before
  syntax checking and minification; keep each selected result valid JavaScript.
  Raw sources remain valid JavaScript for device-free development and tests.

For example:

```javascript
```

Unknown predicates and malformed blocks fail generation, including blocks in
unselected modules. `tests/test_portal_asset_gates.js` preprocesses the generated
headers, decompresses selected payloads, and checks widget/fragment parity,
helper ordering, syntax, and absent disabled-feature symbols across headless,
display, opt-out, and device-class profiles. Existing behavior tests exercise
enabled editors and unsupported-configuration safety. The generated
`portal-assets.json` records the actual decisions and compressed payload sizes.

Generic catalog-driven action controls, ordinary field/layout helpers, and
existing image-path selection stay shared intentionally. They support multiple
features or preserve configuration, rather than implement a disabled device
feature. Imported unsupported widgets retain their selected type and data;
saving an edit requires clearing or replacing an unsupported widget, matching
the existing unsupported-action recovery behavior. Do not silently drop fields
or repopulate unavailable editors just to support cross-board import.

#### Shared JavaScript Bundle

Shared JavaScript source files are concatenated into a single `portal.js` asset at build time.

**How it works:**

1. `src/app/web/portal.js.bundle` lists every JS module in dependency order (one filename per line, `#` comments ignored)
2. `tools/portal_assets.py` resolves each manifest entry across `src/app/web/` and `src/app/device_classes/*/web/`, rejecting collisions
3. The builder selects matching chunks and feature blocks, concatenates their files, minifies the result, and gzip-compresses it into `web_assets.h`
4. Every HTML page loads a single `<script src="/portal.js"></script>`
5. One C++ handler (`handleJS`) serves the bundled asset

#### Component Assets

Components can provide feature-specific assets without adding them to the shared
bundle. Set `ComponentDef.portal_script` and/or `ComponentDef.portal_style` to
dedicated route paths. `GET /api/portal/nav` publishes those optional paths for
each component; `portal_nav.js` loads that item's styles and scripts when it is
opened, before invoking its fragment initializer. Concurrent requests and
revisits share successful asset loads. Failed loads can be retried without
blocking unrelated navigation items.

The camera components demonstrate this pattern: they advertise
`/portal-camera.js` and `/portal-camera.css`, served by dedicated handlers in
`web_portal_pages.cpp` and routes in `web_portal_routes.cpp` under `HAS_CAMERA`.
Their source assets remain outside `portal.js.bundle`, so non-camera builds do
not embed or serve camera payloads.

The Bluetooth component uses the same pattern with `/portal-bluetooth.js`.
Its fragment, script, handler, and route share the `HAS_BLE || HAS_BLE_HID`
gate. Power and event validation, fragment initialization, and saved-value
updates stay in that script rather than the shared configuration bundle.

**Module organization:**

| Category | Files | Purpose |
|---|---|---|
| Core | `portal_core.js` | Navigation, mode detection, shared utilities |
| Shared libraries | `portal_binding_validator.js`, `portal_action_editor.js` | Reusable components used by multiple pages |
| Configuration | `portal_config_actions.js`, `portal_config.js` | Home page settings (fragments before main) |
| Firmware | `portal_firmware.js` | Firmware update page |
| Health | `portal_health_sparkline.js`, `portal_health.js` | Health widget (sparkline fragment before main) |
| Pad editor | `portal_pad_colors.js`, `portal_pad_io.js`, `portal_pad_blocks.js`, `portal_pad_icons.js`, `portal_pad_defaults.js`, `portal_pad_grid.js`, `portal_pad_dialog.js`, `portal_pad_editor.js` | Visual pad editor (fragments before main) |
| Entry point | `portal.js` | Must be last — bootstraps the application |

**Adding shared JS:**

1. Create the module in the correct root:
  - Shared module: `src/app/web/portal_myfeature.js`
  - Device-class module: `src/app/device_classes/<class>/web/portal_myfeature.js`
2. Add the filename (basename only) to `portal.js.bundle` in the correct dependency position (before any file that calls its functions, after any file it depends on)
3. Use a matching feature predicate for feature-only code, then run `./build.sh <board>`

**Fragment pattern:** Large modules are split into a main file and one or more fragment files. Fragments are listed before the main file in the bundle manifest so their functions are available when the main file executes. For example, `portal_health_sparkline.js` (fragment) appears before `portal_health.js` (main).

**Build-time validation:** The build automatically validates the bundle before minification:

- **Manifest check** — every file listed in the `.js.bundle` manifest must exist; missing files cause a hard build error
- Selected JavaScript is checked with `node --check` after filtering, before minification

> **Feature branches** may add additional modules such as `portal_brews.js`. These follow the same pattern: add the file, add it to the bundle manifest, no C++ changes needed.

#### CSS Bundle

CSS files can also be bundled using the same manifest pattern. This allows feature branches to keep their CSS in separate `_`-prefixed files that get concatenated into the primary stylesheet at build time — avoiding merge conflicts in shared CSS files.

**How it works:**

1. `src/app/web/portal-all.css.bundle` lists CSS files in cascade order (one filename per line, `#` comments ignored)
2. The minifier concatenates the listed files, minifies with `csscompressor`, and gzip-compresses the result into `web_assets.h`
3. The primary CSS file (e.g., `portal-all.css`) is served as a single asset — same as without a bundle

**Concatenation order matters:** CSS cascade rules mean later entries override earlier ones at equal specificity. List base/shared styles first and feature-specific overrides last.

**Adding feature CSS:**

1. Create `src/app/web/_portal_myfeature.css` (underscore prefix excludes it from individual serving)
2. Create or update `portal-all.css.bundle` with the filename before the primary CSS file
3. Use a matching feature predicate, then run `./build.sh <board>`

**Build-time validation:** Every file listed in a `.css.bundle` manifest must exist; missing files cause a hard build error.

### Adding REST Endpoints

1. Add handler function in `web_portal.cpp`:
   ```cpp
   void handleNewEndpoint(AsyncWebServerRequest *request) {
       JsonDocument doc;
       doc["data"] = "value";
       String response;
       serializeJson(doc, response);
       request->send(200, "application/json", response);
   }
   ```

2. Register route in `web_portal_init()`:
   ```cpp
   server->on("/api/newpoint", HTTP_GET, handleNewEndpoint);
   ```

3. Update `web_portal.h` documentation comments

4. Document in this file (REST API section)

### Testing Portal Modes

**Test Core Mode:**
```bash
# Reset config to trigger AP mode
curl -X DELETE http://192.168.1.100/api/config
# Or erase flash
./upload-erase.sh
./upload.sh
```

**Test Full Mode:**
```bash
# Configure WiFi via portal, then access at device IP
curl http://192.168.1.100/api/info
```

## Troubleshooting

### Cannot Access Portal in AP Mode

- Check SSID: Should be `ESP32-XXXXXX`
- IP address: Always `192.168.4.1`
- Disable mobile data (can interfere with captive portal)

### Portal Not Responding After WiFi Config

- Check serial monitor for IP address
- Verify WiFi credentials are correct
- Check router DHCP settings
- Use fixed IP if DHCP fails

### WiFi Connection Issues After OTA or Reboot

If WiFi fails to connect after firmware update or reboot:
- Device has automatic reconnection with 10-second watchdog
- Hardware reset sequence clears stale WiFi state on each connection attempt
- Check serial logs for detailed connection status (SSID not found, wrong password, etc.)
- If persistent, use physical reset button to fully power-cycle WiFi hardware
- Auto-reconnect and event handlers ensure recovery from temporary drops

### OTA Update Fails

- Verify `.bin` file (not `.elf` or other format)
- Check file size vs available OTA partition space
- Ensure stable power supply during update
- Monitor serial output for error details

### Health Monitoring Shows "N/A"

- **Temperature N/A**: Normal on original ESP32 (no internal sensor)
- **WiFi stats N/A**: Normal when not connected to WiFi
- **CPU 0%**: Check FreeRTOS configuration

### Cannot Connect to mDNS Hostname

- Windows: Install Bonjour service
- Linux: Install `avahi-daemon`
- Some networks block mDNS (use IP instead)

### Entering Config Mode Without a Button

headless sensor builds (`!HAS_DISPLAY && !IS_EPAPER_FRAME`) configured for
`duty_cycle_ha` or `duty_cycle_ble` temporarily select `PowerMode::Config`
on any reset other than `ESP_RST_DEEPSLEEP`. They connect to saved Wi-Fi,
falling back to the recovery AP if needed, without modifying `operating_mode`.
Explicit Config/AP entry requests take precedence. Always-on and device-class
duty-cycle modes retain their existing boot behavior.

`portal_idle_timeout_seconds` controls recovery inactivity; zero disables
auto-sleep. Its compile-time default is `CONFIG_DEFAULT_PORTAL_IDLE_SECONDS`
(120 seconds globally, overridden to 30 on the sensor-node boards).
Persisted values take precedence. Portal activity resets the timer; OTA and
configuration uploads inhibit timeout sleep. Automatic duty-cycle recovery
sleeps for `duty_cycle_wake_seconds`, then resumes the saved mode on deep-sleep
wake. Other recovery entries retain their existing sleep duration, equal to
the portal timeout.

If `POWERON_CONFIG_BURST_ENABLED` is enabled, two qualifying power-on boots
force the recovery AP. The first arms an NVS marker, which expires after about
ten seconds of uptime or is cleared before intentional sleep. A second
`ESP_RST_POWERON` while armed consumes the marker and requests the AP.
Non-power-on resets clear the marker. This remains a fallback when a direct
recovery AP entry is needed; it does not change the saved operating mode.

## Security Considerations

**Current Implementation:**
- Optional HTTP Basic Authentication for the portal UI pages and all `/api/*` endpoints (Full Mode only)
- In Core Mode (AP + captive portal), authentication is intentionally disabled to allow initial provisioning
- Basic Auth credentials cannot be changed via the web UI/API while in Core Mode

**Limitations:**
- The portal uses plain HTTP by default; HTTP Basic Auth does not provide transport encryption. Use only on trusted networks, or put the device behind a VPN/reverse proxy/TLS terminator.

**Production Recommendations:**
- Enable HTTP Basic Auth when the device is reachable on a shared network
- Prefer HTTPS (with real certificate validation) when feasible
- Implement rate limiting on sensitive endpoints
- Add CSRF protection for POST/DELETE operations
- Whitelist allowed WiFi SSIDs (prevent evil twin attacks)

## Related Documentation

- [Script Reference](scripts.md) - Build and upload workflows
- [Library Management](library-management.md) - Adding dependencies
- [WSL Development](wsl-development.md) - Windows development setup
