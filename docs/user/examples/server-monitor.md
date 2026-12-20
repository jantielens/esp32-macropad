---
title: Monitor a server without confusing device health
description: Display Home Assistant server telemetry and keep local-device status clearly labeled.
---

A server-monitor pad turns telemetry from another machine into CPU/memory
gauges and trends. The `health:` scheme describes the macropad itself, so remote
measurements need their own Home Assistant entities.

Configure a Home Assistant integration or automation to expose numeric
`sensor.nas_cpu_percent`, `sensor.nas_memory_percent`, and
`binary_sensor.nas_online` entities. The collector owns sampling, shutdown
state, and stale/offline handling; a retained value alone cannot detect a silent
server failure.

## Add live widgets

On firmware paired through the ESPHome Native API, create a Gauge for
`[ha:sensor.nas_cpu_percent]`, Min 0/Max 100, labeled `NAS CPU`. Add a second
gauge or Bar Chart for memory with the same scale. Use numeric inputs without
units; put `%` in labels.
Add a Sparkline with CPU/memory, 10-minute window, 5-second points, shared scale.
Save Pad and confirm values change in Home Assistant before relying on the
display.

## Separate local diagnostics

Add another clearly named button, `Pad health`, using `[health:cpu]%` and
`[health:wifi_rssi] dBm`, or a
[health List](../widgets/list.md#display-device-health).
Do not label a local health sparkline `NAS CPU`.

Disconnect the collector and inspect what remains displayed. Sparkline
carry-forward can look healthy while stale. Show the collector's availability
entity with an explicit unknown fallback, and use an external monitoring
system for unattended alerts.

[Data sources](../pads/data-sources.md) | [Examples](README.md) | [User guides](../README.md)
