---
title: CrowPanel Advanced 9-inch revision 1.2
description: Hardware assignments and supported features for the CrowPanel Advanced 9-inch ESP32-P4.
---

Target `crowpanel-9-advanced` is for the Elecrow CrowPanel Advanced 9-inch
revision 1.2. It uses a 1024 x 600 EK79007 MIPI-DSI display in landscape,
GT911 touch, an ESP32-C6 Wi-Fi and BLE coprocessor, and an external speaker.
Files use internal flash; the [SD variant](../crowpanel-9-advanced-sd/README.md)
uses a card instead.

Display and touch, backlight, speaker playback and mute, Wi-Fi, USB HID and
BLE HID have been tested on revision 1.2 hardware, including simultaneous
Wi-Fi and BLE operation.

## Connections and recovery

Use the USB-UART connector for flashing and 115200 baud diagnostics. Use the
native USB connector for USB HID. Back up files and configuration before
switching targets or installing a different partition layout.

| Signal | GPIO |
| ------ | ---- |
| GT911 SDA / SCL | 45 / 46 |
| GT911 reset / interrupt | 40 / 42 |
| Backlight PWM | 31 |
| Speaker LRCLK / BCLK / data | 21 / 22 / 23 |
| Speaker amplifier control | 30, active low |
| C6 SDIO CLK / CMD / D0-D3 | 18 / 19 / 17, 16, 15, 14 |
| C6 enable | 32 |

The microphone, camera and battery reporting are not enabled. GPIO29
controls a backlight power circuit in the schematic, but the vendor example
does not drive it; its default state and polarity require hardware validation.

## Wireless coprocessor

The P4 has no built-in Wi-Fi. Its C6 must run compatible ESP-Hosted SDIO
firmware. The vendor revision 1.2 IDF examples use ESP-Hosted approximately
2.7.0; this project's Arduino core 3.3.12 contains host version 2.12.13.
Wi-Fi and BLE operation have been verified with the tested board's C6 firmware.
Compatibility with other C6 firmware versions is not guaranteed.
After a successful connection, the serial log reports the C6 firmware version.
If the hosted link fails, check the C6 firmware and vendor recovery instructions
before changing it. Do not assume the vendor factory image is compatible or
automatically overwrite it. BLE HID also requires compatible C6 firmware.
Follow the [HID guide](../../../docs/user/integrations/keyboard-mouse-gamepad.md)
to select a transport and pair in a trusted environment.

## References

* [Elecrow revision 1.2 hardware guide](https://github.com/Elecrow-RD/CrowPanel-Advanced-9inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen/blob/master/Eagle_SCH%26PCB/1.2/readme.md)
* [Elecrow examples and firmware upgrade guides](https://github.com/Elecrow-RD/CrowPanel-Advanced-9inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen)
* [Hardware index](../../../docs/user/hardware.md)
