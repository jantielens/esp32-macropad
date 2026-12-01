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

1. Select Free Pour on the device, then tap Start.
2. Put the assembled brewer, filter, and ground coffee on the scale, then tap
   Tare.
3. When the instruction says to start pouring, pour to begin the count-up timer.
4. Tap Finish when the brew is complete and review its summary.

Follow the displayed stage and instruction rather than assuming every template
uses the same start/tare sequence.

For V60, capture coffee dose before preparing/taring the brewer.
Advanced V60 provides staged bloom/pour targets; some stages advance by time,
not weight. A displayed target is guidance, not a valve controller.
Do not leave a pour unattended while waiting for automatic completion.

During timed automatic stages, the primary button says Stop: tapping it ends
the brew, while leaving it alone lets the stage advance automatically.

## Build a brew pad

Use an [Option selector](../../widgets/option-selector.md#choose-from-a-list-source)
to choose a template, then a separate button to start and advance the brew:

1. Set the selector's Options source to `[brew:templates]`, use Bound mode,
   and set Selected ID source to `[brew:template]`.
2. Add **Set brew template** as an option action. Enable Dynamic for its
   Brew template argument and enter `[item:id]`.
3. Give the primary button the label `[brew:next_label]` and the **Advance brew**
   action. It starts the selected template, advances manual steps, finishes the
   brew, and starts another brew after completion.
4. Show `[brew:instruction|]` and `[brew:stage_status|]` beside live
   `[scale:weight]`, `[scale:flow_rate]`, and
   `[expr:duration([brew:timer_ms],"ms")]` readings. Use `[brew:summary_json]`
   as a Table widget's data source for the summary.
5. Add `[brew:error]` to a status label to show tare or storage failures.
   It is empty when no error is reported.

Keep the action caption on the primary button rather than repeating it in
instruction or status labels. Instructions show template guidance and default
to "Brew complete." after a brew; they are unavailable before starting unless
the template supplies an idle instruction. Stage status reports active-stage
progress only. The empty fallbacks above leave these labels blank when there
is nothing to show.

`[brew:advance_state]` is `automatic` while tapping the primary button has no
effect, and `action` when it starts, advances, stops, or restarts the brew.
Selecting a template resets an active brew without saving it. Keep selection
and Start as separate interactions, not two actions on the same tap.

A [List](../../widgets/list.md) can use the same template source and
**Set brew template** item action with dynamic `[item:id]`. Template IDs remain
stable when their order changes. For a fixed-template button, use
**Set brew template** and choose its Brew template argument from the list.

For a separate tare button, **Tare for brew (temporary)** zeros the scale
without saving its offset. **Tare scale and save offset** stores the offset
for subsequent boots. Template stages already handle the normal brew tares.
Consult the device Binding reference for other readings and targets.

### Keep visualization positions stable

One shared brew pad can reserve four positions without depending on template
names. Set button visibility from target availability; hidden buttons leave
their grid positions empty.

* Use a [Bar chart](../../widgets/bar-chart.md) for weight progress. For
  cumulative progress, use `[scale:weight]` with maximum
  `[brew:stage_weight_target]`. For the planned stage portion, use
  `[brew:stage_weight_added]` with maximum `[brew:stage_weight_amount]`.
  Show it only when that target or amount is positive.
* Use a [Gauge](../../widgets/gauge.md) for `[scale:positive_flow_rate]`.
  Show it on stages with a positive `[brew:stage_flow_target]`, set Target
  Value to that binding and Target visibility to
  `[brew:stage_flow_guidance_active]`. Use the same flag for guidance colors
  or captions, so the gauge stays neutral after the weight target is reached.
* Use a [Sparkline](../../widgets/sparkline.md) with
  `[scale:positive_flow_rate]` and a zero Y minimum for pouring flow.
  Negative signed flow is clamped for this visualization; unavailable or
  invalid readings remain unavailable. `[scale:flow_rate]` retains the signed
  signal for diagnostics. Clamping does not remove positive measurement noise.
* Use [Progress](../../widgets/progress.md) for
  `[brew:stage_time_pct]`, visible when `[brew:stage_time_target]` is
  positive. `[brew:stage_transition]` distinguishes automatic time advance
  from an advisory countdown on a manual stage.

The [template progress metadata](templates.md#describe-progress-for-a-shared-brew-pad)
defines planned weight intervals and when flow guidance stops. It does not
change the primary button's Start, Stop, Next, or Finish behavior.

### Reuse and tune the guided brew design

The [Coffee Scale recipe catalog](../../../samples/coffee-scale-recipe-catalog.json)
packages five complete pads: Home for free weighing, Settings for calibration,
a brew template chooser, Guide, and Summary. The Guide
contains these four visualizations with named bindings. The full recipe is
restricted to Coffee Scale firmware and includes both button layers, fixed
grids, pad appearance, and nine shared `coffee-*` named colors. Weight readouts
use a warm amber background with white text.

1. Follow [full recipe installation](../../pads/recipes.md#install-complete-pads)
   and review the five distinct destination pads, preselected as Pad 1 through
   Pad 5 (Home, chooser, Guide, Summary, Settings). Installing replaces every
   setting and both layers on those pads.
2. Review shared setting changes before confirming. The recipe downloads
   Atkinson Hyperlegible Next only when its font ID is missing, then selects
   it as the device-wide default with a 26 px base text size. It also sets
   6 px button spacing, zero pad insets, and 4 px pixel-shift distance.
   Other pads inheriting these settings are affected. After installation,
   use the offered **Reboot Now** button if a font was uploaded or typography
   changed; installation never reboots automatically.
3. Review any named-color conflicts. All pads use fixed 4 x 8 grids targeting
   a 480 x 800 portrait display; adjust track sizes for other displays.
   All navigation follows your five destination choices, including Home
   and Settings, without an external Home parameter.
4. Open the pad's Bindings inspector to tune `weight_visible`, `flow_visible`,
   `time_visible`, `flow_color`, and `flow_caption`. Gauge target visibility
   uses `flow_guidance`. Widget fields reference these names instead of
   repeating expressions. `stage_portion` defaults to `0` for cumulative
   weight; set it to `1` for stage-relative progress.

Home shows live weight, a flow gauge, and weight/flow trends for free weighing;
it does not record a brew. Settings explains calibration versus tare, offers
1 g and 10 g reference-mass adjustments, and has separate Tare and
confirmation-protected Calibrate controls. Follow the
[calibration procedure](#calibrate-mass) with a known reference mass.
Installing the recipe does not tare or calibrate the scale.

The chooser lists templates already installed on the device. Selecting one opens
the Guide; **Resume brew** appears while a brew is active. The recipe does not
install templates, including custom ones, or change scale calibration.

On the Guide, **Templates** navigates without stopping or resetting the brew.
The primary control uses `[brew:next_label]` and hides after completion,
revealing **Review summary** in Overlay at the same position. The Summary
shows coffee dose, water, ratio, and brew time. **New brew** returns to the
chooser without starting a brew; **Retry save** occupies that position in
Overlay when saving fails. The named `brew_finished` binding centralizes
completion detection.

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

## Customize a workflow

Use [brew template authoring](templates.md) for the user-uploaded JSON language.
Inspect/download a built-in template before adapting it.
Uploading or deleting a template does not change a running brew or a report
awaiting storage. The next brew uses the updated template registry.

[Specialized workflows](../README.md) | [User guides](../../README.md)
