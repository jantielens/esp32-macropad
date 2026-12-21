---
title: ESP32 Macropad
description: Turn ESP32 boards into shortcut panels, live dashboards, game controls, and specialized instruments.
---

Your favorite shortcut, one tap away. Your home's energy use, live on your desk.

**ESP32 Macropad** is open-source firmware for customizable touchscreen controls
and dashboards, with game controls and specialized instruments to explore too.
Flash a supported board, then build and configure it in your browser.
No coding required for everyday configuration.

## 🚀 Try It

1. Choose your exact board and firmware variant in the [online installer](https://jantielens.github.io/esp32-macropad/). Check [supported hardware](#-supported-hardware) if you're still choosing a board.
2. Connect it by USB and flash in **Chrome** or **Edge**. No compiler or command-line tools needed.
3. Join its setup hotspot, connect it to your Wi-Fi, and open the web portal to make your first button.

Start with a Macropad build for touchscreen controls and dashboards.
[First-time setup](#-getting-started) walks you through a "Hello!" button that
needs no keyboard pairing or Home Assistant connection.

## 💡 What Can You Build?

### A Macropad: Your Shortcuts, Without the Finger Gymnastics

Put a complex keyboard combo behind one button. Add text snippets, presentation
controls, and media keys beside it. **USB and BLE keyboard macros** put your
favorite shortcuts on screen instead of making you memorize them.

On USB or BLE HID boards, add a **Mousepad** for pointing, clicking, and button-zone dragging,
a **Scrollpad**, or **gamepad controls** with two sticks, two triggers, a hat,
and 16 buttons. Multicontact drivers support button-zone dragging, simultaneous controls, and
two-finger Mousepad scrolling.

All controls use the selected USB or BLE transport. Gamepad output is generic HID,
not XInput; host and application support varies.
See [keyboard macros](docs/user/integrations/keyboard-mouse-gamepad.md),
[mouse controls](docs/user/widgets/mousepad.md), and
[gamepad controls](docs/user/widgets/gamepad.md).

### A Smart Home Panel: Controls That Fit Your Routine

Lights, blinds, music, and a good-night scene belong together when you use them
together. Build a bedside remote that calls **Home Assistant services** over
the ESPHome Native API.

Pair through Home Assistant's ESPHome integration. Supported device entities
and controls appear there without custom discovery YAML. Automations can switch
screens, wake the display, and send sounds or notifications back.

[Connect to Home Assistant](docs/user/integrations/home-assistant.md).

### A Live Dashboard: Your Data at a Glance

Is the house running on solar or drawing from the grid? Put the answer in a large
gauge, give battery charge its own bar, and show the day's trend in a sparkline.
Mix **gauges, bar charts, sparklines, tables, and scrollable lists** with ordinary
buttons and adjustment rockers. Advanced options include multi-ring gauges with
target zones and multi-line sparklines; supported builds can backfill history
from Home Assistant after reboot.

For a playful alternative to readings, a [Face widget](docs/user/widgets/README.md#face)
can blink, look around, and react to your data through emotion bindings.

For a Home Assistant sensor reporting watts, the label
`Solar: [ha:sensor.solar_power;;%.0f W]` shows the live reading with its unit.

Arrange up to **16 pads** with flexible grids (up to 8x8, board-dependent) and
buttons spanning multiple positions. Style them with icons, images, colors,
and aligned labels. Try DSEG7 for seven-segment readings, Doto for a pixel look,
or Bebas for bold labels. Smooth value animations bring readings to life;
idle pads, display sleep, fading, and pixel shifting handle downtime.

[Design your first pad](docs/user/pads/editing.md).

### Live Bindings: A Dashboard That Reacts to Your Data

A gauge can turn red when consumption rises; a control can disappear when it
isn't available. **Bindings** connect data to labels, colors, widgets, button
states, and action values. Add `[health:cpu]%` for device load, or
`[time:%H:%M;Europe/Amsterdam]` for a local clock.

Combine Home Assistant entity values and JSON fields with clocks, timers, health, and data from
enabled media or camera features. Expressions, formatting, fallbacks, and named
bindings keep it reusable. The editor checks syntax and previews live values.

Read enabled local sensors using
`[sensor:temperature;%.1f|N/A]` or a key listed for your board. See
[local sensor bindings](docs/user/pads/data-sources.md#read-local-sensors-and-health).
Use `[battery:percentage;%.0f|N/A]` for
[shared battery information](docs/user/pads/data-sources.md#show-battery-information);
unsupported measurements use the fallback on battery-telemetry boards with
fewer capabilities. Boards without battery telemetry omit the battery scheme.

[Explore binding templates](docs/user/pads/bindings.md).

### Automation & Timers: One Tap Starts the Routine

Configure one persistent alarm in the portal's **Alarm** settings. Choose
weekdays for weekly repetition, or leave them all unselected to ring once at the
next selected local time and then disable. Add up to three ring and stop actions.
Missed alarms recover within a device-wide lateness window, default six hours,
after time synchronization. Only the latest eligible occurrence rings.
Use **Alarm Control** on pad buttons or MCP to Snooze and Cancel. **Loop Tone**
and **Loop MP3** are available for ring actions. The dedicated **Timezone**
settings offer grouped cities and a device-time preview; changes apply on Save.
The device-wide timezone also supplies the default for `[time:format]` bindings.
See the [alarm guide](docs/user/device/alarms.md).

Start a focus timer, lower the brightness, and show a confirmation with one tap.
When time is up, play a sound and pulse the screen. **Three independent timers**
support countdowns, stopwatches, and expiry actions.

Chain up to three actions per tap or long-press, including delays and pausable
confirmation actions. Notifications and confirmations share two device-wide
appearance templates, edited under **Pads → Dialog appearance**. Swipes,
full-screen taps, physical buttons, boot, and camera motion can trigger actions
where supported. Notifications, pulsing
alerts, beep patterns, and MP3 sounds provide the feedback.

[Configure actions](docs/user/pads/actions.md) and
[timers](docs/user/device/timers.md).

### Images, Cameras & Music: More Than a Control Panel

Turn an unused display into a **JPEG/PNG slideshow**, advance photos with buttons,
or bring remote images and camera views into your dashboard.

Camera builds add preview, snapshots, a camera roll, and MJPEG streaming.
Local motion detection can trigger actions or keep the display awake without
cloud processing. It detects movement, not a person sitting still.

Audio builds can play your **MP3 library** with metadata, progress, and volume
controls. Supported music-analysis builds add audio-level and frequency-band
visualizations.

See [images](docs/user/media/images.md),
[camera workflows](docs/user/media/camera.md), and
[music](docs/user/media/audio.md#manage-a-music-library).

## 🎨 Make It Your Own

### Build in Your Browser

Drag buttons into place, resize them, pick an icon, and preview the layout at your
device's aspect ratio. Save and see the result on your device. **Template pads**,
shared styling defaults, and building blocks let you reuse what works.

Offline widget type icons identify both local and inherited buttons in the pad
editor. Unlabeled widgets show a larger symbol and their name when space allows;
the grid remains a configuration overview rather than a live data preview.

Display builds offer **Display > Fonts and typography** for shared text defaults
and, on supported hardware, uploaded static TrueType
fonts. Use them for device typography or individual labels. Upload only trusted
files and check the [font guide](docs/user/media/fonts.md) for supported formats,
memory risks, and replacement behavior.

Install parameterized recipes from your device-saved catalog, starting with the
repository's Pomodoro, Alarm Clock, and Home Energy examples. Alarm Clock installs
disabled, with links to finish configuring its schedule and behavior. Copy buttons or pads, and
import/export configurations as JSON to back up or share your work.

The portal also handles settings, media, health diagnostics, and screen previews,
with optional HTTP Basic Auth. Supported builds offer **over-the-air updates**
with rollback protection.

Supported builds also expose recent logs, retained crash reports, and screen
captures for troubleshooting. Check the [diagnostics guide](docs/user/device/diagnostics.md)
for availability, privacy warnings, and how to distinguish saved evidence from
the device's current state.

[Open the pad editor guide](docs/user/pads/README.md) or
[tour the web portal](docs/user/portal.md).

### Ask an AI Assistant to Help

"Create a pad with a clock, a CPU gauge, and a kitchen-lights button."

The built-in **Model Context Protocol (MCP) server** lets compatible clients such
as VS Code Copilot Chat, Cursor, and Claude Desktop inspect the device, resolve
bindings, control available features, and author pads and buttons.
It is off by default, requires a token, and separates read, control, and pad
authoring permissions. Enable it only on a trusted LAN; its HTTP transport is not
encrypted.

[Connect your assistant](docs/user/integrations/ai-assistants.md).

### Add Something the Built-In Widgets Cannot Do

A Nixie clock, a word clock, Matrix rain, or a clock with a game running inside it:
**native Extensions** add custom visualizations and interactions to your buttons.
Download a package for your device target, upload it through the portal, and
configure each button that uses it.

Extensions run native code, so install only modules you trust. Support and slot
capacity depend on the board; oversized packages are rejected.

[Browse the Extensions catalog](https://jantielens.github.io/esp32-macropad/extensions.html)
or [build your own](docs/dev/extensions.md).

## 🔬 Beyond the Macropad

### A Dashboard That Sleeps Between Updates

An **E-Paper Frame** wakes, fetches an image, refreshes the panel, and returns to
deep sleep. Rotate images, choose hourly refresh windows, and estimate battery
life in the portal. Supported service setups can cache a batch
for offline refreshes between network syncs.

Want buttons instead? **Interactive E-Paper** runs the customizable pad UI with
black-and-white or grayscale rendering. It is a different firmware experience
from the sleep-first image frame.
Depending on the hardware, navigate with touch or physical buttons.
Use the [hardware reference](docs/user/hardware.md#e-paper) for panel support,
wiring, and control assignments.

[Choose an e-paper experience](docs/user/specialized/epaper.md) or
[set up an E-Paper Frame](docs/user/specialized/epaper-frame/README.md).

### A Sensor Node Without a Screen

Report temperature, humidity, pressure, battery level, or presence with the
appropriate sensors and board. Run continuously or wake periodically to send
supported state through the ESPHome Native API, then sleep. BLE telemetry builds can send **BTHome** sensor
advertisements without starting Wi-Fi on normal wakes. The browser portal still
handles configuration, even when there is no display.

### ☕ Your Next Brew, Measured

The **Coffee Scale** firmware combines a load cell with live weight and flow-rate
readings. Follow stage-based espresso or pour-over templates, then revisit the
recorded brew history. Calibration, templates, and brew logs live in the web portal.

[Set up a Coffee Scale](docs/user/specialized/coffee-scale/README.md).

### 🎞️ Tools for the Analog Darkroom

The **Darkroom Timer** handles enlarger exposures, f-stop test strips, light
metering, and print logs, with Shelly Wi-Fi relays controlling the enlarger and
safelight. The **Shutter Tester** measures camera shutter speeds and curtain timing
with photodiodes, and saves sessions for comparison.

Explore the [Darkroom Timer](docs/user/specialized/darkroom-timer/README.md) and
[Shutter Tester](docs/user/specialized/shutter-tester/README.md).

### 🎙️ Voice as Another Input and Output

The **Voice Assistant** variant records speech, transcribes it through Azure,
and can send the result to a Home Assistant service over the ESPHome Native API.
Speak binding-driven text using cloud
text-to-speech for audible replies. It provides the voice pieces for your own
automation, not a standalone conversational assistant; cloud credentials and an
external reply workflow are required for that experience.

[Set up the Voice Assistant](docs/user/specialized/voice-assistant.md).

## 📱 Supported Hardware

From a compact round display to a 7-inch control panel or a battery-powered
e-paper frame, choose the board that fits the job. Features depend on the exact
board and firmware variant. The [hardware index](docs/user/hardware.md) links
every target to its connections, safety notes, and recovery procedure; use it
alongside the [installer](https://jantielens.github.io/esp32-macropad/) to choose
the right combination.

Supported display boards require PSRAM for the firmware's memory needs.
Headless sensor targets have different requirements.

Persistent storage uses internal flash or a MicroSD card, depending on the
target. It holds pad configurations, images, sounds, and recorded data such as
brew logs or shutter-test sessions. SD-primary variants give media and recordings
more room without using the board's internal flash for those files.

| Board | Chip | Display | Resolution | Shape |
|-------|------|---------|------------|-------|
| **Guition ESP32-S3-4848S040** | ESP32-S3 | 4.0" IPS LCD | 480 × 480 | Square |
| **Guition JC3248W535** | ESP32-S3 | 3.5" IPS LCD | 480 × 320 | Landscape |
| **Guition JC4827W543C** | ESP32-S3 | 4.3" IPS LCD | 480 x 272 | Landscape |
| **JC3636W518** | ESP32-S3 | 3.6" IPS LCD | 360 × 360 | Round |
| **M5Stack StopWatch** | ESP32-S3 | 1.75" AMOLED | 466 × 466 | Round |
| **Waveshare ESP32-P4 Touch LCD 4B** | ESP32-P4 | 4.0" IPS LCD | 720 × 720 | Square |
| **Guition JC4880P433** | ESP32-P4 | 4.3" IPS LCD | 480 x 800 | Portrait |
| **Guition JC1060P470C** | ESP32-P4 | 7.0" IPS LCD | 1024 × 600 | Rectangle |
| **CrowPanel Advanced 9-inch v1.2** | ESP32-P4 | 9.0" IPS LCD | 1024 × 600 | Rectangle |
| **Soldered Inkplate 5V2** | ESP32 | 5.17" 3-bit grayscale e-paper | 720 × 1280 | Portrait |
| **Soldered Inkplate 6FLICK** | ESP32 | 6.0" e-paper, Frame or Interactive firmware | 1024 x 758 | Landscape |
| **Seeed reTerminal E1003** | ESP32-S3 | 10.3" e-paper, Frame or Interactive firmware | 1404 x 1872 | Portrait |
| [**Seeed reTerminal Sticky**](src/boards/reterminal-sticky-interactive/README.md) | ESP32-S3 | 3.97" four-level e-paper, GT911 touch; [SD variant](src/boards/reterminal-sticky-interactive-sd/README.md); hardware acceptance pending | 800 x 480 | Landscape |
| **Elecrow CrowPanel 4.2 Interactive** | ESP32-S3 | 4.2" SSD1683 B/W e-paper, physical inputs, no touch | 400 x 300 | Landscape |
| **ESP32-C3 Super Mini** | ESP32-C3 | Headless sensor node | N/A | N/A |
| **DFRobot FireBeetle 2 ESP32-C6** | ESP32-C6 | Headless AHT10 sensor node | N/A | N/A |

### Pick the Right Variant

JC3636W518 SD-primary builds offer no HID (`jc3636w518-sd`), USB
(`jc3636w518-sd-usb`), or BLE (`jc3636w518-sd-ble`).
Use the USB variant to retain the unsuffixed target's
previous USB support. See the [SD variant guide](src/boards/jc3636w518-sd/README.md).

| Capability | What to check |
|------------|---------------|
| USB keyboard, mouse, and gamepad | Firmware HID support and a native device/OTG connector, not a USB-UART or host-only port |
| BLE keyboard, mouse, and gamepad | BLE HID support in the exact firmware and a compatible Bluetooth host |
| Alarms | Alarm support in the installed firmware |
| Native Extensions | Supported architecture, package ABI, and usable slot capacity |
| Audio, microphones, and cameras | Hardware and firmware support vary; check the exact installer target |
| SD primary storage | Required card format and mount behavior; changing backend does not migrate files |
| OTA updates | A supported OTA partition layout; not available on every target |

Specialized firmware can require additional sensors or services. Start with the
[specialized workflows](docs/user/specialized/README.md), then check the exact
board reference for wiring, power, storage requirements, and firmware limits.

More boards are welcome. The [modular display and touch drivers](docs/dev/display-touch-architecture.md)
provide a starting point for adding yours.

## 🚀 Getting Started

### Install Firmware

Use the [online firmware installer](https://jantielens.github.io/esp32-macropad/).
No compiler or command-line tools are needed.

1. Choose a device class, then select your exact board and firmware variant.
2. Open the linked USB flash page in **Chrome** or **Edge** (WebSerial required).
3. Connect your board via USB, click **Connect**, and follow the installer prompts.

Already running an OTA-capable build? [Update over Wi-Fi](https://jantielens.github.io/esp32-macropad/update.html)
from the site or use the device's web portal.

The installer's **Footprint** view shows firmware sizes for the latest deployed
stable release. A **Firmware footprint** link beside each board's enabled
features opens its report when data is available. PR and manual build reports
are downloadable from the workflow's `firmware-footprint` artifact; releases
also attach the combined report ZIP and JSON. See the
[report guide](docs/dev/scripts.md#github-build-and-release-reports) for details
and local viewing.

### First-Time Setup

After flashing, the device starts a setup Wi-Fi network for initial configuration.
The device screen shows the active network name, password, and portal URL. The
network is open by default; see the [setup guide](docs/user/getting-started.md)
to configure a shareable AP password.

1. Connect to the device's Wi-Fi hotspot. Macropad builds use `ESP32-MACROPAD-XXXXXX`; other device classes use their own prefix.
2. Configure your Wi-Fi credentials in the captive portal.
3. After the device reboots, open `http://<device-name>.local` on your network.

On a Macropad build, make your first button do something you can see:

1. Open **Pads**, choose a pad, and add a button labeled `Hello`.
2. Add a **Show notification** tap action with the message `Hello!`.
3. Save, open that pad on the device, and tap the button to see the message.

No Home Assistant connection or HID setup is needed for this first test.

For HID controls, select your transport in **Connectivity > Keyboard, Mouse & Gamepad**,
save, and reboot. Output defaults to Off. Check your
[board's connector and power guidance](docs/user/hardware.md) before connecting
HID hosts or multiple power sources.

[Follow the first-time setup guide](docs/user/getting-started.md).

For portable settings and pad backups, see
[Back up and restore configuration](docs/user/device/backup-and-restore.md).

## 📚 Documentation

| Guide | Description |
|-------|-------------|
| [User Guide](docs/user/README.md) | Find focused configuration tasks, examples, and troubleshooting |
| [First-Time Setup](docs/user/getting-started.md) | Initial configuration after flashing |
| [Web Portal Guide](docs/user/portal.md) | Navigation, saving settings, and reboot behavior |
| [Pad Authoring](docs/user/pads/README.md) | Layouts, actions, bindings, and reusable controls |
| [Widgets](docs/user/widgets/README.md) | Choose and configure visualizations and touch controls |
| [AI Assistants and MCP](docs/user/integrations/ai-assistants.md) | AI-assisted inspection, control, configuration, and pad authoring |
| [E-Paper Frame](docs/user/specialized/epaper-frame/README.md) | Image sources, scheduling, battery use, and wake behavior |
| [Home Assistant Integration](docs/user/integrations/home-assistant.md) | Live entity bindings, discovery, service access, and controls |
| [Specialized Workflows](docs/user/specialized/README.md) | Instruments, sensor nodes, voice, and e-paper experiences |
| [Hardware Reference](docs/user/hardware.md) | Exact targets, connections, power warnings, and recovery |
| [Home Assistant ESPHome Native API (dev)](docs/dev/home-assistant-native-api.md) | ESPHome pairing, native entities, state bindings, and service calls |
| [Extension Developer Guide](docs/dev/extensions.md) | Build, install, and author trusted native ESP32-P4, ESP32-S3, and classic ESP32 Extensions |

### Developer Documentation

Building firmware requires Node.js 18 or newer and npm for the pinned Terser
asset minifier, alongside the Arduino and Python tooling. Run `npm ci --prefix tools`
before building offline. See the [build guide](docs/dev/build-and-release-process.md).
`build.sh` selects C++17 for the Inkplate platform, whose default C++11 mode
cannot compile the shared action descriptors. Other platforms retain their defaults.
It also links the shared idle-task allocator so every core gets at least a
4 KiB internal-RAM idle stack; see the [build guide](docs/dev/build-and-release-process.md#build-configuration).
The compile-time `BLE_BACKEND` selector supports the pinned NimBLE-Arduino
[broadcast profile](docs/dev/build-and-release-process.md#ble-backend-and-broadcast-profile),
initially selected only by Sticky; other boards retain their core BLE backend.

Building from source, contributing, or adding new board support? See the [developer docs](docs/dev/).
For a feature-size attribution report from an existing build, use the
[standalone firmware size reporting spike](docs/dev/scripts.md#toolsfirmware_size_reportpy).
For the standalone P4 board-family C6 updater, see the
[C6 updater instructions](docs/dev/scripts.md#toolsbuild-c6-updatersh).
To check the HA Assist satellite's native API against Home Assistant's client
without a device, run the
[native API interoperability check](docs/dev/scripts.md#toolsha-native-api-interoprunsh).
For portal-only UI work, use the [device-free portal development server](docs/dev/web-portal.md#local-device-free-development) to work against production assets without flashing a board. Its default P4 profile includes memory-backed pad editor fixtures and failure scenarios.
For Template widget layouts, use the
[local preview workflow](docs/user/widgets/template.md#preview-a-template-locally)
to render a catalog entry without a device.
Widget firmware and portal packaging share one explicit manifest; see the
[widget manifest generator](docs/dev/scripts.md#toolswidget_manifestpy) and
[editor extension contract](docs/dev/web-portal.md).
Portal assets are resolved with the firmware compiler for each build, without
enumerating feature combinations. See the
[asset builder](docs/dev/scripts.md#toolsportal_assetspy) for generated paths
and focused regeneration.

The [device power API](docs/dev/web-portal.md#device-power-control) includes:

| Method | Path | Description |
|--------|------|-------------|
| `POST` | `/api/reboot/ota` | One-shot reboot with Bluetooth disabled for firmware upload. |
| `POST` | `/api/sleep?seconds=N` | One-shot deep sleep for 1 to 65535 seconds, using portal authentication; does not save or change operating mode. |
| `POST` | `/api/component/power-savings/activity` | Authenticated user-activity notification on firmware with battery inactivity shutdown. |
| `GET`, `PUT` | `/api/component/microphone/...` | Test microphone levels, optionally hear input, and adjust input settings without saving; see the [microphone API](docs/dev/web-portal.md#microphone-api). |
| `GET`, `POST`, `DELETE` | `/api/component/voice-notes/...` | Manage recordings, transcripts, and summaries when Voice Notes is enabled; see the [portal API](docs/dev/web-portal.md#voice-notes-api). |
| `GET`, `POST`, `DELETE` | `/api/files/{provider}/...` | Shared paged management and inline/download access for Music, Images, Fonts, Sounds, Snapshots, and Storage; see the [file manager API](docs/dev/web-portal.md#shared-file-manager-api). |
| `GET` | `/api/bindings` | Discover binding schemes, named composition support, runtime safety bounds and UTF-8 input byte limits; see the [binding metadata API](docs/dev/web-portal.md#get-apibindings). |
| `POST` | `/api/ha/key` | Explicitly reveal/copy the saved ESPHome encryption key using portal authentication and `X-Portal-Key: reveal`; responses are not cached. |
| `GET` | `/api/external-data` | Inspect cached external JSON values and binding paths; see [external data inspection](docs/dev/web-portal.md#external-data-inspection). |
| `GET`, `POST` | `/api/templates` | Read or replace the complete Template widget catalog without rebooting; pad exports retain template IDs but not the catalog. See the [Template widget guide](docs/user/widgets/template.md). |
| `GET`, `POST` | `/api/component/named-colors/config` | Read or replace device-wide named literal colors; references use `[color:name]`. See [named colors](docs/user/pads/appearance.md#reuse-named-colors). |
| `GET`, `POST` | `/api/component/{pad-defaults,button-defaults,fonts}/config` | Read appearance defaults or replace only the selected section's overrides; see the [defaults API](docs/dev/web-portal.md#pad-and-button-defaults-api). |

### Running Tests

Host-native unit and integration tests run on the development machine (no ESP32 needed). They require CMake 3.20 or later. If CMake is installed through ESP-IDF but is not on `PATH`, use its toolchain directory for the commands below:

The portal asset tests also require Python's `csscompressor` package and the
locked Node.js dependencies. Install those with `npm ci --prefix tools`.

```bash
export PATH="$HOME/.espressif/tools/cmake/<version>/bin:$PATH"
```

```bash
cmake -S . -B build/host-tests
cmake --build build/host-tests --parallel 4
ctest --test-dir build/host-tests --output-on-failure --parallel 4
```

The host build limits compiler concurrency to four jobs, matching CI. Omitting
the number after `--parallel` allows unlimited jobs with GNU Make and can
exhaust runner resources.

CTest runs up to four tests at once. Explicit scheduling costs prioritize both
Voice Notes storage profiles and the portal asset matrix, including on the first
run. Checks that modify the shared build tree use a resource lock; other tests
can continue alongside them. Use `--parallel 1` for a serial troubleshooting run.
Do not run separate builds or test suites concurrently in the same build tree.

## 📄 License

This project is licensed under the MIT License. See [LICENSE](LICENSE) for details.

---

Made with ❤️ for ESP32 by [@jantielens](https://github.com/jantielens)
