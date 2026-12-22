---
title: Changelog
description: Notable changes for ESP32 Macropad releases.
ms.date: 2026-12-21
ms.topic: reference
---

## Overview

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

* Add three ESPHome remote action buttons with configurable device action lists
  under **Actions > Home Assistant Actions**. Home Assistant automations can
  invoke them with `button.press`; repeated presses of a busy slot are ignored.
* Expose environmental readings, presence, last camera motion, scale readings,
  and supported battery measurements through
  [Home Assistant's ESPHome integration](docs/user/integrations/home-assistant.md#esphome-entities).
  Local sensor providers can use instance IDs to distinguish multiple sources
  of the same measurement.

### Changed

* Reduce ESPHome sensor traffic with a one-minute minimum between numeric
  environmental and battery change reports, per-measurement change thresholds,
  and a 15-minute refresh for valid readings. Scale changes report at most
  once per second. Availability and on/off changes still report immediately,
  and local sampling is unchanged. Check dashboards and automations if Home
  Assistant discovers a replacement for an existing sensor entity.
* Show an explicitly invalid local sensor reading as unavailable in bindings
  and the health API. Skipped updates leave the last reading in place.

## [1.54.0] - 2026-12-21

### Breaking changes

* Remove MQTT support, including discovery, telemetry, publish actions,
  bindings, and incoming action triggers. BTHome over Bluetooth is unchanged.
* Replace direct Home Assistant connections for live bindings and service
  actions with ESPHome. Pair the device through Home Assistant's ESPHome
  integration and enable **Allow the device to perform Home Assistant actions**
  to use service actions.
* Replace per-feature file-management REST APIs with `/api/files/{provider}/...`
  without compatibility aliases. External clients must migrate to the
  [shared file API](docs/dev/web-portal.md#shared-file-manager-api).
* Remove the deprecated Azure Voice Assistant device class and its dedicated
  LCD4B firmware target, actions, bindings, and configuration.

### Upgrading from 1.53.0 or earlier

1. Before updating, [back up pads, settings, and separate files](docs/user/device/backup-and-restore.md).
   Follow the [update guide](docs/user/device/updates-and-recovery.md) for your device.
2. If you use MQTT or a direct Home Assistant connection, pair through
   **Home Assistant > Overview** after updating. Enable
   **Allow the device to perform Home Assistant actions** in HA's ESPHome
   integration to let buttons control HA. Update automations and dashboards
   that used MQTT entities to use the new ESPHome entities. See the
   [setup guide](docs/user/integrations/home-assistant.md#pair-through-esphome).
3. If you use MQTT, replace its bindings, actions, and incoming triggers with
   HA bindings, service actions, event actions, or HA automations as appropriate.
   There is no automatic conversion. Pads still load, but an action list
   containing a removed action is disabled in full, including its supported
   actions. Review the portal warnings and recreate needed action lists
   before saving.
4. If you use `[ha:...]` bindings, check their compatibility: states and
   top-level attributes remain supported, but nested paths and lists do not.
   Boolean attributes now read `on` or `off`, and live values require PSRAM. See
   [live values over ESPHome](docs/user/integrations/home-assistant.md#live-values-over-esphome).
5. If you use external scripts or integrations with old file-management
   endpoints, migrate to the
   [shared file API](docs/dev/web-portal.md#shared-file-manager-api).
6. If you use Azure Voice Assistant firmware, choose a supported target for
   your hardware and configure Home Assistant Assist instead.

### Added

* Pair supported Wi-Fi devices through Home Assistant's built-in ESPHome
  integration, with guided sign-in, pairing, and automatic reconnection under
  **Home Assistant > Overview**. Home Assistant 2026.9 or later provisions the
  encryption key automatically; manual key and API setup remain available.
  Pairing, live `[ha:...]` bindings, and service actions do not need an HA URL
  or token. Sign in only on a trusted network. See
  [Home Assistant setup](docs/user/integrations/home-assistant.md#pair-through-esphome).
* Add a tap-to-talk Home Assistant Voice Assistant widget with inline
  transcripts and replies, streaming MP3 speech on supported speakers,
  independent cue and reply volumes, and customizable chat appearance.
  Start, Cancel, and Toggle actions and `[assist:...]` bindings let custom
  controls share the conversation. Select the assistant in Home Assistant.
  See the [Voice Assistant guide](docs/user/integrations/home-assistant.md#home-assistant-voice-assistant).
* Add local wake word detection with microWakeWord, "Okay Computer" and
  "Okay Nabu", on ESP32-P4 LCD4B SD and M5Stack Tab5 standard and SD-primary
  firmware. Run up to three configured actions, including starting Assist.
  Enable, Disable, and Toggle actions and `[wakeword:key]` bindings provide
  runtime control and status. See
  [wake word setup](docs/user/integrations/home-assistant.md#wake-word).
* Play Home Assistant media, live radio, and TTS on supported speakers without
  requiring a microphone or Voice Assistant. Supports play, stop, and
  master-volume control; Home Assistant must proxy audio as MP3. See
  [speaker playback](docs/user/integrations/home-assistant.md#play-media-on-the-speaker)
  for playback priority and limitations.
* Trigger Home Assistant automations with named events and optional data or one
  discoverable event entity offering 20 event types. See
  [Home Assistant event actions](docs/user/integrations/home-assistant.md#trigger-home-assistant-automations).
* Expose device controls and diagnostics through ESPHome: Wi-Fi signal,
  screen controls, battery readings, and online E-Paper Frame refresh results
  where supported. Camera-capable firmware exposes **Camera presence** and
  **Save snapshot**, but not an MJPEG camera entity.
* Support Home Assistant satellite announcements and start-conversation prompts
  on voice-capable boards with a speaker. Remote microphone starts can be
  disabled with a setting that takes effect after restart. See
  [satellite controls](docs/user/integrations/home-assistant.md#speaker-only-satellite-controls).
* Enable microphone capture and Home Assistant Voice Assistant on M5Stack
  StopWatch and on both standard and SD-primary M5Stack Tab5 firmware. Tab5 also
  supports browser microphone monitoring. Support text-only Assist on
  reTerminal Sticky and its SD variant, without audio playback, announcements,
  or Home Assistant-started conversations.
* Add `jc4880p443-v3` and SD-primary `jc4880p443-v3-sd` targets for Guition
  JC4880P443C_I_W boards with ESP32-P4 production silicon. The existing
  `jc4880p433` targets remain for pre-v3 hardware.
* Add Dial Mosaic Clock, a native Extension that displays time with 24
  animated dials. Configure transitions, ambient effects, colors, and shadows;
  animation-disabled displays show a stationary clock. See the
  [Dial Mosaic Clock guide](extensions/dial-mosaic-clock/README.md).

### Changed

* Use a consistent file browser for Music, Images, Fonts, Sounds, Snapshots,
  and Storage, with sorting, paging, downloads, and upload progress and
  cancellation where supported. The Snapshots browser now lists `latest.jpg`
  and dated folders instead of showing a gallery. See
  [shared file controls](docs/user/device/storage.md#browse-and-download).
* List eligible Music and Image Library files even when they exceed runtime
  catalog limits.
  Managed Music and Image uploads go to the library root and reject duplicate
  names; only Storage can create folders or upload into them. Raw Storage
  changes do not reload feature catalogs or repair indexes.
* Group Home Assistant settings in a top-level portal category with Overview
  and Connections, plus Voice Assistant and Camera sections where supported.
  The HA URL and token remain available for optional features such as entity
  search and history; spoken Assist replies use only the URL.
* Upgrade LVGL to 9.6.1 for all boards. ESP32-P4 builds now use the released
  library instead of a development commit while retaining ESP-IDF 5.x PPA support.

### Fixed

* Keep saved pads usable when actions, widgets, or List collections are
  unavailable in the installed firmware. Disable affected action lists in full
  and reset unavailable widgets to normal buttons, preserving their positions
  and appearance. Include inherited content and disable navigation to removed
  Lists. Keep editor warnings visible until dismissed and apply cleanup only
  on Save Pad.
* Select the MIPI-DSI PHY clock through ESP-IDF to use the appropriate clock
  for pre-production and production ESP32-P4 silicon.

## [1.53.0] - 2026-12-15

### Breaking changes

* Template `font_size` no longer forces Montserrat. It inherits the font family
  from the enclosing container or device default. Add `"font": "@builtin"` to
  retain Montserrat.
* Remove Coffee Scale `tpl_N_*` and `template_count` bindings. Choose templates
  through the `[brew:templates]` List source and pass `[item:id]` to
  **Set brew template**. Remove the duplicate `brew:weight`,
  `brew:stage_weight_current`, `brew:flow_rate`, and `brew:stage_flow_current`
  bindings; use `[scale:weight]` and `[scale:flow_rate]` for live readings.

### Added

* Add a reusable Template widget for custom dashboards with responsive layouts,
  live bindings, repeated collections, interactive child buttons, scrolling,
  drawing primitives, and inherited typography. Manage the shared catalog in
  the portal and preview layouts as PNGs offline with a watch-mode CLI and
  VS Code workflow. Include weather, clock, gauge, chart, timer, pad launcher,
  and device health examples. See the
  [Template widget guide](docs/user/widgets/template.md).
* Add device-wide named colors for pad backgrounds, buttons, and supported
  widget fields. Manage up to 32 shared colors in **Pads > Named colors** or
  through MCP, and update their uses without editing each pad or rebooting.
  See [named colors](docs/user/pads/appearance.md#reuse-named-colors).
* Support complete multi-pad recipes with fixed grids, Main and Overlay buttons,
  pad settings, bindings, and linked navigation that follows selected
  destinations. Confirm before replacing pads or conflicting shared colors.
  See [full recipe installation](docs/user/pads/recipes.md#install-complete-pads).
* Add a five-pad Coffee Scale recipe for free weighing, brew template selection,
  guided brewing, summaries, and calibration, with a shared palette and font.
  Add template and recent-brew collection sources, plus shared visualizations
  for planned pours, flow guidance, and stage progress.
  See the [Coffee Scale guide](docs/user/specialized/coffee-scale/README.md).
* Expand Progress with positive and negative contributions around zero,
  three bindable reference lines, per-series Material icons, and automatic
  unit density and spacing. Preserve existing saved numeric unit counts unless
  auto-fit is enabled. See the [Progress guide](docs/user/widgets/progress.md).
* Browse cached external JSON as a tree and copy bindings for individual values
  from **Connectivity > External Data**.
  See [live data sources](docs/user/pads/data-sources.md#read-external-json).
* Add contextual **Widget event data** helpers for dynamic action arguments
  and searchable collection item fields in the Binding editor, so event values,
  adjustment steps, and item bindings can be inserted at the cursor.
* Format supported ISO timestamp strings with `datetime()` expressions,
  preserving offset-free wall times and converting offset-bearing timestamps
  to the requested or device timezone.
* Support wrapped List titles and descriptions within fixed-height rows
  without changing the visible-item count.
  See the [List guide](docs/user/widgets/list.md).

### Changed

* Split appearance settings into **Pads > Pad defaults**, **Button defaults**,
  and **Named colors**. Combine typography selection and font management under
  **Display > Fonts and typography**; each defaults section saves only its own
  settings.
* Align Button Builder value customization with the Binding editor: show compact
  attribute lists, formatting controls, lookup samples, and inline errors.
  Return from source selection with
  **Back to button draft** without losing the button design.
* Add independent Gauge target visibility for binding-controlled guidance.
* Disable MQTT and native Extension support on Inkplate 6FLICK Interactive to
  reduce its firmware footprint; other board profiles retain these features.

### Fixed

* Make Robot Eyes and Doodle Buddy pupils and eyelid cutouts reveal the actual
  background, respecting transparent and semi-transparent button backgrounds.
* Increase idle-task stack headroom to address a CrowPanel stack-overflow crash.
* Restore collection sources and their field descriptions in Binding Reference.
* Improve Coffee Scale brew-record saving, history imports, and calibration
  validation. Report save failures and allow retrying or discarding a retained
  report; keep active brews on their original template when templates change.
* Preserve edited decimal places and fallback text when changing Button Builder
  attributes or sources; clear incompatible display units with an explanation.
* Show an actionable **Stop** label during running automatic brew stages.
* Honor `[brew:ratio]` fallback values when no coffee dose is available.
* Reduce idle display-task CPU usage for Lists and clarify their style
  validation errors.
* Prevent an LVGL crash while editing pads.

## [1.52.0] - 2026-11-29

### Added

* Add a standalone ESP32-P4 wireless-companion updater with board-family builds
  for ESP-Hosted 2.12.13. Verify the image and versions, refuse downgrades, and
  return to the other P4 application slot after a verified update or when already
  current. Install through Manual Upload after backing up settings and files;
  board-family compatibility and direct C6 recovery limits still apply. See the
  [updater instructions](docs/dev/scripts.md#toolsbuild-c6-updatersh).

### Changed

* Remove unused board configuration files and stale hardware references.
  Active firmware targets and runtime behavior are unchanged.

### Fixed

* Restore a compact attribute list in the Binding editor and update numeric
  formatting defaults when selecting Home Assistant values, including
  thermostat temperature units. Preserve edited formatting and raw widget inputs.
  Show the retrieved HA value as a labelled Lookup sample instead of an initial
  live test that can run before the subscription is ready; explicit testing
  remains available. See the [HA binding guide](docs/user/integrations/home-assistant.md#display-live-entity-state).
* Enable USB Serial/JTAG application logs on the standard and SD-primary
  JC4880P433 and JC1060P470C targets while retaining UART and portal logging.
  The JC1060P470C path still requires hardware verification.

## [1.51.0] - 2026-11-28

### Breaking changes

* Change the reTerminal Sticky Interactive partition layout for native
  Extensions. Back up files and install the full layout over USB; an older
  internal filesystem must be erased before restoring files.
* Upgrade the native Extension ABI to version 18 for interactive controls.
  Rebuild and re-upload existing Extension packages for the new firmware.
* Make `jc3636w518-sd` a no-HID build. Select `jc3636w518-sd-usb` to
  retain its previous USB keyboard, mouse, and gamepad capability.
* Disallow Save volume and Save brightness in alarm ring/stop actions because
  they now pause until saving completes. Existing alarms containing either
  action are disabled until their settings are reconfigured and saved.

### Added

* Add CrowPanel Advanced 9-inch revision 1.2 support with a 1024 x 600
  EK79007 display, GT911 touch, backlight control, speaker playback,
  Wi-Fi and USB/BLE HID. Provide internal-storage and SD-primary targets.
  See the [CrowPanel board reference](src/boards/crowpanel-9-advanced/README.md).
* Add the binding-driven State icon widget to show one icon selected by exact
  numeric or text values. Configure up to 16 mappings with shared icon sizing
  and color; unavailable or unmatched values leave the icon region empty.
  Preserve ordinary button labels and actions, and use expressions to map
  numeric ranges, such as Open-Meteo weather codes, to icon states.
  See the [State icon guide](docs/user/widgets/state-icon.md).
* Add the passive, binding-driven Progress widget for displaying values as
  ordered dots, blocks, or strips. Stack up to four nonnegative sources with
  per-series colors, shared fractional units, and animated color boundaries.
  Customize layouts, appearance, fill order, and transitions, or apply a sample
  look. Animations are disabled on e-paper.
  See the [Progress guide](docs/user/widgets/progress.md).
* Add 20 shared USB/BLE host layouts, including US International, European
  layouts, and Brazilian ABNT2, with one table-driven mapping engine.
  Add literal Type text actions for up to
  2,048 UTF-8 bytes, common accents, optional Enter/Tab output, typing progress,
  and cancellation. Larger messages use sequential caller-managed chunks.
  Invalid, oversized, or unsupported text is rejected before output.
  Layout changes affect existing macros without migrating them; raw
  `hid:XX` keys retain physical-key control.
  See the [HID guide](docs/user/integrations/keyboard-mouse-gamepad.md).
* Add optional automatic typing after a Voice Note is transcribed, using the
  existing keyboard connection without changing recording or processing.
  Add latest-transcript text and note ID bindings for preview and manual typing.
  Automatic typing requests last until reboot and are attempted once.
  See the [Voice Notes guide](docs/user/media/voice-notes.md#type-a-transcript-on-a-connected-computer).
* Enable native Extensions on both reTerminal Sticky Interactive variants.
  See the [Sticky board reference](src/boards/reterminal-sticky-interactive/README.md).
* Add an interactive Calculator Extension with immediate arithmetic, memory
  keys, configurable colors and fonts, and device-managed tap feedback.
  See the [Calculator reference](extensions/calculator/README.md).
* Add an optional shutdown message and delay to reTerminal Sticky's Shutdown
  action. A message requests a full e-paper refresh and remains visible after
  power-off; shutdown waits for message presentation and the configured minimum
  delay, leaving time for button feedback. A final full refresh holds the retained
  image against later partial updates. Unacknowledged messages time out
  without powering off.
  Existing assignments keep immediate behavior with no message.
* Add JC3636W518 SD-primary USB-only and BLE-only HID
  firmware targets. All SD variants prefer PSRAM for ordinary allocations
  larger than 128 bytes. BLE requires further physical workload validation;
  the combined USB/BLE target is excluded after initial memory testing.

### Changed

* Combine portal binding and expression authoring in one Binding editor with
  progressive source selection, expression templates, reversible syntax editing,
  inline validation, and Start over. Preserve compatible formatting and fallbacks
  when changing sources, restore HA entity details when reopening bindings, and
  keep the dialog layout stable.
  See the [binding guide](docs/user/pads/bindings.md).
* Move editable-field binding previews into the Binding editor and remove
  automatic previews from the button inspector and named pad bindings.
  Test completed selections and committed formatting or fallback changes through
  a coalesced, single-flight queue, with a refresh icon for explicit testing.
  Typing does not evaluate bindings, stale results are identified, and failed
  tests do not retry automatically.
* Use synchronized double-buffered presentation across all ESP32-P4 MIPI-DSI
  profiles to avoid split-frame tearing. Native orientation retains dirty-area
  rendering; rotated orientations use a logical PSRAM framebuffer and hardware
  rotation before presentation. Preserve independent rendering rollback options.
* Improve ESP32-P4 display rendering with hardware acceleration for supported
  drawing operations and reusable patterned-fill masks. Enable bounded,
  PSRAM-only pattern caches on supported ESP32-S3 LCD/AMOLED boards as well.
  Keep detailed display-performance diagnostics disabled on every board.
* Show save progress for Pad and Button Defaults, including the current pad
  and artwork preparation, upload, and save stages when regenerating icons.
  Reuse the pad editor's dialog to block editing and navigation during saving
  and report partial failures after defaults have been saved.
* Use black-and-white appearance defaults on interactive e-paper devices,
  including 2 px button borders and gauge and bar-chart track outlines.
  Existing saved overrides remain in effect. LCD boards retain their existing
  defaults. See [interactive e-paper](docs/user/specialized/interactive-epaper.md).
* Use a final full refresh for automatic shutdown notices on e-paper after
  presentation acknowledgement and one second of settling. Hold display updates
  until power-off and release the hold on cancellation or failure.
* Default to preferring PSRAM for ordinary allocations larger than 512 bytes
  when PSRAM is available, preserving explicit board overrides.
* Default BLE HID support off globally, with explicit opt-ins preserving
  existing supported boards. Advertise E1003 Interactive BLE HID in installer
  metadata. Runtime HID selection still defaults Off.

### Fixed

* Prevent Save volume and Save brightness actions from crashing when invoked
  on a PSRAM-backed display task. Persist the selected level on the main loop
  and continue the action list only after a successful save.
* Preserve saved-pad HA subscriptions and cached values when testing unsaved
  bindings. Add and remove preview subscriptions on the existing connection,
  expire preview-only references after 60 seconds, and reject late replies and
  events from retired subscription lifetimes. Preserve authentication rejection,
  memory limits, and bounded retry backoff.
  See the [HA integration guide](docs/user/integrations/home-assistant.md#display-live-entity-state).
* Prevent Voice Notes list polling from blocking boot on slow SD storage.
  Cache artifact availability and titles in the existing filesystem index,
  recover interrupted updates, and defer catalog preparation and automatic
  processing until normal runtime starts. Bound portal list requests and back
  off polling after failures.
* Prevent Voice Notes detail requests from blocking the networking task during
  result saves. Load details on a storage worker with bounded admission, a
  timeout, and cancellation when the browser disconnects.
* Allow incompatible saved alarm, shutter session, darkroom relay, and camera
  motion actions to be replaced from the portal. Show a warning and load safe
  defaults instead of blocking Save. Loading does not rewrite saved files;
  failed saves preserve them, and read or allocation failures remain errors.
  When recovering an alarm, saving either section also replaces the other
  section with defaults. Verified replacements remain loadable after reboot.
* Preserve explicit track outline settings when editing pads, and prevent
  saving or importing with unavailable firmware appearance defaults.
* Play the configured Long-Press Feedback sound for hardware button holds.
  Preserve tap feedback and suppress feedback when an action already produces
  audio.
* Refresh cached portal JavaScript and styles after every firmware build, even
  when the release version is unchanged. Share one timestamp-based build ID
  across bundled and optional assets, while retaining immutable browser caching
  for repeat visits. Unversioned or stale-ID requests are not cached; local
  portal development keeps its existing reload behavior.
* Defer full-frame display rotation when OTA becomes active while waiting for
  DMA access. Release the DMA token without changing scanout ownership, then
  redraw when rendering resumes after OTA ends.
* Include HTTP/TLS error codes and internal RAM/PSRAM availability in Voice Notes
  transport failure logs instead of suggesting only a connectivity problem.
  Keep TLS allocation and retry behavior unchanged.

## [1.50.0] - 2026-11-21

### Breaking changes

* Replace the `transparent` button background color with Background opacity.
  Opening or importing a pad clears unsupported background overrides from
  Main and Overlay drafts, with a notification. Stored pads change only on
  **Save Pad**. Reapply transparent backgrounds with 0% opacity.

### Added

* Add optional local-image pad backgrounds with a Pad Appearance selector and
  editor preview. Images fill the screen with centered cropping. Consecutive
  pads sharing a file reuse one decoded background; other images load on demand.
  See [pad background images](docs/user/pads/appearance.md#set-a-pad-background-image).
* Add 0-100% button background opacity in the Background color picker, with a
  slider and checkerboard preview. Background color and opacity inherit together
  from Pad and Button Defaults; resetting Background clears both overrides.
  Labels, icons, borders, patterns, images, and widget fills retain their own
  appearance. See [transparent button backgrounds](docs/user/pads/editing.md#use-a-transparent-button-background).
* Add a customization dialog when pasting copied buttons and widgets. Replace
  Home Assistant entities, other binding tokens, matching plain-text labels,
  and explicit colors, or paste unchanged. Matching values share one control;
  Home Assistant replacements also update sparkline history references while
  preserving binding formatting. Actions and other settings remain unchanged.
  See [copying buttons](docs/user/pads/reuse.md#copy-fill-and-clear).
* Add optional relative widths to Option selector options. Set Weight on an
  empty option to reserve space and push status labels or icons toward an edge.
  See [option widths and spacers](docs/user/widgets/option-selector.md#set-widths-and-reserve-empty-space).
* Allow named pad bindings to reuse other names on the same effective pad, so
  labels, widget properties, and colors can share one decision expression.
  Support two-level named chains in rendering, previews, MQTT topic and Home
  Assistant entity discovery, and raw history expansion. Cycles, missing names,
  and exhausted stack or work budgets become unavailable or use a fallback.
  Saving does not validate the dependency graph; the existing 191-byte UTF-8
  template limit and 12-level arithmetic nesting ceiling remain unchanged.
  See [named bindings](docs/user/pads/bindings.md#name-a-source-on-the-pad)
  and [#149](https://github.com/jantielens/esp32-macropad/issues/149).
* Add MCP `replace_pad` to replace geometry, both button layers, bindings, and
  actions in one validated save without intermediate clearing. Omitted optional
  fields do not merge from the old pad. Image passwords are redacted on reads;
  replacement requires explicit credentials rather than retained-secret markers.
  Replacement uses the existing storage path, without new power-loss or rollback
  guarantees; read the pad back after a timeout before retrying.
  See [complete pad replacement](docs/user/integrations/ai-assistants.md#replace-a-complete-pad)
  and [#164](https://github.com/jantielens/esp32-macropad/issues/164).
* Add external button inputs R1 (GPIO40), R2 (GPIO2), and R3 (GPIO1) on the
  ESP32-4848S040 rear connector, for use without the optional relay module.
  See [connector button inputs](src/boards/esp32-4848S040/README.md#connector-button-inputs).

### Fixed

* Fix the ESP32-4848S040 display's red tint by leaving GPIO0 under display
  control instead of configuring it as a runtime or boot-hold button.
  BOOT remains available for serial download recovery. Previously saved BOOT
  actions transfer to R1; review them before connecting an external button.
  Thanks to [@zoeimogen](https://github.com/zoeimogen) for the fix in
  [#166](https://github.com/jantielens/esp32-macropad/pull/166).
* Prefer the strongest matching Wi-Fi access point on ESP32-P4 when connecting,
  without locking the connection to a specific access point. Allow up to ten
  seconds on the first attempt so scanning and address assignment can finish.
  Log the C6 firmware version after a successful Wi-Fi startup.
* Complete MCP background-image discovery with field types, defaults, limits,
  binding/authentication rules, firmware availability, and widget restrictions.
  Add valid Home Assistant service examples and explain the bare-service rule
  through the shared action catalog. Portal image-control visibility and
  runtime validation remain unchanged. This addresses the discovery portion
  of [#163](https://github.com/jantielens/esp32-macropad/issues/163).
* Correct named pad-binding authoring examples and publish
  machine-readable authoring restrictions in the binding API and MCP
  capabilities. Clarify same-pad context, name/count limits, and the 191-byte
  UTF-8 template limit in the portal reference and user guide. Existing input
  limits are unchanged.
  See [#148](https://github.com/jantielens/esp32-macropad/issues/148).
* Prevent the darkroom test-strip table binding from overrunning small output
  buffers, including when referenced through a named pad binding.
* Run MCP and portal binding previews on the LVGL task, restoring the live pad
  context afterward. Avoid redundant all-pad cache rebuilding during MCP saves
  and release write buffers when dispatch rejects a job. Add timing diagnostics
  without extending timeouts.
* Reuse mounted filesystem capacity during storage-usage refreshes, avoiding
  LittleFS's duplicate usage query after saves. Used space still refreshes at
  the existing interval, and mount/forced refreshes update both values.

## [1.49.0] - 2026-11-19

### Breaking changes

* Increase CrowPanel 4.2 Interactive OTA slots to 3.5 MiB each, reducing
  LittleFS storage to 896 KiB. Back up settings/files before upgrading from
  the 3 MiB-slot layout, perform a full USB flash, reinitialize file storage,
  and restore files. Firmware-only OTA cannot migrate the partition table.
  See the [CrowPanel board guide](src/boards/crowpanel-4.2-interactive/README.md#display-and-firmware-limits).
* Replace legacy actions with typed operations. Back up configurations before
  upgrading and recreate actions using the [action picker](docs/user/pads/actions.md);
  they are not converted automatically. Opening or importing older pads clears
  their actions in the draft while preserving other pad settings. Unsupported
  swipe, boot, hardware-button, MQTT-trigger, and timer-expiry configurations
  reset in memory to empty, saveable settings, including MQTT topics and filters.
  A notification identifies the reset; stored configurations are replaced only
  on explicit Save. Numeric Rocker adjustments use a Dynamic argument with
  `[event:step]` instead of `{step}` substitution.
* Replace Voice Clips with **Voice Notes**. Existing `voice_clip` actions,
  `[recorder:...]` bindings, endpoints, and recording folders are not migrated.
  Download recordings you want to keep before updating, and recreate affected
  pads and integrations. Voice Notes requires SD-primary storage: the
  flash-backed LCD4B and reTerminal Sticky targets no longer include it. Back
  up recordings before switching variants; files are not migrated.
* Replace legacy provider/filter Lists and `[list:...]` selection bindings.
  Existing Lists are not migrated; choose a typed source and assign a unique
  List ID within each pad. Replace health Table buttons using `[health:table]`
  or `[health:extended_table]` with Lists.
* Standardize timestamp bindings on Unix seconds and return unavailable when
  the timestamp is unknown. Replace `[alarm:1_once_epoch]` and
  `[alarm:1_next_epoch]` with `[alarm:1_once_at]` and `[alarm:1_next_at]`,
  and replace alarm `*_local` bindings with `datetime()` expressions. Rename
  `[camera:last_motion]` to `[camera:last_motion_at]` and the sensor field
  `camera_last_motion` to `camera_last_motion_at`. Replace `[brew:timer]` with
  `[brew:timer_ms]` and duration format parameters on timer, exposure, and
  test-strip bindings with `duration()` expressions. Update affected pads;
  these binding changes are not migrated automatically.
* Remove full-device configuration import. Device exports are reference-only;
  compatible, separately exported pads can still be imported as drafts and
  saved.

### Added

* Add searchable actions with familiar fixed controls and a **Dynamic** option
  for eligible arguments. Use widget values, List items, live bindings, or
  expressions to decide what an action does when it runs. For example, open
  the pad tapped in a List or set Wi-Fi station mode from an Option Selector.
  See [actions](docs/user/pads/actions.md).
* Add Voice Notes processing through configured Azure transcription and LLM
  deployments. Record locally, process a note manually or enable background
  processing, and browse saved transcripts, titles, and summaries. Recording
  works offline; processing requires Wi-Fi and sends audio or transcripts to
  Azure. Failed attempts preserve saved results. Automatic retries use bounded
  backoff, respect provider cooldowns, and do not connect Wi-Fi or keep the
  device awake. A **Process saved notes** action and status bindings are also
  available. See [Voice Notes](docs/user/media/voice-notes.md).
* Add configurable List and Text reader widgets for display devices with PSRAM.
  Lists show up to 20 items with styled labels, colors, tap and long-press
  actions, optional selection, and scrolling or paged navigation. Sources
  include saved pads, recent Voice Notes, shutter tests, and health metrics.
  Use `[item:field]` in row content and supported action arguments; item context
  remains available throughout the activated action sequence. The Text reader
  offers scrolling or paging and can display complete loaded Voice Notes text.
  See [Lists](docs/user/widgets/list.md) and the
  [Text reader](docs/user/widgets/README.md#text-reader).
* Add **Load saved note** and **Delete saved note** actions for custom Voice
  Notes pads. Load a List item without waiting for storage I/O before navigating,
  and use `[voice_note:loaded.*]` bindings for metadata and text previews.
  Loaded details remain unchanged until another load, a matching action deletion,
  or reboot, including after edits or deletion through the portal.
  See [loaded Voice Notes](docs/user/media/voice-notes.md#show-a-loaded-voice-note-on-a-pad).
* Add **Audio > Microphone** for digital input gain, rumble reduction, a level
  meter, and optional listening in desktop Chrome. Changes apply immediately and
  can be saved as defaults or undone. One listener can stream at a time; capture
  uses PSRAM and stops on disconnect or firmware update. Audio is not saved or
  encrypted, and listening is indicated in the browser only. Use a trusted
  network and enable portal authentication when needed.
  See [Microphone](docs/user/media/audio.md#configure-and-test-the-microphone).
* Add **Boot into OTA Mode** under **Firmware > Manual Upload** for unreliable
  uploads. Bluetooth and MQTT are disabled for one boot without changing saved
  settings; the next reboot restores normal operation. The portal returns to
  Manual Upload after reconnecting.
  See [firmware updates and recovery](docs/user/device/updates-and-recovery.md#upload-a-firmware-application-file).
* Add the `esp32-p4-lcd4b-sd` board variant with SD-primary storage. A readable
  FAT32 card is required at boot; existing files are not migrated from internal
  flash. See [LCD4B SD storage](src/boards/esp32-p4-lcd4b-sd/README.md).
* Add `datetime()` and `duration()` expression functions for formatting Unix
  timestamps and durations. Choose a timezone and date format or a compact
  duration format. See the
  [expression guide](docs/user/pads/expressions.md#format-dates-and-durations).
* Create an editable Welcome pad during initial setup on pad-capable displays.
  Three tap-free buttons show setup guidance and live portal URLs. Existing
  configurations are preserved, and a deleted Welcome pad is not recreated.
* Add **Capsule**, an arcade-style Face widget option with all eight expressions.

### Changed

* Build portal assets for each firmware configuration, excluding disabled
  features. Preserve unavailable widget data when opening pads and prevent edits
  that would discard it.
* Open the first available portal section when selecting a sidebar category.
  Use the chevron to browse another category without leaving the current
  section; selecting a section closes the other categories.
* Clarify conditional text and units in the Expression builder with a quoted
  **if / then / else** template and a **Numeric formatting** hint. Return `""`
  to hide a value and its unit without repeating the condition or changing
  expression syntax. Find examples in Binding Reference and the
  [expression guide](docs/user/pads/expressions.md#show-a-value-and-unit-only-when-a-condition-is-true).

### Fixed

* Apply board-defined volume and default button feedback beeps on fresh devices,
  even when no saved configuration exists. Enable automatic display sleep by
  default on non-e-paper displays, but leave it disabled on e-paper. Preserve
  saved preferences, audio-disabled boards, and manual frontlight-only behavior.
* Leave remote-image letterbox bars transparent when the button background is
  `transparent`, so overlay buttons reveal the buttons underneath. Preserve
  opaque letterbox backgrounds and Fill modes.
* Correct reTerminal Sticky battery current and power for the stock gauge
  profile. Current and power are unavailable if the profile cannot be
  confirmed; voltage, percentage, and runtime estimates are unchanged.
* Fill Sparkline areas toward zero instead of the chart bottom, including
  negative values and zero crossings. Clip off-screen zero baselines to the
  chart edge without changing the scale.
* Preserve specific binding syntax errors in the widget editor. List item-context
  errors identify the List, field, and action position.
* Fix hardware-button and MQTT-trigger saves counting nested action panels as
  extra entries.

## [1.48.0] - 2026-11-14

reTerminal Sticky joins the supported boards in this release. It is also the
first consumer of several new shared-firmware capabilities, including local
voice clips, hardware RTC support, and guarded SD writes during shutdown.
These capabilities are reusable on compatible boards, not Sticky-only features;
availability depends on the installed firmware and hardware.

> [!IMPORTANT]
> Review the migration guidance under Changed before updating existing pads
> or integrations. Wi-Fi command and binding names, battery bindings, and
> saved Bluetooth transmit-power settings need attention.

### Added

* Add Seeed reTerminal Sticky as a new board with the
  `reterminal-sticky-interactive` Macropad target. Support SSD1677/SSD2677
  black-and-white partial refresh and full-refresh cleanup, four-level
  grayscale full refresh, GT911 touch, three configurable physical buttons,
  Up startup recovery, and a hardware **Shutdown** action. Integrate buzzer
  feedback and alerts, the onboard microphone, SHT40 temperature and humidity,
  BQ27220 battery readings, and external-power detection with shared firmware.
  Hardware acceptance remains incomplete; SSD2677 is physically unverified.
  See [Sticky hardware and limits](src/boards/reterminal-sticky-interactive/README.md).
* Add the `reterminal-sticky-interactive-sd` board variant with microSD-primary
  storage for pads, icons, voice clips, and other persistent files. NVS settings
  remain in flash. A readable FAT32 card is required at boot, with no internal
  storage fallback or automatic formatting. Back up files before switching
  variants; installation does not migrate them.
  See [Sticky SD storage](src/boards/reterminal-sticky-interactive-sd/README.md).
* Add compile-time-gated local voice clips to shared firmware, with
  reTerminal Sticky as the first enabled board. Record using **Voice clip**
  Start, Pause, Resume, Save, and Discard actions, and show recorder status on
  pads. Play, seek, download, or delete saved WAV files through the portal,
  grouped by recording date with **Unknown date** for clips made before clock
  synchronization. Other compatible boards can opt in; firmware without the
  feature excludes its recorder and portal assets.
  See [voice clips](docs/user/media/audio.md#record-and-manage-voice-clips).
* Add board-independent battery telemetry and `[battery:...]` bindings to
  shared firmware. Expose supported voltage, percentage, signed current and
  power, discharge power, status, external-power detection, and runtime
  estimates through bindings, MQTT, and Home Assistant. Unsupported or stale
  measurements use unavailable fallbacks rather than invented zeroes.
  reTerminal Sticky supplies gauge readings; other battery providers expose
  only what their hardware can measure.
  See [battery information](docs/user/pads/data-sources.md#show-battery-information).
* Add shared battery-only inactivity shutdown under **Device > Power Savings**
  on boards with hardware power-off support. reTerminal Sticky defaults to
  300 seconds; M5Stack StopWatch defaults to disabled. Set `0` to disable;
  timers and alarms do not block shutdown. Try to display **Powered off
  automatically** before power-off; e-paper retains the notice when displayed.
  A shared SD filesystem mutation guard prevents controlled shutdown during
  guarded writes, with Sticky SD as its first consumer. Unfinished voice
  recordings are discarded; unexpected power loss can still damage storage.
  E-Paper Frame scheduling is unchanged.
  See [automatic shutdown](docs/user/device/display-and-sleep.md#save-battery-power-with-automatic-shutdown).
* Add shared BTHome button-event actions for Home Assistant remote control
  through Bluetooth advertisements. Choose device-wide Button 1-10 and Press,
  Double press, or Long press. Configure burst duration and advertising interval
  under **Connectivity > Bluetooth**; timing saves apply to the next burst
  without reboot. Coordinate events with HID advertising on supported backends.
  Events are unencrypted and best-effort; queue admission does not confirm
  delivery or automation execution.
  See [BTHome button events](docs/user/integrations/home-assistant.md#send-a-bthome-button-event).
* Add opt-in **Offline** operation to shared firmware across supported
  interactive devices. Boot without Wi-Fi initialization or connection
  attempts while keeping local controls and supported Bluetooth/BTHome actions
  available. Always-On remains the default; existing devices keep their normal
  behavior unless Offline is selected.
  See [Offline boot](docs/user/device/network-and-access.md#boot-offline).
* Add compile-time-gated hardware real-time clock (RTC) support, with
  reTerminal Sticky as the first consumer using its onboard PCF8563.
  Restore valid time at boot without Wi-Fi for clock labels and alarms,
  and update the RTC after successful NTP synchronization. Retain time
  across reboot and hardware Shutdown while the RTC remains powered.
  Boards without enabled RTC support retain their NTP-only behavior.
  See [offline time](docs/user/device/time.md#time-without-wi-fi) and
  [Sticky RTC support](src/boards/reterminal-sticky-interactive/README.md#offline-clock).
* Control network access without reboot using **Connect to Wi-Fi**,
  **Disconnect from Wi-Fi**, **Enable AP**, **Disable AP**, and **Turn off Wi-Fi**
  device commands, also available through MCP. Turn off Wi-Fi stops either
  network or AP access while preserving Bluetooth. An action-enabled AP keeps
  the current pad and exposes the full portal; restart/recovery APs remain
  restricted. Choose AP or offline fallback when saved Wi-Fi fails at normal
  boot, and optionally protect either AP purpose with an AP password. Manual
  connections use the boot path's strongest matching AP selection, with
  background scanning and the association timeout starting after preparation.
  SDK fallback and coprocessor-managed selection remain where applicable.
  These controls are shared-firmware features on supported devices.
  See [network actions and access](docs/user/device/network-and-access.md#enable-network-access-from-an-action).
* Add coherent, interaction-priority e-paper presentation to shared display
  paths used by reTerminal Sticky, CrowPanel 4.2, reTerminal E1003 Interactive,
  and Waveshare 7.8 Interactive. Present completed render frames, preserve
  newer updates during active waveforms, and let changed focus, navigation,
  dialogs, and user-variable interactions bypass background presentation waits.
  User-triggered variable changes resolve pad bindings promptly. Required full
  refreshes and controller waits remain intact; Inkplate does not support
  interaction priority.
  See [Interactive E-Paper presentation](docs/user/specialized/interactive-epaper.md#balance-freshness-and-panel-work).
* Add per-board selection of an opt-in NimBLE-Arduino advertising backend
  for eligible ESP32-S3 builds with PSRAM. reTerminal Sticky is the first
  consumer of its broadcast profile, without scanning, connections, or HID.
  Existing boards retain the bundled backend by default.
  See [BLE backend selection](docs/dev/build-and-release-process.md#ble-backend-and-broadcast-profile).
* End a maintenance session with **Device > Operating Mode > Sleep now**.
  Choose a one-shot sleep duration without changing the saved mode or Wake
  Interval. Sleep is refused during updates or configuration writes.
  See [manual deep sleep](docs/user/device/updates-and-recovery.md#put-the-device-to-sleep-after-configuration).
* Choose a transparent button background on Main or Overlay to place labels,
  icons, or widgets over the content underneath. Background bindings can switch
  between a color and transparency. The color picker uses a checkerboard swatch
  with the same size and hover styling as other colors. Existing backgrounds
  and Overlay input blocking remain unchanged.
  See [transparent button backgrounds](docs/user/pads/editing.md#use-a-transparent-button-background).

### Changed

* Move battery label bindings from `[sensor:battery_...]` to the shared
  `[battery:...]` scheme without aliases. For example, replace
  `[sensor:battery_voltage]` with `[battery:voltage]` and
  `[sensor:battery_percentage]` with `[battery:percentage]`.
  M5Stack StopWatch no longer publishes `battery_charging`; update integrations
  to use `battery_status` and `external_power_present`, which distinguish
  charging from external supply detection. Existing voltage, percentage, and
  current API/MQTT field names remain unchanged where supported.
  See [battery information](docs/user/pads/data-sources.md#show-battery-information).
* Replace the saved `wifi_reconnect` command with `wifi_connect` without an
  alias; update existing actions that use the old command.
  See [network actions](docs/user/device/network-and-access.md#enable-network-access-from-an-action).
* Consolidate shared Wi-Fi health bindings around `wifi_state`, covering radio
  off, startup, connection, recovery, AP, shutdown, and shutdown failure.
  `wifi_ssid` and `wifi_ip` describe the active network or AP; supporting details
  use consistent `wifi_` names. Remove the old `wifi_status`, `ap_active`,
  `ap_ssid`, `ap_ip`, `rssi`, `ip`, and `hostname` health keys without aliases;
  update affected bindings. Cache network details on connection transitions
  and every two seconds to reduce repeated string allocations. Saved hostname
  changes appear in bindings after reboot. HTTP telemetry field names are
  unchanged.
  See [Wi-Fi status bindings](docs/user/device/network-and-access.md#enable-network-access-from-an-action).
* Keep InkplateLibrary unchanged while separating private LVGL drawing from
  library-owned presentation buffers. Wake scheduling waits for manual full
  refreshes and preserve background cadence, uncapped settling, and frontlight
  behavior. Interaction priority and bounded active-refresh interruption remain
  unsupported on Inkplate.
  See [Inkplate display behavior](src/boards/inkplate6flick-interactive/README.md#touch-and-display-behavior).
* Share one Bluetooth transmit-power setting across BTHome button events,
  sensor telemetry, and Bluetooth keyboard/mouse/gamepad HID. Move power
  control from Operating Mode to **Connectivity > Bluetooth**; save and reboot
  to apply it. Hosted backends leave power under co-processor control.
  Earlier saved sensor-power settings are not migrated; power defaults to
  +9 dBm, so reselect a lower value after updating if needed.
  See [Bluetooth configuration](docs/user/integrations/home-assistant.md#send-a-bthome-button-event).
* Organize board-exclusive display, touch, and sensor adapters under
  `src/boards/<board>/drivers/`, keeping board-wide initialization separate
  from drivers and reusable controllers and helpers shared. Apply this ownership
  pattern to Sticky, CrowPanel, Inkplate interactive, Tab5 and its SD variant,
  and the E1003 Frame adapter while preserving existing HAL interfaces and
  explicit compilation registration.
  See [driver ownership and selection](src/app/drivers/README.md).

### Fixed

* Wait for IT8951 display-engine completion rather than HRDY readiness alone
  before validating the presented frame. Keep screenshots invalid after
  cancelled or incomplete presentations and recover with a full refresh.
* Safely drain owned CrowPanel and IT8951 controller work during cooperative
  shutdown, wake policy waits promptly, and release partial allocations on
  initialization failure or restart. Keep Inkplate framebuffer bindings valid
  across wrapper cleanup and retry full refreshes after power-on failure.
* Keep RGB565 luminance lookup tables compile-time initialized on Inkplate's
  C++11 toolchain without changing conversion results or table size.
* Open temporary configuration access on saved Wi-Fi after a reset or power
  cycle on headless MQTT/BLE duty-cycle sensor nodes. Deep-sleep wakes keep
  their normal duty cycle. New sensor-node configurations default to a
  30-second portal idle window; existing saved timeouts remain unchanged.
  See [sensor-node recovery](docs/user/device/updates-and-recovery.md#open-a-sleeping-sensor-nodes-portal).
* Keep Gauge start labels aligned with their rings by fitting them together,
  including when binding text changes. Center Gauges without labels vertically.
* Prevent crashes when saving or rebuilding a pad while a Bar chart transition
  or Gauge needle animation is running by cancelling state-owned animations
  before widget state is reused.

## [1.47.0] - 2026-11-09

> [!NOTE]
> If a button background used Letterbox, reselect **Letterbox** under
> **Image fit** and save the pad after updating. Old Letterbox settings are
> not migrated. Label spacing and alignment also changed; review existing
> button layouts on the device.

### Added

* Place button labels and icons over a widget at nine anchor positions, while
  keeping the widget's full content area and existing touch behavior. An
  optional backdrop uses the button background color to improve readability
  over widget content and is off by default.
  See [button appearance](docs/user/pads/appearance.md#arrange-button-content).
* Choose center, top, bottom, left, or right cropping for button backgrounds
  with **Image fit**. **Letterbox** continues to show the entire image without
  stretching. See [button images](docs/user/media/images.md).
* Adjust Sparkline chart height and override fill opacity, line width, and
  current dot size for individual lines. Shared settings remain available.
  MCP assistants can discover the controls through widget capabilities.
  See [Sparkline history](docs/user/widgets/sparkline.md#arrange-the-chart).
* Reserve empty label positions with a button's **Reserve space for empty
  labels** option. Each position reserves one line; longer text may be clipped.
  See [button appearance](docs/user/pads/appearance.md#arrange-button-content).
* Adjust Option selector height without shrinking touch targets. Existing
  selectors keep their full height by default.
  See [Option selector](docs/user/widgets/option-selector.md#style-the-selector).
* Add an assistant-guided `/prep-release` workflow to prepare release notes,
  validate changes, and prepare a pull request without publishing a release.

### Changed

* Center button labels predictably and reduce excess space between them using
  font metrics. The configured labels form a compact group by default; reserve
  empty positions to keep the center label centered. Existing button layouts
  may shift; review them on the device.
* Simplify the pad editor overview to highlight button content and widget
  purpose rather than device appearance, with larger background symbols.
  Remove the redundant graphical preview from Button Builder.
  See [edit and save a pad](docs/user/pads/editing.md).
* Increase the default pad grid limit to 10 columns and 10 rows for more
  flexible layouts. Board-specific grid limits and button limits remain
  unchanged. See [edit and save a pad](docs/user/pads/editing.md#build-the-layout).
* Default Gauge needles to off and tick counts to 0. Gauges without explicit
  settings use these defaults; saved needle and tick settings remain unchanged.
  See [Gauge readability](docs/user/widgets/gauge.md#tune-readability).
* Replace the button background `bg_image_letterbox` boolean with
  `bg_image_fit`. Old boolean settings are not migrated; reselect Letterbox
  where needed.

### Fixed

* Prevent edits from silently removing a widget that the device does not support.
* Reset custom row heights, column widths, and stale editor state when using
  Clear Pad so leftover settings cannot prevent saving the empty pad.
  Preserve device-wide defaults and clipboards.
  See [copy, fill, and clear](docs/user/pads/reuse.md#copy-fill-and-clear).
* Restore full-screen pad tap actions above Main and Overlay buttons, and fix
  their activation through physical-button navigation.
  See [full-screen tap actions](docs/user/pads/actions.md#use-full-screen-tap-actions).
* Apply valid color picker edits when clicking outside instead of losing them.
  Use **Cancel** or Escape to discard changes; invalid edits stay open.
  See [edit and save a pad](docs/user/pads/editing.md#build-the-layout).
* Remove unintended right and bottom margins caused by grid spacing on pads
  and in the pad editor grid. Automatic tracks may differ by one pixel.
* Keep standalone center labels vertically centered when oversized text is
  clipped, including scaled text and binding updates.
* Prevent the pad editor canvas from flashing when clearing a button by
  preserving unchanged button previews.
* Keep Option selector color previews within the button editor and align color
  controls when labels wrap.
* Keep long-binding tips from disrupting the button editor layout. Show them in
  the existing validation banner with a link to named bindings.

## [1.46.0] - 2026-11-07

> [!WARNING]
> The shared button/widget layout replaces the previous specialized widget
> layouts. Existing pads may look different on the device after updating;
> legacy layout settings are not migrated. Review your pads on the device and
> adjust label/icon placement, widget position, and group sizing as needed.
> Buttons without a saved icon position or default now place icons to the left
> of labels instead of above them.

### Added

* Add up to four external HTTP or HTTPS JSON data sources for display bindings,
  such as weather data. Configure refresh intervals in **Connectivity > External
  Data**, select JSON fields with `[ext:source;path]`, and use the binding
  builder to preview cached values and source statistics. Failed refreshes
  retain the last value. Saved URLs are visible in the portal and configuration
  API. See [external JSON data](docs/user/pads/data-sources.md#read-external-json).
  MCP assistants can configure sources and inspect cached fields; source writes
  need control permission and inspection needs pad-authoring permission.
  Prefer keyless URLs.
* Add a Face widget with Robot Eyes and Doodle Buddy styles, eight emotions,
  irregular blinking, wandering gaze, and smooth emotion transitions. Its
  artwork follows the button text color, including live bindings. Use bindings
  to make the face react to your data, and choose Still liveliness to disable
  idle motion while keeping emotion changes. Interactive e-paper supports motion
  at its configured polling and presentation cadence.
  See [Face widget](docs/user/widgets/README.md#face).
* Add an Option selector widget with up to five labeled or icon choices.
  Run shared actions with the selected value, and choose no selection, a
  temporary local selection, or a selection reported by a binding. Changing
  options requires pointer input.
  See [Option selector](docs/user/widgets/option-selector.md).
* Add opt-in Sparkline area fills with shared 0-100% opacity, per-series
  bound colors, and preserved history gaps. Add circular icon badges with
  bindable or automatically blended backgrounds and adjustable padding that
  follow shared icon layouts. Fill and badges default to off. Material icon
  colors can follow text or use a separate color or binding; automatic badges
  blend the resolved icon color with the button background.
  Settings round-trip through pad editing and import/export.
  See [Sparkline](docs/user/widgets/sparkline.md) and
  [icon badges](docs/user/pads/appearance.md#add-an-icon-badge).
* Add a **Show a value with icon and history** Button Builder template with a
  suggested icon and a shared initial accent color for the icon and history
  line. See [create a button from a source](docs/user/pads/editing.md#create-a-button-from-a-source).

### Changed

* Replace widget-specific layouts with a shared group of up to three labels
  and an icon, positioned above, below, left, or right of the widget.
  Configure icon placement independently, and choose Auto sizing or a fixed
  group percentage. Unconfigured labels and icons consume no space;
  widget-owned data captions and interactions remain available.
  Default widgets to the right of the group and Slider length to 100%.
  Rocker and Numeric Rocker instead center the group between their directional
  controls by default; choose **Beside widget** for the split layout. Group
  sizing does not change their tap zones or actions.
  See [button appearance](docs/user/pads/appearance.md#arrange-button-content).
* Reduce icon-preload filesystem work when loading pads at startup.
* Restore large, subdued widget-type icons in the portal pad preview. Keep
  them inside the widget region, scale them down on small buttons, and prevent
  them from intercepting clicks or consuming label/icon layout space. Centered
  rockers show approximate directional markers around the group instead.
* Document the Main and Overlay pattern for conditional icons and expose it to
  MCP assistants.
* Let MCP assistants request focused binding-scheme or widget capabilities
  instead of the full manifest. Clarify that pad validation does not verify
  live binding resolution.
* Edit one expression within a field while preserving surrounding text and
  bindings. Simplify the Expression builder's output and validation messages,
  and allow unsupported values to be replaced explicitly.
  See [Expressions](docs/user/pads/expressions.md).
* Choose a suitable button width for Button Builder templates based on the
  grid and available space, falling back to a smaller width when needed.

### Fixed

* Reduce pad save delays and watchdog risk on icon-heavy pads by preparing icon
  validation incrementally. Unused generated icons are cleaned up at the next
  normal startup.
* Make small buttons selectable in the pad editor and scale resize grips to
  fit selected buttons. Keep the button selected after resizing.
  See [move and resize](docs/user/pads/editing.md#move-and-resize).
* Prevent icons from reloading in the pad editor when moving or resizing
  buttons and widgets.
* Fit horizontal Bar chart captions to their text.
* Allow large MCP tool results without the copied-string size limit that can
  reject capability responses.
* Reduce stack usage while parsing and saving pads to prevent crashes with
  complex configurations.

## [1.45.0] - 2026-11-04

### Added

* Add a touch-only Slider widget with decimal ranges, live numeric sources,
  up to three release actions, a configurable drag-value bubble, and drag
  ownership independent of pad swipe actions.
  See [Slider widget](docs/user/widgets/slider.md).
* Add mouse and generic HID gamepad output over BLE using existing actions and
  widgets. Host and application support varies. Remove the saved device from
  the host and pair again after updating from keyboard-only BLE firmware.
  See [keyboard, mouse, and gamepad output](docs/user/integrations/keyboard-mouse-gamepad.md).
* Add volatile device-global runtime variables through `[var:name]` bindings
  and the **Set variable** action. Use expressions for counters and toggles;
  values survive pad changes and configuration reloads but clear on reboot.
  See [actions](docs/user/pads/actions.md#set-a-runtime-variable) and
  [bindings](docs/user/pads/bindings.md#read-a-runtime-variable).
* Support binding templates in button background image URLs. Changed sources
  load asynchronously, retain the previous image on failure, and discard stale
  downloads. Dynamic URLs do not support authentication.
  See [Button images](docs/user/media/images.md#follow-a-changing-url).
* Add an Expression Builder to the shared Binding tools menu. Insert functions,
  bindings, and colors, validate field limits and widget formatting rules, and
  preview resolved results. See [Expressions](docs/user/pads/expressions.md).
* Add `m5stack-tab5` and `m5stack-tab5-sd` targets, including
  BLE HID, native extensions, speaker audio, conservative charging, and
  INA226 battery voltage and current readings. Battery percentage and charging
  status are not estimated. The SD target uses the new SPI SD storage backend
  and requires a readable card at boot; the other uses internal flash. ST7121
  and ST7123 panels are supported; older ILI9881C/GT911 panels are not.
  Some individual features still require hardware validation.
  See [M5Stack Tab5](src/boards/m5stack-tab5/README.md).
* Add a firmware history report with offline HTML charts, release highlights,
  subsystem comparisons, and CSV/JSON exports. Compare shipped application
  sizes across GitHub releases without rebuilding firmware.
  See [Firmware history report](docs/dev/scripts.md#toolsfirmware_historypy).

### Changed

* Apply portal volume and brightness slider changes immediately without
  persisting them until **Save** is selected. Volume and brightness actions,
  the MCP backlight tool, and MQTT volume commands also change only the current
  level. Use the new **Save volume** and **Save brightness** actions to retain
  the respective level across reboots. See [audio](docs/user/media/audio.md) and
  [display and sleep](docs/user/device/display-and-sleep.md).
* Use bonded Legacy Just Works BLE pairing without a passkey or LE Secure
  Connections. Pair in a trusted environment: a passive observer can capture
  the initial pairing. Security changes may require removing the saved host
  device and pairing again. Require encryption and bonding before HID reports,
  and reject new owners outside the pairing window. See
  [BLE pairing](docs/user/integrations/keyboard-mouse-gamepad.md#pair-ble).
* Coordinate intentional software restarts across portal, configuration, OTA,
  actions, MCP, Wi-Fi recovery, and e-paper controls. Wait for active firmware
  and configuration writes, and let the audio worker shut down output on
  drivers that require it. Restart after a one-second audio shutdown timeout
  or failure; unexpected resets cannot guarantee cleanup. Abort interrupted
  firmware uploads before releasing update ownership.
* Make toggle switch sizing independent of label length. **Switch width (%)**
  now measures button content width, defaults to 50%, and remains height-capped.
  Shared rows keep the switch right-aligned and truncate long center labels;
  switches without a center label or left icon are centered at full available
  width. Existing saved percentages use the new sizing rule.
  See [Toggle switch](docs/user/widgets/README.md#toggle-switch).
* Use native LVGL buttons for actionable ordinary buttons, gauges, sparklines,
  bar charts, and camera previews on displays with animations enabled. Start
  visual feedback on press with a short transition and background-aware contrast,
  while preserving configured appearance, tap actions, and long-press actions.
* Align rocker, numeric-rocker, held gamepad-button, and list-row feedback with
  short fades while retaining their existing interaction targets and triggers.
  Keep specialized widget controls and no-animation display behavior, and
  anchor rocker feedback to the original button rectangle.
  See [Press feedback](docs/user/pads/appearance.md#press-feedback).

### Fixed

* Wait for buffered audio to drain before changing alert volume overrides or
  restoring device volume, keeping each alert's final samples at its own volume.
* Avoid Pillow deprecation warnings during PNG asset generation while retaining
  compatibility with older Pillow releases.
* Initialize background image fetching before showing the first pad so camera
  images can register at startup. Warn when a button cannot register an image.
* Hide the incorrect "Keyboard unavailable on this board" warning for Send keys
  actions on boards that support BLE or USB HID keyboards.
* Show buttons created with the Button Builder immediately in the pad preview.
* Clear previous action settings when editing another button so new sliders and
  other buttons do not inherit Home Assistant service fields or other action
  values. Preserve each button's drafts when switching action types or returning
  to that button.
* Pause remote image downloads across the initial Home Assistant history batch
  to reduce overlapping network-buffer pressure. Resume images when the batch
  completes or must defer, without holding them through retry backoff.
* Reduce boot time by sharing icon cleanup directory scans across all pads and
  loading saved button defaults before caching pads. Skip unused pads during
  cache rebuilds instead of reporting misleading allocation failures.
* Update the boot splash as soon as Wi-Fi connects, showing the IP address on a
  separate line during device preparation, icon loading, and MQTT connection.
  Show offline status when disconnected and remove the final 500 ms pause.
* Let idle tasks run during Home Assistant history processing by briefly blocking
  the worker at processing checkpoints instead of only yielding, reducing the
  risk of task watchdog resets during large history downloads.
* Prevent intermittent crashes during Home Assistant history cleanup by keeping
  network clients alive until their HTTP client is destroyed.
* Play the configured tap sound when a toggle switch accepts a tap. Keep ignored
  taps silent and suppress duplicate feedback when the selected actions play audio.

## [1.44.0] - 2026-10-24

### Added

* Add Main and Overlay button layers to pads for conditional warnings and
  controls above the main layout. Overlay buttons can share Main positions;
  hidden Overlay buttons leave Main buttons usable, while visible enabled or
  disabled Overlay buttons block input beneath them. Use state bindings to
  show, disable, or hide buttons. Edit each layer independently in the Pad
  Editor while sharing pad settings, grid dimensions, and one combined button
  limit. See [Edit Main and Overlay buttons](docs/user/pads/editing.md#edit-main-and-overlay-buttons).
* Add a Toggle switch widget with local state or an authoritative state binding,
  including Home Assistant states and expression-derived categories. Reuse the
  button's two action lists for turn-on and turn-off commands. Local state resets
  off when leaving the pad; bound switches wait for reported confirmation,
  suppress repeated taps while pending, and block input when unavailable.
  Configure read-only mode, track/knob colors, switch size, and icon position,
  with automatic placement around existing labels and binding-aware styling.
  A **Show a toggle switch** Button Builder template creates controllable Home
  Assistant lights and switches with entity-state bindings and separate
  turn-on and turn-off actions.
  See [Toggle switch](docs/user/widgets/README.md#toggle-switch).
* Add a searchable foreground-icon picker for Material Symbols, Noto emoji,
  and local PNG, JPEG, or WebP images. Filter by source and category, with
  catalog artwork shown on the button's background in a fixed-size dialog.
  Upload, drop, or paste a local image and downscale it to 128, 256 (default),
  512, or 720 pixels on its longest side, preserving aspect ratio without
  upscaling. Preview the resulting dimensions and file size before applying.
  Retain selected source artwork on the device for offline resizing and copying,
  with streamed binary PNG uploads for local sources, source-aware recipes,
  and pad import/export. Reuse matching generated PNGs and recover unused
  artwork at startup and after saving while preserving shared and template
  references; skip cleanup when saved configurations cannot be read safely.
  Material Symbols follow the button's foreground color; emoji and local
  images retain their original colors. This replaces the previous built-in
  foreground-icon format: reselect icons in older pads and recipes because
  no automatic migration is provided.
  See [Add labels and icons](docs/user/pads/appearance.md#add-labels-and-icons).
* Add custom row heights and column widths in the Pad Editor's Layout tab.
  Set individual sizes in device pixels while Auto rows and columns share the
  remaining space equally, without changing button positions or spans. Preview
  valid edits live, with save-time validation and scaled resize handles.
  See [Customize row and column sizes](docs/user/pads/editing.md#customize-row-and-column-sizes).
* Add `abs`, `min`, `max`, `clamp`, `round`, `floor`, and `ceil` to expression
  bindings. Document the functions in the portal Binding Reference and MCP
  pad-authoring capabilities.
* Add a reusable portal operation dialog for pad saving, with current-stage
  progress and image-upload counts. Block editing and navigation until saving
  and editor refresh finish, and keep errors visible until dismissed.
  See [Keep track of edits](docs/user/pads/editing.md#keep-track-of-edits).

### Changed

* Simplify Pad Editor layout previews with button styling, configured labels,
  and large subdued widget symbols. Abbreviate raw bindings with full text
  available on hover, without substituting sample or live values. Show an
  editor-only dotted boundary when a button blends into the pad background.
  Distinguish selection from button borders with an external contrasting frame
  and four persistent resize grips, using dark grips on very light backgrounds
  and white grips otherwise. Click the empty canvas to deselect without
  discarding edits. These guides do not affect saved button styles.
  See [Build the layout](docs/user/pads/editing.md#build-the-layout).
* Reduce Pad Editor work while typing by updating only affected button previews
  and retaining unchanged icon artwork. Reuse image-list requests, resolve
  bindings only when their inputs change, and ignore stale inspector responses
  after switching buttons.
* Remove the fixed file limit on pad deletion.
* Upgrade LVGL from 9.5.0 to 9.6.0 while keeping LVGL PPA acceleration
  disabled. Migrate affected flag setters and the FreeType glyph-entry pointer.
  The Tiny TTF allocation-failure check still exposes unsafe backend OOM
  handling: its known cache-creation crash now produces a warning and a CTest
  skip rather than failing CI. Unexpected failures remain fatal; graceful
  backend OOM recovery is not guaranteed.
  See [Accepted backend OOM limitation](docs/dev/display-touch-architecture.md#accepted-backend-oom-limitation).

### Fixed

* Hold the portal's two concurrent fetch slots until response bodies finish
  downloading, rather than releasing them when headers arrive. Preserve readable
  responses and release slots on download failures or cancellation. Native
  script, stylesheet, and image requests remain outside this limiter.

## [1.43.0] - 2026-10-22

### Added

* Add shared Binding Builder and Button Builder workflows for Home Assistant,
  MQTT, and on-device bindings, replacing the Home Assistant-only builders.
  Share source selection, formatting, fallback controls, and previews while
  preserving Home Assistant lookup, attributes, history, and light/switch toggles.
  Inspect exact MQTT topics to select a received raw payload, JSON scalar field,
  or custom path, with explicit handling for missing messages, empty payloads,
  zero, and truncated values. Temporary inspection subscriptions are released
  when no longer needed; wildcard discovery and inferred MQTT control commands
  are not supported.
  Search the On-device bindings catalog for the running firmware's registered
  schemes, keys, descriptions, format presets, and declared examples.
  Numeric widgets require explicit capability metadata and suitable samples;
  numeric-looking text does not imply a type or unit.
  Open Binding Builder with a compact wand control beside bindable fields;
  **fx** opens the separate Binding Reference, without builder navigation.
  Color fields expose these controls only inside the color picker.
  Customize beside the sample and exact generated token, with Copy and
  Cancel/Insert controls. Complete catalog values go straight to customization,
  while **Edit value** allows parameter changes. Previews use declared examples
  or the initial Home Assistant/MQTT reading.
  Button scenarios follow source capabilities and available widgets; buttons
  remain ordinary unsaved drafts until **Save Pad**. Manual entry, the binding
  reference, and existing binding syntax remain available.
  See [Build a token from a source](docs/user/pads/bindings.md#build-a-token-from-a-source)
  and [Create a button from a source](docs/user/pads/editing.md#create-a-button-from-a-source).
* Support up to three readings from different sources in one history button,
  including live MQTT and on-device values. Automatic shared scales require
  matching known source units; entered unit text does not convert readings.
  Local labels and live history also work on display firmware without
  Home Assistant or MQTT. Single-value buttons use a compact title, current
  value, and taller trend preview; additional values use a comparison layout.
  See [Create a button from a source](docs/user/pads/editing.md#create-a-button-from-a-source).
* Extend lossless presented-frame PNG screenshots to the Inkplate 6FLICK and
  IT8951 e-paper drivers. Captures preserve the completed B/W or grayscale
  presentation and orientation, use a single in-flight slot, and return a
  retryable error when available heap is below the capture reserve.

### Changed

* Extend Sparkline history ranges to 30 days and prefer raw Home Assistant
  recorded entity states, using Recorder `mean` statistics only for an older
  uncovered prefix. A shared raw history limit in Sampling controls the split:
  zero requests raw data for the full window; positive limits reserve raw data
  for the recent suffix. Incomplete raw responses discard partial samples
  before a full-window statistics fallback.
  Raw-history gaps and missing statistics periods remain visible; overlapping
  initial statistics periods are included. Transient source failures retry
  without finalizing partial history or overwriting locally collected samples.
  Widgets reconnect when streams register after the screen is built, without
  needing to save the pad again.
  The per-line statistic selector is removed; saved configurations containing
  that selector may need to be re-created.

### Fixed

* Accept signed Extension packages regardless of their local filename. Stage
  identity and version from the verified descriptor, retain ABI and target
  compatibility checks, and return actionable upload errors.
* Increase the Home Assistant service action's portal input limit from 19 to
  63 characters to match existing firmware support, allowing longer service
  names such as `media_previous_track` without increasing fixed RAM usage.

## [1.42.0] - 2026-10-20

### Added

* Add live Home Assistant entity bindings through
  `[ha:entity_id;path;format]`, reusing the existing server URL and long-lived
  access token without requiring MQTT. Read states and attributes in labels,
  widgets, and expressions, with automatic subscriptions and portal connection
  diagnostics. Available on builds with `HAS_HA_LIVE`; use HTTP/WebSocket on a
  trusted local network. Existing MQTT integration remains unchanged.
  See the [Home Assistant guide](docs/user/integrations/home-assistant.md).
* Add a Home Assistant Button Builder for empty pad positions. Select an empty
  position, then choose **HA Build a button with Home Assistant ...** at the top
  right of the canvas to generate value labels, bar charts, single-ring gauges,
  history sparklines, or light/switch toggle buttons with state-dependent icons.
  History charts combine up to three readings with per-value decimal places,
  units, and colors, shared or independent scales, and recorded mean statistics
  where supported, otherwise collecting live values while the device runs.
  Bar charts and gauges suggest editable ranges. Previews never control
  entities and use illustrative history trends.
  Generated buttons remain ordinary, editable drafts until **Save Pad**;
  existing and inherited buttons are unchanged.
  See [Create a button from Home Assistant](docs/user/pads/editing.md#create-a-button-from-home-assistant).
* Add a Home Assistant binding builder in the Binding Reference & Builders
  dialog, with server-side entity autocomplete, attribute suggestions, decimal
  and unit formatting, sample values, and Copy/Insert controls. Numeric states
  initially suggest Number formatting with one decimal place and the entity's
  unit; suggestions remain optional and preserve user edits and refresh choices.
  Open the reference with compact fx controls or jump directly to the builder
  with adjacent HA shortcuts, including in Pad Binding fields. Color-binding
  shortcuts stay inside the shared color dialog rather than beside swatches.
  Group shortcuts and resolved previews within their fields, with keyboard
  refresh and full-value inspection for truncated results.
  HA shortcuts appear once the integration is configured on supported devices.
  Autocomplete requires an HA administrator token; manual entry and normal live
  bindings do not. Exclude the builder's assets from firmware without HA support
  and the binding dialog's assets from firmware without a display.
* Add an Ask for confirmation action that pauses its sequence without blocking
  a task. Approval resumes the remaining actions once; cancellation, timeout,
  replacement, screen transitions, or OTA activity discards them. Choose a
  timeout of 1-300 seconds or No timeout. Physical navigation first selects an
  option without activating it; touch activates either button directly.
  Invalid or oversized dialog bindings stop the sequence instead of showing
  truncated text.
* Add Pads > Dialog appearance with one notification template and one
  confirmation template. Configure fonts, colors, patterned backgrounds,
  opacity, layout, and confirmation buttons, with approximate previews and
  Test now controls for unsaved appearance. Uploaded TTF fonts accept
  whole-pixel sizes from 8 to 96.
* Add configurable normal-boot Wi-Fi failure behavior, a shareable setup AP
  password, live Continue offline, and a Device command to restart into the
  setup AP. Show active AP credentials on setup screens and support
  two-power-on recovery within the startup window.
* Add configurable font size and text/background colors for the boot, Wi-Fi
  setup, and info screens, plus optional PNG/JPEG logo uploads on eligible
  display builds. Configure them under Display > System Screens and select
  Save Appearance; changes take effect on the next boot.
* Add the Waveshare 7.8-inch Interactive E-Paper board with an externally powered
  IT8951 e-paper HAT, FeatherS3[D] reference wiring, grayscale and black/white
  rendering, partial updates, a physical button, and three native Extension slots.
  Use the `waveshare-7.8-interactive` target in build commands and installer links.
* Configure panel VCOM in Interactive E-Paper's advanced settings using
  negative volts, with changes applied after restart by supporting drivers.
  Both interactive IT8951 profiles use the saved value; other drivers can
  ignore it. Use board default saves a zero selection that follows the
  current firmware's panel default, including after changing profiles,
  while explicit voltage overrides remain saved. Calibration EEPROM is unchanged.
* Add opt-in display profiling through `HAS_DISPLAY_DIAGNOSTICS`, disabled by
  default on every board. Developer builds expose retained navigation/render
  samples, LVGL phases, glyph-cache activity, and IT8951 presentation timings;
  production builds compile out this extra collection and state.

### Changed

* Breaking change: replace button-level `confirm`/`confirm_text` settings with the
  confirmation action. Notification actions now contain only `message` and
  `duration_ms`; remove their old `notify_*` content and styling fields.
  Confirmation actions contain `message`, `timeout_ms`, `approve_text`, and
  `cancel_text`. There is no migration or compatibility layer; reconfigure
  existing buttons and notification actions using the new fields.
* Make notifications modal to pad input, with durations up to 300 seconds or
  Until dismissed. The newest successfully displayed dialog replaces either
  dialog type; failed replacement preserves the existing dialog. Appearance
  changes apply to the next dialog, not one already open.
* Replace info-screen diagnostics with the friendly device name, connected
  Wi-Fi network, and configuration URLs for the IP address and registered mDNS
  hostname. Reuse the boot/setup appearance and logo, wrap instructions, and
  hide unavailable URLs while disconnected, waiting for an IP address, or
  restarting mDNS.
* Rename Actions > Boot Screen & Actions to Boot Actions and move appearance
  controls to Display > System Screens. Save Boot Actions and Save Appearance
  operate independently; existing stored settings and API names are unchanged.
* Keep the shared color picker open when selecting palette or recently used
  colors. Require **Apply** to commit the selection, matching custom colors
  and patterned fills. Closing without applying leaves the original color
  unchanged.
* Use flat Bar Chart fill edges when Track Outline Width is greater than zero,
  while preserving rounded track corners and rounded fills without an outline.
  Apply the same behavior to horizontal, zero-centered, and paired bars without
  adding another setting.
* Replace the large user manuals with [focused, task-oriented user guides](docs/user/README.md)
  for setup, device settings, pads, widgets, integrations, and specialized
  workflows. Each topic introduces its purpose before configuration steps.
  Move board-specific connections, pinouts, safety, and recovery notes into
  board READMEs, linked from the [hardware index](docs/user/hardware.md).
  Retire the old manual paths; use the new guide instead of old bookmarks.
* Speed up IT8951 framebuffer conversion with exact RGB565 lookup tables and
  packed-row writes. Increase the Waveshare 7.8-inch profile's LVGL draw buffer
  from 4 to 32 lines to reduce flush overhead.
* Avoid sparkline redraws when generated points, colors, reference lines, and
  marker labels are unchanged, including duplicate label refreshes in one poll.
* Reduce per-action memory use from 412 to 272 bytes; the three-action-per-gesture
  limit is unchanged.
* Add scoped agent guidance for maintaining short, authoritative documentation
  topics and reconciling narrative docs against the completed change set before
  committing or handing work off as ready to commit.

### Fixed

* Fix the M5Stack StopWatch display occasionally staying blank and off-white
  after a software reboot by allowing the panel reset to settle. Startup takes
  150 ms longer.
* Show server validation messages when saving a pad fails, rather than a generic
  error, while preserving the draft for correction.
* Keep sparkline current-value labels within the chart when series end near
  opposite edges, and align their dots with line endpoints on the first frame,
  including the initial e-paper refresh.
* Clarify the Background image refresh interval note: `0` loads snapshots once
  without automatic refresh, but plays MJPEG streams continuously. Positive
  intervals control snapshot refreshes and throttle MJPEG frame reads.
* Prevent idle browser connections from stalling the local portal development
  server.

## [1.41.0] - 2026-10-15

### Added

* Style button backgrounds, bar chart series, and bar tracks with diagonal,
  reverse diagonal, crosshatch, dots, or checkerboard patterns on LCD and
  interactive e-paper displays. Patterns have separate bindable colors and
  shared static spacing/stroke controls, preserving the base color. None is
  the default. Edit fills through Base Color and Pattern sections with one
  shared Apply operation, threshold generators, and combined color badge
  previews. Pattern controls open when an applicable pattern is active and
  preserve manual toggles during routine edits. Gauge patterned fills are not
  supported; images and their letterbox bands still cover patterns. Complete
  widget styling is previewed on the device, not in the editor grid.
* Add whole-track outlines to bar charts and gauges with a static width and
  bindable color. Outlines default to off. Bar tracks also have a static
  corner radius, defaulting to 4 pixels, that shapes tracks and fills even
  without an outline; dual-bar baseline joins remain square. Bar and gauge
  track settings are grouped in Content.

### Changed

* Reorganize the button Appearance tab with Background/Text, Button Shadow,
  UI Offset, and bindable Button State first, followed by Borders & Geometry
  and Patterns. Refine pad-editor labels, binding-reference controls, reset
  icons, and paired-field alignment, with clearer collapsible surfaces in
  light mode. Group local and remote background-image controls without
  changing capability gates.
* Increase the shared tap and long-press audio feedback limit from 250 ms to
  1 second, including silence gaps, so longer multi-beep patterns play in full
  within that limit.
* Refactor widget development around widget-owned editors and one shared
  manifest for firmware and portal packaging. Shared editor code handles
  reusable field, action, validation, and draft mechanics, while specialized
  behavior stays with each widget. This enables cleaner widget additions
  without widget-specific changes to generic editor orchestration.
* Keep web portal navigation categories collapsed on initial load unless
  opening a direct section link, and allow only one category open at a time.

### Fixed

* Eliminate idle speaker hiss by keeping the output amplifier muted after boot
  and between playback sessions by default. Allow 120 ms for output settling before the
  first sound after idle so short tap beeps remain audible. Keep the amplifier
  enabled through tone-pattern pauses and a brief playback drain/grace period.
  Add a separate Amplifier settings section in Audio > Volume on supported
  boards to toggle idle muting and configure the wake delay (0-1000 ms, default
  120 ms). Settings persist and apply without reboot. Disabling idle muting
  keeps the amplifier enabled for faster feedback, but idle hiss may return.
* Fix native Extension canvas text corruption when Device Typography uses an
  uploaded TTF. Respect glyph formats, stride, baseline placement, and explicit
  uploaded font names, with Montserrat fallback. Word Clock now inherits the
  device font when no font family is configured.
* Show pad-editor validation failures in one dismissible inspector overlay
  without shifting settings or duplicating the bottom notification. Invalid
  numeric, binding, and action fields share error highlighting; dismissal
  retains pending errors and Save reopens the message. Device and network
  save failures still use notifications.
* Avoid ESP32-P4 rendering stalls by using LVGL software drawing instead of
  PPA drawing, which can encounter buffer-size alignment errors. Keep LVGL at
  9.5.0 for compatibility with the stable Arduino-ESP32 SDK. Display-driver
  PPA rotation remains enabled.

## [1.40.0] - 2026-10-12

### Added

* Customize pad button labels and widget text with uploaded TrueType fonts on
  supported display boards with storage and PSRAM. Manage trusted, static
  `.ttf` files through **Pads > Fonts** or the authenticated font API, then use
  styles such as `font:my-font;font_size:40`. Adjust line spacing and baseline
  without changing glyph size using `font_metrics:bounds` or a multiplier such
  as `font_metrics:1.5`. Missing or unloadable fonts fall back to bitmap text;
  native extension canvas text remains bitmap-only. Fonts are validated before
  rendering, including checks for cyclic or excessively nested composites.
  Loading a font leaves unrelated font-store operations available; deleting
  that font during loading returns a retryable conflict. Instances are cached
  per pad and released when it rebuilds or is destroyed. Very large sizes or
  many simultaneous instances can exhaust memory; stock LVGL/STB rendering
  can hang or reboot on allocation failure. See the
  [font memory limitations](docs/dev/display-touch-architecture.md#accepted-backend-oom-limitation).
  `HAS_TTF_FONTS` can disable uploaded fonts for bitmap-only builds.
* Set a device-wide font and base text size in **Button Defaults** to give
  labels, widget annotations, dialogs, notifications, and system text a
  consistent appearance. Changes apply after reboot, with pending status in
  the portal, and are also available through the defaults API and MCP component
  configuration. Font family and size inherit independently; explicit sizes
  remain absolute, and icons and geometry do not scale. `font:@builtin` selects
  Montserrat, bitmap fallback uses the nearest compiled size, and missing font
  selections remain saved.
* Use the CrowPanel 4.2 as an interactive e-paper Macropad with a B/W SSD1683
  display and six configurable hardware contacts. Default bindings provide
  button and rocker focus, Tap/Tap & Hold, confirmation, and full refresh.
  Pads open without a selection; Previous/Next selects the last/first
  actionable target, and custom pads provide screen selection. The
  `crowpanel-4.2-interactive` profile follows Elecrow's reference wiring and
  refresh sequence, with 8 MB flash, OPI PSRAM, OTA, and LittleFS. SPI-SD and
  electrical Reset are not software inputs/features.
* Use the M5Stack StopWatch as a touch-screen Macropad with a round AMOLED
  display, two programmable buttons, and battery telemetry. The
  `m5stack-stopwatch` profile includes the full 466 x 466 canvas, internal
  storage, Wi-Fi/portal, OTA, Home Assistant history, and remote image fetching;
  the local image library is disabled. Board-local hardware modules configure
  the CO5300 display, CST820B touch, and expander-controlled power/reset.
  Presentation rules keep splash, info, and notification text within the
  display. USB logging skips blocked writes to keep the device responsive
  without a serial reader, and coordinated brightness fades and panel
  sleep/wake restore the retained image. Touch, partial updates, USB reconnect,
  repeated touch-wake, MP3 playback, and volume checks passed on hardware.
  ES8311 speaker support remains enabled for validation but unadvertised in
  installer capabilities. All rotations, cold USB/battery boot, broader
  sleep/wake acceptance, and worst-case memory/load checks remain pending;
  deferred peripherals are not advertised.
* Control M5Stack StopWatch vibration, status LED, power, and charging from
  button actions in the **M5Stack StopWatch** category. **Vibrate** accepts
  nonblocking vibrate/pause patterns such as `20,100,20` (default `200`; `0`
  stops it; up to 15 steps, odd count, positive whole milliseconds, at most
  5 seconds including pauses). **Status LED** changes last until reboot.
  **Shutdown** stops audio and vibration before PMIC power-off, excludes OTA,
  and does not resume later actions. **Set charging mode** selects off,
  nominal 185 mA, or nominal 425 mA; runtime changes reset on reboot.
  `STOPWATCH_CHARGING_MODE` sets the boot policy (0 off, 1 low/default, 2 high).
  Charging is disabled before current changes, and failed I2C operations do
  not trigger a later enable. These actions and hardware loops are excluded
  from other boards and need no board-specific portal assets.
* Choose crisp black-and-white output or dithered shading for interactive
  e-paper in **E-paper Presentation**. CrowPanel, Inkplate, and reTerminal
  default to a luminance threshold of 128; controls offer a threshold from
  1 to 255, 4x4 Bayer dithering, and fixed 64x64 blue-noise dithering. Changes
  apply after restart. Conversion is screen-anchored and needs no extra
  framebuffers; grayscale, E-Paper Frame images, monochrome uploaded-font
  rendering, and refresh waveforms are unaffected. B/W-only panels disable
  grayscale in the portal and reject it in API writes, advertised through
  `epaper_supported_render_modes`. Settings and assets are excluded from
  builds without `HAS_LVGL_EPAPER`.
* Read sharper uploaded-font text on eligible B/W interactive e-paper builds
  with automatic font hinting. The default-enabled `HAS_FREETYPE_FONTS` uses
  bundled minimal FreeType 2.13.2 with license notices and checked heap
  workspaces, preserving the 16 KB rendering stack and recovering glyph
  rendering after allocation failures without invalidating pinned bitmaps.
  Grayscale retains STB; disabling the flag restores STB for both modes.
  Disabled display, TTF, or FreeType features exclude unused dependencies and
  cache state. Hardware rendering/navigation and focused recovery, OTA, and
  feature-isolation checks passed.
* Start with appearance defaults suited to your display. Interactive e-paper
  boards use high-contrast colors, a light theme, square bordered buttons,
  and no pixel shifting; LCD boards retain their existing defaults. Boards can
  override pad/button appearance, shared widget palettes, shadows, spacing,
  insets, and pixel shifting. The portal inherits firmware defaults without
  saving them as device overrides; explicit device, pad, and button settings
  and device-class widget palettes remain unchanged.
* Navigate buttons and rockers with **Previous**, **Next**, **Tap**, and
  **Tap & Hold** actions on every display board, without requiring e-paper or
  hardware inputs. CrowPanel ships with preassigned bindings; other boards'
  defaults remain unchanged. Bindings use generic board-default action JSON
  without a navigation-specific feature flag.
* Show local sensor readings in pads without an MQTT broker using
  `[sensor:key;format|fallback]` bindings, with board-aware field metadata,
  numeric formatting, and expression support. API, MQTT, and bindings share
  cached readings and retain last-good values after failures. Sensor adapters
  declare a sampling callback, field catalog, and optional interval (two
  seconds by default); event sensors refresh on changes, and MQTT/BLE
  duty-cycle wakes sample once before publishing.
* Adjust the Mousepad **Back** button size in the pad editor to suit your
  layout. `widget_mousepad_back_size` accepts 1-512 device pixels (default 44);
  the button and touch target shrink to fit the widget, and the arrow scales
  around its center. Visibility remains opt-in, and navigation does not send
  mouse movement or clicks. Addresses
  [#119](https://github.com/jantielens/esp32-macropad/issues/119).
* Install fonts required by recipes automatically from direct HTTPS links to
  static TTF files before saving the pad, reusing installed font names. Recipes
  requiring fonts are unavailable on devices without TTF support. The Alarm
  Clock sample uses downloadable DSEG7 Classic text, and the recipe **Target
  Pad** list shows available pad names alongside their numbers.
* Capture the image actually displayed on CrowPanel as a PNG through
  `GET /api/screenshot?format=png`. Screenshots use the last completed physical
  presentation, not pending drawing-buffer changes. The default screenshot
  format is unchanged; requests return 503 before a frame is available.
* Inspect task stack headroom on demand through authenticated health reports
  using `?task=<name>` for `audio`, `async_tcp`, `img_local`, `img_fetch`,
  `ha_stats`, `LVGL`, and `loopTask`. Arbitrary task lookup is not supported;
  the older AsyncTCP query remains available. Sampling leaves audio
  capabilities and stack sizes unchanged, uses the shutdown-aware display-job
  bridge for LVGL, and waits for local image worker creation.

### Changed

* Alarms take priority over ordinary alerts and Music, while tap and
  confirmation sounds play over any source without cancelling or ducking it.
  Priority applies consistently to tones and MP3. Scheduled alarms retain
  ownership through one-shot silence until dismissal, snooze, or timeout;
  failed MP3 alarms attempt bounded tone fallback. No-audio, beep-only, and MP3
  capability boundaries remain intact.
* Music resumes from the beginning of its remembered track after an
  interruption only if it is still meant to be playing. **Play/Pause** controls
  that intent; **Next/Previous** during interruption changes selection without
  forcing playback. Missing tracks fail rather than substituting another song,
  and Music bindings expose `interrupted`.
* Stop alerts, stop Music, or stop all audio independently. **Stop alerts**
  (`sound_alert_kind: "stop"`) preserves Music intent and scheduled ringing
  ownership; **Stop all audio** (`sound_alert_kind: "stop_all"`) also clears
  Music intent and feedback. Firmware updates stop all playback without
  automatic Music restart. Master volume changes made during an alert survive
  its volume override.
* Existing pads using decorative bitmap fonts must switch to uploaded TTF
  fonts. Bebas, Doto, DSEG, the 48 px Montserrat bitmap, former decorative
  family aliases, and numeric `font` size shorthand are removed. Montserrat
  bitmap sizes 12, 14, 18, 24, 32, and 36 px remain; use `font_size` for sizes.
  The Label Style Reference shares the Binding reference dialog's theme and
  styling.
* More internal RAM remains available for active features on supported boards.
  The local image worker uses an 8 KB stack instead of 12 KB, with image buffers
  still in PSRAM. ESP32/S3 audio workers default to 8 KB for tone-only builds
  or MP3 with PSRAM decoder scratch, retaining 24 KB for on-stack scratch and
  other chip families. AsyncTCP defaults to 8 KB on classic ESP32 and ESP32-S3,
  including separately compiled libraries; explicit board overrides remain
  respected. Persistent alarm/session actions, timer state, MQTT binding
  scratch, button defaults, the pad-list cache, and confirmation actions prefer
  PSRAM with internal-RAM fallback. Allocation failures leave affected features
  unavailable or use immutable default styling; DMA buffers and the action ABI
  are unchanged. On StopWatch, static internal RAM is 74,808 bytes, audio and
  AsyncTCP stacks are 8 KB each, and HA statistics and remote image stacks
  remain 16 KB. Consolidated, feature-gated CORS preflight handling preserves
  existing responses and reduces portal startup heap use to 30,740 bytes.
  Automatic portal startup stack scans are removed; authenticated
  `/api/health?async_tcp_stack=1` reports lifetime minimum free stack on demand.
* Smaller firmware leaves more room for features and OTA updates. URL routing
  uses validated path segments instead of general-purpose regex, unused portal
  assets are excluded, and JavaScript is minified with pinned Terser while
  preserving HTML callback names. The filesystem-less C3 OTA target excludes
  LittleFS; factory reset clears NVS without formatting a nonexistent
  partition, while filesystem-backed boards retain their reset behavior.
* Audio drivers report availability, mute, volume, and teardown results
  explicitly and share startup allocation and failure cleanup. Codec
  programming, silence priming, and clock settling stay inside the ES8311 or
  PCM510xA driver; board-owned power/mute controls remain separate from codec
  logic.
* Coding-agent test guidance prioritizes existing checks and meaningful
  regression coverage. New test files and harnesses need justification;
  implementation-detail assertions are discouraged. KISS reviews follow the
  same policy and distinguish focused local verification from the full CI suite.

### Fixed

* An active MQTT siren keeps sounding until its original deadline when a
  replacement is rejected for an invalid tone or full audio queue. Replacement
  ownership is published only after successful admission, synchronized with
  audio-worker guard checks.

## [1.39.0] - 2026-10-09

### Added

* Searchable Binding reference in the pad editor, built from the firmware's
  binding registry so it lists only bindings available on the device. Each scheme
  documents its parameters, keys, and examples; the Format strings guide lists
  common number, clock, and duration formats, and `expr` lists its operators and
  `threshold()`. Copy and Insert actions put tokens into the field the help was
  opened from. `GET /api/bindings?docs=1` and the MCP manifest serve the same docs.
* Firmware footprint view in the installer, with per-board links beside Enabled
  features and downloadable release reports. Reports show full-flash partition
  layout, app-slot usage and projected headroom, subsystem attribution, static
  variable RAM, and searchable owning flags. BLE HID, USB HID, shared HID, and
  the Bluetooth stack have separate rows. Reports use existing linker maps
  without additional builds; PR, manual, and release builds produce per-board
  JSON and job summaries, plus a combined report ZIP and JSON listing missing
  boards. Attribution is not guaranteed savings from disabling a feature; flash
  capacity and artifact limitations are explicit. Older releases retain the
  installer without report links.

### Changed

* Color picker popover: the color-or-expression box now has an **fx** binding-help
  badge, a live preview swatch, and inline validation of colors and bindings;
  **Apply** stays disabled until the value is valid, and `#RGB` expands to
  `#RRGGBB`. A **+** swatch opens the browser color picker. "Recently Used" is now
  "Used in your pads" and includes bindings. The threshold helper reloads an
  existing `threshold()` expression, supports adding and removing stops, shows
  visible default breakpoints, and flags missing or descending thresholds instead
  of guessing. Swatches and the close control are keyboard-accessible buttons, and
  Escape closes the popover regardless of focus.
* Rocker and Numeric Rocker indicator colors use the shared picker in literal-only
  mode, hiding expression controls and rejecting bindings. Binding-capable widget
  colors have **fx** hints, including compact sparkline line colors. Waveform hints
  identify its 11-character binding limit and creation-time color resolution.
* Disable alarms on JC3248W535, JC3636W518, and JC3636W518 SD to preserve
  internal RAM. USB HID and native extension support remain enabled.
* Disable MCP and MQTT on ESP32-C3 with sensors to reduce OTA firmware size.
  BLE telemetry, sensor support, Wi-Fi configuration, and OTA remain enabled.
* Prefer PSRAM for ordinary allocations larger than 512 bytes on classic ESP32
  and ESP32-S3 boards with PSRAM, including Inkplate builds, to preserve internal
  RAM headroom. Other targets and boards without PSRAM retain the SDK allocation
  policy; DMA-specific allocations and task-stack policy are unchanged.
* Move the MCP manifest's `health_keys` list into the `health` scheme's `key_docs`.
* The `mqtt` binding scheme registers on every MQTT display build, so pads and
  the reference recognize it before a broker is configured; its tokens show
  their fallback until values arrive.
* `[meter:...]` and `[print:...]` bindings accept only a key. The portal
  previously accepted a format parameter that the device rendered as an error.
* Raise the binding scheme limit from 16 to 24 so device classes with several
  schemes cannot exhaust it.
* Require new, renamed, and removed feature flags to have maintained firmware
  footprint classification or a reasoned exclusion, enforced by focused tests
  and documented in the developer and agent checklists.
* Upgrade the ESP32 Arduino core from 3.3.7 to 3.3.12, bundling ESP-Hosted
  2.12.13 on ESP32-P4 boards. The updated transport handles SDIO RX/TX buffer
  allocation failures without the previous assertions and includes recovery
  fixes for dropped RX reads. Native extension builders and package checks use
  the matching 2601 toolchains and support explicit toolchain-directory overrides.

### Fixed

* Fix internal RAM leakage when time bindings use a timezone different from
  the device timezone, including Word Clock and Nixie Clock extensions.
  Reuse bounded timezone storage while preserving timezone overrides,
  device timezone restoration, and extension ticks.
* Image fetching now yields for one scheduler tick when HTTP or HTTPS
  single-byte reads have no data, preventing idle-task starvation and watchdog
  resets while waiting for stalled or incomplete response headers. Existing
  request timeouts are unchanged.
* Reduce editor color swatches to 36 px and align sparkline marker/reference rows,
  gauge color rows, and mobile Button Defaults controls. Sparkline marker and
  reference color fields have explicit Color labels beside their **fx** hints.
* Match waveform, sparkline marker/reference, and bar background color input limits
  to firmware storage so the picker rejects values that would be truncated.
* Firmware color parsing now requires exactly 3 or 6 hex digits. `#RGB` expands
  correctly (previously `#FFF` rendered as blue), and values with extra digits or
  trailing characters are rejected instead of being silently truncated.

## [1.38.0] - 2026-10-08

### Added

* Alarm clock on alarm-enabled display boards, with persistent settings, one stable slot,
  weekly weekday scheduling, configurable snooze and auto-dismiss, and up to
  three synchronous ring and stop actions. Alternating checksummed filesystem
  snapshots preserve settings and handled occurrences. Scheduling requires
  current-boot time synchronization. One device-wide maximum lateness setting
  covers startup recovery and live delays, defaults to six hours, and accepts
  0-10080 whole minutes (zero allows on-time only). Only the latest eligible
  occurrence rings; persisted edit/timezone eligibility fences prevent surprise
  catch-up after configuration changes. Ringing and snooze sessions are not restored.
* Alarm Clock recipe with a digital clock, scheduled-time status, Snooze, and
  confirmed Dismiss alarm controls. It opens the selected pad when ringing and
  installs Alarm 1 disabled, preserving its schedule and durations. Recipe
  confirmations, the reserved `${target_pad}` substitution, alarm/audio capability
  requirements, and recipe-specific post-install instructions and internal links
  support setup. Component configuration runs only after the pad saves successfully;
  partial installation failures are reported without showing completion instructions.
* Alarm Control buttons and MCP commands for Snooze, Cancel, and editing alarm
  time, weekdays, and enabled state. Signed minute adjustments wrap within
  24 hours and support Numeric Rocker steps. The action editor shows only fields
  relevant to the selected command. Read-only bindings expose settings,
  readiness, session state, active ID, next occurrence, schedule and snooze
  countdowns, errors, command completion, and save status.
* Batched persistence for queued alarm-setting changes: settings apply live
  immediately and save after 10 seconds without a substantive change. No-ops do
  not extend the delay. Failed delayed saves retain live settings and retry;
  OTA defers writes. Explicit configuration saves and occurrence records remain
  immediate. Reboot or power loss before verification can lose pending changes.
* One-shot alarms when no weekdays are selected. Save an enabled alarm to
  schedule the next valid local occurrence; its fixed target survives reboot
  and timezone changes. Initial triggering attempts to durably consume the
  occurrence and disables future scheduling, while snooze remains available within the session.
  Missed one-shots disable rather than moving to another day. The Alarm form
  explains once versus weekly settings and displays the saved device-local date.
  Weekly and one-shot alarms ring even when occurrence-record writes fail.
  RAM prevents duplicates during that boot; failed records retry every ten
  seconds and expose storage errors. Reboot before a successful retry can repeat
  the alarm.
* Dedicated Timezone settings with grouped city choices, a non-mutating
  device-time preview, and save without reboot. The device timezone supplies
  alarm scheduling and the default for clock bindings without an explicit
  timezone override.
* Loop Tone and Loop MP3 alarm actions, using the shared audio engine and
  session guards. MP3 repeats after successful playback without a gapless
  guarantee; playback stops on session invalidation, replacement audio, OTA,
  or playback failure. Stop Audio remains available for configured cleanup.

### Changed

* Move specialized action forms, command handling, defaults, validation, and
  payload construction into dedicated portal editor extensions. Keep the shared
  editor focused on catalog-backed fields, extension dispatch, unsupported-action
  preservation, and action-list infrastructure; preserve bindings and existing
  widget helper consumers.
* Portal navigation and all fragment titles use Google-hosted Material icons,
  with clean text-only fallbacks when the font is unavailable. Content sections
  have consistent headings, spacing, 8px corners, and theme-aware backgrounds;
  light-mode sections are subtly tinted while inputs remain white.
* Align standard portal content and controls with the navigation's compact
  typography, tighten section spacing, and consolidate shared CSS rules. Tables
  use section backgrounds, and standard text uses one scale across viewport sizes.
  Pad inspector fields, dropdowns, tabs, helper text, and workspace headings reuse
  the shared scales; remove duplicate input and dropdown focus styling.
  Action slots keep the same tinted surface, accent border, and spacing in Boot
  Actions and other hosts as in the pad/button inspector.
* Simplify Pad Editor navigation: remove the legacy pad dropdown and duplicate
  Pad Settings menu entry, expose button Actions and Appearance controls without
  same-named nested accordions, and remove the repeated Pad Bindings heading.
* Successful screen, back, and pad-cycle actions wake the display and reset
  its sleep timer, preserving the original screen's navigation history when
  leaving an idle screen. Internal navigation remains non-waking by default.
* Load component-specific portal assets on first opening rather than fetching
  every advertised script and stylesheet during portal startup.

### Fixed

* Move ESP32-4848S040 to the existing 4 MiB OTA-slot layout so firmware fits
  without removing features.
* Preserve selected and deferred Screen action targets when refreshing available
  screens, including list-widget synthetic targets.
* Keep Pad Editor list labels in `Pad X: Name` format when selected or not.
  Selection retains the regular font weight so longer labels do not wrap merely
  because the pad is selected; color, background, and border still highlight it.
* Restore JC3248W535's full Screen Saver settings, including the enable
  checkbox and configurable Fade In/Fade Out. Keep its combined display/touch
  controller awake while fading the backlight off, without applying the legacy
  instant-transition policy. Load idle-pad choices reliably on first opening.

## [1.37.0] - 2026-10-06

### Added

* Device Logs viewer on boards with `HAS_REMOTE_LOG` enabled and PSRAM,
  with live logs, startup history,
  copy/download, retained crash summaries, and bounded coredump downloads.
  Diagnostics include the reset reason, SDK version, firmware ELF SHA256,
  decoded exception causes, and SDK-saved registers, with separate copy commands
  for crash and current-boot diagnostics. Access follows configured portal
  authentication and defers during OTA; downloads do not erase crash dumps.
  Capture and JSON storage use bounded PSRAM buffers without internal-heap
  fallback or additional serial-logging waits. Consistent snapshots, incremental
  polling, browser history limits, and retryable initialization and crash-summary
  requests keep memory use and network work bounded. Log counters distinguish
  device capacity, record IDs, browser history, overwritten records, and drops.
  ESP32-S3 atomic counters use internal DRAM; Inkplate IDF 4 builds retain
  compatible firmware identity and register diagnostics.
* Native USB HID keyboard, consumer-control, mouse, and gamepad support on
  JC3248W535. Select USB in the keyboard transport settings and reboot;
  output defaults to Off. Native USB no longer provides a serial log console,
  and serial diagnostics use UART0 at 115200 baud.
* Two-contact AXS15231B touch support on JC3248W535, with independent tracking
  IDs for two-finger Mousepad scrolling, button-zone holds with pointer movement,
  and simultaneous controller widgets. Other AXS15231B boards retain the
  single-contact default.
* Bounded, request-local `Server-Timing` headers across portal information,
  health, configuration, navigation, pad, catalog, fragment, and asset responses.
  DevTools reports preparation phases and handler or response-only totals without
  changing JSON bodies or adding requests; asynchronous delivery is not measured.
* Development-only `POST /api/debug/crash` for abort, failed assertion, and
  invalid-memory-write tests, gated by `DEBUG_CRASH_API_ENABLED`. The flag
  defaults off on every board and requires explicit dev/test opt-in; keep it
  disabled in production firmware.
  No UI is added. Requests follow portal authentication, require explicit
  confirmation, and reject OTA or duplicates.
* Compile-time action and widget identifier capacity guards, with host tests
  for NUL-aware boundaries and stored-name registry lookup. Runtime parsing and
  configured buffer capacities remain unchanged.

### Changed

* Redesigned the Pad Editor with a pad navigation rail, a persistent canvas
  matching the device's screen proportions, and contextual pad and button
  inspectors. Button settings are grouped into Content, Actions, and Appearance
  tabs; pad settings use Layout, Appearance, Bindings, and Actions tabs. Save Pad,
  Show on Device, and More remain in the toolbar. Desktop and tablet inspectors
  provide more editing space; mobile uses a full-screen inspector and an
  accessible Save Pad command. Button edits update one in-memory draft without
  separate Apply or Cancel commands, and switching buttons retains incomplete
  inputs. Save Pad validates and persists the draft; unsaved-change guards
  protect pad switching and portal navigation. Device defaults and confirmed
  device imports continue to save separately. Stable selection outlines,
  consistent Copy/Paste/Clear controls, and unobstructed status notifications
  accompany the redesign.
* Pad Editor widgets use consistent offline Material Symbols markers,
  including Mousepad, Scrollpad, Gamepad Joystick, Gamepad Button, and inherited
  template buttons. Directional symbols follow configured axes; unlabeled
  widgets show a larger symbol and their name when space permits. Template
  buttons remain readable with lighter fading and a dashed outline. The grid
  remains a configuration overview, not a live preview. Widget-owned display
  names, symbols, and axis variants are exposed in `GET /api/info?catalog=1`,
  independent of MCP, instead of a central editor icon mapping.
* JC3248W535, `jc3636w518`, and `jc3636w518-sd` use two 4 MiB OTA firmware
  slots for firmware headroom while retaining native Extensions and 7.625 MiB
  of internal filesystem storage. Back up internal files and
  Extension packages before migrating from the 3 MiB-slot layout: partition
  offsets change and require a full serial flash, storage reinitialization,
  and restoration. Firmware-only OTA cannot migrate the partition table;
  OTA updates remain supported afterward. SD-card contents are unaffected.
  Other boards keep their layouts.
* Remove Mousepad single-touch tap-then-drag to prevent unintended dragging
  when moving after a tap. Preserve pointer movement, tap clicks, double-clicks,
  and two-finger scrolling. Dragging remains available through optional mouse
  button zones on multicontact drivers; single-contact drivers no longer support
  dragging.
* Serial logging defaults to DEBUG with diagnostics enabled for all modules.
  Sensitive action and network payloads are omitted, repeated warnings and
  errors are rate-limited, and retry and failure diagnostics are bounded.
* Portal startup avoids duplicate device-info and health requests. The Pad
  Editor loads pad data and appearance defaults before sound files, building
  blocks, and native extension catalogs. Catalog controls retain saved selections
  while their choices load, and concurrent health consumers share one request.
* Device-info responses reuse immutable RAM-cached pad names instead of reading
  pad files on each request. Saves, renames, imports, and deletes refresh names
  through the existing pad cache lifecycle without a separate invalidation timer.
* Action and widget catalogs serialize through temporary PSRAM-preferred buffers
  and bulk response writes while retaining live availability checks. Server timing
  separates catalog construction from JSON preparation and writing.

### Fixed

* Display Sleep retains touch polling with a task delay capped at 20 ms when
  touch is initialized, preventing quick wake taps from falling between the
  previous 200 ms sleep polls. Serial logs include sleep/wake transition timing
  and touch sampling fault summaries limited to one every five seconds.
* A genuine touch release during wake suppression clears the release guard,
  preserving the first intentional tap afterward. Held or renewed contacts
  and read errors retain click-through protection. Isolated short sampling
  gaps are debug-level; warnings remain for errors and sustained or long stalls.
* Keep the JC3248W535 controller active during display sleep using backlight-only
  blanking, restoring touch wake at the cost of higher sleep power use. Skip panel
  wake commands in backlight-only mode to avoid overlapping active SPI transfers.
* Restore JC3248W535 touch continuity and Mousepad movement across malformed
  AXS15231B reports. Unsupported contact counts during an active touch retain
  contact for recovery within 100 ms; persistent malformed data cancels input
  safely. Malformed idle reports allow input to rearm, while valid zero-contact
  and lift reports release immediately. Failed or incomplete I2C transfers
  retain throttled diagnostics and error handling.
* Suppress repeated idle touch-cancel debug logs during OTA updates while
  preserving input resets, release guards, and one-time active-touch diagnostics.
* Serial logging respects severity filters, serializes concurrent output,
  sanitizes control characters, and marks truncated messages. Memory diagnostics
  report valid samples instead of misleading unavailable values.
* Display-less builds omit display-only fields from the configuration log
  summary, fixing E-Paper Frame compilation.
* Portal component-capacity checks preserve C operators in complex expressions
  and cache compiler results across boards.

## [1.36.0] - 2026-10-04

### Added

* USB gamepad support with two sticks, independent triggers, an eight-direction
  hat, and 16 buttons. New Gamepad Joystick and Gamepad Button widgets and
  Gamepad tap/down/up actions are available in the pad editor and MCP metadata.
  Gamepad Button shows held and release feedback and releases automatically
  when its contact ends. Output uses the USB keyboard transport; XInput is not
  included.
* Mousepad dragging and double-clicks: tap, touch again within 300 ms, and move
  to hold the left mouse button until the finger lifts. A stationary second tap
  double-clicks. Optional left/right mouse-button zones let you hold a button
  while another finger moves or lifts and repositions on multicontact drivers.
  The zones occupy the bottom 20% of the Mousepad and default off.
* Two-finger Mousepad scrolling on multicontact drivers, with dominant-axis
  lock, reverse direction, and optional inertia (default off). Scrolling shares
  pointer sensitivity and the movement threshold, without pointer acceleration,
  and stops when either finger lifts. Single-contact drivers support pointer
  movement, taps, and tap-then-drag; Scrollpad provides one-finger scrolling.
  The new Mousepad settings are exposed in the pad editor and MCP metadata.
* Multicontact GT911 input lets gamepad widgets capture fingers independently
  and supports the new Mousepad gestures, with single-touch fallback on other
  drivers. Captured gestures remain active outside button bounds. Controller
  interaction suppresses ordinary navigation until all fingers lift; cancelled
  input requires a fresh all-released scan before resuming.
* Optional pad-wide swipe suppression on Mousepad, Scrollpad, Gamepad Joystick,
  and Gamepad Button, plus a touch-isolated top-left Back button on Mousepad.
  Both settings default off and are exposed in the pad editor and MCP metadata.
  Back uses navigation history and does nothing when it is empty.
* Native USB keyboard, consumer/media-key, mouse, and gamepad HID on
  `jc3636w518` and `jc3636w518-sd`, with UART0 diagnostic logging at 115200 baud.
  Both boards disable BLE and BLE HID; output defaults to Off until USB is
  selected.
* `[health:usb_status]` reports native USB HID status as `disabled`, `ready`,
  `connected`, `suspended`, or `error`. The binding is available on USB HID
  builds and advertised through the shared portal and MCP binding catalog.

### Changed

* USB HID interface and configuration names use the device friendly name with
  the existing ` USB` suffix instead of TinyUSB labels.
* Native USB HID builds now send diagnostic logs through UART0 at 115200 baud
  instead of USB CDC. On dual-USB-C P4 boards, use native USB/OTG for HID and
  the USB-UART connector for flashing and debugging. Setup guides explain port
  selection and connector power precautions.
* Native USB starts only when the selected keyboard transport is USB. BLE and
  Off no longer start the USB runtime or expose a CDC serial console; UART
  logging remains available.

### Fixed

* Ordinary button taps and touch navigation work with USB HID disconnected or
  disabled, including the first tap after boot. Mouse state resets only on
  disconnect and epoch transitions, and idle input resets no longer require a
  fresh release. Held contacts, suppression, and errors retain fresh-release
  protection.
* AXS15231B preserves stationary holds, polls active contacts, and retries failed
  reports without another interrupt. AXS15231B and CST816S distinguish checked
  I2C failures from releases; persistent errors cancel holds after 100 ms and
  require a fresh released sample before another press.
* CST816S leaves touch unavailable after failed bus initialization or auto-sleep
  configuration, until successful reinitialization.
* XPT2046 preserves buffered contacts and routes invalid samples through touch
  error cancellation. Its SPI library cannot distinguish every bus failure
  from release.

## [1.35.0] - 2026-10-02

### Added

* Native USB keyboard and consumer/media-key support on `jc1060p470c`,
  `jc1060p470c-sd`, `jc4880p433`, `jc4880p433-sd`, and `esp32-p4-lcd4b`,
  selectable as an alternative to BLE through the Keyboard portal. Both
  transports reuse existing Send keys actions and keystroke macro syntax.
  USB CDC diagnostic logging remains available with USB, BLE, or Off selected;
  BLE and Off enumerate CDC only, without a USB keyboard interface.
  The other JC4880 variants and LCD4B Voice retain their existing USB settings.
  Hardware validation so far covers `jc1060p470c-sd` only.
  The Keyboard portal separates the saved preference from the active connection
  and shows pending-reboot status. Configuration and health APIs and MCP
  responses expose transport and status; selection remains portal-only for MCP
  clients. Device names append ` USB` or ` BLE` without changing the saved name
  or stable USB serial identity. USB-only builds omit BLE pairing controls.
  Both transports share one non-blocking macro executor that rejects busy
  requests and cancels on disconnect, USB suspension, failed reports, OTA, or
  the 60-second deadline, without replay or fallback to another host session.
  Neutral-report recovery is limited to one report per main-loop pass, with
  USB lock and completion waits each limited to 5 ms. Macro storage is allocated
  lazily in PSRAM when available, or released after use on internal-only boards;
  Off allocates no workspace and allocation failures reject the request.
* Relative USB mouse support alongside the USB keyboard, with an optional
  single-touch Mousepad widget, adjustable sensitivity, optional acceleration
  (one 0-5 control, default off), and tap-to-left-click.
  Movement begins beyond 3 device pixels. The widget consumes pad swipes and
  ordinary button actions. Mouse output follows the USB keyboard transport
  selection; BLE mouse and dragging are not included.
* Single-touch Scrollpad widget for vertical (default) or horizontal USB mouse
  scrolling, with per-widget sensitivity, reverse direction, and optional
  inertia (one 0-5 control, default off). It retains
  touches outside its bounds, consumes ordinary actions and pad swipes, and
  preserves fractional wheel steps without adding clicks. Coasting stops on
  touch on either mouse surface, pad hide, USB disconnect/reconnect, or OTA.
* Mouse Button action for complete Left, Right, or Middle USB mouse clicks,
  usable by ordinary buttons, action-dispatching widgets, and other action-list
  hosts. It follows the host's gesture rules without changing Mousepad gestures
  or adding hold-to-drag.
* BLE telemetry transmit power is configurable in the Operating Mode portal
  from -12 to +9 dBm in 3 dB steps, with help text explaining the battery and
  reception tradeoff. The setting is persisted and applies after reboot.
  First-time configuration saves retain the +9 dBm default, while an explicitly
  saved 0 dBm setting is preserved.
* API-only display diagnostics in `/api/health` now include a `display_perf`
  snapshot with sampling-window average and peak timings for the LVGL handler,
  data-stream polling, screen updates, the display-mutex-held cycle, and
  buffered presentation.

### Changed

* Keyboard configuration replaces `ble_enabled` with persisted, reboot-applied
  `keyboard_transport` choices: Off (`none`) and the compiled USB/BLE backends.
  Devices without a saved transport choice default to Off, including upgrades
  from the old BLE toggle; explicitly saved valid USB/BLE choices are preserved.
  Off rejects key actions without initializing a keyboard backend. Independent
  BLE telemetry remains unaffected.
  The portal fragment identifier changes from `ble` to `hid`. Routine macro and
  BLE protocol/control/LED logs now use DEBUG instead of INFO, and periodic
  keyboard diagnostic counters are removed. Builds without a HID backend omit
  the keyboard loop and Send keys action registration.
* Touch registration explicitly applies the configured 10 ms LVGL input
  timer period instead of inheriting the 33 ms display refresh period.
  Display refresh remains unchanged.
* Gauge captions skip repeated layout work when their resolved text is
  unchanged, and apply caption colors only when changed. Configuration
  rebuilds still refresh caption geometry and fonts.
* LCD passive binding refresh is independent of live widget updates, button
  visibility/enabled state, and image-frame handoff. The `jc1060p470c-sd` target
  uses a 100 ms passive interval; other LCD defaults and existing e-paper
  coalescing remain unchanged. Initial pad display and rebuilds still refresh
  passive content immediately.

### Fixed

* Display update FPS is normalized by actual elapsed sampling time and returns
  zero in quiet windows instead of retaining an old active value. The FPS
  Benchmark screen shows measured cycle time rather than adding overlapping
  rendering and presentation times; update FPS is not panel scanout frequency.
* BLE-only duty-cycle wakes skip Wi-Fi initialization, removing its 700 ms
  fixed delays and unnecessary station-mode startup. Config/recovery mode
  retains Wi-Fi access.

## [1.34.0] - 2026-09-28

### Added

* **Device-class firmware installer**: the GitHub Pages site now offers
  general-purpose and specialized firmware guides with board-specific flash
  links, class icons, and setup guidance. Dedicated pages handle USB flashing,
  Wi-Fi updates, Extensions, and device health; existing firmware downloads and
  legacy installer links remain available.
* Native Extension support now includes classic ESP32 devices alongside
  ESP32-S3 and ESP32-P4. Inkplate 6FLICK Interactive is the first classic ESP32
  board to use it, with one 32 KiB ELF slot. Signed `-esp32.ext` packages are
  built and published without a catalog-wide size filter; each device enforces
  its own slot capacity. Inkplate 6FLICK Interactive uses a 3.5625 MiB no-OTA
  app partition, 280 KiB LittleFS filesystem, and 40 KiB Extensions partition.
  Back up stored files before serial-flashing the new layout and restore them
  afterward; the smaller filesystem cannot preserve the old contents.
* **E-Paper Frame wake diagnostics**: an optional, downloadable and clearable
  wake CSV records refresh outcomes, battery readings, batch request results,
  fallback timing, and the preceding wake's requested sleep interval. The
  photoframe site logs safe, correlated `/next` and `/next-batch` ingress,
  completion, and batch phase timings without exposing signed content URLs.
* **Device-free portal development server**: `python3 tools/portal-dev-server.py`
  serves the production portal shell, core assets, and available fragments with
  deterministic in-memory API fixtures. Developers can work on portal UI without
  flashing or connecting a device, including deep links such as
  `?profile=reterminal-e1003-frame&fragment=epaper-image`.
* **E-Paper Frame Battery Horizon**: a client-side battery-life estimator now
  combines battery capacity, image workload, refresh settings, and hourly
  scheduling into a live day estimate, timeline, daily energy budget, detailed
  assumptions, and context-aware battery-saving tips. The compact sticky horizon
  remains visible with its controls while the page scrolls; schedule shortcuts
  update the estimate immediately, and narrow screens hide the wide timeline to
  avoid horizontal scrolling.

### Fixed

* Waking at 0% brightness now restores the awake state instead of treating the
  unlit frontlight as Display Sleep. Extensions continue updating during
  backlight-only sleep on e-paper, while LCD boards retain their rendering
  pause during Display Sleep.
* Word Clock can use the bundled 12-pixel Bebas font in compact buttons whose
  letter cells are 11 pixels high, avoiding an unavailable widget on those
  layouts.
* Reinstalling an existing custom partition scheme now updates its registered
  maximum app size to match the current CSV instead of retaining the old limit.

## [1.33.0] - 2026-09-24

### Added

* **E-Paper Frame offline image queue**: Service mode can prefetch up to 16
  upcoming SD-cached images during an online synchronization, then render them
  on subsequent timer wakes without initializing Wi-Fi or MQTT. The new
  **Offline refreshes between syncs** setting makes the battery/latency tradeoff
  explicit. Prefetched content is authenticated and validated before use;
  offline-cycle telemetry is reported on the next connected wake. Button
  refreshes, cache clears, and relevant configuration changes discard the
  best-effort retained queue.
* **reTerminal E1003 Interactive Extensions**: the ESP32-S3 interactive profile
  supports three native Extension slots, including portal upload slots on
  audio-disabled boards. Its dedicated partition layout retains the 8 MiB OTA
  slots but shrinks LittleFS by 256 KiB. Back up files before upgrading:
  mounting an existing larger filesystem with the new layout can assert and
  reboot until the old layout is restored or storage is erased.
* **Extension canvas upscaling**: per-button 1x to 4x canvas scaling reduces
  memory usage for canvas-based Extensions; allocation failures show a specific
  message with a suggested adjustment.

### Fixed

* **Pad editor image controls**: remote image and local image backgrounds are
  offered only when the connected board supports image fetching or the image
  library, respectively. The attached-camera preview remains independent, and
  background image scaling remains available when either background is supported.

## [1.32.0] - 2026-09-23

### Added

* **Interactive E-Paper displays**: always-on Macropad boards can now render
  with buffered B/W or grayscale output and configurable refresh controls.
  `inkplate6flick-interactive` is the first supported board; its 3 MB no-OTA
  application partition requires USB flashing for firmware updates.
* **Seeed reTerminal E1003 Interactive E-Paper board**: the new
  `reterminal-e1003-interactive` ESP32-S3 Macropad target supports the 10.3-inch
  1872 by 1404 IT8951 panel and GT911 touch. Changed regions use DU B/W or GC16
  grayscale updates; initial, manual, and scheduled grayscale refreshes use
  full-panel GC16 to manage ghosting.
* **Interactive E-Paper refresh controls**: B/W and grayscale share a configurable
  passive binding interval, minimum presentation interval, and full-refresh
  threshold. Inkplate grayscale always uses full waveforms and ignores the threshold.
* **Screen rotation**: interactive display boards can choose 0, 90, 180, or 270
  degrees relative to their built-in orientation under **Display > Rotation**
  in the web portal. The setting persists across reboots and rotates both the
  display and touch input after restarting; E-Paper Frame rotation is separate.
* **Display animation policy**: boards can set `DISPLAY_DISABLE_ANIMATIONS` to
  suppress visual transitions while retaining immediate state updates. Existing
  boards are unchanged by the default-off setting.

### Changed

* **Breaking E-Paper naming migration**: `HAS_EPAPER_PANEL` now describes only physical panel capability. The sleep-first product class is **E-Paper Frame**, selected with `IS_EPAPER_FRAME` and identified by the `epaper_frame` device-class slug; the always-on LVGL profile is **Interactive E-Paper**, selected with `HAS_LVGL_EPAPER` and remaining a Macropad device class. Frame targets now use the `-frame` suffix, and the Interactive E-Paper target is `inkplate6flick-interactive`.
* **Breaking E-Paper Frame contract migration**: renamed frame modules, device-class branding, board macros, portal category, and the persisted operating mode from `duty_cycle_epaper` to `duty_cycle_epaper_frame`. The Interactive E-Paper settings and API fields now use the `epaper_` prefix, including `epaper_render_mode` and refresh intervals. There are no compatibility aliases or persisted-setting migrations for retired names, including previous per-mode refresh settings.

### Fixed

* **Pad editor button outlines**: configured buttons and widgets now have solid outlines, while empty positions and ghost previews retain dashed outlines.
* **PNG icon validation**: invalid or oversized PNG icon uploads are rejected before decoding, and display builds report their accepted icon dimension limit.
* **Interactive E-Paper refresh settings**: persisted refresh intervals are validated, invalid stored values fall back to safe defaults, and live consumers read synchronized settings snapshots.
* **Interactive E-Paper full refreshes**: manual refresh requests now report unavailable or failed queue operations, and failed refresh initialization is exposed as unavailable.
* **E1003 icon memory use**: uploaded icons are capped at 192 pixels per side so
  decoded ARGB caches remain within the PSRAM headroom left by the e-paper framebuffers.

## [1.31.0] - 2026-09-21

### Added

* **Recipes**: display boards now include a device-persisted Recipe Catalog for managing declarative pad setups. Recipes support fixed or adaptive layouts, optional parameters, named pad bindings, component configuration, safe placement and recovery options, and post-install navigation. Pomodoro and Home Energy examples are available in `docs/samples/recipe-catalog.json`.

### Fixed

* **Deep expression bindings no longer reboot the device**: expression evaluation now bounds recursive nesting and reports `ERR:depth` for unsupported depth instead of exhausting the main-loop task stack. Valid nested ternary and `threshold()` expressions continue to evaluate normally.

## [1.30.0] - 2026-09-09

### Added

* **E-paper timer wake protection**: scheduled image refreshes now apply configurable overall, WiFi, image-download, and MQTT time limits. When an interruptible network stage exceeds its limit, the device keeps the existing panel image, records the outcome in its RTC journal, and returns to deep sleep. Button and cold-boot refreshes retain their existing best-effort behavior, and an active panel refresh is never interrupted.
* **E-paper wake budget controls**: the **Images & Schedule** portal page now provides advanced controls for expected stage times, enforced limits, the total timer-wake limit, and an optional cutoff retry interval. Defaults are based on initial field telemetry and can be tuned without reflashing.
* **E-paper budget telemetry**: wake events now report the active overall and per-stage limits, timing targets, remaining budget, and cutoff cause, making tuning possible from retained diagnostic archives.

### Changed

* **Image Library portal workflow**: display builds can browse bounded local `/images` folders, upload or delete JPEG and PNG files up to 4 MiB with traversal-safe paths and atomic publication, configure slideshow folders and intervals, and select local button backgrounds or the `[image:current]` binding with cover or letterbox scaling.
* **Firmware installer page**: board cards now show their distinguishing firmware capabilities alongside hardware specifications, searchable by capability. Cards group hardware, enabled features, and downloadable artifacts into labeled rows, with tooltips that explain each feature.
* **Firmware installer update flow**: the Wi-Fi update path now clearly requires an already-installed firmware image, while new or recovery devices are directed to USB WebSerial flashing. Optional device authentication is collapsed by default.
* **Extension catalog**: each Extension now has one card with P4 and S3 downloads, an optional GitHub README link, and a collapsed usage section.

## [1.29.0] - 2026-09-08

### Added

* **GUITION JC4827W543C support**: this 4.3-inch ESP32-S3 macropad with a 480 by 272 NV3041A QSPI display and GT911 capacitive touch now has a tested 4 MB firmware target. It retains WiFi, web portal, MQTT, and LittleFS, while omitting OTA updates, native Extensions, BLE HID, MCP, and remote image fetching to fit its single application partition. Hardware validation and detailed test results were provided by @00lems00 in [#81](https://github.com/jantielens/esp32-macropad/issues/81).
* **E-paper wake diagnostics**: non-retained MQTT events at `devices/<name>/epaper/wake` provide correlated WiFi, image, panel, NTP, MQTT, and end-to-end timing for each wake. Events include stable session and wake identifiers, refresh outcome, radio context, image source, and journal status. Home Assistant can archive the raw events through its File integration.
* **E-paper offline diagnostics**: a 16-record RTC journal retains failed, interrupted, and unconfirmed MQTT wake events for oldest-first delivery after connectivity returns. Deferred events preserve their original refresh outcome and report journal overflow.

### Changed

* **E-paper Home Assistant telemetry**: retained state exposes `wake_loop_ms` as the routine dashboard metric, while complete diagnostic timing is available from the wake-event archive. Retired detailed timing entities are removed automatically.
* **Task-stack placement is explicit**: new internal-RAM task helpers verify stack placement for work that may access LittleFS, Preferences/NVS, OTA, or other flash-backed operations. Audio now uses the shared helper; PSRAM-stack helpers are documented for compute, network, decode, and render work that does not access flash-backed storage.

### Fixed

* **Pad saves no longer stall data-stream rebuilds**: stream registration now snapshots only widget settings and pad bindings instead of copying every full pad configuration on the LVGL task. Cache replacement is synchronized with the compact snapshot, preventing a concurrent pad save or deletion from invalidating its source data.
* **E-paper wake duration and MQTT behavior**: MQTT connection attempts, reTerminal image requests, and stalled response bodies have bounded timeouts. The e-paper telemetry connection avoids availability, discovery, health, and control traffic, reducing radio-on time during duty-cycle wakes.

## [1.28.0] - 2026-09-08

### Highlights

* **Sparkline history combines coarse Home Assistant data with recent live detail**: Home Assistant Recorder history now backfills fine-grained sparklines instead of being skipped below five-minute intervals. Consecutive historical readings are visually interpolated, with missing periods held at their prior value; locally collected samples keep the configured finer resolution and always take precedence.
* **ESP32-P4 screen previews preserve fine colored UI detail**: Screenshot JPEGs now default to quality 85 with YUV444 chroma sampling, avoiding color artifacts on sparklines, charts, and text. The screenshot API accepts `quality=1..100` and `subsample=420|422|444` for transfer-size tradeoffs.
* **Wi-Fi recovery is faster and diagnosable**: all boards now allow a five-second automatic-reconnect grace period before active retries at 5, 10, 20, and then 30-second intervals. Gateway liveness is advisory, manual reconnect acts immediately, and health telemetry reports association-time RSSI, channel, BSSID, disconnect reason, retry count, and recovery duration without recurring ESP-Hosted Wi-Fi queries.
* **Write-only portal credentials now show clear state and pending changes**: WiFi, MQTT, Home Assistant, Basic Auth, Voice Assistant, and e-paper credential fields show whether a value is stored without revealing it. Entering a replacement shows an orange pending-save indicator; emptying the field restores its stored or unconfigured state.

### Added

* **Flight Radar Extension guide**: Flight Radar now includes installation, configuration, operating-limit, and package-build documentation. The guide covers ADSB.lol connectivity, the location and polling settings, shared request streams, and supported widget limits.

### Fixed

* **Native Extension configuration is now consistent across clock widgets**: Matrix Rain uses the shared `time` binding key used by the other clock Extensions, while retaining `clock` as a compatibility alias. Its examples now accurately show its `HH:MM` display format. Brick Breaker Clock now interprets its documented decimal `speed` multiplier correctly, so `1.0` runs at normal speed; existing whole-number percentage values remain supported.
* **Non-audio boards no longer request unavailable sound files**: the Pad editor and shared action controls now load uploaded sound files only when the device reports sound-player support, preventing browser console errors from calls to the unavailable endpoint.
* **ESP32-P4 LCD4B native Extensions no longer crash on launch**: LCD4B and LCD4B Voice firmware now uses a 16 MB-compatible flash layout that keeps the flash-mapped Extensions partition below the affected 16 MiB instruction-mapping boundary. The boards retain their physical 32 MB flash chips, but use 6.25 MB OTA slots and 3.125 MB internal flash storage until the upstream P4 behavior can be resolved and retested.
* **External Widgets now recreate reliably after pad saves**: workerless Extensions such as Word Clock no longer enter a transient stopping state between the old and replacement widget during a synchronous pad rebuild. Extensions with a background worker retain their cancellation-aware retry behavior.
* **Native Extensions no longer flash corrupted pixels on first render**: the shared RGB565 canvas host now clears each newly allocated buffer before LVGL can display it, preventing stale memory from appearing while an Extension waits for its first render tick.
* **Portal updates no longer use cached JavaScript or CSS from an earlier firmware**: the fresh portal shell now references static assets by firmware version, while those versioned assets remain cached for repeat visits.
* **Pad image-source passwords no longer leak through the portal API**: `GET /api/pad` now removes each button's HTTP password and supplies a stored-state marker instead. Saving an unchanged button retains its stored password, while a non-empty replacement still takes effect.

## [1.27.0] - 2026-09-07

### Added

* **Word Clock native Extension**: ESP32-P4 pads can now render the current time as a responsive English word clock. Rounded mode selects the nearest five-minute phrase, minute-dots mode uses the preceding phrase with one to four corner dots, and accurate mode spells each minute on its expanded 18 by 18 face. Per-button settings select a bundled font, fitting size, inactive-letter color, time binding, and burn-in shift interval. The package includes catalog metadata, rendered previews, a configuration guide, and exhaustive phrase-map tests.
* **Native Extensions for ESP32-S3 display boards**: supported 16 MB ESP32-S3 boards can now install signed Xtensa Extension packages alongside ESP32-P4's flash-mapped RISC-V packages. Each Extension source builds into target-qualified P4 and S3 packages; S3 loads executable code into internal executable RAM and data into PSRAM.

### Changed

* **Native Extension ABI 17**: creation callbacks now report success, and canvas buffer registration reports failure. The host counts only successfully created Extension instances, while every shipped package handles failed canvas setup and releases partially allocated buffers.
* **jc3636w518 Extension memory profile**: the constrained 360 by 360 ESP32-S3 board family disables MCP, remote image/MJPEG fetching, and audio output so WiFi, SD storage, and native Extensions retain sufficient DMA-capable internal RAM. Font icons, emoji, and locally stored icons remain available.

### Fixed

* **Stalled display renders are diagnosable without serial logs**: health telemetry now reports main-loop, LVGL, mutex, flush, and sleep-refresh state. Flush telemetry is safe in the ISR path, full-sleep refreshes avoid in-flight DMA, and native Extensions pause while the display is fully asleep with slow ticks attributed to their package.

## [1.26.0] - 2026-08-27

### Added

* **OV02C10 camera support**: supported ESP32-P4 camera boards can capture JPEG snapshots and provide an MJPEG preview stream at up to 4 fps. The Camera portal page exposes live preview, JPEG quality, output dimensions, rotation, exposure, and white-balance controls. Captures save to `/camera/latest.jpg` and an optional date-organized camera roll. A `camera_capture` action makes saved snapshots available from buttons and automations, while MCP exposes camera status, settings, capture control, and capability discovery without returning image bytes over the tool transport.
* **Camera motion detection**: camera-enabled boards can provide local motion-derived presence sensing, with a Camera portal control for enabling it, sensitivity, presence hold time, an `motion_analyze_every_nth_frame` divider from 1 through 4, and up to three actions per motion episode. Display-capable camera boards can also keep the display awake during continuous detected motion, and the generic **Wake display** action can wake Display Sleep or exit an Idle Screen. Motion analysis reuses shared RAW10 captures and publishes Camera Presence through MQTT and Home Assistant. Earlier `cam_mot_fps` settings migrate to the nearest safe divider.
* **Pad and Button Defaults**: Device-wide defaults now control button appearance, labels, icon position, pad background, grid spacing, edge insets, burn-in pixel shift distance, and button shadows. Pads inherit the default background unless explicitly overridden; individual buttons inherit appearance while pads and buttons can independently enable or disable shadows. Shadows support opaque backing plates or blurred drops, fixed colors or darker button-background tints, and live updates for dynamic background bindings. Pixel shift distance defaults to 4 px, shares its layout reserve with pads, and can be set to 0 to disable both movement and reserve.
* **Brick Breaker Clock native Extension**: ESP32-P4 pads can now run a responsive, self-playing retro brick-breaker clock. A timezone-aware `[time:]` binding forms the current hour and minute from original-style colored brick sprites; the ball breaks every clock brick, including the colon, and restores missing clock bricks together on the next paddle hit by default (with timed respawn available). Separate level bricks beneath the clock clear permanently, advance through random arcade formations, and are prioritized by the near-perfect paddle AI with a randomized miss offset. The paddle, ball, and field scale to the owning button while retaining its resolved background color. It ships embedded pixel-art sprites, catalog metadata, a preview, and a configuration guide.
* **Nixie Clock native Extension**: ESP32-P4 pads can now render an amber Nixie-tube clock from a configured timezone-aware `[time:]` binding. The Extension accepts four digits for HH:MM or six digits for HH:MM:SS, keeps the artwork's aspect ratio across button sizes, avoids upscaling, and leaves unused button space black. Optional cathode-strike, separator-breathing, and rare single-tube flicker effects each expose intensity and timing settings, with a global disable switch. It ships compact palette-RLE RGB565 artwork, source-art and asset-generation tooling, catalog metadata, and a configuration guide.
* **Two-stage screen saver**: Display-capable devices can show an optional Idle Screen pad after inactivity, with or without Display Sleep. Idle Screen switches immediately at normal brightness, while Display Sleep retains its fade-to-black and fade-from-black transitions. The temporary pad is never added to navigation history; a touch or MQTT wake fully restores the previously active screen. Fresh configurations enable Display Sleep after five minutes while Idle Screen remains off until configured. Portal validation requires Idle Screen to name a pad and use a shorter timeout than Display Sleep only when both features are enabled. Host tests cover timeout boundaries, disabled stages, missing pads, repeated activation guards, and Display Sleep precedence.
* **Matrix Rain native Extension**: ESP32-P4 pads can now render configurable character streams using firmware fonts directly in an RGB565 canvas. Per-button settings control the font, falling speed, stream density, trail length, animation cadence, rain color, and clock color. An optional binding-driven clock supports timezone-aware display and burn-in shifting, while rain fades into the containing button's background color.
* **Block Drop Clock native Extension**: ESP32-P4 pads can now host a responsive pixel-art clock with a live falling-block playfield. The Extension adapts its grid to the containing button, supports time bindings, optional burn-in shifting, and a configurable playfield speed. Its catalog metadata, preview, and development guide are included with the package.
* **RGB565 sprite blitting for native Extensions**: the canvas host API now copies caller-owned RGB565 sprites into exact destination rectangles with clipped nearest-neighbor scaling. This gives animated Extensions a compact, reusable primitive for pixel-art assets without per-source-pixel canvas calls.
* **FireBeetle 2 ESP32-C6 AHT10 sensor-node target**: the new `firebeetle2-esp32c6-aht10` target supports DFRobot's battery-powered FireBeetle 2 ESP32-C6 v1.2 with an AHT10 on GPIO19/GPIO20. Its built-in LED on GPIO15 remains unconfigured. The target reads the onboard GPIO0 2:1 LiPo divider and uses the `huge_app` partition, so it does not support OTA updates.
* **Reusable battery ADC sensor adapter**: battery-powered boards can enable `HAS_SENSOR_BATTERY_ADC` and configure their ADC pin, divider, calibration multiplier, and averaging count. The adapter publishes battery voltage and an interpolated single-cell LiPo percentage through API, MQTT/Home Assistant discovery, and BTHome BLE telemetry.
* **Guided Coffee Scale brew templates**: built-in Free Pour and V60 Pour-Over flows now use consistent short labels and phase guidance, while Advanced V60 provides a 16 g / 250 g three-minute guide with cumulative water targets, flow targets, timed bloom and second-pour stages, and a manual final finish. Brew templates support phase instructions, `target_time_s` advisory targets for any stage, and automatic advancement only for `auto_time` stages. New `[brew:advance_state]` and `[brew:stage_status]` bindings let pads distinguish manual from automatic stages and present compact live pour/timing guidance.

### Changed

* **Binding validation now follows the running device**: the Pad editor loads its binding schemes, parameter limits, and finite keys from the new `GET /api/bindings` endpoint instead of maintaining its own scheme and key catalogs. Firmware validation, portal guidance, and the MCP capability manifest use the same live registry, so a binding key added by firmware automatically becomes available to both clients. The editor continues structural validation when the metadata request is unavailable, while device-side validation remains authoritative when saving.
* **Home Assistant diagnostic telemetry is more focused**: CPU usage and battery voltage remain enabled by default, while advanced memory diagnostics are opt-in. Discovery no longer advertises static flash or filesystem-capacity values, resource counters no longer create long-term measurement statistics, and ESP32-P4 boards expose opt-in DMA-capable internal-heap metrics for diagnosing network-buffer pressure.
* **Numeric rocker tap areas**: Numeric rocker zones now scale with wide buttons instead of stopping at 80px, and the Pad editor exposes a 50-150% per-button Tap Area Scale control for further tuning. Visual arrows, touch handling, and tap feedback share the padded content geometry. Touches are classified from their initial press position, preventing a slight release drift from turning a small adjustment into a large one.
* **Portal UI/UX quality-of-life improvements**: The web configuration portal now uses the configured device name in its header and browser title, presents settings in clearer high-contrast sections, and makes repeated pad edits faster with an accessible Save Pad control.
* **Countdown targets can be prepared after boot**: a positive **Set countdown** or **Adjust countdown** action now turns a stopped stopwatch timer into a paused countdown with that target. Toggle or Resume starts the prepared target without replacing it with Toggle's configured duration, and Reset returns to it. The timer's expiry actions remain snapshotted only when that countdown first starts, so Timer Settings edits made while selecting a target still apply.
* **Native Extension ABI 16**: Extensions now use grouped host services exclusively, canvas text selects firmware fonts by name, and each External Widget placement can define its own tick interval. All shipped native Extension packages are rebuilt for the new ABI.

### Fixed

* **Pad rebuilds no longer crash during a button tap flash (#26)**: each button now owns and cancels its pending tap-flash timer before its LVGL overlay is deleted. Rapid taps replace the pending flash and restore the overlay geometry, preventing stale timers from accessing deleted screen objects.
* **OTA updates now quiesce competing background work (#66)**: manual uploads and online downloads share one race-safe activity lifecycle, preventing concurrent flash writers while image fetching, MQTT processing and health publication, LVGL updates and display presents, Home Assistant history backfill, and native-extension HTTP work defer at their own safe points. The OTA upload path, online-update status polling, portal responses, WiFi, and safety-critical device-class loops remain active.
* **Rapid Pad saves no longer leave the display blank**: pad persistence now serializes its temporary backlight blanking, restoring the configured brightness before the next save begins. A portal regression test covers concurrent saves.
* **Native Extension sprites now stay within their target cells**: exact-size RGB565 blitting prevents one-physical-pixel trails on pad sizes whose grid cells are not an integer multiple of a sprite's source dimensions.
* **Coffee Scale calibration weight accepts Numeric Rocker step values**: the **Adjust calibration weight** action editor now accepts `{step}` placeholders so the same numeric-rocker workflow works for calibration deltas as it does for other adjustment actions.
* **Timer actions are available in the Pad editor again**: the action catalog once again exposes the Timer command choices required by the editor, including Toggle, Start, Stop, Pause, Resume, Reset, Set countdown, and Adjust countdown.
* **Coffee Scale brews now save reliably**: brew logs lazily create their Coffee Scale-owned `/brews` directory on the selected storage backend, initialize and persist their NVS log-ID counter, and report storage write failures accurately instead of claiming every save succeeded. Starting a brew now waits for its deferred tare to complete before accepting the first-pour weight threshold, preventing an existing cup weight from immediately starting the timer.
* **Portal navigation no longer silently omits late-registered fragments**: the fixed component registry capacity increases from 32 to 64 entries, restoring the Coffee Scale **Brew Templates** page on feature-rich boards. A board-matrix test now evaluates every configured board's active portal registrations and fails if any exceed the registry limit.

## [1.25.0] - 2026-08-12

### Added

* **Native Extensions for ESP32-P4 boards**: ESP32-P4 builds now reserve two 56 KiB small slots and one 120 KiB large slot for trusted, flash-mapped RISC-V Extensions. The Device portal includes an Extensions manager with slot-specific upload, replacement, enable/disable, deletion, staging, reboot-pending, and ABI-incompatibility status. Each package is a signed `id@version.ext` upload file containing a relocation-free RISC-V ELF plus a 64-byte ECDSA P-256 signature. Firmware accepts only packages signed by the embedded first-party public key, verifies them at staging, installation, and load time, and rejects unsigned or modified code. The Pad editor's Extension widget selects an enabled package, passes up to 511 bytes of per-button configuration, marks Extension buttons with `EXT`, and lets the package handle or pass through tap and long-press events. Extensions can run one cooperative worker per package and resolve live binding templates in their own pad context, including named `[pad:]` bindings. The GitHub Pages installer catalogs the latest stable packages with a summary, configuration usage, and a direct `.ext` download. Developer samples and [the Extension guide](docs/dev/extensions.md) document the versioned host ABI, package signing, flash-mapping constraints, and lifecycle callbacks.
* **Voice Assistant device class**: `esp32-p4-lcd4b-voice` captures microphone audio and sends bounded 16 kHz WAV recordings to an Azure AI Foundry transcription deployment. Voice actions support manual recording, one-tap recording until detected trailing silence, manual stop, and recording cancellation; `[stt:status]` and `[stt:text]` bindings make the result available to follow-up actions such as MQTT Publish. Automatic capture exposes per-action trailing-silence and microphone-RMS threshold settings. Transcription has a fixed 30-second deadline, below the 60-second action-continuation limit, does not retry automatically, and reports provider timeouts as `Azure request timed out`. The Voice Assistant portal page stores the Azure host, deployment, optional ISO language, and write-only API key in NVS.
* **Azure Text-to-Speech for Voice Assistant**: the Voice Assistant portal now stores separate Azure TTS host, deployment, API key, optional two-letter language, optional verbatim Azure instructions, and default `alloy` voice settings. The new Speak text action accepts bindable text plus optional voice and volume overrides, requests MP3 audio from an Azure `gpt-4o-mini-tts` deployment, and plays it directly from a bounded PSRAM buffer. New requests stop current speech and prevent stale downloads from playing later.
* **Ordered action continuations and Delay action**: action arrays can now pause for an asynchronous action and resume their remaining actions on the normal dispatch task without blocking the device UI or main loop. The first built-in consumer is **Delay**, which waits for a required whole-number duration from 1 to 55,000 ms before continuing the current list. Up to three pausable actions can be pending device-wide at a time by default; another pausable action stops its action list and logs a clear warning when all continuation slots are occupied.
* **Microphone input abstraction and ESP32-P4 driver**: audio-input boards now expose a board-neutral API for one-task-at-a-time capture of native interleaved PCM frames. The `esp32-p4-lcd4b` target enables the ES7210 microphone ADC through the existing ES8311 I2S transport, starting RX only while a caller owns a capture session. The abstraction leaves recording, encoding, storage, and network delivery to its callers.
* **Demand-driven microphone level bindings**: audio-input display boards now expose read-only `[audio:input.rms]` and `[audio:input.peak]` bindings as 0-100 sound levels, plus `[audio:input.active]` to report whether the microphone meter is currently sampling. Sampling starts only while one of these bindings is resolving on a visible button, so boards and pads that do not use the feature do not spend I2S or CPU time on microphone reads.

### Changed

* **ESP32-C3 sensor target omits runtime hardware-button actions**: `esp32c3-withsensors` retains GPIO9 boot-hold configuration mode but no longer includes configurable tap/hold actions, MQTT-triggered action chains, or their portal and MCP controls, keeping its firmware within the 2 MB OTA application partition.
* **Action modules now own their full contracts**: each built-in action keeps its parse, serialization, dispatch, availability, validation, binding traversal, and portal/MCP catalog metadata together in one self-registering module. The action registry now routes all shared consumers, while device-class actions remain compiled only through their owning class aggregators.
* **Action editor UX is now consistent across the portal and MCP**: actions are organized into catalog-driven groups such as Navigation, Connectivity, Audio, Display, Timer, and Device, with sentence-case type and command labels. Multi-command actions expose their commands from the firmware catalog, device-class actions use the same metadata path, and Shutter Tester actions are organized by command family. Action arrays now use three fixed ordered slots with contextual labels such as **Action 1**, **Left action 1**, or **Select action 1**; empty slots collapse to **Add action** and are omitted when saved. Existing persisted action types, fields, and JSON remain unchanged, including round-tripping actions unavailable in the current build. The same catalog also supplies concrete field metadata to MCP clients, while `GET /api/info?catalog=1` supplies the portal projection.

### Fixed

* **Action configuration validation and controls now follow the registered action contract**: pad and component configuration rejects unsupported actions, action-specific invalid data, and invalid binding schemes consistently. Brightness, Volume, Device command, and Music again expose their command and value controls in the portal action editor.

## [1.24.0] - 2026-08-06

### Added

* **Music CD Player**: audio boards with the sound player enabled now discover and publish up to 32 MP3 files recursively under `/media` in stable CD order through Play/Pause, Next, Previous, and Stop actions. The Music portal page lists, streams uploads, and deletes library files without exposing transport controls. Read-only `[music:]` bindings report the current file, index, count, elapsed time, total time, status, and optional demand-driven pre-volume RMS, peak, and eight-band visualizer levels on enabled ESP32-P4 audio boards. Analysis levels clear while paused or stopped; Tone Alerts overlay active Music; MP3 Alerts remain exclusive.
* **Selectable persistent storage backends**: firmware now uses internal LittleFS by default or, when selected at compile time, a FAT32 MicroSD card as its primary persistent storage. The shared storage facade covers pad configuration, icons, sounds, and indexed data; health telemetry reports the active backend, mount state, usage, and SD card type; and reset removes only application-owned SD directories. The read-only Storage portal page and MCP storage tools report the active backend and support folder and file browsing. SD-backed firmware stops boot when the card is absent or unreadable rather than falling back to internal flash. The new `jc1060p470c-sd`, `jc3636w518-sd`, and `jc4880p433-sd` targets enable this mode for boards with on-board card slots.
* **Sparkline history backfill from Home Assistant**: a sparkline used to start empty after every reboot, which made long time windows close to useless. Each line can now name a Home Assistant entity and fetch its long-term statistics through the Recorder `get_statistics` service once the clock is synchronized. Live data always takes precedence, and the background PSRAM-stacked fetch task never blocks the UI. Configure Average reading, Latest state, or Accumulated total beside each line's live binding. The new `HAS_HA_HISTORY` compile-time flag enables the feature on boards with PSRAM, MQTT, and a display.
* **Interactive Screen Preview controls**: touch-display boards can now queue a normal on-screen tap by clicking a captured portal screenshot. The preview maps only the displayed image area to native display pixels, refreshes automatically after selecting a screen or queuing a tap, and keeps its screen selector synchronized with navigation from the device, pads, MQTT, or MCP. The new control-gated MCP `tap_screen` tool supports the same workflow. A successful request means queued, not delivered; drag, swipe, long press, and multi-touch remain unsupported.
* **Navigate through configured pads with the new Navigate Pad Sequence action**: move to the next or previous non-empty pad in numeric order, optionally wrap at the first or last eligible pad, and exclude specific pads from the sequence. The action is available anywhere shared actions are configured, including buttons, swipes, boot actions, timers, hardware buttons, MQTT triggers, and MCP pad authoring.
* **Full-screen pad tap actions**: each pad can now define up to three local actions that run when the user taps anywhere on the pad. The override takes precedence over buttons and widgets while retaining configured swipes and suppressing long-press dispatch. It uses the shared action editor, supports MQTT binding-topic collection, is available through MCP `set_pad`, and makes an action-only pad eligible for Navigate Pad Sequence. Clearing the list restores normal button interaction.
* **Timer starts now carry their mode and duration**: Start and Toggle actions explicitly select Stopwatch or Countdown, and countdown actions store their duration. Copying a button now preserves how its timer starts. Per-slot expiry-action lists remain in Timer Settings and are snapshotted when a countdown begins.
* **MCP reports the outcome of Home Assistant button actions**: `press_button` returns an execution ID when a button contains Home Assistant service actions. The new `get_ha_execution_result` tool reports whether that execution is queued, running, succeeded, or failed, including the HTTP status and a bounded response or error message. Results remain available for the four most recent executions.

### Changed

* **Audio action vocabulary**: serialized `beep` and `sound` actions are replaced by `sound_alert` with explicit `tone` or `mp3` kind. The generic action editor also adds the canonical `music` action with its four CD transport commands.
* **Audio output supports four boards at 48 kHz**: ES8311 output on esp32-p4-lcd4b, jc4880p433, and jc1060p470c now runs at 48 kHz; jc3636w518 adds PCM510xA output with stereo playback; MP3 files at every supported source rate play at the intended speed.
* **Timer configuration is intentionally incompatible with earlier Timer JSON**: mode and countdown duration moved from global Timer Settings into Start and Toggle actions. Timer Settings and the `timers` component now accept expiry actions only. The built-in Countdown Timer block and the Lap command were removed.
* **Sparkline time windows above 18 hours now work**: the stream window was stored as a 16-bit value while the pad editor accepted up to 86400 seconds, so anything past 65535 silently wrapped (a 24-hour window became roughly 5.8 hours). Windows are now 32-bit end to end, with a maximum range of seven days.
* **Sparkline sample slots are aligned to wall-clock time** once NTP is available, rather than to the time since boot. This is what lets history from Home Assistant line up with locally sampled data; the ring is reset once when the clock first becomes valid.
* **Sparkline sampling controls now use human time units** for both the chart range and the desired interval per point. The editor calculates the required point count and explains the 1024-point limit. Home Assistant history settings now sit beside the live binding they backfill, with clearer historical-value names and an explicit enable control.
* **MCP physical-device write assertions (#61)**: the new read-only `get_identity` tool returns the application SoC's immutable factory-MAC identifier together with the configured/fallback name, hostname, IP, board, and device class. MCP initialization identifies the connected device first. Authoring, destructive, and persistent configuration writes now require an exact `expected_device_id` assertion and reject missing, malformed, or mismatched values before dispatch. Tool schemas advertise the requirement centrally, successful protected writes return only the confirmed device ID, and the MCP guide documents identity-first aliases because client-generated outer namespaces are not physical identity.

### Fixed

* **Permanent display freeze when a MIPI-DSI flush collided with an in-flight copy**: `esp_lcd_panel_draw_bitmap()` returns `ESP_ERR_INVALID_STATE` when the previous DMA2D transfer has not finished, and in that case fires no completion callback. Both call sites ignored the return value, so `lv_display_flush_ready()` was never called and LVGL waited forever. Both paths now release LVGL and log the failure, and the existing PPA-rotate error path also clears the in-flight flag that had stalled pad polling.
* **MIPI-DSI cyan display flicker from health telemetry**: PSRAM largest-free-block telemetry is now disabled on continuously scanned MIPI-DSI framebuffers instead of walking the PSRAM heap. Internal largest-block telemetry is sampled on the timer daemon at most every 30 seconds and read from a cache, so health bindings and `/api/health` no longer walk an allocator pool on the LVGL task. Health history records only safe counter metrics, and a host-test guard rejects new telemetry pool walks that could starve display scan-out. Safe free and minimum memory metrics remain live; use a pipe fallback with `[health:psram_largest]` on MIPI-DSI boards.
* **Reclaimed a wasted DPI framebuffer on every ESP32-P4 MIPI-DSI board**: the panel was configured with `num_fbs = 2`, but the second framebuffer was allocated and never scanned out. Dropping to one framebuffer frees roughly 1.0 MB of PSRAM on esp32-p4-lcd4b, 0.77 MB on jc4880p433, and 1.2 MB on jc1060p470c, and halves the work done when the screen saver blanks the panel.
* **PNG button backgrounds render correctly on first load and refresh (#57)**: LVGL's bundled PNG decoder returns an owned draw buffer rather than a packed pixel pointer. The image-fetch decoder now reads RGBA pixels from that buffer using its validated row stride and releases it through LVGL on every success and error path, preventing garbage pixels, horizontal bands, out-of-bounds reads, and leaked pixel storage. Alpha remains intentionally discarded when converting backgrounds to RGB565.
* **Device configuration imports preserve each pad's template and actions**: full-device import now restores the imported pad's template selection and pad-level action list before saving it. Pad saves use an immutable snapshot while their asynchronous requests run, process sequentially, report the pad that failed, and reload the editor once only after every checked request completes. This prevents imports from saving a later pad's layout, template, actions, or icons into an earlier pad.
* **Unavailable Timer controls now fail instead of reporting success**: Stop, Pause, Resume, and Reset propagate the Timer engine's result through shared action handling and MCP controls. A valid timer ID therefore returns a clear error before the engine is initialized or when its mutex cannot be created, rather than claiming that a control operation succeeded.
* **Accepted Home Assistant service actions are delivered deterministically**: a fixed three-entry FIFO replaces the overwrite-prone single pending slot, so rapid button presses retain their order or fail explicitly when capacity is exhausted. Mixed Home Assistant and local actions preserve their configured order, every tracked execution reaches a terminal result, and both connection setup and response waits use a four-second timeout.
* **Home Assistant service actions now reject invalid authoring before a pad is saved**: the shared MCP and web portal validator requires a domain-qualified entity ID, a bare service name, and an optional JSON object encoded as a string. Qualified services such as `media_player.media_play_pause` return a correction using the bare service segment. Service storage now accepts names up to 63 characters, including `media_previous_track`, without truncation. The MCP capability manifest documents the same contract and includes a valid media-player example.
* **Home Assistant history requests now stay aligned for arbitrary sparkline intervals**: point intervals that were not an exact number of seconds (for example, 24 hours divided across 255 points) were truncated before reconstructing the Recorder request timestamps. The tiny per-point error accumulated across the Unix epoch and could shift the requested window by weeks, producing repeated "no statistics in window" responses.
* **Sparkline auto-scaling no longer breaks on gaps**: empty slots were included in the min/max computation, which could collapse or distort the Y-axis range. Non-finite slots are now skipped.
* **The first sample in a sparkline stream is no longer written to the wrong slot**, which caused a spurious point at the right edge of a freshly created chart.
* **Deferred portal and MCP work no longer leaks stale results or accesses expired requests**: the web-to-main-loop and web-to-LVGL dispatch paths now use a shared fixed-buffer, single-slot completion model with static internal-RAM semaphores. Oversized and invalid requests fail explicitly, timed-out requests retain their slots until their consumers finish, and deferred previews own copied request data through completion. Timed-out screenshot captures release payloads exactly once on the LVGL task. Host tests cover contention, timeout boundaries, cleanup, result isolation, and deferred preview lifetime.
* **Evicted pads no longer show a bare background frame on return**: screen navigation now builds the newly selected screen before its first LVGL render pass, so a pad whose cached arrays were evicted does not expose its empty background while buttons are rebuilt. The normal end-of-pass refresh is skipped for that one iteration.
* **jc1060p470c reclaims measured internal-RAM stack headroom**: runtime high-water measurements under portal, MQTT, pad, and MP3 playback load reduced the Arduino loop task from 8 KB to 6 KB and AsyncTCP from its 16 KB default to 8 KB. Both retain more than 2.6 KB of minimum observed headroom; LVGL and audio stacks remain unchanged.
* **ESP32-P4 recovers LVGL IRAM for application code**: LVGL's fast-memory attribute no longer places its hot routines in P4 IRAM. The P4 uses a unified instruction/data L2 cache, so the firmware now keeps those routines in flash while retaining the existing ESP32-S3 IRAM placement. Hardware testing found no responsiveness regression.
* **jc1060p470c MIPI-DSI now uses continuous high-speed signaling**: the JD9165 driver left `disable_lp` at `false`, unlike the ST7703 panel where continuous HS mode measured faster and removed visible flashes. It is now `true` for consistency. Hardware A/B on jc1060p470c measured the two settings as FPS-neutral; this does not by itself resolve the intermittent full-screen cyan frames on that panel, which are still under investigation.

## [1.23.0] - 2026-07-28

This release rebuilds the e-paper photoframe as a **local, battery-first system**, delivered as a matched pair: a self-hosted **photo management site** that runs on your own network, and a new **firmware client** that talks to it over a small versioned HTTP API. The cloud storage backend is gone.

The organising goal was **battery life**, and the design follows from one observation: on a device that sleeps between wakes, almost all of the energy goes to the radio and the panel, so the cheapest wake is the one that uses neither. Previously the frame fetched images from a cloud storage account over the internet and worked out for itself what to show — both expensive. Now the site owns the decision and sits on the LAN. The frame makes exactly **one authenticated request per wake**, carrying a fingerprint of the picture it is currently displaying, and the site replies with a new image or with `204 No Content` meaning *keep what you have*. A `204` wake never powers the panel and finishes in roughly **29 ms**. When there is something new, it arrives over the LAN in about **1.4 seconds** rather than the 16–25 seconds a cloud fetch took over a bandwidth-delay-limited internet path, and a cache-hit refresh completes in about **3.4 seconds** — an end-to-end wake roughly **3–4× faster**, with the radio window shortened again by deferring the clock resync until after the panel has drawn.

Moving the decision to the server has a second effect: scheduling, freshness windows, one-shot photos, and expiry all become site-side policy that you can change without reflashing or even waking the device. And because the site is a real service rather than a storage account, the things a storage account could never do arrive with it — multiple frames each with their own private gallery, backup and restore, bulk upload, and post-upload editing.

The other half of battery life is not wasting energy on failure. A wake that never ends is the worst possible outcome for a battery, so every phase of a wake is now explicitly bounded, and — most importantly — a panel that fails to draw now says so instead of reporting success and updating its cache for a picture nobody ever saw.

### Added

* **Self-hosted photoframe site — a complete replacement for the cloud image backend** — the photoframe no longer depends on a cloud storage account. `tools/photoframe-site/` is a small self-contained Python service (FastAPI + Starlette + Jinja2 + Pillow) that you run on your own network — a Raspberry Pi, a NAS, an LXC container, anything that runs Docker. It stores nothing in a database: photos, per-photo sidecars, per-device settings, and the site configuration are all plain files under one data root, so a backup is a `tar` of a directory and a restore is a copy. First boot walks you through creating the admin account and your first device; from then on the web UI gives you an upload page with interactive crop and per-image tone controls, a gallery with rotation status and countdown labels, a settings page, and a device list. Ships as a container image with a `Dockerfile` and `run_local.sh` for development. See [tools/photoframe-site/README.md](tools/photoframe-site/README.md).

* **Next-image service client on the frame — one request per wake, no polling** — a new firmware client (`src/app/device_classes/epaper_frame/epaper_frame_next_client.{h,cpp}`) talks to the site's versioned `/api/v1/next` endpoint. The frame sends a single authenticated request per wake carrying a fingerprint of the image it is currently showing (`Photoframe-Current-Image-Key` and `Photoframe-Current-Content-CRC32`); the site answers `200` with a new image, `204` to say *keep what you have*, or `302` to redirect. On `204` the frame skips the panel refresh entirely and goes straight back to sleep. Every response carries a mandatory CRC32 over the exact transport bytes, which the frame verifies before it decodes anything, and re-verifies on every read back from the SD cache. The E-Paper Frame portal gains an image-source selector, a service base URL, a write-only bearer token field, and a single refresh interval; the persisted configuration now carries an explicit `source_mode` discriminator so slot-carousel and service mode can never be confused for one another. See [docs/epaper-frame-guide.md](docs/epaper-frame-guide.md).

* **Multiple frames from one site, each with its own private gallery** — the site manages any number of devices side by side. Each device gets its own bearer token, its own display profile (width, height, transport formats, JPEG quality, image transform), its own photo library, and its own rotation state, all under `devices/<device-id>/`. Photos uploaded for the kitchen frame are never shown on the hallway frame, even when the two frames have identical dimensions — device scoping is built into the storage layout and the selection index rather than applied as a filter afterwards. The frame itself is unchanged by this: it still presents exactly one token and knows nothing about devices; the site derives the device from the token. Adding a device mints a URL-safe id, creates its directories, and generates a token; the settings page shows only a short fingerprint of that token until you re-enter your password to reveal or rotate it.

* **Device and whole-site backup, restore, and transfer** — any single device or the entire site can be exported to a `.zip` bundle and imported again, which covers moving to new hardware, cloning a working configuration, and recovering from a mistake. Import is deliberately paranoid: archive entries are checked for path traversal, symlinks, encryption, and oversize content *and* re-checked for containment during extraction; every file is verified against a SHA-256 checksum table using a constant-time comparison; every image's stored CRC32 is recomputed against its actual bytes; the device id, output profile, and token are all re-validated; and the incoming configuration is loaded in a dry run before anything is committed. The apply step is atomic — the new tree is staged, swapped in under a lock, and the old tree kept as a backup — and a site import interrupted midway is completed or rolled back automatically the next time the service starts. Bundles are accepted across site versions as long as the archive schema is compatible, so taking a backup before an upgrade does not strand you. Both operations require re-entering your password, and a whole-site import replaces your credentials, so the service marks itself as needing a restart and refuses further requests until you restart it.

* **Bulk photo upload** — a new *Bulk upload* page accepts a whole selection of images at once and processes them **one at a time**, showing per-file progress and a running count, so filling a fresh frame no longer means a dozen trips through the single-upload form. Files that fail are reported individually and the rest still upload; the button then turns into *Retry failed* and retries only the ones that did not make it. Because uploads are strictly sequential and reuse the existing single-image endpoint, a large batch places no more load on the server than a person uploading by hand.

* **Edit a photo's caption and lifetime after upload** — the gallery gains an *Edit photo* panel on each card, so a typo or a wrong lifetime choice no longer means deleting and re-uploading. You can rewrite the caption and switch the photo between *Show once*, *Keep always*, and a fixed expiry (1, 6, 12, 24, or 48 hours, one week, or one month from now), or leave the lifetime untouched. The image and all of its processing metadata — crop rectangle, tone adjustments, and the encoded transport variants — are preserved exactly, so editing is genuinely free.

* **Panel health diagnostics on the e-paper status page** — the reTerminal E1003 driver now retains counters across deep sleep for HRDY timeouts, the phase in which the most recent timeout occurred, the initial HRDY pin state seen at initialisation, controller recovery attempts and their outcomes, and cumulative HRDY wait time, all surfaced in the portal's e-paper status component. A healthy device stays silent; a frame that is intermittently struggling can be identified from the portal instead of by watching a serial log, and a long unattended run can be told apart from one that quietly recovered a few times along the way.

* **Published conformance bundle for the next-image protocol** — `docs/dev/photoframe-next-image/` now contains everything needed to build an independent client, server, or bridge: a normative contract document, an OpenAPI description, a machine-readable assertion list, and a set of golden conformance vectors (valid and deliberately invalid) for the reTerminal E1003 landscape profile. Two runnable checkers ship with it — `verify_vectors.py` validates an encoder against the golden bytes, and the site's `conformance_adapter.py` executes every service-role assertion against a live instance. A host test (`tests/test_photoframe_vector_drift.sh`) re-runs the vector producer against the production encoder on every test run, so an optimisation can never silently change the bytes on the wire.

* **Optional remote access over Tailscale** — for reaching the site from outside your own network, the README documents an end-to-end Tailscale setup. **Serve** is presented first and recommended: it keeps the site private to authenticated members of your tailnet. **Funnel** is documented as the exception for when a client cannot join the tailnet, with an explicit warning that it publishes the site — including its login, upload, and site-import endpoints — to the public internet, and guidance to complete the initial admin setup on your trusted LAN first, rebind the container to loopback, and enable secure cookies. Companion sections spell out what protects the service on a hostile network and what does not.

### Changed

* **The photoframe backend is now local — a breaking change with no migration path (breaking)** — the cloud service, its deployment script (`deploy/azure-deploy.sh`), its startup configuration, and its benchmarking harness are removed, and the example configuration file goes with them. There is no automated migration: the storage layout is different (photos now live under a per-device directory tree instead of a single shared pool, alongside per-image sidecars that did not previously exist), the frame is configured with a service URL and a bearer token instead of a storage URL, and the site's own configuration is created by its first-boot setup wizard. **Treat 1.23.0 as a greenfield redeploy**: stand the new site up, create your device, upload your photos again, then point the frame at it. Frames left pointing at the old backend keep working in slot-carousel mode and are unaffected until you switch them over.

* **NTP resynchronisation is deferred until after the panel has been drawn** — on a battery-powered frame the wake budget is dominated by the radio, and the SNTP client previously competed with the image download for it, intermittently costing several seconds. The clock resync now happens *after* the refresh completes, runs only when it is actually due rather than every wake, is bounded by an explicit maximum wait, and is always torn down with an explicit stop before the device sleeps — leaving a clean network stack at sleep time. The static-IP fields in the portal and the setup wizard now explain why they matter on battery devices: skipping DHCP negotiation measurably shortens the connect phase.

* **Image integrity verification is always on; the `EPAPER_VERIFY_CRC32` build flag is removed (breaking for custom builds)** — CRC32 verification of downloaded payloads used to be opt-in at compile time, which meant it was possible to ship a build that decoded unverified bytes straight into the panel buffer. Verification is now unconditional and lives in one shared place: `epaper_transport_crc32.{h,cpp}` provides the single checksum implementation used by the driver, the service client, and the host tests, replacing a driver-local copy, and `epaper_media_validation.{h,cpp}` holds the one set of format checks for G16P, JPEG, and G16Z payloads. Custom board configurations that defined `EPAPER_VERIFY_CRC32` should simply drop the define. See [docs/compile-time-flags.md](docs/compile-time-flags.md).

* **The site reuses one image conversion for both grayscale transport formats** — devices that request both the uncompressed (`G16P`) and deflate-compressed (`G16Z`) grayscale formats used to run the full decode, crop, tone-mapping, and quantisation pipeline twice. The compressed variant is now produced by deflating the exact bytes of the uncompressed one, so an upload does the expensive work once. This meaningfully shortens upload processing on modest hardware, and because both variants come from the same source bytes they cannot drift apart. Thumbnails and transport bytes are byte-for-byte identical to before, with hash-level regression coverage and the vector drift guard to keep it that way.

* **Hardened request handling for internet-facing deployments** — the site enforces explicit limits on everything a caller can send: separate size ceilings for form posts, image uploads, and archive uploads, plus a timeout on reading the request body so a deliberately slow upload cannot tie up a worker. Decoded images are bounded by both maximum dimensions and total pixel count, which rejects decompression bombs before they can allocate, and crop geometry is validated against the source. Every state-changing form carries a CSRF token. Failed logins are throttled on three independent axes — per client IP, per account, and globally — with exponential backoff, so neither a targeted attack on one account nor a spray across many can be brute-forced. `X-Forwarded-For` is ignored unless the connecting peer is in an explicitly configured trusted-proxy list, so the throttles cannot be side-stepped or turned against another user by a forged header. Pillow is upgraded to 12.3.0 in the same change.

### Fixed

* **Frames no longer report a successful update when the panel never actually drew (reTerminal E1003)** — the IT8951 controller signals readiness over an HRDY line, and the driver's wait helper returned without telling its caller whether the line had ever gone ready, so every command in the display chain proceeded as if the controller had responded. In the field this produced a pathological failure: a single wake spent roughly **three minutes** retrying — dozens of consecutive three-second timeouts — kept the panel powered the whole time, drew nothing, and then reported the refresh as **successful**, so the cached image and the stored fingerprint were both updated for a picture that was never displayed. The wait helper now returns a result, with a short 250 ms timeout for ordinary commands and a longer 3 s allowance only at startup, and every step in the chain — register writes, device info, VCOM, temperature, power-on, frame upload, and the GC16 refresh — propagates failure and releases the SPI bus cleanly on the way out. Device info is validated as well, so a controller returning nonsense geometry or an invalid image-buffer address is caught at initialisation instead of corrupting an upload. A wedged panel is now detected in a fraction of a second rather than minutes, which on a battery device is the difference between a bad wake and a flat battery.

* **A failed panel gets one clean recovery attempt, and an honest result either way** — when the display chain fails, the driver performs a single bounded recovery: it releases both chip selects, tears the SPI bus down, power-cycles the panel rails, re-initialises the controller from scratch, and retries the upload and refresh exactly once. If that succeeds the wake proceeds normally. If it does not, the failure is logged plainly and reported as a failed draw — and, critically, the SD cache is **not** committed and the stored image fingerprint is **not** updated, so the next wake retries rather than believing it is already showing the right picture. The same rule now applies to the slot-carousel path: the cache is only written after the panel confirms it drew.

* **Stalled image downloads are abandoned instead of hanging the wake** — a download that opened successfully and then stopped producing data, such as a half-open connection or a server that accepted the request and went away, would wait indefinitely. The body reader now tracks when it last made progress and aborts after 15 seconds without new bytes, logging how far it got, and responses too short to be a valid image are rejected outright. Combined with the deferred NTP work and fast HRDY failure detection, every phase of a wake is now bounded.

* **Cache clearing no longer runs on the async network task** — the *Clear image cache* button deleted every cached file directly on the AsyncTCP callback, which is exactly where long blocking work must not happen: a small stack, no allowance for multi-second I/O, and on the reTerminal E1003 the SD card shares its SPI bus with the display, so the deletion could collide with a panel transaction. The request is now handed to the main loop and returns `202 Accepted` immediately (or `409` if a clear is already running), with the portal reporting the outcome. As a side benefit the SD work and the panel refresh now run on the same task and can no longer interleave on the shared bus. The delete loop also yields between files so a large cache cannot starve the watchdog.

* **Cached images are re-verified before they are trusted** — an entry read back from the SD cache has its CRC32 recomputed and its format re-validated before it is decoded. A cache file that has been truncated or corrupted is freed, evicted, and logged, and the frame falls back to a fresh download instead of drawing garbage or failing the wake.

* **Gallery countdown labels are shown again** — the *fresh for* and *expires in* labels on gallery cards had been left blank, so photos with a pending expiry or inside their freshness window gave no indication of how long they had left. Both are calculated again and rendered compactly (days and hours, hours and minutes, or minutes as appropriate), with no label shown for photos that have no deadline or whose deadline has already passed.

* **Smaller correctness fixes across the site and the frame** — an upload with a malformed lifetime value now returns a clear error instead of silently making the photo permanent, matching the behaviour the edit form already had. A wake whose cached image fails to draw and whose retry returns *keep* is reported as skipped rather than as a failed draw, so it no longer distorts reliability statistics. Image-processing failures return a fixed message to the caller with the detail logged server-side rather than echoing the raw exception. Archive import ignores files that no sidecar references. A configuration defining more than one user is now rejected at load with a clear error instead of silently hiding the site-administration surface. The legacy `tools/epaper-prep-gray16.py` cloud uploader is marked deprecated.

## [1.22.0] - 2026-07-23

### Added

* **Visual alert — full-screen pulsing color overlay (#42)** — a new `visual_alert` button action raises a strong ambient visual cue: a full-screen color overlay on `lv_layer_top()` that `breathe`s, `blink`s, or shows `solid`, to grab attention across the room (e.g. a critical threshold). Symmetric with the `beep` action, so it works from every trigger source (buttons, swipe, boot, timer expire, and MQTT triggers) — the energy use case is simply an MQTT trigger with an `[expr:...]` threshold firing this action, and pairs with `beep` for a coordinated audio+visual alarm. The action is self-describing: `op` (`start`/`stop`), a **bindable** `color` (default red, so `[expr:...]` can pick red/amber), `pattern` (default breathe), `period_ms` (default 800), `intensity` (max opacity 1–100, default 100), and `duration_ms` (0 = persist until stopped). Raising an alert wakes the screen first; it clears on `stop`, a duration timeout, or a tap. Exposed in the pad editor action list and as a new control-gated MCP tool `visual_alert`. Gated behind `HAS_DISPLAY` (graceful no-op on headless boards, which can still pair `beep` for an audio-only alarm). New files `src/app/visual_alert.{h,cpp}`; host coverage in `tests/test_action_parse.cpp` and `tests/test_action_bindings.cpp`. See [docs/pad-editor-guide.md](docs/pad-editor-guide.md) and [docs/mcp-guide.md](docs/mcp-guide.md).

  As part of this, MQTT topics referenced by **binding tokens inside button tap / long-press actions** (e.g. the bindable visual-alert `color`, or an `[mqtt:...]` in a notification field) are now discovered and subscribed by the pad scan — previously such tokens only resolved to live data if the same topic happened to be referenced elsewhere on the pad.

* **Button action confirmation (#39)**: Normal pad buttons can now require an explicit Cancel/Confirm prompt before either their tap or long-press action list runs. The setting is opt-in per button, supports optional custom prompt text, and auto-cancels after 10 seconds; confirming runs the complete ordered action list, while cancellation runs none of it. Widget-owned interactions and programmatic MCP `press_button` calls remain outside the confirmation flow. Active prompts are cancelled when the screen changes. The pad editor, shared validator, MCP authoring manifest, and user guides expose the new `confirm` and `confirm_text` fields.

* **Hardware JPEG screenshots on ESP32-P4 (#41)** — `GET /api/screenshot` now defaults to hardware-encoded JPEG with YUV420 subsampling on ESP32-P4 boards, avoiding the RGB565-to-BGR888 conversion and substantially reducing response size. Non-P4 boards retain the existing 24-bit BMP default. Callers can select `?format=bmp|jpg` and set JPEG quality with `?quality=1..100` (default `85`); hardware encode failures transparently fall back to BMP. The web portal's Display category now separates Brightness from Screen Preview, where users can switch the active screen and capture or refresh an on-demand preview without loading a framebuffer when the fragment opens.

* **Live binding preview — resolve `[scheme:params]` tokens against live data without saving** — both the MCP server and the web portal can now show what a binding *actually* resolves to on the device right now, instead of editing a throwaway label and reading it off the screen. A new authoring-gated MCP read tool **`resolve_bindings`** takes an array of binding strings and/or a proposed `button` object (its bindable `label_*` / `*_color` / `btn_state` / `widget_data_binding[_2..4]` fields), plus an optional `screen` for that pad's `[pad:name]` context, and returns the resolved **values** (not a pixel render — use `GET /api/screenshot` for visuals). In the pad editor, every bindable field that holds a binding shows its **live resolved value inline**, right after the field's **fx** hint (and, for colors, a resolved swatch), powered by the new **`POST /api/pad/resolve`** endpoint; values resolve when the dialog opens and refresh as bindings are edited, and clicking a value forces a fresh reading. Because `binding_template_resolve()` is LVGL/main-task only, resolution is deferred to the main loop through a neutral, `HAS_MCP`-independent bridge (`src/app/main_loop_bridge.{h,cpp}`, extracted from `web_mcp`); the tool and the endpoint share one resolver (`src/app/pad_resolve_request.{h,cpp}` + `pad_resolve()` in `pad_binding.cpp`). New files `pad_validate.{h,cpp}`, `pad_resolve_request.{h,cpp}`, `main_loop_bridge.{h,cpp}`; host test `tests/test_pad_binding.cpp` covers `pad_resolve`. See [docs/mcp-guide.md](docs/mcp-guide.md) and [docs/pad-editor-guide.md](docs/pad-editor-guide.md).

* **Network activity bindings — subtle visual cues for live network traffic** — a new `net` binding scheme (`src/app/net_binding.{h,cpp}`) exposes live network / transport activity so labels, icon colors, and widget inputs can react whenever the device sends or receives data. A tiny lock-free tracker (`src/app/net_activity.{h,cpp}`) records the last-activity timestamp per channel from any task (a single aligned 32-bit store, no mutex), and the scheme reads it on the LVGL task like every other binding. Channels: `portal` (inbound web portal HTTP), `mcp` (inbound MCP calls), `mqtt_rx` / `mqtt_tx` (inbound / outbound MQTT), `mqtt` (either MQTT direction), `http` (outbound HTTP client — image fetch and Home Assistant REST), `ble` (BLE HID reports), `ota` (firmware flash writes), and `any` (aggregate). `[net:channel]` returns `1` when the channel was active in the last ~400 ms else `0`; `[net:channel;age]` returns milliseconds since the last activity (capped at `999999`). Typical use is an icon color such as `[expr:[net:any]?"#22c55e":"#334155"]` for a device-wide network heartbeat. Instrumentation hooks are single, low-cost marks at the existing choke points (`portal_auth_gate`, `mcp_dispatch`, the MQTT publish/receive paths, the image-fetch and HA HTTP requests, the BLE notify path, and both OTA writers); the tracker always compiles (even headless), while the `net` scheme is gated by `HAS_DISPLAY`. The pad-editor binding help and client-side validator gain the `net` scheme, and a host-native unit test (`tests/test_net_activity.cpp`) covers the age/window/rollover/aggregate logic. See [docs/pad-editor-guide.md](docs/pad-editor-guide.md).

### Fixed

* **MCP portal copy actions work over plain HTTP (#40)**: The generated-token and VS Code configuration copy buttons now use the portal's fallback clipboard path when the browser blocks the secure-context Clipboard API on a LAN address. Copy failures show an error instead of silently doing nothing. After a token is generated, the current page also injects it into the ready-to-paste VS Code `mcp.json` snippet and warns that the configuration contains a live secret. The token remains write-only: it is never returned by `GET /api/config`, and reloading the page restores the `YOUR_TOKEN_HERE` placeholder.

* **MQTT topics from MCP-authored bindings now subscribe immediately (#37)** — adding an `[mqtt:...]` binding (directly or via a pad-level `[pad:name]`) through the MCP tools (`set_button` / `set_buttons` / `set_pad`) previously did not subscribe the topic, so the widget showed `---` until the pad was re-opened and re-saved in the portal. The MCP save path now runs the same `mqtt_sub_store_subscribe_all()` reconcile the portal save does (on the main loop, after the write persists), so newly referenced topics start flowing right away. Additionally, the live-preview resolve path (`resolve_bindings` / `POST /api/pad/resolve`) lazily subscribes to any MQTT topic a binding references so a **not-yet-saved** binding can resolve: the first preview typically shows empty (`---`) because the retained/live message is asynchronous, so the editor treats an empty *or* `---` result as unresolved and retries a couple of times (~1 s apart) until the value fills in. Lazy preview subscriptions are reconciled/reclaimed by the next `subscribe_all()` (mark-and-sweep), so they do not accumulate. New `mqtt_sub_store_ensure_subscribed()` / `mqtt_sub_store_ensure_binding_subscribed()`; affects `mqtt_sub_store.{h,cpp}`, `mcp_tools_pads.cpp`, `pad_binding.cpp`, and the pad-editor web assets.

* **Web portal pad save now uses the authoritative validator; nested `[pad:]` bindings rejected** — the pad-config save path (`POST /api/pad`) previously ran only a thin grid-bounds check and accepted binding tokens the MCP tools would reject, so a bad binding could be persisted from the portal and fail silently at render time. Both front-ends now validate through one shared `pad_validate()` (`src/app/pad_validate.{h,cpp}`, extracted from `mcp_tools_pads.cpp`): unknown binding schemes, bad health keys, over-long fields, malformed widget config, and — new — a pad-level `[pad:name]` binding whose value itself contains another `[pad:...]` token (which the engine refuses to resolve and renders blank) are all rejected up front with a clear message. The portal keeps its intentional off-grid behavior (buttons outside a shrunken grid are hidden and reappear when it grows) via a `tolerate_offgrid` flag, while MCP authoring stays strict so a mis-placed button is caught. The `[pad:name]` scheme's `get_capabilities` entry documents the one-level limit. Affects `mcp_tools_pads.cpp`, `web_portal_pad.cpp`, `pad_binding.cpp`.

* **Dynamic color bindings in label styles now apply and update** — the `color:` sub-field of a label style DSL (`label_top_style` / `label_center_style` / `label_bottom_style`) now accepts a full `[scheme:...]` binding and updates live, matching the button's own `fg_color` behavior (issue #36). Previously a binding-valued `color:` was resolved once at config load with a hex parser, failed, and was silently discarded — the label fell back to the static foreground color and never reacted. The style DSL parser is now bracket- and quote-aware when splitting on `;` (so a binding color containing `;` or quoted `:` survives), captures the raw binding token per label, and registers it as a runtime color binding resolved every poll cycle (new `RuntimeColorBinding` targets for the top/center/bottom labels). A per-label color — static or bound — now takes precedence over `fg_color` (this also fixes a latent bug where a static per-label `color:` was clobbered by a bound `fg_color`), while the mono-icon recolor still tracks `fg_color`. The label-style length cap was raised from 64 to 128 (editor input 127) to avoid mid-binding truncation, and the parser was extracted to `src/app/label_style.cpp` with a host-native test (`tests/test_label_style.cpp`). Affects `pad_config.{h,cpp}`, `label_style.cpp`, `pad_screen.h`, `pad_tile_builder.cpp`, `pad_screen_poll.cpp`, `mqtt_sub_store.cpp`, `mcp_tools_pads.cpp`, and the pad-editor web assets. See [docs/pad-editor-guide.md](docs/pad-editor-guide.md).

## [1.21.0] - 2026-07-01

This release turns every board into an **AI-controllable device**: a built-in **Model Context Protocol (MCP) server** lets a local LLM client (Claude Desktop, Cursor, VS Code Copilot Chat, …) both inspect and control the device through chat — read live status, sensors, and health; navigate screens and press buttons; author pads; adjust device settings, timers, volume, and notifications; and drive the specialized device classes (Shutter Tester, Darkroom Timer, Coffee Scale) end to end. The MCP surface is off by default, STA-mode only, and gated behind a hardware-RNG bearer token with layered opt-in toggles for control and pad authoring. Alongside MCP, this release adds two new device-level automation surfaces — **MQTT-triggered actions** and **hardware (GPIO) button actions** — plus a **Home Assistant Service** button action, a substantially upgraded **bar chart widget** (up to four bars, per-bar captions, gauge-style scale options), **sparkline line separation**, configurable **button content padding**, and a batch of MIPI-DSI panel sleep/wake fixes for the jc1060p470c.

### Added

* **Configurable button content padding** — buttons gain a **Padding** setting (0–50 px, firmware default 4) that controls the inset between the button border and all of its content — the top/center/bottom labels, the icon, and any widget — so left/right-aligned labels no longer crowd the border or rounded corners and widgets can be given more breathing room. Like border width and corner radius, it cascades **button override → device Button Defaults → firmware default** and shows a **↩** reset link when a button overrides the inherited value. The field is a plain integer (no binding templates) stored as `content_pad` on both the per-button config and the device Button Defaults JSON (`GET/POST /api/button-defaults`), and the pad-editor preview mirrors the inset for WYSIWYG. Internally the value drives the tile's LVGL `pad_all` (which the content-aware widgets — gauge, sparkline, bar chart, table — already honor via the content area), the label widths, the icon-left and tap-overlay insets, and the list / numeric-rocker widgets were switched from a hardcoded 4 px assumption to the tile content area so they inset consistently. The legacy fixed `TILE_PAD_PX` constant is removed. Affects `pad_config.{h,cpp}`, `button_defaults.cpp`, `button_defaults_component.cpp`, `mcp_tools_pads.cpp`, `pad_tile_builder.cpp`, `list_widget.cpp`, `numericrocker_widget.cpp`, and the pad-editor web assets. See [docs/pad-editor-guide.md](docs/pad-editor-guide.md).
* **MCP server — connect a local AI assistant to inspect and control the device** — every board can now expose a built-in **Model Context Protocol (MCP)** server so a local LLM client (Claude Desktop, Cursor, VS Code Copilot Chat, Continue, …) can both read and control the device through chat ("what's my device status?", "press the kitchen-lights button", "switch to the dashboard screen", "reboot it"). The server is a single `POST /mcp` JSON-RPC 2.0 endpoint implementing the MCP **Streamable HTTP** transport (protocol `2025-06-18`, JSON-only responses, stateless — no session id), with `initialize` / `tools/list` / `tools/call` / `ping` and `202`-acknowledged notifications. It is **off by default** and opt-in from a dedicated **MCP Server** page under the portal's **Connectivity** category: an enable toggle, a separate control toggle, a pad-authoring toggle, and a "generate token" button, alongside sample assistant prompts and a ready-to-paste VS Code `mcp.json` snippet (pre-filled with the device endpoint). A dedicated bearer **token** is minted server-side with the hardware RNG (`esp_fill_random`, 128-bit / 32 hex chars), returned exactly once at generation and never echoed afterward (`/api/config` reports only whether a token is set); the gate fails closed (enabled with no token → all requests refused) and compares the token in fixed-length, branch-free constant time. The endpoint is **STA-mode only** (inert in AP/setup mode → `404`), performs Origin validation (any browser `Origin` is rejected; native clients send none), and leaves the global CORS allow-list untouched. An extensible registry (`REGISTER_MCP_TOOL`, `mcp_tool_registry.{h,cpp}`) lets any translation unit self-register a tool; core board-agnostic tools live in `mcp_tools_core.cpp` and device-class tools aggregate through `mcp_components.cpp`. **Read tools** (always available once enabled): `get_device_status`, `get_health`, `get_sensors`, plus `list_screens` / `get_current_screen` / `list_pads` / `get_pad` on display boards. **Control tools** (hidden and refused unless the control toggle is on): `press_button`, `set_screen`, `set_backlight`, `wake`, and `system_command` (`reboot` / `wifi_reconnect` / `screensaver`). **Authoring tools** (hidden and refused unless the pad-authoring toggle is on; display boards only) let an assistant build pads: `get_capabilities`, `get_pad_blocks`, and `validate_pad` (read-only), plus `set_button` / `set_buttons` / `set_pad` / `remove_button` / `clear_pad` — pads are addressable by index or friendly name, and writes are validated before being persisted on the main loop (last-write-wins per pad). Control and authoring tools never touch `action_dispatch`, LVGL, the display manager, or blocking I/O on the async web task — they enqueue to the main `loop()` (spinlock slot + binary semaphore, bounded ~2 s wait) and `reboot` is deferred behind a short grace period so the JSON-RPC response flushes before `ESP.restart()`. The whole feature is gated by a new `HAS_MCP` compile-time flag (default `true`, independent of `HAS_DISPLAY`); building with `HAS_MCP false` compiles it out entirely (no endpoint, no portal page, ~26 KB flash saved on a constrained board). Because MCP clients send `Accept: application/json, text/event-stream`, the route uses a custom `AsyncWebHandler` (the stock callback handler rejects event-stream requests via `isHTTP()`). New modules `src/app/web_mcp.{cpp,h}`, `src/app/mcp_tool_registry.{cpp,h}`, `src/app/mcp_tools_core.cpp`, `src/app/mcp_tools_pads.cpp`, `src/app/mcp_components.cpp`, and the portal component `src/app/components/mcp_component.cpp` + `src/app/web/mcp.fragment.html`. See [docs/mcp-guide.md](docs/mcp-guide.md).
* **Shutter Tester MCP tools — inspect and drive the shutter tester from an AI assistant** — `IS_SHUTTER_TESTER` boards (e.g. `jc4880p433-shutter`) now register a set of device-class MCP tools so a local LLM client can read live shutter results and run the tester through chat, on top of the board-agnostic MCP core. **Read tools**: `get_shutter_status` (active preset/sensors/sample rate, comparison target speed + lock, freeform/guided session state, alignment readout, and the latest measurement with per-sensor health), `get_shutter_history` (rolling history of recent measurements), `get_shutter_waveform` (the latest capture's per-sensor ADC waveform, decimated min-per-bucket so the exposure pulse stays visible while the payload stays bounded — tunable via `MCP_SHUTTER_WF_MAX_POINTS` / `MCP_SHUTTER_WF_MAX_SENSORS`), `list_shutter_sessions` / `get_shutter_session` (saved-session manifest, and one session's metadata plus a `detail_url` — the full per-shot record with per-sensor waveforms is large, so it is fetched by streaming `GET /api/sessions/{id}` rather than parsed on the web task), and `list_shutter_tests` / `get_shutter_test` (guided-test script definitions). **Control tools** (gated by the MCP control toggle): a single `shutter_control` command mapping 1:1 onto the shutter `ButtonAction` ladder — target speed (`set` / `adjust` / `toggle_lock`), sessions (`sess_start/stop/toggle/discard`), guided runs (`guide_start/stop/skip/redo`), and capture (`align_start/stop`, `recalibrate`) — plus `delete_shutter_session` (destructive). **Authoring tool** (gated by the MCP pad-authoring toggle): `set_shutter_tests` overwrites the guided-test script file. Control commands build a `ButtonAction` and defer to the main loop via `mcp_control_dispatch()` (never dispatching actions or touching LVGL on the web task); reads run inline on mutex-protected snapshot getters. The `shutter_control` description guides the assistant through the hands-on capture workflow — align the camera over the sensors, then the user *physically fires the shutter* for each measurement (there is no per-shot command); results are polled from `get_shutter_status` / `get_shutter_history`. All tool code lives in `src/app/device_classes/shutter_tester/mcp/mcp_tools_shutter.cpp`, gated `HAS_MCP && IS_SHUTTER_TESTER` and aggregated through a single `#if IS_SHUTTER_TESTER` include in `mcp_components.cpp`, so non-shutter firmware compiles none of it. The shared MCP tool-registry capacity was raised from 32 to 48 to give device classes headroom. See [docs/mcp-guide.md](docs/mcp-guide.md).
* **Darkroom Timer MCP tools — inspect and drive the darkroom timer from an AI assistant** — `IS_DARKROOM_TIMER` boards (e.g. `jc4880p433-darkroom`) now register a set of device-class MCP tools so a local LLM client can read live darkroom state and operate the enlarger through chat, on top of the board-agnostic MCP core. **Read tools**: `get_expose_status` (single-exposure timer state, dry-down-compensated effective time, countdown remaining/elapsed, relay state), `get_strip_status` (f-stop test-strip sequencer state, base time / step interval, current-phase timing, estimated total time, and the per-segment cumulative/incremental/offset table), `get_meter_status` (Lref + Zone V inputs, bright/dark lux, computed SBR + recommended grade/time, and magnification-compensation readings), `get_relay_config` (the enlarger/safelight relay action object), and `list_prints` / `get_print` (saved print-session manifest with summary fields + a `detail_url`, and one print's full record — exposure fields, metering context, test-strip segments, notes, star — streamed individually from `GET /api/prints?id=ID`). **Control tools** (gated by the MCP control toggle): `expose_control`, `strip_control`, and `meter_control` each map 1:1 onto their engine's `ButtonAction` command ladder (start/stop/pause, focus, dry-down, base/step/segment/countdown/pause setters, sensor reads, magnification), plus `relay_control` (enlarger/safelight on/off), `print_control` (star/unstar the most recent print), and the destructive `delete_print` / `delete_all_prints`. **Authoring tools** (gated by the MCP pad-authoring toggle): `set_print` edits any saved print's notes/star by id (unlike `print_control`, which only stars the most recent print), and `set_relay_config` writes the relay action configuration. Control commands build a `ButtonAction` and defer to the main loop via `mcp_control_dispatch()` (never dispatching actions or touching LVGL on the web task); reads run inline on lock-free engine snapshot getters newly added to `expose_timer` / `test_strip` / `meter`. The control-tool descriptions also carry hands-on workflow guidance so an assistant coordinates with the user — e.g. `meter_control` takes sensor reads one at a time (the single probe is repositioned between readings), and `expose_control` / `strip_control` confirm the paper/mask setup before a real exposure. All tool code lives in `src/app/device_classes/darkroom_timer/mcp/mcp_tools_darkroom.cpp`, gated `HAS_MCP && IS_DARKROOM_TIMER` and aggregated through `mcp_components.cpp`. See [docs/mcp-guide.md](docs/mcp-guide.md).
* **MCP core config tools — read and adjust device settings, notifications, volume, and timers from an AI assistant** — the board-agnostic MCP surface gains six tools (in `src/app/mcp_tools_config.cpp`) so an assistant can manage the same knobs a user sets in the web portal, not just pads. **Read tools**: `get_config` returns the current device settings (device name, network, MQTT/Home Assistant, power/transport, display + screen saver, audio) with secrets redacted to `<field>_set` booleans (passwords and tokens are never returned); `get_component_config` returns the saved JSON for one auxiliary feature — `timers`, `swipe`, `boot`, `button-defaults`, `hw-buttons`, or `mqtt-triggers` — reading it verbatim from the Storage facade (only components compiled into the board are accepted). **Control tools** (gated by the MCP control toggle): `notify` shows a message bubble on the screen (empty text dismisses it); `set_volume` sets (0–100) or adjusts (signed delta) the speaker volume; `timer_control` drives the three on-screen timers (`start`/`stop`/`toggle`/`pause`/`resume`/`reset`/`lap`/`set`/`adjust`, seconds for set/adjust); and `set_config` writes a curated, SAFE subset of device settings that apply **live without a reboot** — device name, backlight brightness, the `screen_saver_*` group, `mqtt_publish_interval_seconds`, `mqtt_publish_scope`, and `audio_volume`. WiFi/MQTT/HA credentials, operating mode, and security toggles are intentionally **not** writable over MCP (they can disconnect the transport carrying the request or lock the assistant out) and stay in the web portal. `notify`, `set_volume`, and `timer_control` build a `ButtonAction` and reuse the shared action-dispatch path; every control tool defers to the main loop via `mcp_control_dispatch()` (never touching `action_dispatch`, LVGL, or NVS on the web task). `set_config` parses its request on the web task into a PSRAM struct (the 192-byte screen-saver wake binding does not fit the 256-byte control slot) and applies it on the main loop, where screen-saver fields take effect live because the screen saver reads the same `DeviceConfig` instance. Tools self-gate on board capability (`notify`/`timer_control` need a display, `set_volume` needs audio). See [docs/mcp-guide.md](docs/mcp-guide.md).
* **MCP `set_component_config` + capability advertising** — the auxiliary-feature surface is now symmetric: `set_component_config` is the write counterpart of `get_component_config`, overwriting one feature's configuration (`timers`, `swipe`, `boot`, `button-defaults`, `hw-buttons`, `mqtt-triggers`) with a full-replacement `config` object. Unlike the portal's raw save paths, the write is **structurally validated** first — correct root/array shapes, action lists capped at `MAX_BUTTON_ACTIONS` with a non-empty `type` each, per-board count limits (`TIMER_COUNT`, `NUM_HW_BUTTONS`, `MAX_MQTT_TRIGGERS`), and non-wildcard MQTT trigger topics — and rejected with a reason if malformed, so an assistant cannot silently corrupt a feature. Read and write share one board-accurate component table (single source of truth), the serialized config is size-checked against each loader's cap, and the save is deferred to the main loop via `mcp_control_dispatch()` (PSRAM buffer, pointer+len, freed after `*_save_raw`). `set_component_config` is gated by the MCP control toggle. Separately, `get_capabilities` now emits a `device_config` section advertising `set_config`'s writable fields and the read/write component list, so an authoring client discovers the non-pad configuration surface from the manifest instead of probing each tool. `mqtt-triggers` read/write now gate on `MQTT_TRIGGERS_ENABLED` (matching the compiled feature) rather than `HAS_MQTT`. See [docs/mcp-guide.md](docs/mcp-guide.md).
* **MQTT-triggered actions** — a new device-level surface dispatches action lists when a matching MQTT message arrives, with no button, swipe, or screen involved. Each trigger pairs a topic with an optional exact-value filter and up to three sequential actions (the same action model as buttons, swipe gestures, boot, and timer-expire actions). When a subscribed topic receives a message, the firmware compares the payload against the filter (empty filter = match any payload) and, on a match, runs the trigger's actions. Triggers are edited from a new **MQTT Triggers** page in the web portal (`GET`/`POST /api/component/mqtt-triggers/config`) and persist to `/config/mqtt_triggers.json`; subscriptions are (re)established on every MQTT (re)connect. Wildcard topics (`#`, `+`) are rejected so each trigger targets one exact topic. The match runs inside the MQTT receive callback but only sets a per-trigger pending bit under a short spinlock — the actions themselves are dispatched from the main `loop()` via `action_list_dispatch()`, keeping the receive path non-blocking. The feature is compiled whenever `HAS_MQTT && (HAS_DISPLAY || HAS_BUTTON)`, so headless boards with a physical button (e.g. `esp32c3-withsensors`) can drive MQTT, BLE-HID, audio, and system actions, while e-paper / display-less + button-less boards (which keep MQTT but no action subsystem) exclude it entirely. Trigger capacity is `MAX_MQTT_TRIGGERS` (default 8, lowered to 3 on non-PSRAM boards); the config cache is allocated through the shared `config_psram_alloc()` helper (PSRAM-preferred with automatic SRAM fallback). New module `src/app/mqtt_triggers.{h,cpp}` and portal component `src/app/components/mqtt_triggers_component.cpp`. See [docs/web-portal-guide.md](docs/web-portal-guide.md) and [docs/dev/web-portal.md](docs/dev/web-portal.md).
* **Bar chart widget — multi-bar rendering, per-bar captions, and gauge-style scale options** — the bar chart widget is brought to parity with the multi-ring gauge, gaining several capabilities in this release. **Up to four bars** render in a single button: three optional **Bar 2 / 3 / 4 data binding** fields (`widget_data_binding_2`/`_3`/`_4`, reusing the framework-wide multi-binding plumbing) each add a bar when non-empty, every bar owns its **own track** (background, gridlines, and marker scoped to a single bar) with the tracks spread evenly across the full extent (columns when vertical, stacked rows when horizontal) at a fixed 6 px gap, and each bar has its own bindable fill color (**Bar 1–4 color**, `widget_bar_color`/`widget_bar_color_2`/`_3`/`_4`, defaulting to green/blue/purple/orange). **Bar width %** sets each bar's thickness *within its own column* (centered), so thin bars stay distributed instead of clustering. Each bar can show its **own caption** — four bindable **Bar 1–4 caption** fields (`widget_bar_label`/`_2`/`_3`/`_4`, 63 bytes each) resolve through the binding engine so a caption can mix static text with live data (e.g. `Solar [mqtt:home/solar;power;%.0f]W`), a literal `\n` becomes a line break for multi-line captions, and an optional **Caption size** field (`widget_bar_label_size`, 0 = auto) pins the caption strip to an exact pixel size (width in horizontal mode, height in vertical). Captions are colored to match their bar's fill, hidden when empty, re-resolve every tick, and render beneath each bar (vertical, centered) or in a strip to the left of each row (horizontal, right-aligned and vertically centered on the row). A shared scale drives three **gauge-style options**: **Zero-Centered** (`widget_bar_zero_centered`) anchors the fill at the scale's zero point so signed values grow in both directions (pair with a negative minimum, e.g. min `-5000` / max `5000`, for net power flow); **Gridlines** (`widget_bar_ticks`, 0–20) draw evenly spaced scale lines with a configurable width (`widget_bar_tick_width`) and bindable color (`widget_bar_tick_color`); and a **Target Marker** (`widget_bar_marker_value`, bindable) overlays a setpoint line with an optional shaded **Target Zone** band sized as a percentage of the range (`widget_bar_marker_zone_pct`), the marker width (`widget_bar_marker_width`) and marker/zone colors (`widget_bar_marker_color`, `widget_bar_marker_zone_color`) all configurable and bindable. Mirroring the multi-ring gauge's dual-ring mode, two **Dual Binding** toggles — **Dual Binding Bar 1 and 2** (`widget_bar_dual_binding_pair_1`) and **Dual Binding Bar 3 and 4** (`widget_bar_dual_binding_pair_2`) — collapse slots 1/2 and 3/4 into a single center-anchored bar when the partner slot is bound: the lower-index (near) bar owns the shared track and grows from the zero baseline toward the minimum while keeping its normal caption side (left horizontally, bottom vertically), and the higher-index (far) bar's fill is hosted inside the same track, grows toward the maximum, and shows its caption on the opposite end (right/top) — a `CAPTION1 ──‖████──‖ CAPTION2` layout horizontally or a stacked top/bottom layout vertically, with both halves scaling on the full `min..max` range (0 fixed at the baseline, so a symmetric look needs a negative minimum) while keeping their own bindable color and caption and leaving the target marker on the absolute scale. Bars that meet the zero baseline — both dual halves and single zero-centered bars — square off their baseline corners for a flat seam there while their outer ends keep the normal rounded corners. All new objects parent to their bar track so they clip to its bounds and reuse the widget's existing color-cache/change-detection pattern, so the render path is untouched when nothing changes. Single-bar, caption-less configurations render identically to before (every new field defaults to off/empty). Configured in the pad editor's **Bar Chart Settings**; see [docs/pad-editor-guide.md](docs/pad-editor-guide.md).
* **Sparkline line separation** — a new **Line Separation** setting (0–6 px, default 0 = off) in the Sparkline widget's Line Style section spreads multi-line charts vertically so lines with near-identical values no longer draw on top of each other. When enabled on a widget with more than one line, each line is nudged by a symmetric per-line offset (two lines fan out by ±offset, three lines by −offset / 0 / +offset) computed in `sparkline_rebuild_points()` and re-clamped into the chart; the current-value dot and min/max markers derive from the same pixel positions, so they shift with their line and stay connected. Reference lines and the Y-axis scale are unaffected (they map values independently). The offset trades a couple of pixels of value accuracy for guaranteed visibility, so it defaults off and existing pads render unchanged. Configured via `widget_sparkline_line_offset`. See [docs/pad-editor-guide.md](docs/pad-editor-guide.md).
* **Binding length guidance in the pad editor** — bindable fields with a shorter character limit (e.g. a sparkline line label or gauge min/max, capped at 63 bytes) now help the user when a binding does not fit instead of silently truncating it. When such a field is typed to its maximum length while it contains a `[` binding token, an inline amber hint appears on its own full-width line below the field pointing to **named pad bindings** as the fix: define the long `[mqtt:…]` topic once in the pad's **Bindings** list and reference the short `[pad:name]` alias in the constrained field. The hint is purely client-side (a delegated `input` listener scoped to the pad-edit dialog plus a re-scan when the dialog reopens, so stale hints clear), and the binding-help overlay's **Pad bindings** section gains a matching note explaining the same long-topic workaround.
* **Home Assistant Service button action** — a new `ha_service` button/swipe/boot/timer action calls any Home Assistant service over the REST API (`POST /api/services/<domain>/<service>`), letting a button toggle a light, run a scene, open a cover, etc. without a round-trip through MQTT. The HA base URL and a long-lived access token are configured once on the portal's **Home Assistant** page (`ha_url` / `ha_token` in `/api/config`, persisted to NVS); HTTPS targets are accepted (certificate not verified). In the action editor, the action takes an **Entity ID** (e.g. `light.living_room` — the service domain is derived from the text before the first `.`), a **Service** (e.g. `toggle`, `turn_on`), and an optional **Service Data (JSON)** object merged into the request body alongside `entity_id`. The call is dispatched from the UI task into a single-slot deferred queue and executed on the main `loop()` (via `action_dispatch_loop()`), so the HTTP request never blocks the LVGL render path; the new `ha_service.{h,cpp}` sender is compiled whenever `HAS_DISPLAY || HAS_BUTTON`. HA service calls are currently dispatched only on boards with a display (the `action_dispatch_loop()` drain is gated behind `HAS_DISPLAY`). The fields are stored literally (no binding-template resolution). See [docs/ha-integration-guide.md](docs/ha-integration-guide.md#service-actions-rest-api) and [docs/pad-editor-guide.md](docs/pad-editor-guide.md).

* **Hardware button actions** — physical GPIO buttons declared by a board can now run configurable tap and hold action lists, reusing the same action model as on-screen buttons, swipe gestures, and boot/timer actions. Boards opt in from `board_overrides.h` by setting `NUM_HW_BUTTONS` and declaring a `HW_BUTTON_DEFS[]` array of `{ pin, active_low, label }` entries (with an optional `HW_BUTTON_HOLD_MS` hold threshold, default 500 ms); the new interrupt-plus-debounce driver (`src/app/hw_buttons.{h,cpp}`) detects tap-vs-hold and dispatches up to three sequential actions per gesture through the shared `action_list_dispatch()`. Per-button tap/hold lists persist to `/config/hw_buttons.json` (`src/app/hw_button_config.{h,cpp}`) and are edited from a new **Hardware Buttons** page in the web portal (`GET`/`POST /api/component/hw-buttons/config`), which lists each declared button by label and GPIO. The feature is independent of `HAS_DISPLAY`, so headless boards (e.g. `esp32c3-withsensors`, which now exposes its GPIO9 button) can trigger MQTT, BLE-HID, audio, and system actions; display-only action types (screen, brightness, notify, timer) degrade to a logged no-op on screenless boards, and the portal page shows a note when the device has no display. The action subsystem (`action_dispatch`, `action_list`, `action_parse`, `action_registry`) and the filesystem mount (`storage_mount()`) are now compiled whenever `HAS_DISPLAY || HAS_BUTTON`.
* **E-paper wake-cycle telemetry breakdown** — the per-wake timing budget now decomposes the previously opaque `crc_to_draw_ms` into three observable sub-steps so long-term trends are visible without a serial console: `resolve_ms` (the carousel URL/API redirect round-trip), `fetch_ms` together with `image_source` (`cache` or `download`, distinguishing an SD-cache hit from a full body download and timing whichever ran), and `draw_ms` (framebuffer upload + GC16 panel refresh). The fields are staged by the active board driver as each phase completes, retained across deep sleep in RTC memory, published in the `<base>/epaper/state` MQTT payload (with four new Home Assistant discovery sensors — URL Resolve, Image Fetch, Panel Draw, and Image Source), and surfaced in the portal status JSON. A CRC-skip wake reports zeros for all three since no fetch or draw occurs. Diagnostic `LOGI` lines also report the URL-resolve time and the panel power-on overlap wait on the reterminal-e1003-frame driver, making the warm-wake critical path measurable at the device.

### Changed

* **Action-list config caches moved to PSRAM with automatic SRAM fallback** — the four action-list-based config caches (hardware buttons, boot actions, swipe actions, timers) previously lived in static internal SRAM. They are now heap-allocated through a new shared helper, `config_psram_alloc(size_t, const char*)` (`src/app/config_psram.{h,cpp}`), which prefers PSRAM (`heap_caps_calloc` with `MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`) when `psramFound()` is true and transparently falls back to internal SRAM (`calloc`) on boards without PSRAM or if the PSRAM pool is exhausted. This reclaims roughly 9.3 KB of internal SRAM on the 13 PSRAM-capable boards while leaving behavior identical on non-PSRAM boards (`esp32c3-withsensors`, CYD-v2). Each module logs its placement once at boot under the `ConfigPSRAM` tag (e.g. "hw_buttons config: allocated 2528 bytes in PSRAM"), checks for allocation failure, and degrades gracefully — the getters return `nullptr` and every consumer (swipe dispatch, boot-action dispatch, and the hardware-buttons / boot-actions / swipe / timers portal pages) guards the dereference, so an out-of-memory board disables only the affected feature instead of crashing. The helper establishes a reusable pattern for future config caches. Affects `hw_button_config.cpp`, `boot_actions.cpp`, `swipe_config.cpp`, `timer_config.cpp`, and their consumers.
* **jc1060p470c UI scale lowered to the LARGE tier** — the 1024×600 Guition board now selects `UI_SCALE_LARGE` instead of `UI_SCALE_XLARGE` (in `src/boards/jc1060p470c/board_overrides.h`), a better fit for its panel size. Pad fonts shift from 18/24/36 to 14/24/32 (small/medium/large), the inter-button gap from 4 px to 3 px, and the icon height from 50% to 45% of button height. The other XLARGE board (`esp32-p4-lcd4b`, 720×720) is unchanged.
* **Gauge target zone drops the redundant edge ticks** — the gauge widget's target zone previously drew two boundary tick lines at the zone start and end *in addition to* the semi-transparent zone band and the center target tick, duplicating information the band's own edges already convey. The boundary ticks are removed so the gauge now matches the bar chart widget's cleaner model: a shaded zone band plus a single center marker tick at the target value. This is an internal rendering change only — no configuration, REST API, or web UI fields change (`widget_gauge_marker_tick_width`/`widget_gauge_marker_tick_color` still drive the center tick, and `widget_gauge_marker_zone_deg`/`widget_gauge_marker_zone_color` still define the band), so existing pads render unchanged apart from the missing edge ticks. Removing the per-ring `zone_ticks_lo`/`zone_ticks_hi` arrays also frees state and skips creating up to eight extra LVGL line objects per gauge. Affects `gauge_widget.cpp`.
* **Asset bundler treats `IS_*` device-class flags as one mutually-exclusive group** — `tools/minify-web-assets.sh` previously emitted `2^N` gzipped `#if`-guarded variants of each chunked web-asset bundle (one per combination of its unique chunk flags), treating the mutually-exclusive `IS_*` device-class flags as independent booleans and so generating combinations no board can ever match (e.g. `IS_SHUTTER_TESTER && IS_COFFEE_SCALE`). The variant generator now splits the flags into independent flags (`HAS_*`, still expanded `2^k`) and the device-class group (`IS_*`, expanded to `class_count + 1` exclusive branches — one per class plus a "none" branch), collapsing `portal.js` from 32 variants to 16 and `portal_all.css` from 8 to 4 while keeping per-board output byte-identical. Each positive class branch negates its siblings and the "none" branch negates all, so the emitted branches are provably exclusive and exhaustive (a misconfigured two-class board would match zero branches → a loud link error, never a silent duplicate). The old "max 5 unique flags" stopgap cap is replaced by a 32-variant backstop that only independent flags can drive toward, so adding further device classes no longer trips it. A new host guard `tests/test_asset_variant_matrix.sh` (wired into `tests/run_tests.sh`) brute-forces the full flag truth-table against the real generator to assert exclusivity and exhaustiveness without building any board. Resolves [#31](https://github.com/jantielens/esp32-macropad/issues/31).
* **Device-class action types expose a single `value_field` accessor** — the per-type `ActionTypeDef` binding hooks (`resolve_bindings`, `has_binding`, `substitute_step`) — each of which only ever targeted the device-class payload's single `value` field — are collapsed into one `value_field(ButtonAction&, size_t*)` accessor. Shared firmware in `action_registry.cpp` now implements binding resolution, the `[`-token scan, and `{step}` substitution generically against the returned field, so a new action type only declares where its bindable value lives. This removes duplicated boilerplate across the darkroom-timer, coffee-scale, and shutter-tester action types with no change to runtime behavior.

### Fixed

* **Sparkline current-value labels no longer slightly overlap** — the per-line current-value labels stacked in the right margin spaced themselves using the font's nominal line height (`+2 px`), which ignores label padding and the real glyph extent, so adjacent labels could touch or overlap by a pixel or two. The collision pass now measures the tallest rendered label box (`lv_obj_update_layout` + `lv_obj_get_height`, the same pattern already used for the min/max labels) and adds an explicit 3 px gap, so spacing matches what is actually drawn. The overflow path was also reworked: when the stack fits, it is shifted as a single block (preserving spacing) rather than clamping each label independently — the old per-label clamp could collapse two or three labels onto the same row when the chart was too short; when the stack genuinely cannot fit, labels are now distributed evenly across the available height instead of stacking. Affects `sparkline_redraw()` in `src/app/widgets/sparkline_widget.cpp`.
* **Sparkline current-value dot no longer detaches from a line that hugs the chart edge** — the per-line current-value dot sits at the line's rightmost vertex, but the chart container (`chart_area` in `src/app/widgets/sparkline_widget.cpp`) inherited a non-zero corner radius from the theme and ran with `clip_corner` enabled. When a data line ran flat along the top or bottom edge (e.g. a value pinned at its auto-scaled max), the rounded top-right corner wedge clipped the line's end *inside* the container, while the dot — a tile child that is not corner-clipped — overhung past the edge, leaving a visible gap. Lines crossing mid-height were unaffected. The container's radius is now forced to 0, so edge-hugging lines reach the corner and stay connected to the dot; rectangular child-clipping still confines lines to the tile.
* **`[pad:name]` bindings now work in Sparkline (and other stream) data bindings** — a named pad binding (e.g. `[pad:grid]`) worked in button labels but silently produced an empty line when used as a Sparkline **Data Binding**. History-based widgets attach to their data through a string-keyed stream lookup: `data_stream_rebuild()` registered each stream under the *expanded* template (`[pad:grid]` → `[mqtt:...]`), while the widget looked its stream up with the *raw* `[pad:grid]`, so the two keys never matched (`data_stream_find()` returned `DATA_STREAM_INVALID`). `PadScreen::buildTiles()` now expands `[pad:]` tokens in each widget's `data_binding[]` (via `pad_binding_expand()`) before `createUI()` runs, so both sides key off the same expanded string. Labels were unaffected because they resolve `[pad:]` live through the binding scheme rather than by stream key.
* **Gauge track/needle/tick color fields no longer accept silently-truncated input** — these three bindable color inputs in the pad editor advertised `maxlength="191"` but their firmware buffers are only 64 bytes (`CONFIG_BINDABLE_SHORT_LEN`), so a long binding entered in the portal was accepted by the browser then truncated on save. The frontend `maxlength` is lowered to 63 to match the backend (consistent with the gauge marker color fields), making the limit honest. For long MQTT-topic bindings that exceed 63 characters, define a `[pad:name]` named binding (191-char value) and reference it instead.
* **Washed-out colors after multi-hour screensaver sleep on jc1060p470c (active LC de-bias)** — on cheap IPS MIPI-DSI panels (JD9165 + HKC), holding the panel in hardware reset all night (`DISPLAY_HARD_RESET_ON_SLEEP`) still left the LC cells washed out for a few minutes after wake: power-down alone does not cancel the DC bias that accumulates in the cells, it only lets it relax slowly. The periodic sleep-refresh hook (`MipiDsiDriver::displayRefreshSleep()`, previously a no-op in hard-reset mode) now performs an active de-bias: it briefly powers the panel back up and drives `DISPLAY_DEBIAS_CYCLES` (default 3) full-frame white↔black inversion cycles — `DISPLAY_DEBIAS_HOLD_MS` (default 80 ms) per half-cycle — to drive opposite-polarity charge through the LC and cancel the accumulated bias, then re-asserts reset to power the IC back down. The backlight stays at 0 throughout (the screensaver is fully asleep), so the de-bias is invisible. The refresh leaves the panel in the same resting state as before (RST low, framebuffers black), so the wake path is unchanged: clean fade from black into the proper screen at the same ~180–230 ms latency. Two new board-overridable knobs (`DISPLAY_DEBIAS_CYCLES`, `DISPLAY_DEBIAS_HOLD_MS`) tune the de-bias strength; the de-bias cadence reuses the existing `SCREENSAVER_SLEEP_REFRESH_MS` (default 15 min). Affects all P4 MIPI-DSI boards that enable `DISPLAY_HARD_RESET_ON_SLEEP`. See [docs/compile-time-flags.md](docs/compile-time-flags.md).
* **Morning flicker after overnight screensaver sleep on jc1060p470c (keep panel powered)** — distinct from the washed-out-colors issue above, the JD9165 + HKC IPS combo also flickered for a couple of minutes after waking from a multi-hour sleep, then self-stabilized (a full power cycle fixed it instantly). The de-bias refresh alone did not resolve it: the hard-reset wake path only toggles RST and replays the DCS init, but never re-initializes the MIPI-DSI PHY/LDO/DPI peripheral the way cold boot does, so a full night of power-down left a marginal VCOM/MIPI-lock state that the lightweight wake could not recover. jc1060p470c now defaults to a new `DISPLAY_KEEP_PANEL_AWAKE_ON_SLEEP` mode instead: the panel stays in normal Display On, scanning an all-black framebuffer (the opaque sleep overlay keeps LVGL rendering black, so the frame is DC-balanced and no image retention or Sleep-In bias builds up) with only the backlight faded to 0 — sleep looks identical to the user. No DCS Sleep In, no RST toggle, no power-cycling, so wake is a clean backlight fade with no flicker and no washout. Trades higher idle power (panel + DSI stay active) for a power-cycle-free wake, acceptable on a mains-powered device. The new flag takes precedence over `DISPLAY_HARD_RESET_ON_SLEEP` in the `MipiDsiDriver` sleep/wake/refresh paths (the two are mutually exclusive); the de-bias and hard-reset behavior remain available for other boards. See [docs/compile-time-flags.md](docs/compile-time-flags.md).
* **Icon store cache is now thread-safe** — the in-memory icon cache (`g_entries`/`g_count`/`g_capacity` in `src/app/icon_store.cpp`) was read by the LVGL render task (`icon_store_lookup()` during tile building) while the async web server task could mutate it (`icon_store_install()` → `cache_entry_buf()`, `icon_store_delete_page_icons()`, `icon_store_enumerate_cache()`). An icon upload that triggered the cache's `realloc` growth — or a page-delete that compacted entries — could invalidate the array pointer mid-read on the render task, risking a crash or corrupted draw. A FreeRTOS mutex now guards every in-memory table access; the critical sections cover only the table touches, leaving PNG decode and `Storage` file I/O outside the lock so the render path is never stalled on disk or decode work. Resolves [#4](https://github.com/jantielens/esp32-macropad/issues/4).
* **E-paper NTP resync no longer taxes every wake** — re-syncing NTP on every duty-cycle wake (added in 1.20.0) paid lwIP's randomized SNTP startup delay (~3–5 s) on the critical path each cycle, racing the HTTPS image download and inflating the wake-to-visible time. The firmware now skips the network sync when the RTC clock is already valid and the last successful sync is under one hour old (matching ESP-IDF's default SNTP update cadence), fetching only on cold boot or when a resync is due — and when it does fetch, it blocks on the SNTP sync-notification callback before starting the download so the two never contend on the WiFi stack. This keeps warm-wake refreshes fast while still bounding RTC drift, and the `ntp_sync_ms` telemetry now reports 0 on skipped wakes and the true cost on resync wakes.

## [1.20.0] - 2026-06-05

This release grows the **e-paper device class** — introduced in 1.17.0 with the single Inkplate 5V2 board — into a proper multi-board class. Two new panels join it: the **Seeed reTerminal E1003** (10.3" 1404×1872 IT8951 on an ESP32-S3) and the **Soldered Inkplate 6FLICK** (6.0" 1024×758 Inkplate 3-bit on an ESP32 classic). Alongside the boards, this release lands the shared image-transport plumbing that keeps the battery-powered wake path fast on all three: a compressed **G16Z** transport that cuts WiFi bytes by ~2–3×, an optional **SD blob cache** that skips the re-download entirely on a cache hit, a self-hosted HTTPS image downloader (replacing InkplateLibrary's crashing one), and a wake-to-visible path that overlaps panel power-up with the WiFi association.

### Added

#### New e-paper boards

* **Soldered Inkplate 6FLICK e-paper board (`inkplate6flick-frame`)** — a third `epaper` device-class target: a 6.0" 1024×758 3-bit grayscale e-paper touchscreen (frontlight present but left disabled) on an ESP32 classic SoC, sharing the same Soldered InkplateLibrary `INKPLATE_3BIT` code path as the Inkplate 5V2. The two Inkplate boards are now served by a single shared driver (`src/app/device_classes/epaper_frame/drivers/inkplate_driver.cpp`, renamed from `inkplate5v2_driver.cpp`) guarded for both `BOARD_INKPLATE5V2` and `BOARD_INKPLATE6FLICK` — identical image fetch/decode, GFX primitives, and TPS65186 VCOM management, with the panel resolution auto-detected by the library. Wired into the build via `config.sh` (`Inkplate_Boards:esp32:Inkplate6Flick`), GPIO36 wake button, and the shared e-paper duty-cycle runtime. Both Inkplate boards now download images themselves through a shared `epaper_http_download` helper (`HTTPClient` + `WiFiClientSecure::setInsecure()`, cross-host redirect following) and pick the decoder by sniffing the JPEG/PNG/BMP magic bytes, replacing InkplateLibrary's HTTPS downloader, which crashed on `https://` hosts. The bundled [`tools/photoframe-site`](tools/photoframe-site/README.md) reference server now emits baseline 3-component (RGB) JPEG so the Inkplate's bundled TJpgDec decoder accepts it (single-component grayscale JPEGs were rejected); a per-device config entry just selects JPEG output at 1024×758. See [docs/epaper-frame-guide.md](docs/epaper-frame-guide.md).
* **Seeed reTerminal E1003 e-paper board (`reterminal-e1003-frame`)** — a second `epaper` device-class target: a 10.3" 1404×1872 16-level grayscale panel driven by an IT8951 controller on an ESP32-S3 (XIAO form factor, 32 MB flash + 8 MB OPI PSRAM). The driver is self-contained (raw IT8951 HSPI sequences plus a 4 bpp PSRAM framebuffer wrapped in Adafruit_GFX) and draws dashboard images at the panel's native resolution with no on-device scaling, prioritizing the battery-powered refresh path. It accepts a server-supplied **G16P** payload (pre-dithered 4 bpp packed nibbles, copied straight into the framebuffer) as the fast path, and falls back to decoding a baseline JPEG with JPEGDEC and Floyd–Steinberg dithering on-device. Shares the existing e-paper duty-cycle runtime (scheduled wake, CRC-skip refresh, status overlay, deep sleep) and Refresh-button wake. The portal VCOM page is hidden on this board (`HAS_EPAPER_VCOM=false`, since the IT8951 sets VCOM internally). Seeed_GxEPD2 is git-installed by `setup.sh`; `Adafruit GFX Library` and `JPEGDEC` are added as registry dependencies. See [docs/epaper-frame-guide.md](docs/epaper-frame-guide.md).

#### Shared e-paper image transport

* **SD image cache for e-paper boards** — an optional downloaded-blob cache for e-paper device-class boards that expose a microSD slot on the panel's shared SPI bus, gated by the `EPAPER_FRAME_SD_CS_PIN` compile-time flag (enabled on `reterminal-e1003-frame`, compiled out on `inkplate5v2-frame`). On a cache hit the firmware reads the cached transport blob (G16Z, or G16P when the server sent an uncompressed frame) from SD and skips the HTTP body download; on a miss the blob is written back to the card on the awake tail so the write stays out of the wake-to-visible path. A **Cache images on SD** portal toggle (NVS key `ep_sd_en`, default off) and a **Clear SD cache** action control it; the toggle is shown only on boards that report the capability. See [docs/epaper-frame-guide.md](docs/epaper-frame-guide.md#sd-image-cache).
* **Compressed G16Z image transport for e-paper boards** — the e-paper firmware and the bundled [`tools/photoframe-site`](tools/photoframe-site/README.md) reference server support an optional raw-DEFLATE `G16Z` wrapper around the G16P framebuffer (`G16Z` magic + raw DEFLATE of the full G16P bytes). The server compresses each upload when it shrinks the payload, so the device pulls ~0.3–0.5× the bytes off WiFi and inflates into a PSRAM buffer with the ROM's malloc-free tinfl before rendering the reconstructed G16P. Raw (uncompressed) G16P blobs are still accepted. On boards with the SD image cache, the **compressed** transport blob is written back, so a later cache hit skips the re-download and reads only ~0.4 MB off the shared HSPI bus (vs ~1.3 MB for a full G16P) before re-inflating in PSRAM. Added a [`tools/photoframe-site/README.md`](tools/photoframe-site/README.md) documenting the server as a sample reference implementation, and clarified [`tools/panel-calibration/README.md`](tools/panel-calibration/README.md) as one-shot bring-up tooling.

### Changed

* **Faster e-paper wake-to-visible path** — the duty-cycle hook now overlaps the slow panel power-up with the WiFi association instead of running them back to back. On boards whose battery sense is independent of the panel rails (E1003), the cell voltage is read and the low-battery gate runs up front, then panel init runs on a background PSRAM-stack task concurrently with the WiFi connect (two independent buses), shaving roughly the shorter of the two off the critical path. Boards whose battery sense is gated behind panel init (Inkplate) keep the original ordering with no behavior change. The hook also no longer sleeps and re-powers the panel between the healthy-battery gate and the draw, so the ~1.6 s IT8951 power-on is paid once per wake rather than twice. New `epaper_driver_begin_async()` / `epaper_driver_begin_join()` / `epaper_driver_battery_ready_before_begin()` HAL entry points back the overlap.
* **Cached-AP RSSI floor is now configurable** — the WiFi reconnect path's signal-strength floor for trusting a cached access point is exposed as the `WIFI_CACHED_RSSI_FLOOR_DBM` compile-time flag (default `-78`) instead of a hard-coded constant, so boards with marginal antennas can tune it via `board_overrides.h`. See [docs/compile-time-flags.md](docs/compile-time-flags.md).
* **WAKE button overrides the e-paper schedule** — a short press of the WAKE button now refreshes the image even when the current local hour is disabled in the hourly schedule. Previously a button wake during a disabled hour went straight back to sleep without drawing; now the button wins and forces the refresh, then normal scheduled sleeping resumes on the next timer wake. Timer wakes still honor the disabled hours.

## [1.19.0] - 2026-06-01

This release promotes three specialized firmware builds — **Coffee Scale**, **Darkroom Timer**, and **Shutter Tester** — into the main project as first-class device classes. Each is selected at compile time by an `IS_*` flag, aggregated under `src/app/device_classes/<class>/`, and gated so it adds zero footprint to every other board built from the same source tree. The shared device-class branding, portal aggregation, action-type registry, and binding-scheme registry introduced in 1.17.0–1.18.0 are what made these three classes drop in cleanly.

### Added

#### Coffee Scale device class

* **`IS_COFFEE_SCALE` device class** — a connected espresso / pour-over scale branded `ESP32-MP Coffee Scale` (SSID `ESP32-MP-SCALE-XXXXXX`), on two ESP32-P4 boards: `jc4880p433-nau7802` (NAU7802 I2C 24-bit load-cell ADC) and `jc4880p433-hx711` (HX711 load-cell amplifier), both on the GUITION JC4880P433 480×800 panel.
* **Scale HAL + smoothing** — sensor-agnostic weight / flow API with EMA + dead-band smoothing, three presets (Stable / Balanced / Responsive), and a tare + cal-weight calibration flow.
* **Brew engine** — count-up state machine (idle / active / done) with per-stage templates, a brew-template DSL, live weight-series recording in PSRAM, and persisted brew logs.
* **`scale` and `brew` action types** — `scale` (tare, calibrate, cal_weight adjust/set) and `brew` (start, next, advance, stop, reset, tare, set_template) for buttons, widgets, and swipe.
* **`[scale:*]` and `[brew:*]` binding schemes** — `[scale:weight|flow|status]` and `[brew:weight|flow_rate|timer|stage|template|ratio|stages_json|summary_json|…]` for pad widgets.
* **REST endpoints** — `/api/scale/*` (calibration), `/api/brews/*` (brew-log list / import / export / delete), and `/api/brew-templates/*` (template CRUD), plus a web portal scale-calibration page, brew browser, and template editor.
* **Documentation** — `docs/device-classes/coffee-scale/README.md` and a Coffee Scale row in the "Device Classes" table.

#### Darkroom Timer device class

* **`IS_DARKROOM_TIMER` device class** — an analog-darkroom enlarger controller branded `ESP32-MP Darkroom Timer` (SSID `ESP32-MP-DARKROOM-XXXXXX`), on `jc4880p433-darkroom` (GUITION JC4880P433 ESP32-P4 480×800 panel) with a TSL2591 light sensor for paper metering and Shelly Wi-Fi relays for enlarger / safelight control.
* **Three concurrent timer engines** — expose timer (with dry-down compensation), f-stop test strip, and light meter (enlargement-factor compensation), all active at once.
* **`expose`, `strip`, `meter`, `print`, and `shelly` action types** — exposure, test-strip, metering, print-log, and relay control for buttons, widgets, and swipe.
* **`[expose:*]`, `[strip:*]`, `[meter:*]`, and `[print:*]` binding schemes** — live timer, metering, and print-log data for pad widgets.
* **Print logging** — print-session log with exposure details, starred status, and notes, persisted to the `Storage` facade as a 500-entry FIFO ring buffer (`DARKROOM_PRINT_LOG_MAX`).
* **Relay controller** — generic relay abstraction with a Shelly HTTP backend, configured through the `shelly` action and the darkroom portal page.
* **REST endpoints** — `/api/relay` (relay slot config) and `/api/prints` (print-log list / detail / notes / delete / export).
* **Documentation** — `docs/device-classes/darkroom-timer/README.md` and a Darkroom Timer row in the "Device Classes" table.

#### Shutter Tester device class

* **`IS_SHUTTER_TESTER` device class** — a precision camera-shutter-speed instrument branded `ESP32-MP Shutter Tester` (SSID `ESP32-MP-SHUTTER-XXXXXX`), on `jc4880p433-shutter` (GUITION JC4880P433 ESP32-P4 480×800 panel, SD-MMC storage).
* **ADC capture engine** — 1, 3, or 4 photodiodes on dedicated ADC pins (selected by preset), sampled continuously at ~27.7 kHz with triggered captures and pre/post buffers.
* **Shutter analysis** — computes open time at each sensor position and derives curtain timing and pass/fail verdicts for focal-plane shutters, with geometry projection across the film plane.
* **`shutter` action type and `[shutter:*]` binding scheme** — capture control and live result data for buttons, widgets, and pad bindings.
* **Session storage + browser** — capture sessions persist to the SD card and stream large captures to flash; REST endpoints `/api/shutter/tests`, `/api/shutter/tests/list`, `/api/sessions`, and `/api/sessions/{id}` back a web-portal session browser.
* **Documentation** — `docs/device-classes/shutter-tester/README.md` and a Shutter Tester row in the "Device Classes" table.

### Changed

* **Action type registry capacity** — `MAX_ACTION_TYPES` raised from 4 to 8 so the larger device-class action sets (e.g. the five darkroom action types) all register.

### Removed

* **Legacy `mem` action type** — superseded by the device-class action handlers.

### Fixed

* **Partial UI after darkroom print-log save** — saving a print session blanks the DSI panel (panel sleep + framebuffer zeroing) to avoid flash-write flicker, but on wake LVGL's dirty-area tracking still believed the screen was painted, so only self-invalidating widgets repainted and the rest stayed black until the next navigation. The blank/restore window now forces a full-screen invalidate on wake so the entire UI repaints into the freshly-blanked framebuffers.
* **Numeric rocker `{step}` substitution for device-class actions** — the numeric rocker widget now substitutes its signed `{step}` value into device-class action value fields (e.g. darkroom `strip` / `expose` / `meter` / `print` `adjust_*` commands and the coffee-scale `scale` `cal_weight` adjust) via a new `substitute_step` hook on `ActionTypeDef`. Previously only the built-in action types (`mqtt`, `key`, `volume`, `brightness`, `timer`) were handled, so device-class actions received the literal string `{step}`.

## [1.18.0] - 2026-05-28

### Added

* **Device-class branding system** — firmware now auto-detects a device class at build time (`macropad` / `epaper` / `headless`) from `HAS_EPAPER_PANEL` and `HAS_DISPLAY`, and uses it to derive the web portal title, default device name, captive-portal SSID, HTTP basic-auth realm, Home Assistant model string, and ESP Web Tools flash-page card label. C++ side: `src/app/device_class_registry.{h,cpp}` owns the single detection `#if` ladder (`device_class_detect()`) and the `DESCRIPTORS[]` table that holds every branding string for every class; `src/app/class_branding.{h,cpp}` exposes the thin `device_class_get_display_name()` / `_slug()` / `_full_name()` accessors. Bash side: `config.sh` exposes `device_class_for_board <board>` and `device_class_brand_prefix <class>`, used by `build.sh` (per-board `PROJECT_DISPLAY_NAME`) and `tools/build-esp-web-tools-site.sh` (per-board flash-page labels). SSID format is `ESP32-MACROPAD-XXXXXX` for the macropad class and `ESP32-MP-{EPAPER|HEADLESS}-XXXXXX` for the others (`XXXXXX` = low 24 bits of the eFuse chip id as fixed-width uppercase hex).
* **Per-board flash-page metadata (`src/boards/<board>/metadata.json`)** — declarative hardware metadata consumed by the ESP Web Tools static site generator. Fields: `device_class` (validated against the class whitelist), `board_label`, `description` (hardware-only one-liner — brand, model, distinguishing features), `chip_family`, `flash_mb`, `psram_mb`, `wireless`, and `display`. Missing file falls back to `device_class=macropad` with a single `INFO` log. All injected values are HTML-escaped.
* **ESP Web Tools static site grouped by device class** — `tools/esp-web-tools-site/` now groups boards into per-class sections (Macropad / E-Paper / Headless) with a class-level description card, accent border, and color theming (purple / cyan / green). Layout is a vertical category stack with a 2-column board grid inside each section at ≥720 px. Per-board cards show brand-prefixed titles, a hardware description, and spec badges (chip / flash / PSRAM / display). Live filter hides empty categories. `jq` is now a required dependency of `tools/build-esp-web-tools-site.sh`.
* **`device_class_for_board` and `device_class_brand_prefix` shell helpers (`config.sh`)** — single source of truth for the bash-side device-class detection rules and brand-prefix mapping, used by both `build.sh` and the flash-page generator. Mirrors the C++ precedence in `device_class_registry.cpp` (`HAS_EPAPER_PANEL` wins over `HAS_DISPLAY`). Drift between the bash helper and the `DESCRIPTORS[]` table is caught by `tests/test_branding_mirror.sh`.
* **README "Device Classes" section** — documents the three classes, their detection rules, brand prefixes, SSID formats, and boards. Pointer to the per-board metadata format.
* **Developer doc: "Device Class Branding"** — new section in `docs/dev/build-and-release-process.md` covering the C++ and bash mirrors, the per-board metadata schema, and a step-by-step checklist for adding a new device class.

### Changed

* **Per-board `PROJECT_DISPLAY_NAME`** — `build.sh` now re-runs `tools/minify-web-assets.sh` per board with a class-derived `PROJECT_DISPLAY_NAME` ("ESP32 Macropad", "ESP32-MP E-Paper", "ESP32-MP Headless") instead of the project-wide value. The embedded HTML, runtime device name, SSID, and HA model strings all stay consistent for a given board. `inkplate5v2-frame/board_overrides.h` drops its custom `PROJECT_DISPLAY_NAME` override — the e-paper class now supplies the branding.
* **Headless captive-portal SSID** — `web_portal_ap.cpp` no longer uppercases `PROJECT_NAME` to build the SSID. Instead it uses the device-class slug with a fixed-width 6-hex-digit chip-id suffix, so headless boards advertise `ESP32-MP-HEADLESS-XXXXXX` and e-paper boards advertise `ESP32-MP-EPAPER-XXXXXX` regardless of how `PROJECT_NAME` is set.
* **`/api/info` adds `device_class` and `device_class_slug` fields** — clients can now distinguish builds without parsing the display name.

### Removed

* **`inkplate5v2-frame/board_overrides.h` `PROJECT_DISPLAY_NAME` override** — superseded by device-class branding.

## [1.17.0] - 2026-05-27

### Added

* **E-Paper Frame device-class release** for Inkplate 5V2 (`IS_EPAPER_FRAME`) with dedicated duty-cycle behavior: WiFi connect, CRC sidecar check, image refresh, telemetry publish, and deep sleep.
* **E-Paper Frame portal category** with four focused pages: Status, Image & Schedule, Status Overlay, and VCOM.
* **E-Paper Frame power and wake controls** including `duty_cycle_epaper_frame`, wake-button handling (`HAS_EPAPER_FRAME_WAKE_BUTTON`), button-only wake (`duty_cycle_wake_seconds=0`), and config-mode entry/exit behavior from the wake button.
* **E-Paper Frame telemetry surface** in portal and MQTT, including per-wake timing budget, refresh outcomes, battery values, and retained `<base>/epaper/state` payloads with Home Assistant discovery.
* **E-Paper Frame VCOM tooling** with read, EEPROM write, and non-destructive preview test-pattern workflows from the portal.
* **E-Paper Frame documentation set** with board behavior and operational details in [docs/epaper-frame-guide.md](docs/epaper-frame-guide.md).

### Changed

* **Portal web-asset architecture for device classes** — bundle resolution now supports `src/app/device_classes/*/web/` in addition to `src/app/web/`, so device-class JS/HTML can be isolated while keeping a single bundled `portal.js` output.
* **Portal component aggregation guidance** — project instructions now document both shared and device-class include patterns for `portal_components.cpp`, reducing missed component-registration mistakes in future feature branches.

## [1.16.0] - 2026-05-24

### Added

- **Hard-reset screensaver sleep for cheap IPS MIPI-DSI panels (`DISPLAY_HARD_RESET_ON_SLEEP`)** — new compile-time flag (default `false`) that holds the panel hardware reset pin LOW for the duration of screensaver sleep so the panel IC fully powers down its internal regulators. Required on boards where DCS Sleep In + framebuffer blanking alone does not de-bias the TFT cells, leading to washed-out colors after multi-hour idle (observed on jc1060p470c: JD9165 + HKC IPS panel). Wake re-runs the full vendor init sequence; latency grows from ~120 ms to ~180-230 ms. `DisplayDriver::needsTwoPhaseWake()` lets the screensaver skip the 120 ms DCS gap and second lock acquisition for single-phase wake paths. Enabled by default on jc1060p470c.
- **Periodic sleep-refresh hook (`SCREENSAVER_SLEEP_REFRESH_MS`, `DisplayDriver::displayRefreshSleep()`)** — new compile-time flag (default 15 min, 0 disables) and virtual driver method called by the screensaver while fully asleep, so drivers can re-blank framebuffers or otherwise scrub residual state during long idle. `MipiDsiDriver` re-blanks both DPI framebuffers (no-op when the hard-reset path is active, since the panel IC is already unpowered).
- **BTHome v2 BLE telemetry transport** — duty-cycle boards can now advertise sensor readings as unencrypted BTHome v2 BLE advertisements instead of (or in addition to) MQTT, removing the Wi-Fi + broker dependency on the device side. Receivers like Home Assistant's built-in Bluetooth integration decode the advertisements directly. A new compile-time flag `HAS_BLE` (default `false`) controls inclusion of the new `ble_telemetry` module, which exposes `ble_telemetry_init()`, `ble_telemetry_set_{u8,u16,s16}(object_id, value)`, and `ble_telemetry_advertise_burst(count, interval_ms)`. Sensor adapters buffer their latest reading from their `update()` path; the duty-cycle orchestrator then emits a configurable advertising burst and deep-sleeps. Two new persistent settings are exposed (gated on `HAS_BLE`): `ble_burst_count` (default 3) and `ble_adv_interval_ms` (default 100). The Home → Operating Mode card gains a "Duty-Cycle (BLE)" radio option (hidden on builds without `HAS_BLE`) with inline burst-count / advertising-interval controls. New reference board `esp32c3-withsensors` (ESP32-C3 Super Mini + dummy_sensor) ships with `HAS_BLE=true`, `HAS_BLE_HID=false`, and `HAS_DISPLAY=false`, advertising its dummy value as BTHome temperature (object id 0x02, scaled by 100).
- **Compile-time capability map in `/api/config`** — the device-config endpoint now includes a `caps` object (`ble`, `mqtt`, `display`, `ble_hid`) reflecting the compile-time `HAS_*` flags. The portal caches this in `window.__device_caps` and uses it to hide UI controls for unsupported features (currently the BLE operating-mode radio).
- **First-boot setup wizard** — when the device boots into AP mode without WiFi configured (first boot or after factory reset), the portal now lands the user directly on a single-card onboarding fragment instead of the generic welcome page. The wizard collects everything needed to get on the network in one form: WiFi SSID + password (required), friendly name (with live mDNS hostname preview), and two checkbox-gated optional sections — "Require login for the portal" (basic auth username/password) and "Use a static IP address" (IP/subnet/gateway/DNS). MQTT, BLE, and operating mode are intentionally left out — they belong to post-onboarding configuration. The wizard submits to the existing `/api/config` endpoint and reboots immediately. Implementation: new `setup` component (`src/app/components/setup_component.cpp` + `src/app/web/setup.fragment.html`), gated to be visible only in AP mode and hides the other Device-category items while active so it is the single hand-off path. `GET /api/portal/nav` now emits an `ap_mode: true` flag and a top-level `primary: { fragment: "setup", category: "device" }` hint, and `portal_nav.js` prefers `primary.fragment` over any stale URL hash when `ap_mode` is true so the wizard wins even if the browser re-opens with a leftover `#welcome` hash.
- **SD card storage option** — boards can now route all persistent file I/O (pad configs, icons, sounds, boot/swipe/timer/button-default configs, indexed stores) to a MicroSD card via SDMMC instead of the internal LittleFS partition. Enabled per board with `HAS_SD_CARD true` + `USE_SD_STORAGE true` in `board_overrides.h`. Primary motivation: on MIPI-DSI / RGB panels, internal-flash cache disables during writes starve the framebuffer DMA and cause visible flicker; moving the working set to SD eliminates the flicker. A new header-only `Storage` facade (`src/app/storage.h`) resolves to `LittleFS` or `SD_MMC` at compile time — both extend `fs::FS` so call sites are identical. When SD storage is enabled, the device halts at boot with a `SD CARD MISSING` splash if the card is missing or unreadable (no runtime fallback). A separate `SD_PROBE_ON_BOOT` flag runs a diagnostic mount + directory listing + write/read round-trip for new-board bring-up. Storage usage published to Home Assistant reports SD card capacity (GB) instead of the partition size (MB). Hardcoded for SDMMC Slot 0 IOMUX, 4-bit @ 40 MHz with the jc4880p433 pinout (CLK=43, CMD=44, D0=39, D1=40, D2=41, D3=42, POWER=45 active-LOW, LDO channel 4); other board pinouts require editing `sd_storage.cpp`. No board enables the flag in this release — the infrastructure is in place for future variants.
- **New `ota_2mb` partition scheme for 4 MB-flash headless boards** — `partitions/partitions_ota_2mb.csv` drops the 128 KB SPIFFS slot (unused on `HAS_DISPLAY=false` builds — `pad_config`, `fs_indexed_store`, and `web_portal_fs_store` are all `HAS_DISPLAY`-gated) and grows each OTA app slot from `0x1E0000` to `0x1F0000` (+64 KB headroom per slot). `esp32c3-withsensors` now ships with `PartitionScheme=ota_2mb` in `config.sh`. Auto-installed via `tools/install-custom-partitions.sh`.

### Changed

- **Renamed `power_mode` config field to `operating_mode` (breaking, no migration)** — the NVS key `pwr_mode` was renamed to `op_mode`, the C++ field `DeviceConfig::power_mode` to `DeviceConfig::operating_mode`, the macro `CONFIG_POWER_MODE_MAX_LEN` to `CONFIG_OPERATING_MODE_MAX_LEN` (16 → 20 chars), and the `/api/config` JSON field `power_mode` to `operating_mode`. The legacy value `duty_cycle` is renamed to `duty_cycle_mqtt` to disambiguate from the new `duty_cycle_ble` transport. Devices flashed from a previous build fall back to the `always_on` default after the rename — the operating mode must be re-selected once in the portal.
- **Operating Mode card converted from `<select>` to a radio group** — the three operating modes (Always-On, Duty-Cycle MQTT, Duty-Cycle BLE) are now rendered as inline radios with per-option descriptions, allowing the BLE option to be hidden cleanly on builds without `HAS_BLE` while the other two remain visible.
- **Factory reset now performs a true full wipe (breaking)** — previously the `DELETE /api/config` endpoint only called `Preferences.clear()` on the `device_cfg` NVS namespace, so everything stored on the filesystem (all 16 pads, button defaults, timers, swipe/boot actions, icons, sounds, indexed-store data like shutter/scale sessions) and every other NVS namespace (`power_burst`, NimBLE bonds, PHY calibration cache) survived the reset. After a "factory reset" the device booted into AP mode but still had all the user's content — not what the UI promised. The reset now calls `nvs_flash_erase()` (wipes the whole NVS partition) followed by `LittleFS.format()` on internal-flash boards, or a recursive delete of `/config`, `/icons`, `/sounds`, and `/storage` on `USE_SD_STORAGE` boards (SD cannot be safely formatted from firmware). The web-portal confirm dialog and the factory-reset docs now list explicitly what is erased. API name changed: `config_manager_reset()` → `config_manager_factory_reset()`.
- **Web portal toast notifications cleaned up** — the green/red toast bubble (`showMessage()` in `portal_core.js`) was triggering for several actions that already had clear visual feedback, and the bottom-right anchor often occluded the pad-editor toolbar (Save / Show / Delete buttons) so users had to wait for the toast to fade before clicking the next action. Changes: (1) toast container moved from `bottom-0 end-0` to top-right, anchored just below the page header via `top: calc(var(--portal-header-height-desktop, 120px) + 12px)` so it never overlaps the pad-editor toolbar; (2) removed redundant toasts where the result is already visible: "Button moved" (drag), "Button pasted" (cell updates visibly), "Device config exported" (browser shows the download), "Import complete — rebooting device…" (the reboot overlay already says this), and the "Selected: file.bin (N KB)" info toast on the OTA file picker (the `<input>` already shows the filename); (3) recolored progress-style toasts from `success` (green) to `info` (grey): "Exporting device config…", "Importing device config…", and "Showing &lt;screen&gt; on device"; (4) trimmed "Configuration saved successfully!" to "Configuration saved" for consistency with the other save toasts.
- **Split overloaded `cycle_interval_seconds` into two purpose-named fields (breaking)** — the single field previously meant two unrelated things depending on `power_mode`: in Duty-Cycle mode it was the sleep duration between wakes, and in Always-On mode it was the MQTT publish cadence. Replaced with two independent fields:
  - `duty_cycle_wake_seconds` (default 120) — how often Duty-Cycle mode wakes. Only used when `power_mode == "duty_cycle"`. Lives on the **Home → Operating Mode** card and is now only shown when Duty-Cycle is selected.
  - `mqtt_publish_interval_seconds` (default 120, 0 = disabled) — periodic MQTT publish cadence in Always-On mode. Lives on the **Network → MQTT** card next to the broker settings. In Duty-Cycle mode the device publishes once per wake regardless of this value.

  Both NVS keys (`cycle_s`, `mqtt_int`) and the REST API field `cycle_interval_seconds` are removed (no migration — devices flashed from a previous build will fall back to the new defaults). The Operating Mode card now shows a contextual hint that describes how MQTT cadence is governed in each mode and points at the Network &rarr; MQTT page.

- **MIPI-DSI panels now use double-buffered framebuffer (`num_fbs = 2`)** — the ESP-IDF DPI driver now allocates two PSRAM framebuffers and ping-pongs between them. `esp_lcd_panel_draw_bitmap()` writes to the back buffer while the DSI scanout reads the front, eliminating the tear/flicker window inherent to single-FB partial writes during active scanout. Applies to all three P4 MIPI-DSI boards (esp32-p4-lcd4b, jc4880p433, jc1060p470c). PSRAM cost is +W×H×2 bytes per board (~1.0 MB on lcd4b, ~0.77 MB on jc4880p433, ~1.2 MB on jc1060p470c) — easily absorbed by the 32 MB PSRAM. Init log now reports `dual FB @ %p / %p`.
- **Smaller LVGL draw buffer on jc1060p470c** — `LVGL_BUFFER_SIZE` reduced from `DISPLAY_HEIGHT * 120` to `DISPLAY_HEIGHT * 80` (matches the other two P4 boards). Saves ~96 KB PSRAM (two buffers) and cuts per-flush DMA bursts from ~144 KB to ~96 KB, reducing PSRAM bandwidth contention with the DPI scanout and the image-fetch task on the largest P4 panel.
- **DRY: shared action-list helpers (C++ and JS)** — extracted the array-of-N-actions plumbing that was duplicated across boot, timer, and swipe consumers into shared helpers. New C++ module `action_list.{h,cpp}` provides `action_list_parse(JsonVariant, ButtonAction*, max) → count` (parses a JSON array, drops empty entries) and `action_list_dispatch(actions, count, label)` (sequential dispatch). Wraps the existing single-action `action_parse()` / `action_dispatch()` primitives. New JS helpers in `portal_action_editor.js`: `actionEditorListRender(containerId, prefixes, labels)`, `actionEditorListLoad(prefixes, actions)`, `actionEditorListBuild(prefixes, opts)` (with trailing-empty trim), and `actionEditorWireFragment(prefixes)` (one-shot fetch + populate of screens and sounds dropdowns). `boot_actions.cpp`, `timer_config.cpp`, `timer_engine.cpp`, and the swipe/boot/timer fragment inits now use these helpers. No behavior change.
- **Headless firmware shrink + per-board compile-time gating** — `pad_config.cpp`, `fs_indexed_store.cpp`, and `web_portal_fs_store.cpp` are now `HAS_DISPLAY`-gated; `mqtt_sub_store_init()` is gated on `HAS_DISPLAY` *and* `mqtt_manager.enabled()` (the ~136 KB topic cache is dead weight on headless boards and when no broker is configured); `tools/minify-web-assets.sh` emits `#if HAS_*` guards around each fragment's PROGMEM array, size constant, and `fragment_assets[]` entry so headless builds skip display/audio/BLE fragments at compile time. Saved ~33 KB of flash on `esp32c3-withsensors`; no functional change on display boards.
- **Single combined portal JS variant per board (replaces multi-chunk scheme)** — `portal.js` now ships as exactly one pre-gzipped PROGMEM blob per board, fetched in one HTTP request and one gzip member. `portal.js.bundle` uses single-line markers (`# [chunk:NAME]` always-on, `# [chunk:NAME HAS_FLAG]` gated). The minifier collects unique `HAS_*` flags across chunks (cap 3 → 8 variants), concatenates enabled chunks per 2^N combination, gzips once, and emits each variant as a `#if`-guarded PROGMEM array under a single symbol — exactly one branch matches per board. Runtime `handlePortalJS` shrunk to a single `begin_gzipped_asset_response()` with no bootstrap, chunk lookup, or client-side chain-loading. Replaces three earlier branch experiments (parallel `/portal-N.js` routes, sequential bootstrap chain, and concatenated multi-member gzip — browser zlib typically decodes only the first member). On `jc3636w518`: 2,744,226 → 2,741,110 bytes; on `esp32c3-withsensors`: 1,919,375 → 1,917,219 bytes with `/portal.js` at 24.7 KB gzip / 96 KB JS in one response.

### Removed

- **Monospace-on-binding font toggle in pad editor inputs** — pad-editor label/min/max inputs and action-editor binding-capable text fields used to switch to a monospaced font whenever their value contained a `[scheme:…]` binding token, via a JS-toggled `has-binding` class and a matching `input.has-binding { font-family: monospace; }` CSS rule. The shell+fragments refactor wrapped the pad-edit modal in `class="portal-form"`, and the new `.portal-form input[type="text"] { font-family: inherit; }` rule beats `input.has-binding` on specificity (0,2,1 vs 0,1,1), so the visual cue had silently stopped working anyway. Rather than re-hoist the selector, the whole feature is removed: `padUpdateMixedBindingFont()` deleted from `portal_pad_colors.js`, the wiring loops deleted from `portal_pad_dialog.js` (label top/center/bottom, widget min/max) and the inline calls dropped from `portal_action_editor.js`, and the `input.has-binding` CSS rule removed from `portal-custom.css`. The `binding-error` red-border validation styling and the unconditional monospace on `.label-style-input` (style-DSL) fields are unaffected; `bindingAttachValidation()` wiring in action editors is preserved.

### Fixed

- **MIPI-DSI screensaver leaving panel under continuous scanout (image retention mitigation)** — `MipiDsiDriver::displaySleep()` previously only sent the DCS Display Off (`0x28`) + Sleep In (`0x10`) commands. The ESP-IDF DPI peripheral keeps scanning the framebuffer over the MIPI lanes at 60 Hz for the entire sleep period regardless of DCS state, so on long idle stretches (e.g. overnight) the panel's source drivers were fed the same identical image for hours — a textbook cause of IPS image persistence (washed-out colors and faint ghosting that fade over several minutes after wake). `displaySleep()` now zeroes both DPI framebuffers (with `esp_cache_msync` PSRAM cache flush) before the DCS power-down, so the DPI peripheral's ongoing scanout reads all-black for the entire sleep period. (Gating the DPI peripheral itself via `esp_lcd_panel_disp_on_off()` was attempted but is not implemented for DPI panels in our ESP-IDF version.) Applies to all three P4 MIPI-DSI boards (esp32-p4-lcd4b, jc4880p433, jc1060p470c); other drivers (Arduino_GFX_ST77916, TFT_eSPI) already had their own sleep overrides and are unchanged.
- **Health widget broken on Pad Editor and Sensor Data fragments** — the floating health bubble's expanded overlay (`{{HEALTH_WIDGET}}`) is already rendered once by the shell (`shell.html`), but `pad-editor.fragment.html` and `sensor-data.fragment.html` also included the placeholder. When either fragment loaded, the DOM ended up with two `#health-expanded` containers, two `#health-close` buttons, and two sets of sparkline canvases sharing the same IDs. `getElementById('health-expanded')` returned the shell's copy (correct), but the duplicate `position: fixed; z-index: 1050` overlay div from the fragment stacked on top of the shell's, intercepting clicks on the close button; the duplicate sparkline canvases (also with shared IDs) confused the sparkline updater so the visible chart never refreshed. Removed `{{HEALTH_WIDGET}}` from both fragments — the shell provides the only copy.
- **Stack canary crash in WiFi gateway-ping task** — the gateway liveness probe (`wifi_ping_start` in `wifi_manager.cpp`, sends one ICMP echo to the router every `WIFI_PING_INTERVAL_MS` to detect "WiFi reports connected but link is dead") created its FreeRTOS task with a 2 KB stack. With lwIP's ICMP send/recv path plus the on-end callback, 2 KB was marginal: when a low-priority ISR fired while the ping task was at peak stack depth the canary watchpoint tripped and the device panicked (`Guru Meditation Error: Stack canary watchpoint triggered (ping)`, PC in `_xt_lowint1`, backtrace corrupted). Reproduced on jc3636w518 after ~90 min of uptime. Bumped `cfg.task_stack_size` to 4096 for comfortable headroom; callbacks remain flag-write-only so the increase is the only change needed.
- **AP-mode first-boot save no longer rejected by basic-auth guard** — the `/api/config` POST handler used to block any payload containing `basic_auth_*` fields whenever the device was in AP mode, to prevent an attacker in a fallback-AP session from locking out the legitimate owner. That guard fired on legitimate first-boot saves too, returning `403 "Basic Auth settings cannot be changed in AP mode"` and surfacing as an "Error saving: failed to save configuration" toast in the wizard. The guard now exempts the true first-boot case (current stored `wifi_ssid` is empty) so the wizard can enable auth during onboarding; the fallback-AP-mode protection is unchanged for any session after WiFi has ever been configured.
- **Captive-portal redirect loop on Android** — `handleRoot` previously issued an HTTP 302 to `/#setup` in AP mode. Android's captive-portal detector follows the redirect under its own probe hostname (`connectivitycheck.gstatic.com/generate_204`), receives an HTML body instead of a 204, and concludes the network still requires sign-in — causing a refresh loop. The root handler now always serves the SPA shell with HTTP 200; landing-fragment selection happens client-side via the nav API's `primary.fragment` field, which is what mobile captive-portal browsers expect.
- **Save button hidden under mobile browser URL bar** — the portal layout used `100vh` for its main flex container. On Android Chrome/Edge, `100vh` is computed against the largest viewport (URL bar collapsed), so when the URL bar was visible the content pane's bottom — including the save bar — sat behind the browser chrome. The layout now uses `100dvh` (dynamic viewport height) with a `100vh` fallback for older browsers, so the save bar stays inside the visible viewport regardless of URL-bar state.
- **Pull-to-refresh fires on portal scroll** (regular browsers only) — added `overscroll-behavior-y: contain` on `body` and `.content-pane` to stop the internal scroller from bubbling a top-of-page event up to Chrome/Edge's built-in pull-to-refresh. The same gesture in Android's captive-portal popup (`com.android.captiveportallogin`) is handled by a system-level `SwipeRefreshLayout` wrapping the WebView and cannot be suppressed from CSS — open the portal in a regular browser tab for the wizard if PTR becomes disruptive.
- **Portal components silently absent from registry** — `src/app/components/setup_component.cpp` was added without a matching `#include` in `src/app/portal_components.cpp`. Arduino's build system only compiles `.cpp` files in the sketch root, so the file compiled successfully (via the IDE indexer) but its `REGISTER_COMPONENT()` static initializer never ran — the component was silently absent from `/api/portal/nav`. Added the include and documented the aggregation pattern in both `.github/copilot-instructions.md` and the new "Component Registration" section of `.github/instructions/web-portal.instructions.md` (also extended the latter's `applyTo` glob to cover `components/*_component.cpp` and `portal_components.cpp`) so future component additions surface the requirement automatically.
- **Infrequent screen flicker with image / MJPEG widgets on ESP32-P4 MIPI-DSI boards** — several PSRAM-bandwidth and synchronization fixes addressing flicker observed when pad buttons display image-URL backgrounds or MJPEG streams on esp32-p4-lcd4b, jc4880p433, and jc1060p470c:
  - **Image fetch zero-copy hand-off** — each image slot now owns a third PSRAM buffer (`lvgl_buf`) that LVGL points to directly. `image_fetch_get_frame()` atomically swaps `front_buf ↔ lvgl_buf` under the slot mutex instead of the previous LVGL-side `realloc` + `memcpy` on every new frame. Removes the per-frame PSRAM copy from the LVGL task. The retired `owned_pixels` / `owned_pixels_size` fields on `ButtonTile` are removed; `PadScreen::pollImageFrames()` now writes the new pointer directly into `lv_image_dsc_t::data` and calls `lv_obj_invalidate()`.
  - **Fetch task pinned to PRO_CPU (core 0)** — the image fetch FreeRTOS task previously ran with `tskNO_AFFINITY` and could land on core 1 alongside the LVGL render task, causing cache-line contention with LVGL during JPEG decode and PPA scaling. Pinning to core 0 isolates it from LVGL.
  - **Removed `heap_caps_check_integrity_all(true)` from fetch hot path** — three diagnostic calls per fetch cycle were stalling the task for several milliseconds when the heap grew large.
  - **MJPEG poll throttle respects `interval_ms`** — the round-robin slot scan no longer short-circuits to streaming slots when a non-zero interval is configured; post-decode yield bumped from 5 ms to 10 ms while streaming. Prevents one MJPEG stream from starving other slots and the LVGL task.
  - **Defer image-frame hand-off while DMA2D flush is active** — new `displayDriverIsFlushBusy()` accessor (backed by `g_displayFlushBusy` set/cleared by the MIPI-DSI driver around `esp_lcd_panel_draw_bitmap` / `onColorTransDone` ISR). `pollImageFrames()` early-returns while the flag is set so `lv_image_set_src` + `lv_obj_invalidate` don't add PSRAM bandwidth pressure or dirty regions that compete with the in-flight scanout. The frame stays buffered in `image_fetch` and is picked up next LVGL tick.

- **DMA-internal heap visibility (ESP-Hosted SDIO crash diagnostics)** — `/api/health` now reports `heap_dma_internal_free`, `heap_dma_internal_min`, and `heap_dma_internal_largest` (bytes from `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL`). This is the pool that backs AsyncTCP / LWIP TX pbufs on ESP32-P4 with the ESP-Hosted SDIO co-processor, and the specific signal that precedes `transport_drv_sta_tx` / `copy_buff` NULL asserts under portal load. The broader `heap_internal_free` can look healthy while this subset is exhausted, so it needs its own metric. The 200 ms health-window sampler also emits a throttled `LOGW("HealthHist", "DMA-internal heap low: ...")` (rate-limited to 5 s, threshold 8 KB) so post-crash serial logs contain a proximate watermark marker.
- **Portal HTTP request reduction (ESP-Hosted SDIO DMA pressure)** — cut the number of concurrent HTTP responses during a portal boot to reduce DMA-internal SRAM fragmentation that was causing `transport_drv_sta_tx` / `copy_buff` NULL asserts on ESP32-P4 boards with the ESP-Hosted SDIO co-processor. Changes: (1) the frontend wraps `window.fetch` with a 2-deep concurrency cap; (2) a new `getDeviceInfo()` helper caches `/api/info` for the page session (5+ duplicate calls → 1) and coalesces concurrent first-time fetches, and `fetchHealthOnce()` in `portal_health.js` exposes the widget's most recent `/api/health` snapshot to the welcome and version-info fragments so they no longer issue their own `/api/health` requests at boot; (3) `bootstrap.min.css` + `portal-custom.css` are concatenated into a single `/portal-all.css` bundle (1 request instead of 2, ~1.5 KB smaller via shared gzip dictionary); (4) `<link rel="icon" href="data:,">` in `shell.html` suppresses the browser's automatic `/favicon.ico` lookup; (5) the legacy `GET /api/mode` endpoint and matching JS `loadMode()` were removed — portal mode is now derived from the new `ap_active` field on `/api/info`; (6) the gzipped PROGMEM asset handler in `web_portal_pages.cpp` (shell HTML, `portal-all.css`, `portal.js`, fragments) now streams via a length-aware chunked `AwsResponseFiller` callback (`HTTP_STREAM_CHUNK_SIZE = 4 KB`) instead of `beginResponse_P()`, so AsyncTCP paces segments as LWIP TX buffers free up rather than dumping the full ~90 KB CSS+JS payload into the DMA-internal pbuf pool when the browser fetches both in parallel. A fresh portal load now issues `/ + /portal-all.css + /portal.js + /api/info + /api/health + /api/portal/nav + /api/section/welcome` (plus the periodic health poll) with at most 2 concurrent in-flight requests. Documented in `docs/dev/web-portal.md` under [Concurrent Request Throttling](docs/dev/web-portal.md#concurrent-request-throttling).
- **Atomic rename idempotency on SD/FAT and LittleFS** — `FsIndexedStore::_atomic_write*()` now removes any pre-existing destination file before calling `rename()`. Both LittleFS and SD/FAT `rename()` fail if the destination already exists, which broke manifest writes (`_index.json`) on SD-backed boards whenever a prior manifest was present. The temp-file-then-rename crash-safety guarantee is unchanged; the extra `remove()` only fires when a stale destination is present.
- **WiFi TX buffer exhaustion prevention** — prevent `transport_drv_sta_tx` assert crashes on ESP32-P4 (ESP-Hosted SDIO) caused by outbound traffic bursts. Large file downloads (session data, FsIndexedStore documents) now stream through a chunked `AwsResponseFiller` callback with a 4 KB cap (`HTTP_STREAM_CHUNK_SIZE`) instead of `request->send(LittleFS, ...)`, letting the async TCP event loop yield between chunks. MQTT post-connect burst (HA discovery, subscribes, state publishes) is paced with `delay(1)` yield points between handler groups in `onConnected()` and between batches of discovery publishes in `ha_discovery_publish_health()`. Total added latency is ~10 ms — imperceptible on connect time. Applies to all boards (non-P4 boards also benefit from reduced lwIP buffer pressure).
- **BTHome v2 advertisements not discovered by Home Assistant** — two issues prevented HA from picking up the new `esp32c3-withsensors` reference build over BLE: (1) the 22-character device name consumed 24 of the 31-byte legacy-advertisement budget, leaving only 4 bytes for the 8-byte BTHome service-data block — the controller silently dropped the service data, so the advertisement on air carried only Flags + Name. The name is now moved to the scan response so the primary advertisement carries Flags + BTHome service data exclusively. (2) Arduino BLE (Bluedroid) defaults TX power to roughly 0 dBm; the reference NimBLE implementation uses `ESP_PWR_LVL_P9` (+9 dBm, roughly 2.5× the range), which matters on boards with a weak PCB antenna (ESP32-C3 Super Mini) trying to reach a BLE proxy across a room. `ble_telemetry_init()` now calls `BLEDevice::setPower(ESP_PWR_LVL_P9, …)` for both `ESP_BLE_PWR_TYPE_ADV` and `ESP_BLE_PWR_TYPE_DEFAULT`. Init log now reports `(TX +9 dBm)`.
- **ESP32-C3 OOM at boot in AP mode + portal stream stalls on small-RAM SoCs** — the ESP32-C3 Super Mini (~400 KB internal SRAM) could not survive boot into AP mode: softAP + lwIP + AsyncTCP exhausted the heap before `mqtt_sub_store` could `calloc` its topic cache, panicking before the portal came up; even after AP came up, portal asset streams stalled because the 4 KB `HTTP_STREAM_CHUNK_SIZE` could not be satisfied from the fragmented DMA-internal heap left after DHCP/DNS pools allocated. Fixes: (1) `app.ino` now skips sensor / BLE / MQTT subsystem init in AP mode, reserving RAM for softAP + portal; (2) `esp32c3-withsensors` `board_overrides.h` sets `HTTP_STREAM_CHUNK_SIZE=1024` (4× less DMA-internal pressure per chunk) and `AP_MAX_CONNECTIONS=1` (honored via `WiFi.softAP()` in `web_portal_ap.cpp`); (3) `portal_nav.js` populates the version badge and starts health polling on first nav so headless / AP landings show fresh values immediately.
- **Dummy sensor showed up in HA Diagnostics tab as a string** — the `dummy_sensor` HA discovery payload set `entity_category="diagnostic"` and omitted `state_class`, so HA placed the entity in the Diagnostics tab and treated the value as a non-numeric string (no history, no graphs). Now uses `state_class="measurement"` and `entity_category=nullptr` to match the BME280 sensor pattern: the entity appears in the main device entity list and HA enables history + graphs.

## [1.15.0] - 2026-05-12

### Added

- **List widget and ListProvider registry** — a new generic list widget that renders a scrollable, tappable list of items inside a pad button. Data is supplied by pluggable providers registered at runtime via `list_provider_register()`. Tapping an item dispatches the button's configured tap actions with scoped `[list:provider_id.selected]` binding resolution; long-pressing dispatches long-press actions the same way. Each provider tracks its own selected item independently, and the binding engine resolves the token to the selected item's ID at dispatch time. The widget shows "No items" for empty providers and "Source not found" when the configured provider ID doesn't exist. The portal relabels tap actions as "Select Action" when the list widget is active and injects a synthetic "Selected {Title} Item" screen-target option that auto-generates the `[list:provider_id.selected]` binding token. Includes a built-in `pads` provider that lists all configured pads with their custom names (item IDs: `pad_0`, `pad_1`, etc.). Covered by 15 host-native unit tests.
- **Web portal UI redesign** — rebuilt the web portal as a single-page application with a responsive two-level navigation shell. The outer sidebar organizes settings into 8 categories (Device, Display, Pads, Actions, Connectivity, Audio, Sensors, Firmware) with emoji icons; clicking a category item loads its content via AJAX fragment injection without a full page reload. Styled with Bootstrap 5.3 (CSS only, no JS bundle) plus a custom `portal-custom.css` overlay for portal-specific theming. Dark/light mode follows the OS preference. The sidebar collapses to a hamburger menu on mobile. Each feature module registers itself through a C++ component registry (`REGISTER_COMPONENT` macro with static constructors) — components declare their nav category, display name, sort order, config CRUD handlers, and custom REST actions. The framework dispatches routes generically: `GET/POST/DELETE /api/component/{id}/config` and `GET/POST/PUT /api/component/{id}/{action}`. Authentication is enforced centrally in the dispatchers (`portal_auth_gate`). Fragment HTML files use a `{{PLACEHOLDER}}` template system for shared partials (binding help, reboot overlay). Old multi-page URLs (`/home.html`, `/network.html`, `/firmware.html`) redirect to the shell with the correct hash fragment for backward compatibility. The portal stress test and documentation are updated to match the new asset paths.
- **Brightness and volume health binding keys** — new `[health:brightness]` (0–100, backlight level) and `[health:volume]` (0–100, audio volume, requires `HAS_AUDIO`) binding keys for displaying current device settings on pad buttons. Both keys also appear as conditional rows in the `[health:table]` / `[health:extended_table]` widget output — brightness shows on all display boards, volume only on boards with audio hardware.
- **Icon + center label co-display** — buttons can now show both an icon and a center label simultaneously. A new **Icon Position** setting controls layout: *Above label* (default, vertical stack), *Left of label* (horizontal row), or *Centered* (icon centered, label underneath). Configurable per-button and as a device-wide button default. The pad editor grid preview reflects all three layout modes. When a gauge, bar chart, or sparkline widget is active, the widget controls icon/label placement and the position dropdown is hidden. All six widget `createUI` signatures now receive the center label explicitly, replacing the gauge's previous child-scan heuristic.
- **Numeric rocker widget** — a new widget type that splits a button into 4 tap zones for fine and coarse numeric adjustment (`«  ‹  center  ›  »`). Uses one action template with a `{step}` placeholder — the widget substitutes the correct signed step value at tap time. Supports both horizontal (default) and vertical axis. Zone widths are pixel-clamped (12%/15% of span, min 40 px, max 80 px) so zones stay usable on any button size. The center zone works as a normal button with full tap and long-press action support; outer/inner zones use a dedicated adjustment action. Step values support decimals (e.g. 0.1, 0.5) and setting a step to 0 disables that zone pair, with the remaining zone expanding to fill the freed space. Visual indicators (`<<`, `<`, `>`, `>>` or `▲▲`, `▲`, `▼`, `▼▼`) mark each zone with configurable color and opacity.
- **Minimum brightness floor** — display brightness is now clamped to a minimum of 5% (`MIN_USER_BRIGHTNESS`) for button actions and NVS config load. Prevents the display from being set to zero brightness (effectively off) without using the screensaver. The transient REST API endpoint (`PUT /api/display/brightness`) allows brightness 0 so the browser can blank the backlight during save sequences on MIPI-DSI boards. The floor is board-overridable via `#ifndef` guard.
- **Bindable action values** — all action value fields now support `[scheme:key]` binding templates, resolved at dispatch time. MQTT topic and payload, BLE key sequence, beep pattern, volume/brightness values, timer values, and all notify fields can use live data from any binding scheme. For example, an MQTT publish action can use `[health:cpu]` as its payload, or a beep pattern field can reference `[mqtt:home/alerts/pattern]`. The pad editor shows an `fx` badge on supported fields. Previously only notify text and color fields supported bindings.
- **Screensaver sleep optimization** — when the screensaver is fully asleep, the LVGL render loop throttles from ~50 fps to 5 Hz (`SCREENSAVER_SLEEP_TICK_MS`, default 200 ms), `screen->update()` calls are gated, and the display panel is put into hardware sleep mode via `displaySleep()`/`displayWake()` on the `DisplayDriver` HAL. CPU usage drops from ~30% to ~2% during sleep. Panel sleep is implemented for all active drivers: MIPI-DSI (DCS sleep-in/out), TFT_eSPI (command 0x10/0x11), Arduino_GFX (bus command), and ST77916 QSPI. FPS correctly reports 0 during sleep. The tick interval is board-overridable via `#ifndef` guard.

### Changed

- **GitHub Actions Node.js 24 compatibility** — updated third-party workflow actions to Node.js 24-compatible versions: `peter-evans/find-comment` v3→v4, `peter-evans/create-or-update-comment` v4→v5, `softprops/action-gh-release` v1→v2 (was Node 12), `actions/upload-pages-artifact` v3→v4 (with `include-hidden-files: true` for `.nojekyll`). Moved `GITHUB_TOKEN` from env var to `token` input in the release workflow. Official `actions/*` repos remain at current versions (Node 24-compatible when forced). (Closes #23)
- **Timer binding numeric default** — `[timer:N]` (no format parameter) now resolves to raw seconds with decisecond precision (e.g. `"45.3"`, `"0.0"`, `"-5.3"`) instead of `mm:ss` formatted text. This makes timer bindings usable as data sources for gauge, bar chart, and sparkline widgets, which parse values with `strtof()`. All named formats (`mm:ss`, `hh:mm:ss`, `ss`, `mm:ss.d`) continue to work when explicitly requested. The portal validator now allows `[timer:N]` and `[timer:N;ss]` in widget data bindings while still rejecting non-numeric display formats.
- **Per-board intermediate build cache** — `build.sh` now passes `--build-path build/<board>/intermediate/` to `arduino-cli compile`, giving each board its own persistent object cache. Switching between boards no longer invalidates the entire library cache, making incremental rebuilds seconds instead of minutes. Disk usage grows to ~170 MB per board (~1 GB for 6 boards). `clean.sh` already removes the full `build/` tree including intermediate caches. CI builds are unaffected. (Closes #25)
- **Unified volume, brightness, and timer action patterns** — volume and brightness actions now use a consistent set/adjust model. "Set" assigns an absolute value; "Adjust" adds a signed delta. Both appear as separate sub-options under System Command in the pad editor. Timer actions gain a new "Set Countdown" command alongside the existing "Adjust Countdown". All three action types store values as strings, enabling the numeric rocker `{step}` placeholder for hardware-driven adjustment. The old `up`/`down` volume and brightness modes and the packed `id:command:value` timer format are replaced (breaking change for existing pad configs using these actions).
- **Volume and brightness moved to System Command** — the "Set Volume" and "Set Brightness" action types are now sub-options of System Command in the pad editor, alongside Reboot Device, Reconnect WiFi, and Enable Screensaver. This consolidates all device-level operations under a single dropdown. On the wire, volume and brightness actions still use their native `type:"volume"` / `type:"brightness"` JSON format for backward compatibility with existing dispatch logic.

### Fixed

- **Brightness lost after screensaver wake** — runtime brightness changes (button actions, REST API) were written directly to the display driver, bypassing the screensaver's internal tracking. When the screensaver activated and then woke, the display reverted to the original NVS-configured brightness instead of the user-chosen level. The fade-out also jumped to the stale tracked value before animating. All brightness changes now route through `screen_saver_manager_set_brightness()` which updates the in-RAM config, internal tracking, and driver atomically. If the display is asleep, setting brightness triggers a wake to the new level.
- **Vertical numeric rocker sign convention** — tapping the bottom zone of a vertical numeric rocker now correctly decreases the value (was increasing). Top zones increase, bottom zones decrease, matching the natural expectation of "up = more".
- **Pad editor long-press action slots** — opening the button editor showed all 3 long-press action slots expanded instead of only slot 1 (with the remaining slots addable via the "+ Add" link). The `padWidgetTypeChanged()` function unconditionally force-showed all LP wraps, overriding the progressive disclosure set during dialog initialization. Now only slot 0 is ensured visible; slots 1–2 respect the dialog's data-driven visibility. Also removed a dead no-op loop over tap action wraps and made the tap add-action link use the same `padUpdateAddLink()` pattern for consistency.

## [1.14.0] - 2026-04-19

### Added
- **System command button action** — new "System Command" action type lets you assign device-level operations to any button tap, long-press, or swipe gesture. Three commands available: **Reboot Device** (with 200 ms flush delay), **Reconnect WiFi** (triggers a clean disconnect + reconnect through the tiered escalation state machine), and **Enable Screensaver** (immediately activates the screensaver). Unknown commands are logged and ignored for forward compatibility. Configurable in the web portal action editor with a command sub-selector dropdown.

- **Pad building blocks** — pre-configured groups of buttons that you can insert into any pad from the **More ▾** menu. Select a block, click an empty cell to place it, and the block's buttons, spans, bindings, and actions are inserted automatically. A live ghost overlay shows where the block will land (green for valid, red for overlap or out-of-bounds). Press Escape or Cancel to exit placement mode. Blocks check grid dimensions, free cell count, and the 64-button limit before offering placement. Ships with a built-in **Countdown Timer** block (3 rocker buttons + 2-column timer display with `font_family:segment`) and a **System Info** block (network bar, triple CPU/RAM/PSRAM gauge, chip info, and uptime — all powered by health bindings). The block catalog uses a registration API (`pad_block_register()`) so feature branches can add their own blocks without merge conflicts.
- **Notification bubble action** — a new "Show Notification" button action that displays a floating message bubble on the device screen. Supports customizable text, duration, text/background/border colors, opacity, font size, and location (top, center, bottom). All text and color fields support binding templates for dynamic content. Duration `0` creates a persistent notification that stays until tapped. Font size defaults to the same scale-tier font used by button center labels (scales with display resolution). Bubble sizing is responsive — minimum 40% screen width with dynamic padding scaled to resolution. Also exposed as a Home Assistant text entity (`~/notify/set`) that accepts plain text (default styling) or JSON for full control. Empty message dismisses the active bubble.
- **Rocker widget** — a new widget type that splits a button into two tap zones. Tap the top half to trigger one set of actions, tap the bottom half to trigger another — ideal for brightness up/down, volume +/−, or any value you want to adjust from a single button. Reuses existing tap and long-press action slots for the two zones (no schema changes). Supports both vertical (up/down, default) and horizontal (left/right) axis. Visual cue: small chevron indicators (▲▼ or ◄►) at the edges. Tap flash covers only the tapped half. Zone B (down/right) uses the device long-press beep pattern for a distinct audio cue. Configure axis, indicator color, and opacity in the button editor under Rocker Settings.
- **Gauge needle cutoff** — new `Needle Cutoff` parameter (0–99%) removes the inner portion of the gauge needle starting from the center point, preventing overlap with the center label or icon. Set in the pad editor under the gauge widget section. Default 0 preserves the existing full-length needle.
- **Per-board grid limits** — `MAX_PAD_BUTTONS`, `MAX_GRID_COLS`, and `MAX_GRID_ROWS` are now overridable per board via `board_overrides.h`. The pad editor dynamically populates grid size dropdowns from the device's `/api/info` endpoint. The jc3636w518 (360×360 round display) is set to 5×5 max grid and 3 LRU cached pads, reducing peak PSRAM usage from ~5.3 MB to ~0.8 MB.
- **Brightness button action** — new `brightness` action type sets, increases, or decreases display backlight brightness (configurable step size or absolute set, default ±10%). Values clamped to 0–100%. Session-only — not persisted to NVS.
- **Expert panel code review system** — new pre-commit review infrastructure with 9 specialized expert reviewers (architecture, binding-system, dead-code, docs, DRY, ESP32, KISS, naming, performance). Run via the `sanitycheck` prompt or `Code Review` agent. Findings are presented in a single numbered table with batch fix/skip triage. Each expert is defined by a standalone `.instructions.md` file in `.github/instructions/review-experts/`, making the system extensible by adding new files.
- **Scoped instruction files** — extracted domain-specific conventions from `copilot-instructions.md` into 8 standalone `.instructions.md` files with `applyTo` frontmatter for automatic context-scoped loading. Covers web portal, config settings, display/touch HAL, terminology, agent guidelines, diagramming, compile-time flags, and binding system. Reduces base agent context from 52 KB to 12 KB; domain knowledge loads only when editing relevant files.
- **Drag-to-resize buttons** — in the pad editor, hover over any button to reveal thin drag handles on all four edges. Drag an edge outward to grow the button into adjacent empty cells, or inward to shrink it. The resize snaps to cell boundaries with an early threshold (~20% into the next cell) for a responsive feel. Occupancy validation prevents overlapping other buttons. Works with both mouse and touch input.
- **Drag-and-drop button move** — in the pad editor, drag any configured button to an empty cell to move it. The button keeps its full configuration (labels, actions, colors, icon, widget). Multi-cell spans are preserved when the target has room, otherwise the button is placed as 1×1. A green dashed outline highlights valid drop targets while dragging. Drag-and-drop is automatically disabled during block placement mode and does not apply to template ghost buttons.
- **Event-driven WiFi reconnection with tiered escalation** — replaced the blocking WiFi reconnect watchdog with a non-blocking state machine driven by `WiFi.onEvent()` callbacks. Display, touch, and screensaver remain fully responsive during any WiFi outage. Three recovery tiers: Tier 1 (0–60 s) trusts SDK auto-reconnect; Tier 2 (60 s–5 min) issues non-blocking reconnects with exponential backoff (10 s → 60 s cap); Tier 3 (5–10 min) performs a hard WiFi stack reset (`WIFI_OFF` cycle on S3, safe disconnect+begin on P4). Device reboots after 10 min total outage. On reconnection: mDNS restarted, RSSI cache refreshed, recovery logged with tier and duration. Gateway ping liveness detection triggers the state machine. All tier thresholds are board-overridable via `#ifndef` guards (`WIFI_TIER1_DURATION_MS`, `WIFI_TIER2_DURATION_MS`, `WIFI_REBOOT_AFTER_MS`, `WIFI_TIER2_BACKOFF_BASE_MS`, `WIFI_TIER2_BACKOFF_MAX_MS`). P4 boards skip `WIFI_OFF` toggle for SDIO stability. Thread safety uses `std::atomic<bool>` flags. Backoff and tier logic covered by 23 host-native unit tests.

### Changed

- **Volume button action no longer persists to NVS** — volume changes from the `volume` button action are now session-only, matching the new brightness action behavior. Volume resets to the NVS-saved value on reboot.

### Fixed

- **Widget animation stuck on rapid bindings** — bar chart and gauge widgets appeared frozen when their data binding resolved faster than the configured animation duration (e.g. `[time:%ms]` every ~10–20 ms vs 300 ms ease-out). Each `lv_anim_start()` replaced the running animation and reset the ease-out curve before any visible progress. Widgets now track the last update timestamp and fall back to direct-set when updates arrive faster than `anim_ms`. Slow-updating bindings (MQTT sensors) still animate smoothly.
- **Compile-time flags report for inheriting boards** — `compile_flags_report.py` now resolves relative `#include` directives in board override files, so boards that inherit from a parent (e.g. `jc4880p433-hx711` including `../jc4880p433/board_overrides.h`) correctly report inherited flags like `HAS_DISPLAY` and driver selectors. Previously these boards showed `(none)` for active features and `—` for driver selectors in build logs and the compile-time flags doc.
- **P4 letterbox scaling black bars** — letterbox mode on ESP32-P4 boards produced unnecessary black bars on both axes because the PPA hardware scaler quantises to m/16 steps, undershooting the ideal scale on most aspect ratios. Replaced PPA with a CPU bilinear RGB565 scaler for letterbox mode while keeping the fast HW JPEG decoder. Cover mode continues to use PPA where quantisation is harmless.
- **PadConfig OOM log flood** — when `buildTiles()` failed to allocate PadConfig or binding arrays, it returned without setting `tilesBuilt`, causing the LVGL task to retry every frame (~30 Hz) and flood the serial log. Now marks `tilesBuilt = true` on OOM so the error logs once per config generation change.
- **Template-inherited icons showing wrong image** — pads using a template pad could display stale or wrong icons for inherited buttons after editing. The icon cache retained old page-local entries even after icon files were deleted, and the preload path skipped refresh for keys already in cache. Fixed by invalidating page-prefixed cache entries when page icons are deleted and always reconciling preloaded icons from the current on-disk or template source.
- **Health table builder missing board config include** — `health_table_builder.cpp` was missing `#include "board_config.h"`, which defines the `HAS_DISPLAY` guard used at the top of the file. Could cause compilation failures depending on include order.

## [1.13.0] - 2026-04-11

### Added
- **CI test job** — host-native unit and integration tests now run automatically on every PR in the GitHub Actions build workflow. Tests execute in parallel with firmware builds, and test failures block the PR summary comment. ArduinoJson headers are installed on-the-fly for tests that need them.
- **Hardware JPEG decode + PPA scaling on ESP32-P4** — image fetch slots on ESP32-P4 boards now use the hardware JPEG decoder (`driver/jpeg_decode.h`) and PPA SRM scaler (`driver/ppa.h`) instead of software tjpgd + CPU bilinear interpolation. Decode time drops from ~50 ms to ~10 ms per frame. The PPA handles both cover and letterbox scale modes with 1/16-step precision. Output buffers are 64-byte cache-line aligned for PPA DMA. The hardware handles are lazy-initialised once and reused across frames. PNG images and all non-P4 boards continue to use the unmodified software path. Falls back transparently to software on any hardware failure. Gated by `CONFIG_IDF_TARGET_ESP32P4`.
- **MJPEG streaming for camera buttons** — when a button's image URL serves a `multipart/x-mixed-replace` MJPEG stream, the device opens a persistent TCP connection and reads frames continuously instead of making repeated per-frame HTTP requests. Eliminates per-frame TCP setup and camera-side capture latency, improving camera button frame rates from ~2–3 fps (snapshot mode) to ~8–15 fps (streaming mode). Mode is auto-detected from the HTTP `Content-Type` response header — no config change needed, existing snapshot URLs continue to work unchanged. Set **Refresh Interval to `0`** for streaming. Compatible with go2rtc, Frigate, and any `multipart/x-mixed-replace` source. Also reduces image fetch internal RAM usage: max slot count reduced 64→16, slot and connection arrays moved from static `.bss` to PSRAM allocation, and MJPEG stream close bypasses the HTTPClient data drain to speed up socket cleanup.
- **Boot actions** — configure up to 3 sequential actions to run when the device boots (e.g., play a startup sound, publish an MQTT message, navigate to a specific pad). Uses the same action system as buttons and swipe gestures. Configure in the new Boot Actions section on the Home page, or via the REST API (`GET/POST /api/boot-actions`). Stored on LittleFS at `/config/boot_actions.json`. Dispatched after the first screen is shown during boot.
- **Sound player** — play uploaded MP3 files through the speaker. Upload `.mp3` files (≤512 KB) via the new Sound Files section on the Home page, or the REST API. Assign a "Play Sound" action to any button with optional volume override. Also available as an MQTT text entity (`~/audio/sound/set`) for Home Assistant integration. Uses the minimp3 decoder (CC0 license) with linear interpolation resampling to 16 kHz. MP3 header validation rejects non-MP3 uploads. Compile-time gated by `HAS_SOUND_PLAYER` (defaults to `HAS_AUDIO`).
- **Custom display fonts** — three additional font families for button labels, ideal for hero values and specialized displays. Use `font_family:dseg7` (7-segment LCD), `font_family:bebas` (bold condensed), or `font_family:doto` (dot-matrix / pixel) in label style overrides. Aliases: `segment` for dseg7, `pixel` for doto. All families share the same 7 sizes as the built-in Montserrat font (12, 14, 18, 24, 32, 36, 48). Gated by `HAS_CUSTOM_FONTS` (defaults to `HAS_DISPLAY`). Font C sources are generated by `tools/generate-fonts.sh` from TTF files via `lv_font_conv`.
- **Deferred flash I/O in LVGL task** — action dispatch now defers NVS writes and LittleFS access to the main loop, preventing crashes on ESP32-P4 boards where the LVGL task stack resides in PSRAM.
- **Device-level timer configuration** — timer mode (count-up / countdown), countdown duration, and expire actions are now configured once at the device level on the Home page, instead of being scattered across individual button actions. Expire actions support the full action system (play sound, MQTT publish, screen navigation, beep pattern, or any combination of up to 3 actions). Stored on LittleFS at `/config/timers.json` with a dedicated REST API (`GET/POST /api/timers`). Timer button actions are simplified to runtime control only (toggle, start, stop, pause, reset, adjust).
- **Table widget** — a new button widget for rendering structured multi-column table data, with configurable table font style and optional scrolling.
- **Health table bindings** — added `health:table` and `health:extended_table` binding keys for structured table payloads, including table-widget validation and binding-reference documentation in the web portal.

### Changed
- **Label style `font` renamed to `font_size`** — the label style DSL property for overriding font size is now `font_size` (e.g., `font_size:24;align:left`). The old `font` key still works for backward compatibility but is no longer documented.
- **Shared action parse/serialize** — extracted `action_parse()` and `action_to_json()` into a shared `action_parse.cpp/h` module, eliminating duplicated code between pad_config, swipe_config, and the new boot_actions module. Also fixes a drift bug where swipe actions were missing `sound_file`, `sound_volume`, and `timer_*` field handling.
- **Timer action simplified** — removed `Set Countdown`, `Set Mode`, `Default Countdown`, `Expire Beep Pattern`, and `Expire Beep Volume` from the button timer action editor. These are now part of the device-level timer configuration. The `timer_countdown`, `timer_expire_beep`, and `timer_expire_volume` fields have been removed from `ButtonAction`.

### Removed
- **Per-button timer configuration fields** — `timer_countdown`, `timer_expire_beep`, and `timer_expire_volume` removed from `ButtonAction` struct. Use the device-level timer configuration on the Home page instead.

## [1.12.0] - 2026-03-27

### Added
- **Widget animations** — bar chart and gauge widgets now smoothly animate to new values instead of jumping. Arcs sweep, needles rotate, and bars grow/shrink with configurable ease-out transitions. Set **Animation (ms)** per widget in the pad editor (0–5000 ms, default 300, 0 = instant). First data arrival always snaps immediately to avoid animate-from-zero on screen load. Zero-centered gauge arcs animate correctly in both directions.
- **Image fetch frame drop telemetry** — the image fetch subsystem now tracks per-slot frame drops (when LVGL hasn't consumed a frame before the next one arrives). Drop counts are exposed in `/api/health` under `image_fetch.slot_N_drops` and logged at debug level. Adds `image_fetch_get_drops()` public API. Closes #18.
- **Template pads** — set any pad as a "template" for another pad. Buttons from the template pad automatically appear in empty grid positions, shown as ghost overlays in the editor. Template buttons and bindings are merged at load time (target pad always wins on conflict). No chaining — a template pad's own template reference is ignored. Configure via the new **Template Pad** dropdown on the Pads page.
- **Device-level button defaults** — set default background, text, and border colors, border width, corner radius, and label styles once for the entire device. All buttons on all pads inherit these defaults automatically, saving you from repeating the same appearance settings on every button. Per-button overrides still take precedence. Configure in the collapsible **Button Defaults** section at the bottom of the Pads page. Stored as a separate JSON file on LittleFS (`/config/button_defaults.json`) with a dedicated REST API (`GET/POST /api/button-defaults`).
- **Reset to default** — when a button has a custom color or border override, a small ↩ link appears next to the field label in the button editor. Click it to revert to the pad default.
- **Audio support for JC4880P433** — enabled ES8311 codec + power amplifier on the GUITION JC4880P433 board. Pin mapping sourced from the [community BSP](https://github.com/csvke/esp32_p4_jc4880p433c_bsp): MCLK=GPIO13, BCLK=GPIO12, LRCK=GPIO10, DOUT=GPIO9, PA enable=GPIO11. All existing audio features (beep patterns, tap/long-press cues, MQTT siren/volume, timer expiry beep) now work on this board.
- **Guition JC1060P470C board support** — new ESP32-P4 board with 7.0" 1024×600 IPS display (JD9165 MIPI-DSI driver), GT911 capacitive touch, and ES8311 + NS4150B audio. Adds `jd9165_dsi_driver` display backend. Configured in portrait orientation (600×1024) by default.
- **MIPI-DSI portrait rotation via PPA** — ESP32-P4 boards with MIPI-DSI displays can now run in portrait orientation using the ESP32-P4's PPA (Pixel Processing Accelerator) hardware for async block rotation. LVGL renders in portrait coordinates; the PPA SRM module rotates each flush block to landscape for the physical panel, then DMA2D transfers to the framebuffer — all asynchronous with no CPU copy. Achieves ~25 FPS in portrait (vs ~30 FPS landscape). Enabled per-board by setting `DISPLAY_ROTATION` to 1 or 3 in `board_overrides.h`.
- **ES8311 codec init fixes** — aligned codec initialization with the official Espressif ADF driver: corrected REG37 DAC source select (0x48→0x08), added REG44 writes for I2C noise immunity and internal reference, fixed COEFF_DAC_OSR (0x10→0x20), and added 50 ms MCLK stabilization delay. Improves reliability on all ESP32-P4 audio boards.
- **Multi-action buttons** — each button now supports up to 3 sequential actions per tap and per long-press (previously limited to 1). Actions execute in order: e.g., MQTT publish → play beep → navigate to screen. Useful for combined workflows like tare-then-start-brew, or publish-then-navigate. The pad editor shows only the first action by default; use the "+ Add tap/long-press action" link to reveal additional slots.
- **Hero label typography controls** — label style overrides now support a larger built-in font size `font:48` for big, high-emphasis button labels (for measurements, status headlines, and other hero text use cases).
- **Label style `font_upscale`** — new optional runtime scale modifier for label text (`font_upscale:1.0` to `font_upscale:2.0`). Works with both automatic scale-tier fonts and explicit `font:<size>` overrides, enabling combinations like `font:36;font_upscale:1.4`.
- **Gauge target zone & markers** — gauges now support a bindable target value with visual markers across all active rings. Configure a target value (e.g., setpoint from MQTT), and the gauge draws a tick mark at that position plus an optional colored zone centered on it. The target zone angle specifies the total zone width in degrees (divided by 2 for ± rendering). Both the marker color and zone color support binding expressions for dynamic theming. Boundary ticks at the zone edges help delineate the target range. Useful for thermostat setpoints, power budget targets, or any "desired value" overlay.
- **Binding syntax validator** — binding fields across the pad editor and Home page now validate syntax in real time as you type. Catches bracket mismatches, unknown scheme names (with fuzzy "did you mean?" suggestions), incorrect parameter counts, invalid health/timer keys, malformed printf format strings (e.g., `%.0f`, `%d`), and expression syntax errors (e.g., `[expr:1 +]`). Nested bindings inside `[expr:]` are recursively validated. Errors appear as inline red messages below the field, and saving is blocked until errors are resolved. Validation runs on a 400 ms debounce while typing and immediately on blur.

### Changed
- **Faster boot sequence** — reduced time-to-first-screen by ~6 seconds on ESP32-P4 boards. WiFi hardware initialization (SDIO link to C6 co-processor) now starts before display and config init, overlapping the ~2–5 s link bring-up with other work. Reduced post-Serial settle delay from 1000 ms to 100 ms. Splash screen IP/status display shortened from 2500 ms to 500 ms and the separate "Ready!" delay removed entirely. MQTT discovery now runs during the splash phase rather than adding to it.
- **Simplified audio defaults** — new firmware defaults for a better out-of-box experience: volume 50% (was 70%), tap beep `500:40` (was silent), long-press beep `500:40 60 1000:40` (was silent). Beep patterns are now a clean 2-level system: device default (Home page) → action override. Per-button beep overrides (the "Audio Feedback" section in the button editor) have been removed entirely. To customize audio for a specific button, add a Play Beep or Play Sound action — this automatically suppresses the device-level feedback beep. Sound actions (`ACTION_TYPE_SOUND`) now also suppress the feedback beep, fixing the previous bug where the beep and MP3 file would overlap.
- **JSON format**: Button actions are now stored as arrays (`"actions": [...]` / `"lp_actions": [...]`). The firmware transparently reads the old single-object format (`"action": {...}` / `"lp_action": {...}`) for backward compatibility with existing configs on the device.

## [1.11.0] - 2026-03-18

### Added
- **Timer engine** — 3 independent timers with count-up (stopwatch) and countdown modes. Assign timer actions to buttons to toggle, start, stop, pause, resume, reset, or lap timers directly from the touch screen. Countdown timers display negative values (e.g., "-0:05") when running past zero.
- **Timer binding scheme** — display timer values on any button label using `[timer:N]` bindings. Supports multiple formats (`mm:ss`, `hh:mm:ss`, `ss`, `mm:ss.d`) and state queries (`[timer:N_state]`, `[timer:N_expired]`, `[timer:N_mode]`).
- **Timer countdown presets** — configure a default countdown duration per button. When navigating to a pad, the first button referencing each timer automatically sets its countdown preset (only when the timer is fresh/stopped at zero).
- **Timer expiry beep** — configure a beep pattern and optional volume override that plays when a countdown timer reaches zero. Edge-triggered to fire exactly once per countdown cycle.
- **Timer adjust countdown** — new `Adjust Countdown Time` action adds or subtracts seconds from a running countdown preset. Useful for "+15s" / "-10s" quick-adjust buttons.
- **Configurable swipe actions** — swipe left, right, up, or down on any screen to trigger actions with full button parity (screen navigation, back, MQTT publish, BLE key sequence, BLE pair). Default: swipe right = back. Configure via the new Swipe Actions section on the Home page or the REST API (`GET/POST /api/swipe-actions`). Stored on LittleFS with 300ms debounce to prevent multi-fire.
- **Shared action dispatch** — extracted button and swipe action execution into a shared `action_dispatch` module, eliminating code duplication between pad buttons and swipe gestures.
- **Shared action editor UI** — extracted the action type/screen/MQTT/key editor into a reusable `portal_action_editor.js` component used by both the button editor dialog and the swipe actions form.
- **WiFi gateway ping liveness check** — the WiFi watchdog now pings the default gateway every 30 seconds to detect "ghost connected" states where `WiFi.status()` reports connected but the radio link is actually dead (common on ESP32-P4 with ESP-Hosted). After 3 consecutive ping failures (~90s), forces a WiFi disconnect and reconnect. Runs as a low-priority async task with zero impact on display rendering. Silent in the happy path — only logs on failure or recovery.
- **Audio subsystem** (ESP32-P4 boards) — ES8311 codec + NS4150B amplifier over I2S with async FreeRTOS playback. New beep pattern DSL (`freq:dur` tones, bare `dur` silence gaps, space-delimited). Device-level volume control (0–100%, NVS-persisted) with slider on the Home page.
- **Beep button action** — new `beep` action type plays a configurable beep pattern with optional per-action volume override.
- **Volume button action** — new `volume` action type sets, increases, or decreases device audio volume (±10% steps or absolute set). Volume changes persist to NVS.
- **Configurable audio cues** — device-level tap and long-press beep patterns that play automatically when a button with an action is pressed. Configured in the Home page Audio section using the beep pattern DSL (e.g. `800:80` for a quick tap click, `600:40 40 600:40` for a double-chirp on long-press). Buttons with no action configured are completely inert — no visual tap flash and no audio cue. Per-button overrides in the button editor's Audio Feedback section let you customize or suppress (enter `none`) the sound for individual buttons. Swipe gestures also use the device-level tap beep. Beep actions are auto-suppressed to avoid double-beep.
- **Home Assistant audio integration** — the device speaker is controllable from Home Assistant via auto-discovered MQTT entities (no YAML needed):
  - **Siren** entity — looping tone with preset selection (default, alert, doorbell, warning, custom), volume override, and optional auto-stop duration
  - **Volume** number entity — set device volume (0–100%), persisted across reboots
  - **Custom Tone** text entity — define a beep pattern DSL string, then play it via the siren with `tone: "custom"`
  - **Beep / Beep Double / Beep Triple** button entities — one-shot beep triggers
  - See [Home Assistant Integration Guide](docs/ha-integration-guide.md) for usage examples and automation recipes

### Fixed
- **BLE auto-re-pair on stale bonds** — when Windows (or another host) drops its BLE bond after a firmware update (due to GATT database hash change), the ESP32 now detects that the reconnecting peer matches the previously bonded owner and automatically clears the stale bond and enters a 60-second re-pair window. Previously, the device would reject the now-unbonded host indefinitely, requiring manual pairing via the web portal. The owner's identity address is persisted in NVS for cross-reboot detection.
- **Missing auth on icon install route** — restored `portal_auth_gate()` on `POST /api/icons/install`.
- **Sparkline min/max labels overlapping current-value labels** — clamped min/max marker labels to the chart plot area so they no longer intrude into the right-side margin reserved for current-value line labels.
- **Sparkline current dot disconnected from line** — changed the X-axis mapping to use `chart_w - 1` instead of `chart_w`, so the rightmost data point stays on the last pixel inside the clipped chart area. Fixes the visual gap between the line endpoint and the current-value dot, and prevents LVGL's rounded line cap from being clipped at the chart edge.

## [1.10.0] - 2026-03-16

### Added
- **WiFi health binding keys** — new `[health:wifi_connected]` (`ON`/`OFF`) and `[health:wifi_ssid]` (connected network name) binding keys for building WiFi status indicators directly on pad buttons
- **BLE HID keyboard** — the macropad can now act as a Bluetooth keyboard. Assign a `key` action to any button to send keystrokes (single keys, modifier combos, media keys, or multi-step sequences) to a paired host. Assign a `ble_pair` action to clear bonds and open a fresh 60-second pairing window. Features:
  - Key sequence DSL with text literals, modifier keys, consumer/media keys, and delays
  - Single-owner pairing policy: one bonded host at a time, unbonded peers rejected outside the pairing window
  - Runtime enable/disable toggle on the Home page (disabled by default, saves ~70 KB RAM when off; requires reboot)
  - BLE state exposed in `/api/health` (`ble_status`, `ble_state`, `ble_name`, `ble_pairing`, `ble_bonded`, `ble_encrypted`, `ble_peer_addr`, `ble_peer_id_addr`)
  - Health binding support: `[health:ble_status]`, `[health:ble_state]`, `[health:ble_name]`, `[health:ble_pairing]`, etc.
  - New BLE Keyboard section on the Home page with connection status, peer details, and "Pair New Device" button
  - New `POST /api/ble/pairing/start` endpoint for triggering pairing from the portal
  - **ESP32-P4 only** — disabled on ESP32-S3 boards (`HAS_BLE_HID false`) due to insufficient internal RAM for NimBLE + WiFi + display concurrently
  - Improved button editor wording: "Send BLE Keys", "Start BLE Pairing", "Keys to Send" with contextual hint when BLE actions are selected
- **Sparkline current-value labels** — per-line labels that display resolved binding text in a right-side margin, tracking the Y position of the most recent data point. Supports up to 3 labels (one per line), full binding expressions, configurable label width (0 = 50px default), and greedy collision avoidance when labels overlap. Label color inherits the line color. Label-only redraws are throttled to 1 Hz to minimize CPU usage
- **16-pad support with LRU memory management** — expanded from 8 to 16 configurable pads. Heavy per-pad arrays (bindings, tiles, color/number/state bindings) are now lazily allocated in PSRAM on first visit and freed via an LRU-8 eviction cache, keeping peak memory usage comparable to the previous 8-pad implementation. Key changes:
  - `MAX_PADS` raised to 16 (overridable per board in `board_overrides.h`)
  - `MAX_SCREENS` derived from `MAX_PADS + MAX_NON_PAD_SCREENS` (default 26)
  - `SCREEN_HISTORY_MAX` controls both back-navigation depth and LRU cache size (default 8)
  - `DATA_STREAM_MAX_STREAMS` raised to 64 for sparkline widget headroom
  - Pad screen IDs and names generated dynamically (`pad_0`..`pad_15`, `Pad 1`..`Pad 16`)
  - Web portal pad dropdown populated dynamically from `/api/info` `max_pads` field
  - Device export/import loops use `max_pads` instead of hardcoded 8

### Changed
- **Zero-allocation health binding resolve** — WiFi SSID, IP address, and connection status are now cached in static buffers during the 2-second telemetry refresh instead of allocating Arduino `String` objects on every resolve call, eliminating heap fragmentation in the LVGL render loop
- **Expanded health binding keys for system pad use** — added 14 new `[health:]` binding keys for building system-status pads with bar charts and labels. New keys fall into three categories:
  - **Memory totals** (for bar chart `widget_bar_max`): `heap_total`, `heap_internal_total`, `psram_total` — read from `heap_caps_get_total_size()` cached once at init, zero runtime cost
  - **Memory used** (for bar chart `data_binding`): `heap_internal_used`, `psram_used` — computed from `total − free` each refresh cycle
  - **Static device info** (cached once at init): `chip`, `chip_rev`, `cores`, `cpu_freq`, `flash_size`, `firmware`, `board`, `mac`, `reset_reason` — zero ongoing overhead
  - All new keys documented in the Binding Reference tooltip (System Info and Memory Totals sections) and user guides
- **Bindable min/max values for all widgets** — bar chart, gauge, and sparkline min/max scale fields now accept binding expressions (e.g. `[health:psram_total]`) in addition to static numbers. This enables dynamic scaling for system-status pads where the maximum value depends on device hardware. Fields are resolved at render time using the existing `resolve_number()` infrastructure with negligible overhead. Sparkline auto-scale (empty = NAN) is preserved.
- **Terminology consolidation** — standardized user-facing terminology across the entire project to a consistent hierarchy: **Screen** → **Pad** → **Button** → **Widget**. Retired "page" (as synonym for pad), "tile" (as synonym for button), and "cell" (in user-facing text). Key changes:
  - Renamed `PadPageConfig` → `PadConfig` and `MAX_PAD_PAGES` → `MAX_PADS` throughout source code
  - Renamed REST endpoint `/api/pad/tile_sizes` → `/api/pad/button_sizes` with JSON fields `button_w` / `button_h` (breaking API change)
  - Updated web UI: "Button Type" → "Widget", "Normal Button" → "None", "Click a cell to edit its button" → "Click a button to edit it"
  - Updated JS: `padTileSizesCache` → `padButtonSizesCache`, `padGetTileSizes` → `padGetButtonSizes`
  - Updated user-facing docs (`pad-editor-guide.md`, `first-time-setup.md`, `README.md`) to use consistent terminology
  - Added enforced **Terminology Conventions** section to `.github/copilot-instructions.md` with definitions, retired terms, and rules

### Fixed
- **GitHub firmware update crash on ESP32-P4 boards** ([#14](https://github.com/jantielens/esp32-macropad/issues/14)) — OTA updates via GitHub Pages crashed on ESP32-P4 boards due to two independent bugs:
  1. The firmware update task used a PSRAM stack (`rtos_create_task_psram_stack`), but `Update.write()` triggers SPI flash writes that disable the SPI cache — making the PSRAM stack inaccessible and causing an assert in `cache_utils.c`. Fixed by forcing the task to use an internal RAM stack via `xTaskCreate()`.
  2. Concurrent image fetching during OTA exhausted the SDIO WiFi driver's RX buffer pool (the ESP32-P4 uses an external ESP32-C6 for WiFi over SDIO). Fixed by suspending image fetch slots before starting the OTA download and restoring them on error.

### Removed
- **NimBLE / BTHome BLE advertising** — removed the entire BLE BTHome v2 advertising subsystem (`ble_advertiser.cpp/h`, `NimBLE-Arduino` library dependency, `HAS_BLE` compile flag, `PublishTransport` enum, BLE timing config fields, web portal Transport Mode selector and BLE Advertising settings). This simplifies the codebase ahead of the BLE HID keyboard feature. Affected 23 files across firmware, web portal, build system, and documentation.

### Improved
- **Stable BLE identity** — BLE pairing no longer rotates the device's identity address or appends an address suffix to the device name. The device always advertises with the same hardware address and the configured device name, matching how standard BLE HID keyboards work. This fixes issues with Windows caching stale BLE device entries after re-pairing.
- **Quieter BLE re-pairing** — after triggering "Pair New Device", the old host (especially Windows) may keep reconnecting briefly with stale keys. These failed reconnection attempts are now logged at DEBUG level instead of WARN to avoid flooding the serial monitor. The old host eventually backs off, or the user removes the device from their Bluetooth settings before pairing again.
- **Health binding reference in tooltip** — replaced the single-line key list with organized tables grouped by category (System, Memory, WiFi, BLE), each key with a brief description of its value/format. Added color-mapping examples for WiFi status (green/red via `wifi_connected`) and BLE status (5-state color map via `ble_status`)
- **Pad editor Copy keeps dialog open** — the Copy button now saves the current button state and copies to clipboard without closing the editor, so you can continue editing or immediately paste elsewhere
- **Pad editor Paste keeps dialog open** — pasting a button now re-opens the editor showing the pasted content, so you can review or tweak before closing
- **Pad editor Paste preserves col/row span** — copied buttons now retain their column and row span values in the clipboard. On paste, spans are applied if they fit at the target position (within grid bounds and no overlap with existing buttons); otherwise they gracefully fall back to 1×1
- **Pad editor Fill strips span** — "Fill pad with copied button" now strips col/row span values so every cell gets a clean 1×1 button
- **Auto-quoting in expression bindings** — resolved binding text values (e.g. `connected`, `Living Room`) are now automatically quoted before expression evaluation in `[expr:]` bindings. Users can write `[expr:[health:ble_status]=="connected"?"#00ff00":"#ff0000"]` without needing to quote the inner binding. Handles spaces, hyphens, dots, and any special characters in resolved values. Numeric values pass through unquoted so arithmetic continues to work

---

## [1.9.0] - 2026-03-13

### Changed
- **Refactor: split large/complex source files** — four high-maintenance-risk files have been split into focused, single-concern units with no behavior changes:
  - `src/app/web/pads.html` (1043 → 453 lines): extracted 6 HTML fragments (`_widget_bar_chart.html`, `_widget_gauge.html`, `_widget_sparkline.html`, `_style_help.html`, `_health_widget.html`, `_reboot_overlay.html`) using the existing `{{PLACEHOLDER}}` template system; `{{REBOOT_OVERLAY}}` also applied to `network.html`
  - `src/app/display_manager.cpp` (822 → 419 lines): split into `display_task.cpp` (LVGL render + present tasks + flush callback), `display_screen_nav.cpp` (screen navigation), and `display_manager_api.cpp` (C-API wrappers); no interface changes
  - `src/app/screens/pad_screen.cpp` (1028 → 175 lines): split into `pad_tile_builder.cpp` (tile build/clear), `pad_screen_events.cpp` (event handlers), and `pad_screen_poll.cpp` (binding polling); compiled via the existing `screens.cpp` single-TU build; `pad_screen.h` unchanged
  - `src/app/web/portal.js` (4357 → 3-line shim): split into 7 focused modules (`portal_core.js`, `portal_config.js`, `portal_firmware.js`, `portal_health.js`, `portal_pad_colors.js`, `portal_pad_io.js`, `portal_pad_editor.js`) served as individual routes and loaded in dependency order; 7 new route handlers added to `web_portal_pages.cpp/h` and `web_portal_routes.cpp`

---

## [1.8.0] - 2026-03-13

### Fixed
- **Binding reference modal corner clipping** — the new docs-style binding popup now enforces consistent rounded corners on all sides by clipping inner header/body layers to the modal radius (`overflow: hidden`), fixing the one-corner-only rounding artifact
- **Dual-binding gauge overlay visibility** — in dual-binding mode, the negative overlay arc could mask the primary ring because it rendered its own main track layer on top. Dual overlay arcs now render indicator-only, so combined rings remain visible and correctly show positive/negative contributions
- **Widget color bindings not updating** — all binding-driven color fields in gauge, bar chart, and sparkline widgets (track color, needle color, tick color, bar background, arc colors, line colors, reference line colors, min/max marker colors) were only resolved once at widget creation and never re-resolved during display updates. Colors driven by binding expressions (e.g. `[expr:threshold([mqtt:topic;value], "#4CAF50", 50, "#FF9800", 80, "#F44336")]`) now update live every display cycle via the widget `tick()` callback. Also fixed the pad screen's `update()` gating — widget color re-resolution no longer depends on a data value change
- **Pad editor newline escape for labels** — label inputs now support explicit `\n` escapes: typing `Line1\nLine2` in the editor is converted to a real newline when saved, and converted back to `\n` when reopened for editing. Applied to top/center/bottom button labels and gauge start labels (`start_label`, `start_label_2`, `start_label_3`), so multi-line text is preserved round-trip instead of being stored as literal backslash+n characters

- **Gauge center label clipping** — the center label inside a gauge arc was clipped to the innermost ring width, causing bound labels (driven by binding templates) to vanish entirely when text was set dynamically. The label now uses a wide draw area (`content_w × 3`) so CLIP-mode rendering is stable after binding updates. `LV_OBJ_FLAG_OVERFLOW_VISIBLE` is set on both the tile and the label so text can render outside the tile bounds

### Added
- **Shared binding reference template** — extracted duplicated inline binding-help markup from `home.html` and `pads.html` into reusable `src/app/web/_binding_help.html`, injected at build time with `{{BINDING_HELP}}`
- **Binding reference docs-style UI** — redesigned the binding popup with sectioned navigation, sticky-ish top toolbar placement between header and content, neutral docs palette, and responsive card-based examples
- **Binding example copy buttons** — each binding example now has a one-click copy action with clipboard fallback and temporary copied-state feedback
- **Binding format-string reference** — added a dedicated Format section with clear `%d` / `%.1f` / `%.2f` / `%05d` / `%s` / `%%` guidance and practical examples for `mqtt`, `health`, `expr`, and `pad` bindings
- **Gauge dual-binding ring pairs** — gauges now support 4 binding slots and two optional pairing modes: Ring 1+2 and Ring 3+4 can be collapsed into shared rings where the first ring contributes positive direction and the second ring contributes negative direction. Includes per-slot colors (`arc_color`..`arc_color_4`) and start labels (`start_label`..`start_label_4`) plus updated runtime binding fan-out (`MAX_WIDGET_BINDINGS = 4`)
- **UI Offset per button** — new **UI Offset** field in the button editor Appearance section nudges all visual content (labels, icons, widget areas) inside a button by a fixed `x;y` pixel amount (e.g. `20;-10`). Positive x moves right, negative x moves left; positive y moves down, negative y moves up. Useful for fine-tuning label or widget placement inside the tile without affecting the tile geometry. Applies to all widget types (gauge, bar chart, sparkline) and plain label/icon buttons
- **Label style `x:` offset** — the per-label style DSL now supports `x:<int>` to shift a single label horizontally by up to ±999 px, independent of the button-level UI Offset. Example: `x:10;y:-4` shifts the center label 10 px right and 4 px up relative to its anchor
- **Gauge — zero centered mode** — new "Zero centered" option for gauges with negative-to-positive ranges (e.g., grid power -3 kW to +3 kW). The arc fills from the zero point instead of the start edge: negative values grow leftward and positive values grow rightward from zero. The zero point is derived from where 0 falls in the min/max range. Ideal for bidirectional metrics like electricity import/export, temperature deviation, or balance indicators
- **Gauge start labels (per ring)** — gauges now support optional start labels for outer, middle, and inner rings (`start_label`, `start_label_2`, `start_label_3`). Each label accepts plain text or binding templates, uses the corresponding ring color, and updates live with the widget
- **Pad bindings** — define named data sources once at the page level (`"bindings": {"power": "[mqtt:solar/power;$.value]"}`) and reference them across all buttons and widgets on that page via `[pad:name]` or `[pad:name;format]`. Avoids repeating the same MQTT topic in every field and makes it easy to switch data sources — change one binding instead of editing every button. Up to 16 named bindings per page. Works inside expressions, widget data bindings, color bindings, and sparkline sources. Includes full web portal UI for adding, editing, and deleting bindings
- **Expression `threshold()` function** — new built-in function `threshold(value, color0, t1, color1, ..., tN, colorN)` for mapping a numeric value to color strings based on ascending thresholds. Variable arity (1–N thresholds), returns a `"#RRGGBB"` string. Replaces verbose nested ternaries for multi-zone color bindings. Composable with any binding type — e.g. `[expr:threshold([mqtt:sensor;temp], "#4CAF50", 25, "#FF9800", 35, "#FF0000")]`

### Improved
- **Pad editor gauge terminology** — gauge editor labels now use consistent ring naming (`Ring 1..4 data binding`, `Ring 1..4 label`) and dual-binding toggle labels now describe ring pairs directly (`Dual Binding Ring 1 and 2`, `Dual Binding Ring 3 and 4`) with explicit guidance about negative minimum values
- **Pad grid preview newline rendering** — preview label elements now use newline-preserving white-space (`pre-line`), so stored multi-line label content renders as line breaks in the web editor preview instead of a single collapsed line
- **Gauge tick marks on all rings** — concentric gauge widgets now repeat their configured tick marks on the middle and inner rings instead of drawing them only on the outer ring, keeping multi-ring gauges visually consistent across all active arcs
- **Gauge multi-ring slot behavior** — inner-ring bindings now remain in slot 3 even when slot 2 is empty (no auto-promotion), so concentric gauges preserve intentional ring gaps from editor configuration through runtime updates
- **Gauge start-label placement** — start-label angle and placement math was refined for consistent readable orientation and tighter ring proximity across all quadrants
- **Widget registration macro** — new `REGISTER_WIDGET(name, stream_fn)` macro in `widget.h` replaces 10-line boilerplate registration blocks in each widget file with a one-liner; applied to bar chart, gauge, and sparkline widgets
- **Widget value clamping utility** — new `clamp_val<T>(v, lo, hi)` template in `widget.h` replaces ad-hoc ternary chains for two-sided clamping in widget config parsing (4 call sites in bar chart and gauge)
- **Widget utility tests** — new `test_widget_common.cpp` with 27 host-native tests covering `clamp_val` across int, uint8_t, float, and uint16_t types including widget-specific ranges; total test count: 191
- **Widget tick color caching** — gauge and bar chart `tick()` functions now cache resolved color values and skip LVGL style setters when the color hasn't changed. Eliminates redundant `lv_obj_set_style_*` calls every frame for static or stable colors. Gauge tick also caches tick mark line pointers at creation time, replacing the per-frame O(N) child scan with a direct array iteration
- **Sparkline snapshot change detection** — sparkline `tick()` now compares each data stream's ring buffer head against a cached value and skips the full redraw when no data has advanced. Chart area dimensions are also cached from creation time, removing a `lv_obj_update_layout()` call from each redraw. Combined with widget tick color caching, measured impact on ESP32-P4 test pad screen: CPU 50% → 25%, frame rate <30 → 56 FPS

### Changed
- **Web asset template pipeline** — `tools/minify-web-assets.sh` now supports `{{BINDING_HELP}}` replacement in addition to `{{HEADER}}`, `{{NAV}}`, and `{{FOOTER}}`
- **Gauge zero-centered wording** — the gauge editor and user docs now label this option as `Zero-Centered` and clarify applicability to single-mode rings, while dual-binding rings continue to use zero-centered semantics internally
- **Color picker — unified input** — the color picker popover now uses a single unified input field that accepts both static hex colors and binding expressions. The previous separate hex/binding dual-input design has been replaced with a wider 380px popover with a close button. Color fields that support bindings show an **fx** badge hint above the color swatch
- **Threshold colors → bindable color fields** — replaced the per-widget 4-zone threshold color system (use absolute, reversed/higher-is-better, color tiers, threshold sliders) with single bindable color fields per widget: `bar_color` for bar chart, `arc_color`/`arc_color_2`/`arc_color_3` for gauge rings. Sparkline already had individual `line_color` fields. All color fields accept `[expr:threshold(...)]` expressions for the same (and more flexible) multi-zone coloring. **Breaking:** existing configs using `threshold_1`–`threshold_3`, `color_good`/`color_ok`/`color_warn`/`color_bad`, `use_absolute`, `higher_is_better`, and `use_thresholds` will have those fields silently ignored — reconfigure colors using binding expressions or the new threshold generator

### Documentation
- **Template placeholder docs updated** — `docs/dev/web-portal.md` and `.github/copilot-instructions.md` now document `_binding_help.html` and `{{BINDING_HELP}}` alongside existing shared templates
- **Power-balance gauge walkthrough** — added a new user-guide example showing dual-binding visualization for house load, solar production, and grid import/export balance (Ring 1 + Ring 2 combined, Ring 3 as resulting grid power; Min/Max `-3/3`, `Zero-Centered` on, needle off) in `docs/pad-editor-guide.md`; linked from `docs/web-portal-guide.md`
- **Color picker — threshold expression generator** — the color picker popover now includes a collapsible "Generate Color by Threshold" helper. Pick 4 zone colors, set breakpoints, and the expression auto-generates as you type into a ready-to-use `[expr:threshold(...)]` binding. Empty thresholds auto-fill with even spacing over 0–100

## [1.7.0] - 2026-03-11

### Fixed
- **Health bubble on Pads page** — the floating health widget was not working on the Pads page because the expanded health overlay HTML (from `{{FOOTER}}`) was missing. Added the health widget expanded overlay directly to `pads.html`
- **Sparkline dot alignment** — current-value dots, min/max markers now use the exact pixel coordinates from the rendered line points, eliminating sub-pixel gaps between dots and the sparkline line

### Added
- **Sparkline smoothing** — new "Smoothing" setting (0–8) applies Gaussian kernel smoothing to sparkline data, producing visually smoother trend lines. Higher values = more smoothing (radius 8 averages 17 neighbors per sample). Min/max markers and current-value dots are repositioned to sit on the smoothed line. Set to 0 (default) for raw data rendering
- **Sparkline widget** — mini trend line that plots the last N data points over a configurable time window. Supports auto or manual min/max, configurable line width and color, optional color thresholds (4-zone, like bar chart), and any binding type (MQTT, health, time, expressions). Supports up to 3 overlaid lines (each with its own data binding and color) sharing the same Y-axis — ideal for comparing related metrics (e.g., solar production vs grid import). Unified auto-scale (default on) ensures all lines share the same Y-axis range for visual comparability; disable for independent per-line scaling. Backed by the new data stream registry for background data collection — sparklines have historical data ready even when navigating to a screen for the first time
- **Sparkline min/max markers** — configurable dot markers at the minimum and maximum data points in the visible range. Each marker has its own size (0 = off, 1–20 px), printf format string for numeric labels (e.g., `hi %.1f`), and optional color override (defaults to line color)
- **Sparkline current-value dot** — optional dot at the right edge of the chart showing the most recent value. Size configurable (0 = off, 1–20 px). Follows threshold color when "Color by value" is enabled
- **Sparkline reference lines** — up to 3 horizontal reference lines at fixed Y values, drawn behind the data. Each line has a configurable color and pattern (Solid, Dotted, or Dashed). Optional "Keep in view" toggle expands auto-scale to guarantee reference lines are always visible (explicit min/max take priority). Useful for target values, alert thresholds, or baseline indicators
- **Data stream registry** — demand-driven background data collection subsystem. History-based widgets (sparkline) register their data needs at config load time; the registry continuously resolves bindings and feeds ring buffers regardless of which screen is active. Per-widget ring buffers with PSRAM allocation and LOCF (Last Observation Carried Forward) for data gaps
- **Bar chart — horizontal orientation** — new "Orientation" dropdown in bar chart settings (Vertical / Horizontal). Horizontal mode fills the bar left-to-right instead of bottom-to-top; Bar Width % controls bar thickness (height) in horizontal mode. Useful for progress-bar style visualizations on wide buttons
- **Gauge widget** — arc-based gauge visualization for buttons, with configurable arc sweep (10–360°), start angle, ticks, needle, and up to 4 color thresholds. Supports data binding for live values (e.g. `[time:%S]`, `[mqtt:sensor/temperature]`). Configurable track, needle, and tick colors, needle width (0 = hidden), tick width, and arc thickness. Center label and icon are positioned inside the arc. Tick marks are placed at interior positions only (N ticks divide the arc into N+1 equal segments). Supports up to 3 concentric rings (outer/middle/inner) — each with its own data binding but sharing the same scale, thresholds, and colors — for Apple Health ring–style visualizations
- **Bar chart — reversed color mode** — new "Reversed, high values are better" checkbox in the bar chart widget settings. When toggled, the four color picker values swap in place (the positional labels Below T1 / T1–T2 / T2–T3 / Above T3 stay fixed). Ideal for battery level, signal strength, or any metric where higher is better

### Changed
- **Web portal — separate Pads page** — the pad editor has moved from the Home page to its own dedicated **Pads** page, accessible via a new tab in the navigation bar (Home | **Pads** | Network | Firmware). The Home page now shows a welcome card with quick links, plus device settings (Operating Mode, Display, Sensors). The Pads page has its own floating footer with Save Pad / Show on Device / More actions, completely separate from the device config Save & Reboot flow
- **Button editor — collapsible card groups** — the button editor dialog is reorganized into card-like collapsible `<details>` sections: Layout, Labels, Bar Chart (conditional), Actions, Icon, Image Background, Appearance, and State. Layout, Labels, and Actions are open by default; the rest are collapsed to reduce visual clutter
- **Unsaved pad changes protection** — switching between pads or navigating away from the Pads page with unsaved changes now shows a confirmation dialog. The browser's `beforeunload` event also warns before closing the tab
- **Home page section order** — reordered sections to Welcome → Display Settings → Operating Mode & Cadence. The welcome card now includes a link to the GitHub repo for docs, source code, and issue tracking
- **Removed `dummy_setting`** — cleaned up the unused example config field from the backend, REST API, JavaScript, and documentation

## [1.6.0] - 2026-03-08

### Added
- **Per-label style DSL** — each button label (top/center/bottom) now supports a compact style string for advanced typography control without cluttering the main UI. Toggle the **Aa** button next to any label field to reveal the style input. Properties are semicolon-separated key:value pairs:
  - `font:24` — override font size (available sizes: 12, 14, 18, 24, 32, 36 px)
  - `align:left` / `align:right` / `align:center` — horizontal text alignment
  - `y:-2` — vertical pixel offset (nudge label up or down)
  - `mode:clip` / `mode:scroll` / `mode:dot` / `mode:wrap` — LVGL long-text mode (clip truncates, dot adds "...", scroll auto-scrolls, wrap wraps to next line)
  - `color:#FF0` — override text color for this label (3, 4, 6, or 8 hex digits)
  - Example: `font:36;align:left;mode:dot` — large left-aligned text with ellipsis overflow
  - A built-in **?** help button documents all properties with examples
- **Sub-second time binding codes** — the `[time:]` scheme now supports custom format codes beyond strftime: `%ms` (000-999 milliseconds within second), `%cs` (00-99 centiseconds), `%ds` (0-9 deciseconds), and `%ums` (raw device uptime in ms, standalone, no NTP needed). Enables sub-second color cycling in expressions (e.g. `[expr:[time:%ums]%1000<500?"#ff0000":"#00ff00"]` toggles every 500ms)

- **Expression binding `[expr:]`** — new binding scheme for inline math, comparisons, and conditional text on button labels. Supports arithmetic (`+ - * / %`), comparisons (`> < >= <= == !=`), ternary (`cond ? "yes" : "no"`), parentheses, and cross-binding math (e.g. `[expr:[mqtt:solar;w] - [mqtt:grid;w];%.0f]`). Inner bindings are resolved first, then the expression is evaluated. Optional printf format suffix via `;` separator (e.g. `[expr:[health:heap_free]/1024;%.1f]`)
- **Host-native unit test infrastructure** — new `tests/` directory with `g++`-compiled tests that run on the development machine (no ESP32 needed). Includes `test_expr_eval.cpp` (66 pure evaluator tests) and `test_expr_binding.cpp` (22 integration tests with mock MQTT/health resolvers exercising the full template→resolve→evaluate pipeline). Run via `tests/run_tests.sh`
- **Binding-based coloring** — button background, text, and border colors now accept binding expressions (e.g. `[expr:[mqtt:topic;path]>50?"#ff0000":"#00ff00"]`) for dynamic color changes driven by MQTT data. Each color field has a default fallback color used until the binding resolves. Replaces the previous toggle-state feature with a more flexible approach
- **MQTT Wake binding** — new `screen_saver_wake_binding` config field that wakes the screensaver and keeps the screen on while a binding expression resolves to `ON`. Supports any binding scheme (`[mqtt:...]`, `[expr:...]`, etc.). When the value leaves ON, the normal idle timeout resumes. Configurable in the web portal under Screen Saver settings. Implemented in `mqtt_wake.cpp/h` (compile-time gated by `HAS_MQTT && HAS_DISPLAY`)
- **Dynamic button state** — new `btn_state` config field provides tri-state control per button: `enabled` (normal, default), `disabled` (visible but ignores tap/hold), `hidden` (invisible, gap preserved). Supports binding expressions for dynamic state (e.g. `[expr:[mqtt:alarm/state;.;%s]=="armed"?"disabled":"enabled"]`). LVGL `LV_STATE_DISABLED` provides native dimmed styling; `LV_OBJ_FLAG_HIDDEN` hides without reflow. Image fetch slots auto-pause when hidden
- **Pad Editor Guide** — new comprehensive documentation (`docs/pad-editor-guide.md`) covering all pad editor features: pad and button settings, label style DSL, icons, widgets, binding template syntax (MQTT, Health, Time, Expression), dynamic colors, bulk pad actions, and six complete real-world examples (energy dashboard, light controls, security cameras, world clock, server monitor, climate control). Web portal guide now links to this dedicated guide instead of inlining the full reference

### Improved
- **Tap indicator overlay** — replaced the old brighten-background tap flash with a semi-transparent overlay that covers the entire button including images, widgets, and bar charts. Uses adaptive color: black overlay (~31% opacity) on light backgrounds, white overlay (~20% opacity) on dark backgrounds, based on perceived luminance (BT.601). Overlay tracks dynamic background color changes from bindings. Eliminates per-tap heap allocation (no more `malloc`/`free` per press)
- **Pad Editor — dotted outline on configured buttons** — configured buttons in the web portal Pad Editor now keep the dashed outline indicator and hover effect; the outline follows the button's configured corner radius via CSS `outline` so the editor grid consistently shows cell boundaries for all buttons
- **Image fetch PSRAM optimization** — `image_fetch_pause_slot()` now frees the double-buffer PSRAM allocations (front_buf + back_buf) when a page is hidden, reclaiming 2 × W×H×2 bytes per slot; LVGL-side `owned_pixels` are preserved so the last frame remains visible on navigate-back; buffers are re-allocated automatically on resume; persistent HTTP connections for paused slots are also closed, freeing socket and TLS memory
- **Telemetry cleanup — reduced PSRAM bus contention** — comprehensive audit and simplification of the device telemetry subsystem targeting ESP32-P4 MIPI-DSI boards where PSRAM free-list walks stall the DPI DMA scan
  - **CPU monitor rewrite** — replaced `uxTaskGetSystemState()` (which suspended the scheduler and caused blue-flash buffer underruns, issue #7) with per-core `ulTaskGetIdleRunTimeCounterForCore()` via `esp_timer` high-resolution counters; zero scheduler suspension
  - **Health window simplified** — 200 ms timer now uses only counter reads (`heap_caps_get_free_size` for internal + PSRAM); `heap_caps_get_largest_free_block` removed from the timer and computed on-demand at `/api/health` request time; internal largest sparkline retains its line but loses min/max band
  - **Health window enabled on ESP32-P4** — re-enabled `DEVICE_TELEMETRY_HEALTH_WINDOW` on `esp32-p4-lcd4b` now that all free-list walks are eliminated from the timer
  - **PSRAM sparkline bands** — added `psram_free` min/max window tracking; PSRAM Free sparkline now shows a min/max band like Internal Free
  - **Temperature sensor** — switched from transient install/read/uninstall per sample to a persistent handle installed once at boot
  - **Removed fields** — dropped `heap_free`, `heap_min`, `heap_largest`, `heap_size`, `cpu_freq`, `psram_fragmentation`, `psram_largest` (redundant with capability-specific fields); removed `display_lv_timer_us` and `display_present_us` debug fields; removed `heap_caps_check_integrity_all()` from heartbeat
  - **Removed tripwire system** — eliminated `TRIPWIRE_ARMED` / `rtos_task_utils.h` / background task dumper entirely
  - **HA discovery** — removed `heap_fragmentation` sensor (was an undocumented internal metric); HA users with dashboards referencing this entity will need to remove it

### Breaking
- **HA MQTT entities removed** — `sensor.macropad_heap_fragmentation` no longer published; dashboards referencing it will show "unavailable"
- **`/api/health` fields removed** — `heap_free`, `heap_min`, `heap_largest`, `heap_size`, `cpu_freq`, `psram_fragmentation`, `psram_largest`, `display_lv_timer_us`, `display_present_us`, `heap_internal_largest_min_window`, `heap_internal_largest_max_window` dropped from the JSON response

## [1.5.0] - 2026-03-05

### Added
- **Wake Screen redirect** — per-pad `wake_screen` setting navigates to a target screen when the screensaver enters sleep (invisible under the sleep overlay); configurable in the web portal Pad Editor "Wake Screen" dropdown; default is to stay on the current screen
- **MQTT Active Screen control** — exposes active screen as an HA `select` entity (`~/screen/state` + `~/screen/set`); HA can navigate the device to any screen and wake the screensaver; navigating to the current screen while asleep wakes the device; inactivity timer resets on HA navigation (mimics a tap)
- **Pad background color** — per-pad `bg_color` setting with color picker and recently-used swatches in the web portal; default is pure black; applied as LVGL screen background on the device
- **Widget button type system** — extensible widget framework for specialized button visualizations beyond simple labels and icons
  - `WidgetType` interface with pluggable `parseConfig`, `createUI`, `update`, and `destroyUI` hooks
  - Registry-based widget lookup by name, stored as a 64-byte config blob per button
  - Web portal: "Button Type" dropdown in the pad button editor to select Normal or widget types
- **Bar Chart widget** — first widget type; renders a vertical bar that fills based on live data
  - Configurable min/max range, bar width %, background color, and up to 4 color thresholds
  - Supports both raw values and absolute-value mode for bidirectional metrics (e.g. grid import/export)
  - Adaptive layout: bar height adjusts dynamically based on presence of icon, top label, and bottom label
  - Uses binding template syntax for data source (e.g. `[mqtt:topic;path]`, `[health:cpu]`), supporting all registered schemes
  - Web portal: full "Bar Chart Settings" section with all config fields; grid preview shows gradient indicator
- **Icon scale percentage** — new `icon_scale_pct` field (0 = auto, 1–250 = explicit %) lets users control icon size per button; widget-aware auto-sizing renders icons at half height for bar chart buttons
- **Monitor logging** — `./monitor.sh --log` writes timestamped serial output to auto-named log files (`monitor_YYYYMMDD_HHMMSS.log`); `--log=file.log` for a custom filename
- **Inline label binding syntax** — labels now support `[mqtt:topic;path;format]` tokens directly in the label text, replacing the separate MQTT Label Binding fields (topic, path, format per label)
  - Extensible `[scheme:params]` registry pattern for future binding types (REST, sensor, time, etc.)
  - Supports static prefix/suffix text around tokens (e.g. `Power: [mqtt:grid;power;%d] W`)
  - Multiple binding tokens per label (e.g. `[mqtt:a;temp;%.0f]° / [mqtt:b;hum;%.0f]%`)
  - Graceful error handling: malformed tokens show `ERR:xxx`, missing data shows `---`
  - `CONFIG_LABEL_MAX_LEN` increased from 32 to 192 bytes; net RAM neutral (replaces 3 × 600-byte `LabelBinding` structs)
- **Binding syntax help dialog** — `?` button next to label fields opens a styled help popup with syntax reference, parameter descriptions, and progressive examples
- **Device health binding scheme** — `[health:key;format]` tokens resolve local device telemetry (CPU usage, heap, PSRAM, RSSI, uptime, IP address, hostname); expensive reads (CPU, RSSI, memory) cached for 2 s, lightweight keys (uptime, IP, hostname) resolve live
- **Date & time binding scheme** — `[time:format;timezone]` tokens display NTP-synced date/time using strftime format strings; supports ~40 Olson timezone names (e.g. `Europe/Amsterdam`) with automatic DST, raw POSIX TZ fallback, and UTC default

### Fixed
- **Square icon PNGs** — emoji/Material Symbol icons are now rendered on a square canvas (using the minimum of width and height) instead of the original rectangular glyph bounding box, eliminating transparent padding above and below icons
- **MQTT multi-label same-topic bug** — multiple label bindings subscribed to the same MQTT topic now all update correctly; previously the per-topic dirty flag was cleared by the first binding, causing subsequent bindings to miss the update
- **MQTT bindings empty on non-initial pad screens** — label and state bindings on pad pages other than the boot page (pad 0) now show retained MQTT data immediately; previously, pad 0 cleared the global dirty flags before other pages could read them, and navigating back to a page would not re-render updated values
- **OTA rollback protection** — `esp_ota_mark_app_valid_cancel_rollback()` is now called at end of `setup()`, preventing the bootloader from rolling back healthy firmware on the next reboot
- **Heap corruption detection** — periodic `heap_caps_check_integrity_all()` check added to the 60 s heartbeat loop for early detection of heap corruption
- **ESP32-P4 health telemetry re-enabled** — background telemetry tasks (CPU monitor, health-window timer, sparklines) re-enabled on both P4 boards (`esp32-p4-lcd4b`, `jc4880p433`); originally disabled during flicker investigation, no longer needed

### Improved
- **Pad Editor aspect ratio** — grid preview now mirrors the device screen's aspect ratio using display dimensions from `/api/info`; portrait devices render as tall rectangles, square devices as squares; capped at 70vh with auto-centering to keep the editor compact
- **Pad Editor button rendering** — improved grid preview fidelity: background image buttons show a 🖼️ placeholder emoji (visible alongside labels/icons); top/bottom labels are pushed to cell edges matching device layout; binding tokens simplified to `[scheme:key]` in preview; spacer divs keep center content vertically centered when only one edge label is present
- **Pixel shift wake logging** — screen saver wake log line now includes the current pixel shift offset (`dx`, `dy`) for easier burn-in prevention verification
- **MQTT payload buffer** — increased `MQTT_SUB_STORE_MAX_VALUE_LEN` from 256 to 2048 bytes to support larger JSON payloads (e.g. Home Assistant media player attributes); store is PSRAM-backed so no internal SRAM impact
- **MQTT JSON parser** — `DynamicJsonDocument` replaced with PSRAM-backed `BasicJsonDocument<PsramJsonAllocator>` (2048 bytes) for reliable parsing of larger payloads
- **MQTT payload overflow detection** — payloads exceeding the 2048-byte buffer are now detected and flagged; labels show `[TOO BIG]` instead of broken JSON, and a `LOGW` is emitted on serial for diagnostics
- **Boot-time MQTT discovery** — HA discovery messages are now published during the boot splash (blocking, 8 s timeout) instead of from the async main loop, reducing concurrent WiFi pressure during the critical early-boot window
- **Deferred image fetching** — `image_fetch_init()` now starts after the pad screen is visible (post-splash), avoiding concurrent HTTP downloads during boot
- **Cached WiFi RSSI** — RSSI is sampled once at boot (and on reconnect) and cached; health publishes no longer issue live `WiFi.RSSI()` RPC calls, eliminating repeated ESP-Hosted SDIO round-trips from the hot path
- **MQTT connect DRY refactor** — extracted shared `attemptConnectWithLWT()` and `onConnected()` helpers, removing ~40 lines of duplicated connect/post-connect logic between boot-time and runtime MQTT paths
- **HTTP keep-alive for image fetch** — camera image downloads now reuse persistent per-slot TCP connections (`setReuse(true)`) instead of creating and tearing down a new connection on every request; eliminates ~3 TCP SYN/ACK+FIN cycles per second that were stressing the WiFi MAC TX queue, addressing the `ppTask` crash in `lmacProcessTxComplete`; connections are automatically torn down on WiFi disconnect, protocol change, or slot cancellation
- **Simplified pad button editor** — removed the separate "MQTT Label Bindings" section (9 input fields) from the web portal; binding configuration is now done inline in the label text fields, reducing UI complexity

## [1.4.0] - 2026-03-03

### Added
- **Pad button icons** — emoji and Material Symbol icon support for pad buttons with PNG storage on LittleFS, PSRAM-cached ARGB8888 draw buffers, and browser-based icon picker with canvas-to-PNG upload
- **Sleep overlay** — opaque black layer rendered on `lv_layer_top()` while the screen saver is asleep, preventing stale content from showing through on displays without true backlight off
- **Pixel shift (burn-in prevention)** — each sleep/wake cycle applies a new sub-pixel offset (±4 px) to the active screen, cycling through 81 positions to distribute pixel wear evenly; pad layouts already reserve `PIXEL_SHIFT_MARGIN` insets
- **HA button press event entity** — every pad button tap/hold publishes an MQTT event to `~/event` with `event_type` (press/hold), page, col, row, and label; Home Assistant auto-discovers it as an Event entity for use in automations
- **Pad editor QoL features** — new web portal quality-of-life improvements for pad/button editing:
  - **Pad naming** — optional custom name per pad page (max 31 chars), shown in the pad dropdown and target screen dropdowns
  - **Button copy/paste** — copy a button's settings (position-independent) and paste into another cell; dialog footer now has Copy and Paste buttons
  - **Fill pad** — fill all cells with the copied button settings in one click
  - **Pad copy/paste** — copy an entire pad (grid size, name, all buttons) and paste into another page
  - **Pad export/import** — export a single pad page to JSON file; import from file loads into the editor (unsaved until Save Pad)
  - **Device config export/import** — export full device configuration (NVS settings + all 8 pad configs) to JSON; import overwrites settings, all pads, and reboots
  - **Used-color swatches** — each color picker in the button editor shows a row of clickable swatches drawn from colors already used on the current pad (and other visited pads), for quick reuse without memorising hex values
  - **"More ▾" dropdown menu** — decluttered pad actions into a compact dropdown: Fill/Copy/Paste Pad, Export/Import Pad, Export/Import Device Config, Clear Pad
  - **Dialog scroll-to-top** — button edit dialog now scrolls to top on open and locks background page scroll
  - **Custom pad names in `/api/info`** — firmware now includes user-defined pad names in the `available_screens` response, eliminating 8 extra HTTP fetches at page load

### Improved
- **Screen navigation: go-back on all screens** — Info, Test, and FPS screens now navigate back to the previous screen on tap (instead of hardcoded Info↔Test cycling); Touch Test screen adds a centered "Back" button so users are no longer stuck on screens without web portal access
- **Multi-step screen history** — "navigate back" now supports a full history stack (up to 8 deep) instead of only remembering the single previous screen; splash screen is excluded from history
- **ESP32-P4 WiFi startup** — replaced blind 5 s delay with active ESP-Hosted link polling (exits as soon as the C6 co-processor's MAC is readable) and reduced inter-retry disconnect delay from 2 s to 500 ms; cuts typical WiFi connect time from ~16 s to ~8 s
- **Splash screen IP address** — boot splash now shows the device IP address (e.g. `Connected - 192.168.1.123` or `AP Mode - 192.168.4.1`) for 2.5 s before the "Ready!" message
- **Splash screen adaptive font** — splash status text and spinner scale with display resolution: three tiers (≤360 px, ≤480 px, ≥600 px) select progressively larger Montserrat fonts (14/18/24) and spinner sizes (40/50/60 px)

### Fixed
- **Image decoder heap safety** — four hardening fixes for the JPEG/PNG → RGB565 pipeline that address a sporadic `CORRUPT HEAP` crash (1-byte off-by-one overflow):
  - JPEG output callback now clips MCU blocks at the image boundary instead of dropping them entirely (tjpgd can deliver blocks extending past image dimensions due to 8/16-pixel MCU alignment)
  - tjpgd work buffer increased from 4 KB to 8 KB for additional margin on complex JPEGs
  - Letterbox scaling clamps `scaled_w`/`scaled_h` to the target dimensions (floating-point rounding could push them 1 px past the output buffer)
  - JPEG intermediate RGB888 buffer now freed with `heap_caps_free()` consistently (was using `free()` for a `heap_caps_malloc` allocation)
- **Phantom touch on screensaver wake** — tapping to wake the screen no longer triggers a click on the underlying screen; after touch suppression ends, a genuine release is now required before new presses are accepted (fixes stale GT911 touch state leaking through)
- **Rounded corners with image backgrounds** — pad button background images are now clipped to each tile's configured corner radius, so image-backed buttons visually match rounded button styling
- **Pad button border default** — new/unspecified button `border_width` now defaults to `0 px` (was `1 px`) in both firmware parsing and web editor defaults
- **Screen flicker on pad save with icons** — on MIPI-DSI boards (`DISPLAY_BLANK_ON_SAVE`), the browser now blanks the backlight for the entire save sequence (icon delete → icon uploads → config save → tile rebuild) and restores it after LVGL has rendered the new state, eliminating cyan/blue flashes caused by PSRAM bus contention between the DPI controller's continuous DMA scan and heavy LittleFS/lodepng I/O
- **Icon upload race condition** — a stale `errored` flag from a prior failed icon upload could silently block all subsequent icon uploads in the same pad save, causing icons to appear missing until reboot; the flag is now cleared at the start of each new upload
- **Pad config save requiring double-click** — the generation counter was incremented before the RAM cache was updated, so LVGL's polling task could rebuild tiles from stale data; cache is now written before the generation bump, ensuring a single save always renders the correct state
- **Splash spinner animation** — LVGL 9 spinner arc sweep changed from 60° to 270° (LVGL 9 requires 180–360° for smooth animation; 60° caused visible jumping)
- **WiFi MAC crash during image fetch** — `WiFiClient` was stack-allocated on the PSRAM-backed fetch task stack; the WiFi MAC DMA engine could access stale/freed memory from the client's internal lwIP structures after `http.end()` returned but before the stack frame was reused, corrupting TX descriptors (Guru Meditation `LoadProhibited` in `ppTask`). Fix: heap-allocate WiFi clients in internal RAM and add a 100 ms drain delay after `http.end()` to let the MAC finish processing TCP close frames before client destruction

## [1.3.0] - 2026-03-01

### Added
- **Letterbox image scaling** — new `ImageScaleMode` option for button background images
  - `IMAGE_SCALE_LETTERBOX`: fit image inside target area with black bars (CSS object-fit: contain)
  - `IMAGE_SCALE_COVER` (default): existing fill + center-crop behavior preserved
  - Per-button `bg_image_letterbox` config field in pad JSON
  - Web portal: "Letterbox" checkbox in button image background editor
- **Smart idle sleep for image fetch** — fetch task now sleeps only until the soonest slot is due, instead of a fixed 500ms delay; improves responsiveness for short refresh intervals

## [1.2.0] - 2026-03-01

### Added
- **Background image fetch** — per-button HTTP(S) image backgrounds with configurable refresh interval
  - `image_fetch` module: FreeRTOS background task with round-robin slot scheduling (up to 64 slots)
  - `image_decoder` module: JPEG (tjpgd) and PNG (lodepng) decode with cover-mode bilinear scaling to RGB565
  - Double-buffered PSRAM pixel data with tile-owned copy for safe LVGL rendering
  - HTTP Basic Auth support for authenticated camera feeds
  - Per-slot pause/resume — only the active page fetches images; hidden pages retain their last frame in memory
  - Web portal: "Image Background" section in pad button editor (URL, auth, refresh interval)
- **LVGL image decoders enabled** — `LV_USE_TJPGD=1` and `LV_USE_LODEPNG=1` in lv_conf.h

### Fixed
- LVGL task stack increased from 8 KB to 16 KB to prevent overflow when rendering scaled images
- WiFiClientSecure heap-allocated only for HTTPS URLs to reduce fetch task stack pressure
- ESP Web Tools flash site: ESP32-P4 boards now correctly identified as `ESP32-P4` chip family with bootloader offset 0x2000 (previously fell through to classic `ESP32` with wrong offset 0x1000)

## [1.1.0] - 2026-02-28

### Added
- **Pad screen system** — multi-page configurable button grid with tap and long-press actions
  - Layout engine with grid computation (up to 8×8) and UI scale tiers per board
  - LittleFS-backed JSON config at `/config/pad_N.json` (8 pages, 64 buttons max)
  - REST API: `GET/POST/DELETE /api/pad?page=N` with full validation
  - LVGL rendering with per-tile colors, border, corner radius, 3 labels (top/center/bottom), spanning
  - Typed action system: navigate to screen, navigate back, publish MQTT
  - Screen saver pixel-shift integration
- **MQTT live labels** — per-label MQTT bindings with topic, JSON path extraction, and printf format strings
  - Thread-safe `mqtt_sub_store` (FreeRTOS mutex, PSRAM-allocated, 64 entries)
  - Subscribe-all-pages on connect for instant data availability
  - Automatic resubscribe on config save/delete
- **Toggle state** — per-button state binding (topic, JSON path, on-value) dims tiles when OFF
- **Web portal pad section** — full CRUD UI for pad configuration
  - Edit dialog with sticky header/footer, scrollable body, mobile-responsive layout
  - Per-button: colors, labels, actions (tap + long-press), MQTT label bindings, toggle state
  - Pad selector with 1-indexed "Pad 1–8" naming
- **Display/touch improvements** — `goBack()` navigation, board-specific UI scale tiers and display shapes
- **LittleFS migration** — filesystem health monitoring with `fs_health` module
- **Board config** — added `DISPLAY_SHAPE` and `UI_SCALE_TIER` for all boards

### Changed
- Partition tables updated for LittleFS support (6MB and 8MB variants)
- Compile-time flags documentation simplified

## [1.0.0] - 2026-02-27

### Added
- Initial release of ESP32 Macropad firmware (forked from esp32-template)
