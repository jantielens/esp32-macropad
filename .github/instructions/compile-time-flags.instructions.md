---
description: "Compile-time flag conventions and firmware-size report coverage for feature gates, board overrides, and driver selection"
applyTo: "**/board_config.h, **/board_overrides.h, **/display_drivers.cpp, **/touch_drivers.cpp, **/widgets.cpp, **/screens.cpp, **/custom_fonts.cpp, **/firmware_size_report.py, **/test_firmware_size_report.py"
---

# Compile-Time Flag Conventions

## Flag Categories

| Category | Pattern | Example |
|---|---|---|
| Feature gates (hardware capability) | `HAS_*` | `HAS_DISPLAY`, `HAS_HOME_ASSISTANT`, `HAS_AUDIO` |
| Product / device-class identity | `IS_*` | `IS_SHUTTER_TESTER` |
| Driver selectors | `*_DRIVER` | `DISPLAY_DRIVER`, `TOUCH_DRIVER` |
| Hardware geometry | `DISPLAY_*` | `DISPLAY_WIDTH`, `DISPLAY_HEIGHT`, `DISPLAY_ROTATION` |
| Hardware pins | `*_PIN` | `LCD_BL_PIN`, `TOUCH_INT`, `AUDIO_I2S_BCLK` |
| Limits & tuning | `MAX_*`, `*_MS`, `*_HZ` | `MAX_PADS`, `LVGL_TICK_PERIOD_MS` |

### `HAS_*` vs `IS_*`

- **`HAS_*`** describes a **hardware capability** ("this board has a display / ESPHome API / sound codec"). Multiple boards across different product classes can share the same `HAS_*` flag.
- **`IS_*`** declares a **product / device-class identity** ("this build is a shutter tester"). It selects which feature-specific modules link in, drives device-class registry routing, and gates large subsystems that are meaningless on other boards.
- When porting a feature branch back to main, pick the `IS_*` name on the feature branch from day 1 — renaming `HAS_X` → `IS_X` later touches every guard in the subsystem.

## Defaults and Overrides

- **Defaults**: `src/app/board_config.h` defines all defaults for every flag.
- **Per-board overrides**: `src/boards/[board-name]/board_overrides.h` overrides specific flags. Included before `board_config.h` so that `#ifndef` guards in `board_config.h` pick up the override.
- **Derived flags**: Some flags derive from others (e.g., `HAS_CUSTOM_FONTS` defaults to `HAS_DISPLAY`, `HAS_SOUND_PLAYER` defaults to `HAS_AUDIO`).

- **Required tuning flags**: When a feature's best setting depends on the board and a wrong default silently costs RAM or CPU, leave the flag undefined and fail the build with `#error` only when the feature is enabled. `WAKE_WORD_ARENA_IN_PSRAM` is the example: a board enabling `HAS_WAKE_WORD` must set it in `board_overrides.h` (`true` saves ~21 KB internal RAM; `false` runs faster with fewer microphone overruns).

## Conditional Compilation Patterns

Use `#if HAS_xxx` (not `#ifdef`) for feature gates — all `HAS_*` flags are defined as `true` or `false`:

```cpp
#if HAS_DISPLAY
  // Display-dependent code
#endif
```

When a module is entirely gated by a feature flag, wrap the entire `.cpp` body:

```cpp
#include "board_config.h"
#if HAS_MY_FEATURE
// ... entire implementation ...
#endif
```

## Compilation Unit Pattern

Arduino does not auto-compile `.cpp` files in subdirectories. The project uses sketch-root compilation units that conditionally `#include` the selected implementation:

- `display_drivers.cpp` — includes the one display driver `.cpp` selected by `DISPLAY_DRIVER`
- `touch_drivers.cpp` — includes the one touch driver `.cpp` selected by `TOUCH_DRIVER`
- `audio_output_drivers.cpp` — includes the output driver selected by `AUDIO_OUTPUT_DRIVER`
- `widgets.cpp` — includes all widget `.cpp` files
- `screens.cpp` — includes all screen `.cpp` files
- `custom_fonts.cpp` — includes all generated font `.c` files

When adding a driver, add its `#include` to the corresponding compilation unit,
not a manager file. For a widget, add one entry to
`src/app/widgets/manifest.json`; `build.sh` generates the guarded includes in
ignored `src/app/widget_modules.h`, consumed by `widgets.cpp`. Keep local
registration in the implementation; do not maintain another widget include list.

Place implementations exclusive to a board or board family under
`src/boards/<board>/drivers/`, grouping supporting files together when needed.
Keep board-wide initialization in its board hardware module and reusable
controller drivers and shared helpers in the shared collection. Preserve the
existing HAL and explicit sketch-root includes; board-local placement does not
automatically register or remove a driver. See
[driver ownership and selection](../../src/app/drivers/README.md).

## Adding a New Feature Flag

1. Add default in `board_config.h` with `#ifndef` guard and **a descriptive comment on the line immediately above** the `#ifndef`. `tools/compile_flags_report.py` requires one comment per flag — a single comment above a *group* of `#ifndef`s is rejected.
2. Override in relevant `board_overrides.h` files
3. Gate all related code with `#if HAS_xxx` (hardware capability) or `#if IS_xxx` (product / device-class identity)
4. Update `docs/compile-time-flags.md` by running: `python3 tools/compile_flags_report.py md --out docs/compile-time-flags.md`
5. Classify the flag in `tools/firmware_size_report.py`: include it in a `FEATURES` row label, map it to an existing row through `FLAG_SUBSYSTEMS`, or add an `EXCLUDED_FLAGS` entry with a specific reason. Add related module, library, and asset ownership rules when needed; flag classification alone does not attribute their bytes.
6. Run `python3 tests/test_firmware_size_report.py`. Its coverage check discovers `HAS_*`, `IS_*`, and `ALARM_ENABLED` in default definitions and board overrides, including inherited overrides. New unclassified flags, stale classifications, invalid target rows, and unexplained exclusions fail without a firmware build.

Apply the report updates and coverage check when renaming or removing a flag
as well. Do not bypass coverage with a wildcard exemption or an unexplained
allowlist. Flags outside the supported naming patterns require an explicit
discovery rule in `FEATURE_FLAG_PATTERN` and a regression test.

## Reference

Full auto-generated flag reference: `docs/compile-time-flags.md` (155 flags across all categories).
