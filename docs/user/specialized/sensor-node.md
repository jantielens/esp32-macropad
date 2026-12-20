---
title: Configure a sensor node
description: Choose always-on, Home Assistant duty cycle, or BLE telemetry and keep a recoverable configuration path.
---

A sensor node collects measurements and reports supported state to Home
Assistant or a nearby Bluetooth receiver. It can remain active or wake briefly
to report state and sleep again; the operating mode chooses that power and
connectivity behavior.

Configure [network/access](../device/network-and-access.md) before switching
into a sleeping mode. In **Device > Operating Mode**, choose an available mode,
save, then reboot.

## Choose transport and cadence

| Mode                         | Normal wake behavior                                                                   | Configure cadence                 |
| ---------------------------- | -------------------------------------------------------------------------------------- | --------------------------------- |
| Always-On                    | Runs continuously; available display, portal, and services remain active               | Board-specific sampling behavior  |
| Duty-Cycle (Home Assistant)  | Wi-Fi connect, ESPHome Native API state delivery, then deep sleep                      | Wake Interval                     |
| Duty-Cycle (BLE)             | BTHome v2 advertising burst, then deep sleep; no Wi-Fi or Home Assistant connection    | Wake Interval and BLE Advertising |

Duty-cycle operation does not keep the portal/display/audio running between
samples. On a headless sensor node, reset or power-cycle once to
[open temporary configuration access](../device/updates-and-recovery.md#open-a-sleeping-sensor-nodes-portal).
Home Assistant duty cycling requires an ESPHome pairing key and an available
Home Assistant connection during the wake window. The device sends supported
current state after Home Assistant connects, then sleeps; it does not queue
history while asleep. Wake Interval is sleep time between cycles, not
guaranteed wall-clock sample spacing; awake work adds time. Zero requests
immediate wake, not disabled sampling.

## Tune Home Assistant reliability

Pair through [ESPHome](../integrations/home-assistant.md#pair-through-esphome)
while the device is online. Set Wi-Fi Backoff Max to bound exponential retry
sleep after a connection failure. A poor signal can cost more energy than a
longer sample interval saves. Check power/sensor details in board-local notes.

## Tune BLE reception

Use a receiver supporting BTHome v2, such as HA's Bluetooth integration.
Burst Count 1-255 defaults to 3; Advertising Interval 20-10240 ms defaults to 100.
The implementation holds the advertiser for count times interval plus a short
margin; this is not a guaranteed exact packet count at the receiver.
Set shared transmit power under **Connectivity > Bluetooth**, not Operating
Mode. It ranges from -12 through +9 dBm (default +9). Choose **Save Transmit
Power** and reboot to apply it; it also affects other supported Bluetooth
features. Hosted backends leave power under co-processor control.
More/stronger advertising trades battery for reception probability.

BLE telemetry is not BLE HID keyboard pairing and does not connect to Home
Assistant over Wi-Fi. Check received freshness, not only the receiver's last
measurement.

## Preserve recovery access

Recovery Portal Auto-Sleep applies in Config/AP recovery. After a reset or
power-on opens temporary configuration access, an idle portal sleeps for the
saved Wake Interval, then resumes duty cycling. Other recovery entries sleep
for the Auto-Sleep Delay instead. Portal activity extends the window; firmware
and configuration uploads prevent auto-sleep while in progress.
Zero keeps recovery awake indefinitely.
Choose a practical window for editing/updating, and test recovery before leaving
the device unattended.

[Storage/reset](../device/storage.md) | [Specialized workflows](README.md) | [User guides](../README.md)
