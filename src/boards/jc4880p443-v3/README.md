---
title: Guition JC4880P443 P4 v3
description: Firmware selection, recovery, and validation for production ESP32-P4 JC4880P443 boards.
---

Target `jc4880p443-v3` is a Macropad build for the
JC4880P443C_I_W with production ESP32-P4 v3.x silicon, 16 MB flash, and
32 MB PSRAM. A v3.2 user tested display, touch, saved Wi-Fi, and the portal
with an earlier build. Other capabilities and the current build
still need hardware validation.
The installed Arduino core supports production revisions v3.1 through v3.99.

> [!WARNING]
> These boards have older and production ESP32-P4 silicon revisions that need
> different firmware. Identify the chip revision before choosing a target.
> The SD target selects file storage, not a different silicon revision.

## Identify the hardware

Check the box, enclosure label, or order listing for `JC4880P443C_I_W` and
SKU `10150002-V3`. The `JC-ESP32P4-M3` module marking alone does not distinguish
old and new silicon. Connect the board through its USB flashing connection and
use [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32p4/installation.html)
to check the chip revision. Replace the example port with your board's port.

On Windows:

```powershell
python -m esptool --port COM20 chip-id
```

On Linux:

```bash
python3 -m esptool --port /dev/ttyACM0 chip-id
```

Read the revision on the `Chip type: ESP32-P4` line:

* Pre-v3 silicon, such as v1.3: use `jc4880p433` or `jc4880p433-sd`.
* Production silicon v3.1 through v3.99: use `jc4880p443-v3` or
  `jc4880p443-v3-sd`.
* Any other reported revision: confirm toolchain support before flashing.

The `-sd` targets use a MicroSD card as primary file storage; the other targets
use internal flash. The command reads identification and resets the board; it
does not erase or flash it. An esptool warning that ESP32-P4 has no chip ID is
normal and does not prevent the revision from being shown.

## Shared configuration and limits

This target inherits the [JC4880P433 configuration](../jc4880p433/README.md).
The reference configuration uses the same panel reset GPIO5, backlight GPIO23,
GT911 SDA/SCL GPIO7/GPIO8, and ST7701 display timing: two 500 Mbps lanes and a
34 MHz pixel clock. The ESP32-C6 SDIO reference wiring also matches the
Arduino P4 defaults.

The upstream v3 reference lowers touch I2C to 100 kHz and SDIO to 20 MHz.
This target retains this project's shared 400 kHz touch and SDK 40 MHz SDIO
settings; extended touch and network stability need testing.

The shared MIPI-DSI driver leaves PHY clock selection to ESP-IDF, which selects
the legacy clock for old-silicon builds and XTAL for production builds.
Audio, camera, keyboard output, and native Extensions inherit the existing
configuration but still need hardware verification. Do not treat inherited
capabilities as a hardware test result.

For primary storage on the onboard MicroSD card, use the
[`jc4880p443-v3-sd` variant](../jc4880p443-v3-sd/README.md).

## Installation and recovery

Back up existing files and configuration, and keep the manufacturer's
known-working firmware before testing. Build this target with:

```bash
./build.sh jc4880p443-v3
```

Use the installer entry for this exact target, or a complete USB flash package
with its bootloader, partition table, OTA initialization data, and application
at the generated partition offsets. Do not use the entry for a different board
or flash only the application binary for a first installation.

If the firmware fails to boot, hold BOOT while resetting, release BOOT, and
reflash through the USB flashing connection. This enters the ROM downloader
without relying on working application firmware. Restore the known-working
full firmware if needed.

Keep subsequent updates on `jc4880p443-v3`; do not install the older
`jc4880p433` application through OTA.

## Hardware validation

Record the exact test package and chip revision, then check:

1. The display shows the splash and a pad without persistent corruption.
2. Touch works across the screen, including its corners.
3. Setup Wi-Fi is available on an unconfigured device, or saved Wi-Fi connects.
4. The portal opens, a button edit saves, and that edit survives a restart.
5. USB reset and a full power cycle both return to working firmware.

If a check fails, capture the serial log from reset and describe the last
successful step. Remove credentials before sharing logs.
Keyboard output, audio, camera, and Extensions require separate checks before
claiming those capabilities work on the new hardware.

## References

* [Project report #182](https://github.com/jantielens/esp32-macropad/issues/182)
* [Hardware report and successful upstream test](https://github.com/jtenniswood/espcontrol/issues/2070)
* [Upstream v3 board configuration](https://github.com/jtenniswood/espcontrol/blob/main/devices/guition-esp32-p4-jc4880p443-v3/device/device.yaml)
* [Upstream panel timing](https://github.com/jtenniswood/espcontrol/blob/main/components/mipi_dsi/models/guition.py)
