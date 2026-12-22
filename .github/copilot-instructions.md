---
title: ESP32 Macropad Copilot Instructions
description: Project orientation, build commands, and routing to task-specific contracts.
---

## Project

ESP32 firmware built with `arduino-cli` from `src/app/app.ino`. Default feature
flags live in `src/app/board_config.h`; each board overrides them in
`src/boards/<board>/board_overrides.h`. Use `HAS_*` capability gates and `IS_*`
device-class selectors as defined in the board instructions.

Arduino only compiles `.cpp` files at the sketch root. Code in subdirectories
must be included through the appropriate sketch-root aggregator or manifest;
otherwise registration can silently fail. Persistent file I/O uses the
`src/app/storage.h` facade, not direct LittleFS or SD_MMC calls.
Place board-exclusive drivers under `src/boards/<board>/drivers/`; keep shared
drivers and board-wide initialization separate. Follow the
[driver ownership and selection guide](../src/app/drivers/README.md).

## Keep It Simple

Understand the existing path and ask whether a change is necessary. Prefer
removing complexity or reusing an existing path before adding code; introduce
an abstraction only when it solves a present problem. Preserve correctness,
security, accessibility, and focused validation.

Verification does not require a new test for every edit. Prefer existing checks
and add permanent coverage for concrete behavioral risks, not implementation
details. Follow the [test addition policy](instructions/agent-guidelines.instructions.md#verification-does-not-require-new-tests)
before adding test files or custom harnesses.

## Task-Specific Contracts

Read the relevant instruction before editing, including for cross-cutting work
that does not match a file's `applyTo` pattern:

* New button actions: [action type conventions](instructions/action-types.instructions.md)
* OTA, competing background work, and persistent filesystem mutations:
  [OTA activity](instructions/ota-activity.instructions.md)
* Board flags and driver selection: [compile-time flags](instructions/compile-time-flags.instructions.md)
* Display and touch: [display/touch](instructions/display-touch.instructions.md)
* Web components, routes, and UI: [web portal](instructions/web-portal.instructions.md)
* Shared file management, including firmware and portal callers:
  [shared file management](instructions/web-portal.instructions.md#shared-file-management)
* Configuration settings: [config settings](instructions/adding-config-settings.instructions.md)
* Binding schemes: [binding system](instructions/binding-system.instructions.md)
* Audio: [audio subsystem](instructions/audio.instructions.md)
* User guides, board READMEs, and commit-ready documentation reconciliation:
  [user documentation](instructions/user-documentation.instructions.md)

For device-class wiring and branding, use the
[device-class guide](../docs/dev/adding-a-device-class.md) and
[build/release guide](../docs/dev/build-and-release-process.md).
The [AI assistant guide](../docs/user/integrations/ai-assistants.md) covers device
control and pad authoring.
For Template widget authoring, use the
[template guide](../docs/user/widgets/template.md#make-layouts-responsive) for
responsive fonts, equal and weighted fills, wrapping, and spacing.
Use its [local preview workflow](../docs/user/widgets/template.md#preview-a-template-locally)
for host-rendered Template images and fixture limitations.

## Local Portal Development

For portal-only HTML, CSS, or JavaScript work, prefer the device-free portal
server before building or flashing firmware:

```bash
python3 tools/portal-dev-server.py --port 8765
```

It serves production portal assets and fragments with deterministic in-memory
API fixtures. Open `http://localhost:8765/?profile=reterminal-e1003-frame&fragment=epaper-image`
for the E-Paper Frame image workflow. Reload the browser for served asset
changes; restart the server only after changing its Python source. Use focused
portal checks for these changes. A firmware build is not required unless the
firmware contract or native behavior also changes.

## Build And Tests

* Firmware builds are expensive. Batch related changes and review fixes before
  a warranted build; do not rebuild after every trivial edit. Prefer focused
  checks and reuse applicable build evidence, including across checker agents.
* `./build.sh <board>` builds one board; bare `./build.sh` builds all boards
  and must run only when explicitly requested.
* `cmake -S . -B build/host-tests`, then
  `cmake --build build/host-tests --parallel` and
  `ctest --test-dir build/host-tests --output-on-failure` run host tests.
* Choose focused checks from `tests/` for the changed subsystem and follow
  [build verification rules](instructions/agent-guidelines.instructions.md)
  before deciding whether a firmware build is needed.

See [README](../README.md) for setup and supported boards,
[scripts](../docs/dev/scripts.md) for build/upload/monitor commands, and
[WSL development](../docs/dev/wsl-development.md) for serial access.
