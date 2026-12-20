---
title: Development Scripts
description: Build, upload, monitoring, and local portal development script reference
---

This project includes several bash scripts to streamline ESP32 development workflow.

## tools/template-preview.py

Render a catalog entry with the host LVGL Template fixture. Follow the
[local preview quick start](../user/widgets/template.md#preview-a-template-locally)
to build the host target and use watch mode. The script accepts a catalog path,
`--id`, `--size WIDTHxHEIGHT` (1 to 1024 pixels per dimension), `--fixtures`,
and `--output`; `--watch` monitors both input files. It writes PNG without an
additional Python image package.

The host uses production catalog parsing and rendering with simulated sources.
Fixture coverage and device differences are documented in the quick start.
The renderer executable defaults to
`build/host-tests/tests/test_template_widget`; set `TEMPLATE_PREVIEW_RENDERER`
to use an executable built in another host-test directory. Failed renders do
not replace an existing PNG.

The optional fixture `time` object supplies fixed strings keyed by exact
`time` binding parameters, including any format and timezone. It does not
simulate a running clock or derive other formats.

## tools/build-c6-updater.sh

Build a standalone, serial-only updater for an ESP32-P4 board family's C6.
It downloads Espressif's ESP-Hosted 2.12.13 C6 OTA image, checks its pinned
SHA-256, and embeds it in the updater. The installed Arduino ESP32 core must
use ESP-Hosted 2.12.13. Confirm that the Macropad build you plan to restore
uses the same host version. The updater does not need Wi-Fi or credentials.

```bash
bash tools/build-c6-updater.sh jc4880p433
```

Choose the family matching your device. Each binary also supports the listed
firmware variants on the same board hardware; it does not change the stored
configuration or storage backend.

| Board argument and binary suffix | Supported variants | Serial output |
| --- | --- | --- |
| `jc4880p433` | `-sd`, `-shutter`, `-hx711`, `-nau7802`, `-darkroom` | Full Speed USB Serial/JTAG |
| `jc1060p470c` | `-sd` | Full Speed USB Serial/JTAG, connector not hardware-verified |
| `esp32-p4-lcd4b` | `-sd`, `-voice` | USB TO UART |
| `crowpanel-9-advanced` | `-sd` | USB-UART |
| `m5stack-tab5` | `-sd` | USB-C Serial/JTAG |

You can pass a variant name instead; the script builds its family binary.
With no argument, it builds `jc4880p433` for compatibility.
The output is `build/c6-updater/c6-updater-<family>.bin`. The command does
not flash a device. The build needs `curl`, `sha256sum`, `xxd`, and the
project's Arduino CLI and ESP32 core.

> [!WARNING]
> C6 firmware 2.3.2 was updated successfully on one `jc4880p433` device.
> With an already-current C6, the updater selected the previous P4 slot and
> initiated a reboot on that device. The other board families and revisions
> have not been hardware-verified.
> Back up Macropad settings and files and establish a board-specific C6 UART
> recovery path before updating. Keep power connected throughout the update.

1. Connect a serial monitor to the board's serial connector in the table before
   uploading. The updater starts automatically and does not wait for a monitor.
   Keep the monitor connected to observe startup. Follow the board's power
   guidance before connecting more than one powered USB cable.
2. Use **Firmware > Manual Upload** to upload the updater application, as
   described in [firmware updates](../user/device/updates-and-recovery.md#upload-a-firmware-application-file).
   Choose the matching board-family binary; the updater cannot identify the
   hardware it is running on.
   The updater expects the currently running Macropad application to remain in
   the other OTA slot. Do not install the updater over serial or flash its
   partition table or merged image: the other slot may contain a stale application.
3. Watch the serial logs.
   The updater checks the image and both versions, then writes only when the C6
   reports an older version. Unknown or newer versions stop without writing.
4. After transfer, the P4 reboots and checks the reported C6 version. Once the
   version is verified, or if it was already current, the updater selects the
   other P4 OTA slot and reboots into it. Confirm the Macropad firmware starts
   and reconnects. A transfer or activation error is not proof of success; retain
   the logs and investigate before retrying.
5. If automatic restore fails, restore the Macropad P4 application over serial.
   An OTA-installed updater has no Macropad portal, and an app-only serial write
   may not select the active OTA slot. With a known-good build for your exact
   original target in its usual build directory and the original partition layout,
   the following command writes
   the bootloader, partition table, OTA selection data and application without
   erasing the entire flash. Close the serial monitor before flashing. The
   following Linux or [WSL](wsl-development.md) example uses the Full Speed
   port for `jc4880p433`; replace both the target and port for your board:

   ```bash
   ./upload.sh --full jc4880p433 /dev/ttyUSB0
   ```

   Confirm the restore build's partition layout matches the device first.
   Do not use a merged image or flash erase for this procedure.

The updater skips a C6 already running 2.12.13 and refuses downgrades. It checks
the expected OTA slot addresses and sizes before selecting the other slot, and
ESP-IDF validates the application image. It cannot verify how it was installed
or whether that slot contains the previous Macropad application. The C6 update
changes its own firmware independently of the P4 application. A failed update
or incompatible C6 partition layout may require direct C6 recovery.

## tools/firmware_history.py

Generate a self-contained HTML report of shipped application sizes across GitHub
releases. The default board is `esp32-p4-lcd4b`. Collection requires Python 3 and
the GitHub CLI (`gh`) with repository access; authenticate with `gh auth login`
when needed. No firmware builds, binary downloads, or Python packages are needed.

```bash
python3 tools/firmware_history.py
python3 tools/firmware_history.py --board esp32c3-withsensors \
  --output build/c3-firmware-history
python3 tests/test_firmware_history.py
```

Open `build/firmware-history/index.html` directly in a browser. The HTML embeds
its data, styles, and SVG charts with no CDN, network request, or server required
for viewing. Release links open GitHub for changelog context. The same directory
contains `history.csv` and `history.json`. Hover, focus, or select a chart marker
to update the release-details section; release-table rows also update it. The
section shows up to two short entries per changelog section (eight total), the
size change, and expandable full release notes. Highlights follow authored order,
not an automated importance ranking or verified attribution of firmware growth.
Release notes are stored in the JSON so the interaction works offline. Older JSON
exports without notes remain usable but display an unavailable-notes message.
Regenerate from saved data offline:

```bash
python3 tools/firmware_history.py \
  --input build/firmware-history/history.json \
  --output build/firmware-history-offline
```

Use `--repo OWNER/REPOSITORY` for a repository with the same asset convention:
`esp32-macropad-<board>-<release-tag>.bin`. Exact matching excludes merged images,
bootloaders, partition tables, and similarly named board variants. Drafts are
excluded; `--include-prereleases` opts into prereleases. Releases without a board
asset are listed as missing and skipped, not counted as zero. Changes compare
adjacent available releases in publication order; charts space releases equally,
not by elapsed time. Values use KiB (1024 bytes) and MiB (1,048,576 bytes).

The report includes application size and change charts, the largest changes,
per-release sizes, and available subsystem snapshots. Footprint attachments must
match the release tag, board, and application binary size. Unavailable or invalid
snapshots produce warnings without discarding the release's binary size. Only
the chosen board's snapshot is retained in the output. Headroom comes from its
selected reference app partition, not a device's active OTA slot.

Sizes measure what was shipped, including feature flags, dependencies, compiler
changes, headers, and alignment. Release notes provide context, not proof of
causation. Subsystem comparisons cover only releases with footprint attachments;
ownership rules can change, and absent categories are not treated as zero.
Runtime heap and task stacks are not measured. Collection failure exits nonzero;
review the report's coverage diagnostics for gaps and footprint warnings.

## tools/firmware_size_report.py

Attribute subsystem sizes from an existing GNU linker map without rebuilding
firmware. This standalone spike does not change `build.sh`.

```bash
python3 tools/firmware_size_report.py build/esp32-p4-lcd4b/app.ino.map
python3 tools/firmware_size_report.py build/esp32-p4-lcd4b/app.ino.map --json
python3 tests/test_firmware_size_report.py
```

The table reports retained code, other data, compressed web assets, flash
payload, static variable RAM, and percentage of attributed flash payload in
KiB (1024 bytes). Rows are sorted by flash payload and followed by totals.
The text table hides rows that are zero in every column; RAM-only rows remain
visible. JSON keeps all subsystem rows and reports exact bytes, context, and
contributing sections for inspection.
Initialized variables count toward
both flash and RAM; zero-initialized and uninitialized variables count only
toward RAM. Code copied into executable RAM counts toward flash payload but
not the static variable RAM column.

The explicit module mapping in `FEATURES` and library mapping in `LIBRARIES`
cover major application subsystems and shared infrastructure. Examples include
MCP, alarms, MQTT, audio, display/touch, LVGL, custom fonts, image decoding,
pads/screens, widgets, bindings, actions, storage, OTA, and native extensions.
Wi-Fi/networking, TLS/cryptography, Arduino/ESP-IDF core, C/C++ runtime, and
shared web assets have separate rows. Each section belongs to only one row;
specific feature ownership takes priority over generic subsystem rules.
There is no feature-level drill-down. Unmatched modules and libraries remain
shared/unattributed. Names include owning flags where applicable, but the
reporter does not detect flag state. A zero row in JSON means no bytes were
attributed, not necessarily that the subsystem is disabled.

### Feature flag coverage

The existing test suite checks every `HAS_*`, `IS_*`, and `ALARM_ENABLED`
definition in `src/app/board_config.h` and board overrides, including inherited
overrides. It reuses the flag-reference parser, not firmware builds. A new flag
must be present in a `FEATURES` label, mapped to an existing subsystem through
`FLAG_SUBSYSTEMS`, or explicitly excluded in `EXCLUDED_FLAGS` with a reason.
Mapped flags appear in compact report rows and can be searched or filtered.
`HAS_PSRAM` is excluded because it controls memory capacity/allocation across
subsystems rather than owning a distinct flash payload.

When adding, renaming, or removing a flag, update the classifications and any
affected module/library/asset ownership rules, then run:

```bash
python3 tests/test_firmware_size_report.py
```

The suite fails on unclassified flags, stale entries, invalid subsystem targets,
or exclusions without reasons. Flags outside these naming patterns need an
explicit `FEATURE_FLAG_PATTERN` discovery rule and test. The check enforces
maintenance coverage, not correct byte ownership, enabled flag state, or savings
from disabling a feature. Related flags on a shared row do not imply that
disabling any one removes the whole row.

### Attribution and artifact context

BLE HID (`HAS_BLE_HID`) and USB HID (`HAS_USB_HID`) have separate rows.
Common keyboard code, the combined HID web fragment, and generic HID library
code remain in Shared HID. Bluetooth libraries and independently gated BLE
telemetry remain in the shared Bluetooth row rather than being charged entirely
to BLE HID. That row lists both `HAS_BLE_HID` and `HAS_BLE`: disable both to
remove Bluetooth support. The report does not assume either flag is currently
enabled. USB libraries follow the USB HID row; library ownership can include
non-HID uses, so these totals are still attribution, not guaranteed flag savings.

The header infers the board name from the map's parent directory and reports
the map modification timestamp in UTC, not a verified build timestamp. It
reads sibling `app.ino.bin` and `app.ino.partitions.bin` files when available
to show actual application size, per-app-partition usage and headroom, and the
preferred app partition selected by the existing partition parser. This is
artifact context, not detection of the device's active OTA slot. Missing or
invalid optional artifacts produce warnings; a binary/map timestamp difference
over 60 seconds also warns of potentially mismatched artifacts. Copy artifacts
from the same build together when using the reporter outside a build directory.

Sizes are attribution, not savings from disabling a feature. Feature-owned
modules include any retained template instantiations they contain. Dependencies
are attributed by library ownership, not assigned to every feature using them.
Action aggregators remain in the actions row and combined web bundles in shared
web assets. Linker-relaxed string/constant backing pools have a shared row:
the linker can place many modules' merged data under the first module's name.
Ambiguous mergeable entries without a relaxation annotation are excluded to
avoid counting overlapping source sizes. This conservative rule may also omit
unchanged-size mergeable sections. Individual asset copies are counted where
linked, including the currently ungated MCP fragment. Alignment, image headers,
and unrecognized sections are excluded. The report shows binary size minus
attributed payload as an unreconciled difference, not an exact explanation of
the remaining bytes. Percentages use attributed payload, not binary size.
Runtime heap and task stacks are not measured. The parser is a GNU-map spike,
not a general ELF memory analyzer.

### Local visual report

Export one or more existing builds into a single view for capacity planning
and subsystem analysis:

```bash
python3 tools/firmware_size_report.py \
  build/esp32-p4-lcd4b/app.ino.map \
  build/jc1060p470c-sd/app.ino.map \
  --site build/firmware-size-preview --demos
python3 -m http.server 8768 --bind 127.0.0.1 --directory build/firmware-size-preview
```

Open <http://localhost:8768/>. Choose a board or demo dataset, inspect app-slot
usage and headroom, and compare ranked subsystem sizes. Search subsystem names
or owning flags, sort the table, or select flag-controlled rows. Table totals
remain the full report totals when filtering. All-zero rows are hidden;
RAM-only rows remain. The flag filter identifies mapped ownership, not detected
build state or guaranteed removal savings.

The first horizontal bar shows the complete partition layout, with the
reference app slot highlighted and a palette distinct from the build footprint.
Hatched portions of app slots show projected headroom if this build were placed
in each slot, not measured free space or installed firmware contents. Missing
binaries produce no headroom hatching; builds exceeding a slot leave no projected
headroom in that slot. Total flash capacity comes from the matching
board's `metadata.json` declaration, not a hardware measurement or captured
build setting. If that declaration is unavailable, the bar uses the partition
table's extent and explicitly labels total flash capacity as unknown. Unmapped
tail space is not firmware headroom. Regions outside partitions may contain
bootloader or partition-table data; the report does not measure their contents.

The second bar shows the reference app's build footprint: code, other data,
web assets, unreconciled bytes, and remaining slot capacity. The slot selector
is hidden when app capacities match and available when they differ. Neither
bar identifies the device's active OTA slot or installed firmware contents.

The optional `--demos` adds clearly labeled synthetic near-capacity,
over-capacity, and missing-artifact scenarios. To preview without any firmware
artifacts, use:

```bash
python3 tools/firmware_size_report.py --site build/firmware-size-preview --demos
```

The export contains HTML, CSS, JavaScript, and versioned compact `reports.json`
data. It does not copy firmware binaries or individual linker contributions.
`--json` remains the detailed single-map output; it cannot be combined with
`--site`. Regenerate the export after source or artifact changes, then reload
the browser. The static server does not need restarting. Stop it with Ctrl+C.
No firmware rebuild, GitHub push, workflow change, or Pages deployment is needed.

### GitHub build and release reports

PR, manual build, and release workflows collect a compact snapshot after each
board build, add subsystem attribution to its job summary, and upload a separate
`footprint-board-<board>` artifact. Collection uses the existing linker map,
application binary, and partition table; it does not trigger another build.

The `firmware-footprint` job combines those snapshots into a downloadable
`firmware-footprint` artifact containing `firmware-footprint.zip` and
`firmware-footprint.json`. The ZIP contains the standalone viewer and its data,
not firmware binaries. Its board selector covers successful collection results;
missing reports are listed explicitly, including runs with no collected data.
Missing means a build failed, was skipped, or collection/upload was unavailable,
not a diagnosis of the build failure. Duplicate, unexpected, malformed, or
different-build snapshots fail aggregation instead of silently mixing results.

Release assets include the same ZIP and JSON. Stable release Pages deployment
renders the JSON using viewer assets from the repository's default branch,
alongside the installer at `firmware-footprint/`. Navigation offers **Footprint**,
and each USB-flash card with report data has a subtle **Firmware footprint** link
after **Enabled features**. The `?board=<board-name>` query selects that board;
changing the selector updates the shareable URL. Older releases without the
JSON asset retain the installer without footprint links. Pages shows the latest
deployed stable release, not the report for a PR or another workflow run.

For a local equivalent of the CI collection and aggregation steps:

```bash
python3 tools/firmware_size_report.py build/esp32-p4-lcd4b/app.ino.map \
  --snapshot build/footprint-inputs/esp32-p4-lcd4b.json
python3 tools/firmware_size_report.py --snapshots build/footprint-inputs \
  --expected-matrix '{"board":[{"name":"esp32-p4-lcd4b"}]}' \
  --site build/firmware-footprint --archive build/firmware-footprint.zip
```

CI additionally supplies `--commit`, `--ref`, and `--run-url` consistently during
collection and aggregation, plus `--fqbn` during collection. `--summary <path>`
appends Markdown to a job summary. Detailed `--json` and compact `--snapshot`
are separate output modes. CI reports never include demo scenarios.

To view a downloaded report, extract the ZIP into a directory and serve it with
`python3 -m http.server 8768 --bind 127.0.0.1 --directory <directory>`.
Opening its HTML directly with a `file:` URL can block the JSON fetch.

## tools/portal_assets.py

Build portal assets for one compiler-resolved firmware configuration.
`build.sh <board>` normally invokes this through `tools/minify-web-assets.sh`,
which ensures the pinned Terser and existing CSS compressor are available.
The builder uses Arduino's expanded C++ recipe to evaluate board, FQBN, PSRAM,
profile, and override-dependent feature expressions. It emits one gzip stream
per selected bundle rather than enumerating variants.

To regenerate after a build has produced its properties file:

```bash
./tools/minify-web-assets.sh esp32-macropad "ESP32 Macropad" \
  --properties build/jc1060p470c-sd/portal-build.properties \
  --output-dir build/jc1060p470c-sd/web-assets
```

Use the same project and display names as that build. The output contains
`web_assets.h`, `project_branding.h`, `repo_slug_config.h`, and
`portal-assets.json` (resolved conditions and gzip byte counts).
For host-only tests, `--cpp-command` accepts a JSON compiler argument array
instead of `--properties`. Unknown gates, unowned standalone assets, missing
bundle members, malformed feature blocks, and selected JavaScript syntax errors
fail generation. See [feature ownership](web-portal.md#feature-ownership-and-selection).

Focused checks:

```bash
bash tests/test_portal_asset_config.sh
node tests/test_portal_asset_gates.js
```

## tools/widget_manifest.py

Generate guarded firmware includes and expand widget assets from
`src/app/widgets/manifest.json`. The manifest owns paths, compile gates, selector
labels, and order; local C++/JS registrations still own behavior.

```bash
python3 tools/widget_manifest.py --firmware src/app/widget_modules.h
python3 tools/widget_manifest.py --bundle src/app/web/portal.js.bundle
python3 tools/widget_manifest.py --validate-editors
```

`build.sh` generates the ignored `.h` before Arduino compilation. Use a header,
not `.inc`, so Arduino stages nested implementation includes consistently.
Host CMake generates it in the binary directory. Asset generation and the mock
server share bundle/template expansion; shared assets appear once. Validation
rejects duplicate types, missing assets, unknown gates, and mismatched JS
registrations. No packages beyond the existing Python/Node toolchain are needed.

## tools/portal-dev-server.py

**Purpose:** Run the production portal UI locally without a device or firmware
build. The server serves the production shell, feature-selected JavaScript
bundle, styles, and rendered fragments with deterministic in-memory API fixtures.
JavaScript and CSS both follow their production bundle manifests and profile
feature gates, including widget-owned stylesheets.
Binding dialogs belong to the shell; rendered fragments do not duplicate them.

**Usage:**

```bash
python3 tools/portal-dev-server.py --port 8765 --profile esp32-p4-lcd4b
```

Open the pad editor (the P4 profile is the default):

```text
http://localhost:8765/?profile=esp32-p4-lcd4b&fragment=pad-editor
```

The existing E-Paper Frame profile remains available:

```text
http://localhost:8765/?profile=reterminal-e1003-frame&fragment=epaper-image
```

Preview JC3248W535's full Screen Saver controls with backlight fading and an
awake panel controller:

```text
http://localhost:8765/?profile=jc3248w535&fragment=screensaver
```

**Notes:**

* Reload the browser after changing a served HTML, CSS, or JavaScript source.
* Manifest edits need only reload; restart after changing Python tools.
* The server binds to `127.0.0.1`. Mock writes are process-local and never contact a device.
* Pad edits, defaults, icon uploads, brightness, and screen commands are retained in memory.
* Fixtures include populated, empty, widget, template, inherited, dense 8x8, and input-control pads.
* The action catalog includes typed operation metadata and is filtered by the
  selected profile's capabilities. Alarm hooks accept legacy actions and typed
  synchronous operations; the mock does not execute them or resolve bindings.
* In Button Builder, use MQTT topic `sensors/room/state` (or `mock/received`)
  for JSON with `temperature: 21.37`, `active: true`, and `nested.value: "ok"`.
  Use `mock/zero` for a scalar numeric value.
* Home Assistant is preconfigured in the P4 profile. Search for `living` or enter
  `sensor.living_room_temperature` for `21.37` degrees Celsius; `light.kitchen`
  has state `on` and attribute `attributes.brightness` set to `128`.
  These lookups are fixtures and do not contact a broker or HA server.
* Binding previews use fixed sample values, not MQTT, Home Assistant, expressions, or device execution. Icon font height is approximate.
* The `esp32-p4-lcd4b-sd` profile adds the Home Assistant **Voice Assistant
  Transport** card. Its mock validates the transport and key like the firmware
  and always reports Direct as the active transport.

Use `--scenario load-error`, `--scenario save-error`, or
`--scenario invalid-bindings` to test failure states. Reset edits, reload fixture
changes, or switch scenarios without restarting:

```bash
curl -X POST http://localhost:8765/__mock/reset \
  -H 'Content-Type: application/json' -d '{"scenario":"normal"}'
```

Reload the browser after resetting. Restarting always discards mock state.
State and the selected scenario are shared by tabs; the profile cookie is shared
by tabs on the same hostname, so use one profile at a time.

Run the focused mock API and catalog snapshot tests:

```bash
python3 tests/test_portal_dev_server.py
```

## tools/ha-native-api-interop/run.sh

**Purpose:** Check the sensor-only and Assist profiles of the ESPHome native API against the
`aioesphomeapi` client used by Home Assistant, without a device. It builds a
host server from the firmware's protocol and connection sources, then drives it
with a pinned client over encrypted and rejected plaintext connections.

**Usage:**

```bash
tools/ha-native-api-interop/run.sh
HA_NATIVE_API_INTEROP_DIR=/tmp/ha-native-api-interop tools/ha-native-api-interop/run.sh
```

**Notes:**

* Requires a C/C++ compiler, libsodium development files (for example,
  `libsodium-dev`), and Python 3 with `venv`. The first run downloads the pinned
  client into a virtual environment under the work directory.
* The default work directory is `build/ha-native-api-interop`.
* The check is opt-in and not part of `ctest` or CI. It does not exercise the
  firmware task, Wi-Fi, audio, or Home Assistant itself.

## config.sh

**Purpose:** Common configuration and helper functions used by all scripts.

**What it contains:**
- Project configuration (`PROJECT_NAME`, `SKETCH_PATH`, `BUILD_PATH`)
- Board targets (`FQBN_TARGETS` associative array)
- Optionally sources `config.project.sh` for project-specific overrides (recommended for template-based projects)
- `find_arduino_cli()` - Locates arduino-cli (local or system-wide)
- `find_serial_port()` - Auto-detects `/dev/ttyUSB*` or `/dev/ttyACM*`
- `get_board_name()` - Returns board name (identity function for compatibility)
- `list_boards()` - Lists all configured boards
- `get_fqbn_for_board()` - Gets FQBN for a board name

**Usage:** Automatically sourced by other scripts. Do not run directly.

**Multi-Board Configuration:**
```bash
declare -A FQBN_TARGETS=(
  ["esp32-nodisplay"]="esp32:esp32:esp32"  # ESP32 Dev Module (no display)
  ["esp32c3_ota_1_9mb"]="esp32:esp32:nologo_esp32c3_super_mini:CDCOnBoot=cdc,PartitionScheme=ota_1_9mb"  # ESP32-C3 w/ custom partitions
  ["jc3248w535"]="esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=ota_4mb_16MB_ext,USBMode=default,CDCOnBoot=default"  # PSRAM-equipped display board
)
```

**Note:** This file centralizes common code to avoid duplication across scripts.

---

## setup.sh

**Purpose:** Install and configure the ESP32 development environment.

**Usage:**
```bash
./setup.sh
```

**What it does:**
- Configures the `ours` Git merge driver (used by `.gitattributes` for auto-generated files)
- Downloads and installs `arduino-cli` to `./bin/`
- Configures ESP32 board support
- Installs ESP32 core platform
- Installs optional custom partition tables used by example board targets (if present)
- Installs libraries from `arduino-libraries.txt`
- Optionally installs Python Pillow (enables PNG→LVGL asset conversion during build)

**When to use:** Run once when setting up the project, or after a clean checkout.

---

## build.sh

Firmware asset generation requires Node.js 18 or newer and npm for pinned Terser
minification, plus Python 3 and `csscompressor` for CSS. The generator installs
missing dependencies. Run `npm ci --prefix tools` before an offline build.

**Purpose:** Compile the Arduino sketch into ESP32 firmware for one or more board variants.

**Usage:**
```bash
./build.sh              # Build all configured boards
./build.sh esp32-nodisplay        # Build only ESP32 Dev Module (no display)
./build.sh jc3248w535             # Build JC3248W535 display board
./build.sh esp32c3_ota_1_9mb  # Build ESP32-C3 using custom partitions (example)
BOARD_PROFILE=psram ./build.sh esp32-nodisplay  # Optional build profile (if defined in config.sh)
```

**What it does:**
- Optionally generates LVGL PNG assets from `assets/png/*.png` into `src/app/png_assets.cpp` + `src/app/png_assets.h` (only when building for at least one display-enabled board)
- Generates guarded widget implementation includes from the widget manifest
- Generates minified web assets per board
  - Also generates `src/app/repo_slug_config.h` when `git remote origin` points at a GitHub repo (used to construct GitHub Pages links)
- Prints a per-board "Compile-time flags summary" (active `HAS_*` features + key selectors) to make it clear what the build will include
- Compiles `src/app/app.ino` for specified board(s)
- Creates board-specific directories: `./build/esp32-nodisplay/`, `./build/jc3248w535/`, etc.
- Uses a per-board `intermediate/` subdirectory for `arduino-cli`'s object cache, so switching between boards does not invalidate the build cache
- Generates `.bin`, `.bootloader.bin`, `.merged.bin`, and `.partitions.bin` files per board
- Detects build errors including:
  - Compilation failures (exit code ≠ 0)
  - Undefined symbol references (e.g., missing driver `.cpp` includes)
  - Common warning patterns that indicate problems
  - Provides helpful diagnostics for Arduino build system limitations
- If `src/boards/<board>/` exists, adds it to include path and defines:
    - `BOARD_<BOARDNAME>` - Board name sanitized to valid C++ macro (alphanumeric + underscore only)
      - Examples: `jc3248w535` → `BOARD_JC3248W535`, `esp32-4848S040` → `BOARD_ESP32_4848S040`
    - `BOARD_HAS_OVERRIDE` (triggers inclusion of `board_overrides.h`)
    - `BUILD_BOARD_NAME` (string literal; used to select the correct per-board app-only GitHub release asset for online updates)
    - Note: these flags are applied to both C++ and C compilation units (LVGL is built as C), so LVGL config can also react to board overrides.

**Board overrides and library builds:**

Some compile-time settings need to apply not only to the sketch, but also to separately-built Arduino libraries (which may compile as their own translation units). For a small allowlist of known-safe settings, `build.sh` propagates values found in `src/boards/<board>/board_overrides.h` into global compiler flags (C and C++).

- Currently allowlisted includes:
  - `CONFIG_ASYNC_TCP_STACK_SIZE` (AsyncTCP task stack size)
  - TFT_eSPI essentials needed for clean/CI builds (pins + SPI frequencies + controller/bus flags)
- Example (inside `src/boards/<board>/board_overrides.h`): `#define CONFIG_ASYNC_TCP_STACK_SIZE 16384`

**TFT_eSPI per-board setup (recommended for reproducibility):**

If a board depends on TFT_eSPI and needs a full TFT_eSPI `User_Setup.h` (or you want to avoid relying on a locally modified Arduino library install), you can add:

- `src/boards/<board>/User_Setup.h`

When present, `build.sh` will force-include that file for the board and set `USER_SETUP_LOADED=1` so TFT_eSPI skips its default setup.

**Build Output Structure:**
```mermaid
graph LR
    Build[build/] --> Board1[esp32-nodisplay/]
    Build --> Board2[jc3248w535/]
    Board1 --> F1[app.ino.bin]
    Board1 --> F2[app.ino.bootloader.bin]
    Board1 --> F3[app.ino.merged.bin]
    Board1 --> F4[app.ino.partitions.bin]
    Board1 --> I1[intermediate/]
    I1 --> IC[core/ libraries/ sketch/]
    Board2 --> F5[app.ino.bin]
    Board2 --> F6[...]
    Board2 --> I2[intermediate/]
```

**Requirements:** Must run `setup.sh` first.

---

## tools/png2lvgl_assets.py

**Purpose:** Convert top-level PNG files to LVGL 8.x `lv_img_dsc_t` symbols for use in the UI.

This is invoked automatically by `build.sh` when:
- `assets/png/` exists and contains at least one `*.png` at the top level, and
- you are building a display-enabled board (`#define HAS_DISPLAY true` in `src/boards/<board>/board_overrides.h`).

**Generated output:**
- `src/app/png_assets.h`
- `src/app/png_assets.cpp`

**Naming:** `assets/png/logo.png` → `img_logo`

**Manual usage:**
```bash
python3 tools/png2lvgl_assets.py assets/png src/app/png_assets.cpp src/app/png_assets.h --prefix img_
```

**Requirements:** Python 3 + Pillow (`python3 -m pip install --user pillow`).

---

## tools/generate-nixie-sprites.py

**Purpose:** Slice the `assets/nixie/nix2.jpg` Nixie digit atlas into isolated RGBA sprites with a local amber glow. The generator excludes the outer cell region when detecting cathode pixels and fades each sprite to transparent at its edges, preventing adjacent-character glow from appearing in a sprite.

**Usage:**
```bash
# Generate selected wide-balanced defaults
python3 tools/generate-nixie-sprites.py

# Write a temporary variant with a wider, softer glow
python3 tools/generate-nixie-sprites.py \
  --output-dir build/nixie-sprites \
  --preview build/nixie-sprites-preview.png \
  --glow-radius 20 \
  --glow-cutoff 4 \
  --glow-gain 5
```

**Output:**
- Twelve RGBA PNG sprites (`0` through `9`, the clock separator, and an empty cell)
- A checkerboard preview showing the sprites' transparency

**Tuning:** Use `--x-edges` and `--y-edges` for a replacement atlas. Use `--glow-radius`, `--glow-cutoff`, `--glow-gain`, `--edge-exclusion`, and `--edge-fade-width` to control cathode detection and glow falloff. The source art was rendered over black, so use the generated sprites on dark backgrounds. Run `python3 tools/generate-nixie-sprites.py --help` for every option.

**Requirements:** Python 3 + Pillow (`python3 -m pip install --user pillow`). Generated files under `assets/nixie/generated/` are ignored because they are reproducible from the source atlas.

---

## tools/generate-nixie-extension-assets.py

**Purpose:** Convert the Nixie source atlas into palette-RLE RGB565 data embedded by `extensions/nixie-clock/nixie_clock.cpp`. The native Extension canvas supports opaque RGB565 blitting only, so this pipeline composites the prepared art over black before encoding it.

**Usage:**
```bash
# Regenerate the tracked include using the 96 x 147 default canonical sprites
python3 tools/generate-nixie-extension-assets.py

# Explore a smaller source atlas for package-size comparisons
python3 tools/generate-nixie-extension-assets.py \
  --width 80 \
  --height 122 \
  --colors 16 \
  --separator-colors 64 \
  --output build/nixie_assets.inc
```

**Output:** `extensions/nixie-clock/nixie_assets.inc` by default. This generated include is tracked because it is required to build the extension package.

**Requirements:** Python 3 + Pillow (`python3 -m pip install --user pillow`). Rebuild the Nixie Clock package after changing its generated asset include.

---

## Native extension builders

**Purpose:** Build an ESP32-P4, ESP32-S3, or classic ESP32 native Extension and,
when signing is configured, a single-file signed upload package. `build-p4-extension.sh` remains
available for P4-only local builds.

**Usage:**
```bash
bash tools/build-extension.sh p4 extensions/hello-world/hello_world.cpp build/extensions/hello-world@1.0.0-p4.elf
bash tools/build-extension.sh s3 extensions/hello-world/hello_world.cpp build/extensions/hello-world@1.0.0-s3.elf
bash tools/build-extension.sh esp32 extensions/hello-world/hello_world.cpp build/extensions/hello-world@1.0.0-esp32.elf

# Discover and build P4, S3, and ESP32 packages for every extension into build/extensions/
bash tools/build-p4-extensions.sh
```

**Requirements:** `setup.sh` must have installed the ESP32 Arduino platform.
The scripts default to the bundled RISC-V and Xtensa toolchains (2601) from
ESP32 Arduino core 3.3.12; set
`ESP32_P4_TOOLCHAIN_DIR`, `ESP32_S3_TOOLCHAIN_DIR`, or `ESP32_TOOLCHAIN_DIR` only
to override a location.

Name the development ELF using `<extension-id>@<package-semver>-<target>.elf`,
for example `build/extensions/hello-world@1.0.0-s3.elf`. With
`EXTENSION_SIGNING_KEY` configured, the builder also creates
`build/extensions/hello-world@1.0.0-s3.ext`: the ELF followed by its 64-byte
ECDSA P-256 signature. Upload the `.ext` file through the Extensions page to a
chosen slot. The upload stages on storage and becomes active after the next boot
installs it into executable flash.

Each extension source exports a descriptor declaring its ID and package semver.
Use those values in the output filename; the builder rejects a mismatch. The
package guard discovers every descriptor-exporting source under `extensions/`
and builds it automatically, so adding an extension requires no test or
documentation list update. `build-p4-extensions.sh` uses the same discovery
rule, creates all three target packages, and accepts an optional output-directory
argument. It signs packages by
default with `.secrets/extension-signing-private.pem`, or uses the
`EXTENSION_SIGNING_KEY` override, and fails when no signing key is available.
The builders link the shared freestanding `memcpy`/`memset` runtime, select the
target ABI, and require the descriptor and shutdown exports.

---

## tools/generate-board-driver-table.py

**Purpose:** Generate a markdown table mapping **board → selected display/touch backends → basic hardware**.

**Source of truth:** `src/boards/<board>/board_overrides.h` (see the "Driver Selection (HAL)" block).

**Usage:**
```bash
# Print the table to stdout
python3 tools/generate-board-driver-table.py

# Update src/app/drivers/README.md between markers
python3 tools/generate-board-driver-table.py --update-drivers-readme

# Update an arbitrary markdown file (path relative to repo root)
python3 tools/generate-board-driver-table.py --update-file path/to/file.md
```

---

## Runtime Fonts

Decorative bitmap generation has been retired. Upload trusted static `.ttf`
files through **Pads > Fonts**; no conversion tool or firmware rebuild is needed.
Uploaded bytes remain on the selected filesystem, outside the application image.
Montserrat at 12/14/18/24/32/36 pixels remains built into firmware.

For device-free UI development, run the existing portal server and select Fonts:

```bash
python3 tools/portal-dev-server.py --port 8765
```

Open <http://localhost:8765/?profile=esp32-p4-lcd4b&fragment=fonts>.
See the [font lifecycle and accepted OOM limitation](display-touch-architecture.md#uploaded-truetype-fonts)
for the stock renderer's limitations and potential future patch work.

---

## tools/compile_flags_report.py

**Purpose:** Generate a compile-time flags report (flag list + per-board matrices + per-file preprocessor usage map) and print the active flags for a specific board.

The source inventory includes tracked and non-ignored untracked files, so new
implementation files appear before staging. Ignored generated files are excluded.

**Outputs:**
- Documentation report: `docs/compile-time-flags.md`
- Build-time summary: printed to stdout

**Usage:**
```bash
# Update docs/compile-time-flags.md (updates marker sections in-place)
python3 tools/compile_flags_report.py md --out docs/compile-time-flags.md

# Print active flags for a board (useful for build logs)
python3 tools/compile_flags_report.py build --board jc3248w535
```

**CI enforcement:** GitHub Actions regenerates `docs/compile-time-flags.md` and fails if it differs, so changes to compile-time flags must be accompanied by a regenerated doc.

---

## tools/portal_stress_test.py

**Purpose:** Run repeatable stress scenarios against the web portal and REST API.

**Usage (examples):**
```bash
python3 tools/portal_stress_test.py --host 192.168.1.111 --no-reboot --cycles 10 --scenario api
python3 tools/portal_stress_test.py --host 192.168.1.111 --no-reboot --cycles 10 --scenario portal
```

**Notes:**
- Use `--no-reboot` when the device should remain up between cycles.

---

## tools/test-portal-api.sh

**Purpose:** Curl-based HTTP integration tests for the web portal. Validates shell page, nav API, fragment endpoints, component config CRUD, CORS preflight, static assets, and error handling against a live device.

**Usage:**
```bash
./tools/test-portal-api.sh 192.168.1.113
DEVICE_IP=192.168.1.113 ./tools/test-portal-api.sh
./tools/test-portal-api.sh --user admin:pass 192.168.1.113
PORTAL_AUTH=admin:pass ./tools/test-portal-api.sh 192.168.1.113
```

**Test cases (12):**
1. Shell page (GET `/`)
2. Nav API (GET `/api/portal/nav`)
3. Fragment endpoints (all known fragment IDs)
4. Unknown fragment (404)
5. Component config GET
6. Config round-trip (POST then GET, verify match)
7. CORS preflight (OPTIONS)
8. DELETE config
9. Custom action dispatch
10. Unknown component (404)
11. Malformed POST (empty, invalid JSON, oversized)
12. Static assets

**Notes:**
- Requires a live ESP32 device — cannot run in CI.
- Exit code 0 on all-pass, 1 on any failure.
- Round-trip tests are idempotent (GET existing config, POST it back unchanged).

---

## tools/install-custom-partitions.sh

**Purpose:** Install/register template-provided custom partition tables into the Arduino ESP32 core.

Some FQBN options (like `PartitionScheme=ota_1_9mb`) only work if:
1. The partition CSV exists in the ESP32 core `tools/partitions/` directory, and
2. The scheme is registered in the ESP32 core `boards.txt`.

This script automates both steps.

**Usage:**
```bash
./tools/install-custom-partitions.sh
```

**When to use:**
- Automatically run by `./setup.sh`
- Run manually after upgrading the ESP32 Arduino core (the install path can change)

---

## upload.sh

**Purpose:** Upload compiled firmware to the ESP32 device.

**Usage:**

**Options:**
```bash
./upload.sh --full        # Flash bootloader + partitions + boot_app0 + app at the correct offsets (preserves NVS by default)
./upload.sh --app-only    # Flash only the app at the correct app offset
./upload.sh --merged      # Flash merged image at 0x0 (legacy; overwrites NVS on most layouts)
./upload.sh --baud 921600 # Set esptool baud rate for flashing (faster on many USB-UART adapters)
./upload.sh --erase-nvs   # Erase NVS only (WiFi/config reset)
./upload.sh --erase-flash # Erase entire flash (destructive)
```

**Single Board Configuration:**
```bash
./upload.sh              # Auto-detects port
./upload.sh /dev/ttyUSB0 # Specify port
```

**Multiple Boards Configuration:**
```bash
./upload.sh esp32-nodisplay              # Upload ESP32 build, auto-detect port
./upload.sh jc3248w535                    # Upload JC3248W535 display build, auto-detect port
./upload.sh esp32c3_ota_1_9mb   # Upload ESP32-C3 build using custom partitions
./upload.sh esp32-nodisplay /dev/ttyUSB0 # Upload ESP32 build to specific port
```

**What it does:**
- Validates board name (required when multiple boards configured)
- Detects connected ESP32 boards
- Infers chip family from the FQBN board id (explicit `esp32*` token or a small heuristic) and prints the resolved chip
- Uploads firmware from board-specific `./build/<board>/` directory to the device
- Auto-detects serial port if not specified

**PartitionScheme note:**
- If the board FQBN includes `PartitionScheme=...`, `upload.sh` defaults to `--full` to ensure partition changes are applied and the app is flashed at the correct offset.
- Use `--merged` only if you explicitly want a merged-at-0x0 flash (destructive on most layouts).
- Use `--app-only` for faster updates when the partition layout is already correct.

**Requirements:** 
- Must run `build.sh [board]` first
- ESP32 device must be connected via USB
- User must be in `dialout` group (see [WSL Development Guide](wsl-development.md))

---

## monitor.sh

**Purpose:** Display serial output from the ESP32 device.

**Usage:**
```bash
./monitor.sh                  # Auto-detects port, 115200 baud
./monitor.sh /dev/ttyUSB0     # Custom port, default baud
./monitor.sh /dev/ttyUSB0 9600 # Custom port and baud rate
```

**What it does:**
- Opens serial monitor connection to ESP32
- Displays real-time output from `Serial.print()` statements
- Press `Ctrl+C` to exit

On builds with native USB HID support, the USB OTG connector is reserved for
HID and does not expose a CDC serial console. Application logs use UART0 at
115200 baud, starting before HID initialization. The native USB runtime is not
started unless the selected keyboard transport is USB. Connect the board's dedicated
USB-UART connector for monitoring and serial flashing, where provided. On the
Waveshare P4 LCD4B, this connector is labeled **USB TO UART**.

The dual-USB-C P4 HID builds are `esp32-p4-lcd4b`, `jc1060p470c`,
`jc1060p470c-sd`, `jc4880p433`, and `jc4880p433-sd`. If monitoring on the HID
connector produces no serial port or logs, switch to the USB-UART connector.
Conversely, the USB-UART connector cannot send keyboard, mouse, or gamepad input;
switch to native USB/OTG for HID. Check the
[connector power precautions](../web-portal-guide.md#keyboard) before using two cables.

The USB-UART bridge stays connected across MCU resets while the bridge remains
powered. Open the monitor before resetting to capture early boot output. Bootloader
and panic output depend on the board's SDK console configuration. Boards without
HID support retain their existing UART or USB CDC logging behavior.

**Requirements:** 
- ESP32 device must be connected via USB
- User must be in `dialout` group

---

## clean.sh

**Purpose:** Remove build artifacts and temporary files.

**Usage:**
```bash
./clean.sh
```

**What it does:**
- Removes the `./build/` directory and all board subdirectories (including per-board `intermediate/` object caches)
- Lists board directories being removed
- Cleans up temporary files (*.tmp, *.bak, *~)
- Prepares for a fresh build

**When to use:** When you want to force a complete rebuild or clean up disk space.

---

## upload-erase.sh

**Purpose:** Completely erase the ESP32 flash memory.

**Usage:**

**Single Board Configuration:**
```bash
./upload-erase.sh              # Auto-detects port
./upload-erase.sh /dev/ttyUSB0 # Specify port
```

**Multiple Boards Configuration:**
```bash
./upload-erase.sh esp32-nodisplay              # Erase ESP32, auto-detect port
./upload-erase.sh jc3248w535                    # Erase JC3248W535 display board, auto-detect port
./upload-erase.sh esp32-nodisplay /dev/ttyUSB0 # Erase ESP32 on specific port
```

**What it does:**
- Validates board name (required when multiple boards configured)
- Infers chip family from the FQBN board id (explicit `esp32*` token or a small heuristic)
- Uses esptool.py to completely erase ESP32 flash
- Prompts for confirmation before erasing
- Auto-detects serial port if not specified

**Requirements:**
- ESP32 device must be connected via USB
- User must be in `dialout` group

**Warning:** This erases ALL data including firmware, WiFi credentials, and stored settings.

---

## library.sh

**Purpose:** Manage Arduino libraries for the project.

**Usage:**
```bash
./library.sh search <keyword>    # Search for libraries
./library.sh add <library>       # Add and install library
./library.sh remove <library>    # Remove from config
./library.sh list                # Show configured libraries
./library.sh install             # Install all from config
./library.sh installed           # Show currently installed
```

**What it does:**
- Searches arduino-cli library index
- Adds libraries to `arduino-libraries.txt` and installs them
- Removes libraries from configuration
- Lists and manages project dependencies

**Requirements:** Must run `setup.sh` first.

**See also:** [Library Management Guide](library-management.md) for detailed documentation.

---

## Typical Workflow

**Single Board Project:**
```bash
# Initial setup (one time)
./setup.sh

# Add libraries as needed
./library.sh search bme280
./library.sh add "Adafruit BME280 Library"

# Development cycle
./build.sh              # Compile firmware
./upload.sh             # Upload to device
./monitor.sh            # View serial output

# Or use convenience scripts
./bum.sh                # Build + Upload + Monitor
./um.sh                 # Upload + Monitor

# You can pass upload.sh options through
./um.sh --baud 921600    # Faster flashing (if supported)

# Clean build when needed
./clean.sh
./build.sh

# Complete flash erase (when needed)
./upload-erase.sh
```

**Multi-Board Project:**
```bash
# Initial setup (one time)
./setup.sh

# Build all boards
./build.sh

# Or build specific board
./build.sh esp32-nodisplay
./build.sh jc3248w535
./build.sh esp32c3_ota_1_9mb

# Upload to specific board
./upload.sh esp32-nodisplay       # Auto-detects port
./upload.sh jc3248w535            # Auto-detects port
./upload.sh esp32c3_ota_1_9mb

# Full cycle for specific board
./bum.sh esp32-nodisplay          # Build + Upload + Monitor
./um.sh jc3248w535                # Upload + Monitor

# With upload options
./um.sh --baud 921600 jc3248w535              # Upload + Monitor at custom baud

# Clean all board builds
./clean.sh
```

## Troubleshooting

**Permission denied on /dev/ttyUSB0:**
```bash
sudo usermod -a -G dialout $USER
# Then fully restart WSL: wsl --terminate Ubuntu (in PowerShell)
```

**arduino-cli not found:**
- Run `./setup.sh` first
- Scripts use local `./bin/arduino-cli`, not system PATH

**Build directory not found:**
- Run `./build.sh [board]` before `./upload.sh [board]`
- Ensure board name matches configured boards in `config.sh`

**Partition scheme not found / build fails with PartitionScheme:**
- Re-run `./setup.sh`, or run `./tools/install-custom-partitions.sh`
- First flash after changing partition tables should be done over serial (USB)

**Board name required error:**
- When multiple boards are configured, specify board name: `./upload.sh esp32-nodisplay`
- List available boards by checking `config.sh` or running with invalid board name

For WSL-specific setup, see [WSL Development Guide](wsl-development.md).
