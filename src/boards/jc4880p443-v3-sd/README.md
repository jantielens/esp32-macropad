---
title: JC4880P443 P4 v3 SD-primary Macropad
description: MicroSD requirements for the JC4880P443 P4 v3 firmware.
---

Target `jc4880p443-v3-sd` uses the [JC4880P443 P4 v3 hardware](../jc4880p443-v3/README.md)
and the same SD-primary storage configuration as the
[JC4880P433 SD target](../jc4880p433-sd/README.md). SD storage has not yet
been verified on P4 v3 hardware.

> [!WARNING]
> Older and production ESP32-P4 silicon revisions require different firmware.
> Check the [chip revision and target selection](../jc4880p443-v3/README.md#identify-the-hardware)
> before flashing. The `-sd` suffix selects primary storage, not the revision.

> [!IMPORTANT]
> Insert a readable FAT32 card before boot. Startup stops if the card cannot
> mount; there is no fallback to internal file storage or automatic formatting.

Back up files before switching targets. Flashing this variant does not copy
files from internal storage to the card. Device settings remain in NVS on
internal flash. Keep the card installed during use and power down before
removing it.

Use the [P4 v3 installation and recovery instructions](../jc4880p443-v3/README.md#installation-and-recovery)
with target `jc4880p443-v3-sd`. Do not install pre-v3 firmware on this board.
