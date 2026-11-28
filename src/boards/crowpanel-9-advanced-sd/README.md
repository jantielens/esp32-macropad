---
title: CrowPanel Advanced 9-inch revision 1.2 SD
description: SD-primary storage requirements for the CrowPanel Advanced 9-inch revision 1.2.
---

Target `crowpanel-9-advanced-sd` uses the
[revision 1.2 board](../crowpanel-9-advanced/README.md) with MicroSD as the
primary file storage. Settings in NVS remain in internal flash.

Insert a readable FAT32 card before boot. A missing or unreadable card stops
startup; the firmware does not format it or fall back to internal files. Back
up files before changing targets, and power down before removing the card.

The card uses SDMMC slot 0 in one-bit mode at up to 10 MHz: CLK GPIO43,
CMD GPIO44 and D0 GPIO39. The Arduino P4 evaluation-board default drives
GPIO45 as an SD power pin, but this board uses GPIO45 for touch SDA. Both
targets override that core default through their board-specific Arduino pin
headers. Build them through the repository build script so the override also
reaches the Arduino core and SD library.

Card mounting, touch after SD mount, and simultaneous Wi-Fi, BLE HID and SD
operation have been tested on revision 1.2 hardware.
