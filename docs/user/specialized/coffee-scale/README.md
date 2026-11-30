---
title: Calibrate and use a Coffee Scale
description: Calibrate mass, choose a brew, follow pour stages, and manage saved brew records without hardware-specific setup.
---

Coffee Scale combines weight and flow readings with guided brew stages and
saved brew records. Use it to weigh a dose, follow a pour, and compare the
results of different brews; calibration establishes the mass reference those
readings depend on.

Check [board wiring/power notes](../../hardware.md), keep liquid away from
electronics, and place the scale on a stable surface before calibration.
Open the portal's Scale, Brews, and Brew Templates sections.

## Calibrate mass

1. Clear the platform and tare.
2. In Scale, choose Calibrate to open the calibration panel.
3. Place a known reference mass on the platform, enter its mass in grams, and
   select Calibrate in that panel. Wait for the success message; acceptance of
   the request does not mean sampling and saving have finished.
4. Remove/reapply it and verify both zero and reference readings.
5. Choose Stable, Balanced, or Responsive filtering, then save.

Balanced is the default compromise between noise and response.
First-boot tare without saved calibration is not a substitute for a known-mass
calibration. Repeat if geometry/load-cell mounting changes or readings drift.

## Make a first brew

Select Free Pour, tare the assembled vessel, and start pouring.
The first-pour weight trigger starts the count-up timer.
Finish manually when complete. Follow the displayed stage/instruction rather
than assuming every template uses the same start/tare sequence.

For V60, capture coffee dose before preparing/taring the brewer.
Advanced V60 provides staged bloom/pour targets; some stages advance by time,
not weight. A displayed target is guidance, not a valve controller.
Do not leave a pour unattended while waiting for automatic completion.

Use supported Brew actions from pads or physical controls.
Use `[scale:weight]` and `[scale:flow_rate]` for live readings.
`[brew:...]` values provide the selected brew, stage, time, targets, captured
weights, and progress; consult the device Binding reference.
To choose a template from a pad, add a Brew action and select it under
**Set Template** in the **Command** menu. Changing the template resets an
active brew, so finish and verify its record first.

## Review and preserve records

Completion/stop queues a brew record with its sampled weight/flow series,
captures, and markers. Saving waits while an update owns storage. Use the
`[brew:save_status]` binding or the MCP brew status to check for `pending`,
`failed`, or `none`. A failed report remains in memory until you use the
**Retry brew save** or **Discard unsaved brew** action, or the corresponding
MCP command. Resolve the failure before starting another brew; a restart or
power loss does not preserve an unsaved report.

In Brews, open a record to inspect charts and Export or
Delete. Export All/Import handles collections; Clear All is destructive.
If a record cannot be read, the list reports how many records were skipped.
An import reports partial failures alongside the number imported.
Fix any storage problem, then retry only failed entries; do not reimport
entries that already succeeded.
The store normally retains up to 200 records, evicting the oldest after a new
brew is saved. If cleanup fails, the new record is kept and later saves retry
cleanup. Export valuable brews outside the device, and do not assume a
configuration backup includes log history.

On a pad, a [List](../../widgets/list.md) can display the newest 20 records
using `[brew:recent_brews]`. The source includes `id`, `title`, `duration_ms`,
`water_g`, `dose_g`, `ratio`, and `recorded_at`. Measurements and timestamps
may be unavailable; `recorded_at` is UTC Unix seconds when known. Use Brews
in the portal to browse the full history.

To choose a template from a List, select `[brew:templates]` as its source and
add **Set brew template** as an item action. Set the template argument to the
dynamic value `[item:id]`. Template IDs remain stable when their order changes.
An [Option selector](../../widgets/option-selector.md#choose-from-a-list-source)
can use the same source and action, with `[brew:template]` as its selected ID
source in Bound mode.

## Customize a workflow

Use [brew template authoring](templates.md) for the user-uploaded JSON language.
Inspect/download a built-in template before adapting it.
Uploading or deleting a template does not change a running brew or a report
awaiting storage. The next brew uses the updated template registry.

[Specialized workflows](../README.md) | [User guides](../../README.md)
