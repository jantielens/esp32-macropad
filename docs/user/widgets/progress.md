---
title: Progress
description: Show numeric contributions as ordered units, with optional signed stacking and reference boundaries.
---

Progress shows a numeric value, or stacked contributions to a total, as an
ordered field of units. A range crossing zero shows positive and negative
contributions independently around zero. It is a display, not a timer: a binding
or another source supplies the value. Unit count is
independent of the minimum and maximum, so a countdown of 900 seconds can use
25 units, while a year can use 365 or 366.

Progress is available when the firmware enables it. A build with Progress
disabled cannot display existing Progress widgets and rejects saves of pads
that still contain them. Back up or update those pads before switching builds.

## Configure Progress

1. Select a button in **Pads**, then choose **Progress** in **Content**.
2. In **Data sources**, open **Series 1** and set **Current value** and its
   **Color**. Set **Minimum**, **Maximum / goal**, and **Unit count** under
   **Scale**. Minimum and maximum accept a literal number or a binding.
   Minimum defaults to 0, and the maximum must exceed it. Leave unit count on
   **Auto** for an automatically sized, complete grid, or enter a whole number
   from 1 to 1024 or a binding. Optionally select **Choose Material icon**
   under a series' **Shape override** to replace its active shapes.
3. Optionally open **Sample looks**, select a look, and confirm. This replaces
   visual settings, including color bindings, but keeps the value source,
   range, inversion, unit count, and reference boundaries.
4. Open the tuning groups to adjust units, appearance, fill and order, and
   animation. Each reset icon restores its individual default; Auto adapts
   geometry, color, or treatment.
5. Select **Save Pad**. No reboot is needed. The editor grid shows a widget
   symbol rather than a live animation. Button labels, icons, and ordinary tap
   and hold actions remain available.

For example, enter `[ha:sensor.work_progress]` as the current value, `60` as the
maximum, and `60` as the unit count, then turn off **Auto-fit complete grid**
to show exactly sixty successive units. Bind both
maximum and count to the same year-length source when the number of days can
change. A named pad binding can shorten longer expressions. For clock minutes,
`[time:%M]` with maximum and count `60` shows completed minutes (0–59);
`[expr:[time:%M]+1]` instead highlights the current minute (1–60).

Unavailable or invalid values, an invalid range, insufficient space, and
allocation failures are reported instead of appearing as zero. Increase the
widget region or reduce spacing if the configured units do not fit. Exact
counts are never silently reduced. Auto and auto-fit choose their counts before
mapping values and references onto the scale; available space and memory may
limit practical counts below 1024. A valid source resumes the display without
replaying missed transitions. Explicit binding fallbacks are treated as valid
values when they resolve successfully.

## Range and interpretation

* **Current value**, **Minimum**, and **Maximum / goal** accept finite numbers
  or bindings. Defaults are 0, 0, and 100. Values outside the range are clamped.
* **Unit count** defaults to Auto and is independent of the range. Auto chooses
  density from the available pixels, keeping approximately square grid cells
  for circles and square blocks. Larger regions generally get more units.
  Explicit block proportions and spacing remain in effect. A number or binding
  can request 1–1024 units, subject to space and memory.
* **Auto-fit complete grid** is checked when you switch from Auto to a number.
  It adjusts that number to a complete grid, balancing count proximity with
  space utilization. Counts stay within 25% of your request (at least
  one unit). If none fit, change the requested count, columns, or spacing;
  the widget reports an error instead of making a large density change.
  Explicit columns remain fixed. Turn it off when each unit represents an
  exact amount, such as a minute or day. Existing saved numeric counts remain
  exact unless you enable auto-fit. Auto unit count always enables auto-fit
  and disables its checkbox.
* **Invert progress** reverses the mapping: the minimum fills all units and the
  maximum empties them. It is available under **Interpretation**, only with one
  series and a range that does not cross zero.

A range with minimum below 0 and maximum above 0 automatically uses diverging
progress: each sign fills away from zero, even with one series. For example, a
value of 10 on a `-20` to `40` scale fills the positive side from 0 to 10, not
from -20 to 10. Ranges wholly above or below zero, or with zero at an endpoint,
use ordinary minimum-to-maximum progress.

Bindable ranges use their resolved values on the device, so changing a bound
limit can switch the interpretation. Crossing-zero ranges require Rows or
Columns order and inversion off. Incompatible settings report an error rather
than being silently changed.

## Stack contributions

Open **Series 2**, **Series 3**, or **Series 4** under **Data sources** to add
another value and color. The collapsible sections have colored cues, as in
Gauge and Bar Chart. A blank additional value contributes nothing; entering
`0` keeps that series configured.

Additional sources enable stacking automatically. For ranges that do not cross
zero, all configured values must be nonnegative, the minimum must resolve to 0,
and inversion must be off.
Series fill consecutively in series-number order, following the selected
activation pattern and starting corner. They share one maximum and unit count.
Values beyond the maximum are clipped in series order, not rescaled. A negative
or unavailable configured value makes the widget unavailable, even if earlier
series already fill it.

In Size and Fill modes, fractional boundaries share one unit rather than
rounding each series.
For example, solar use of 0.14 kW plus grid import of 0.26 kW, with maximum
3 kW and 60 units, fills eight units: two yellow, one 80% yellow and 20% red,
then five red. In Size mode, the scaled shape is partitioned between its sources;
size is a visual cue, not an area-proportional measurement.

Whole mode rounds each position's combined coverage to the nearest full unit:
50% or more shows a full shape or icon, and less than 50% stays inactive.
Each active position uses its largest contributing series' shape or icon and
color. Contributor ties go to the earlier series. For example, 1.6 units from
Series 1 plus 1.4 units from Series 2 display two Series 1 shapes and one
Series 2 shape: three units in total, not two. Ordinary stacks round the
combined total, not each series separately; both the total and the series
breakdown can be approximate.

With maximum 3 and 30 units, each position represents 0.1. A lightning series
at 0.9 and a sun series at 0.09 cover 9.9 units, so Whole displays nine bolts
and one sun. At a sun value of 0.04, the combined coverage is 9.4 units, so
only the nine bolts appear.

Ownership switches without splitting a unit as boundaries move. Signed stacks
apply the same 50% threshold at each position, combining both signs' coverage
when a unit is shared across zero.

Each series can use a different Material icon, tinted with its **Color**.
Choose an icon under that series' **Shape override**, or select **Remove**
to return to the shared Circle/Block shape. Emoji and image files are not
available for these overrides. Inactive positions always keep the shared
shape and inactive treatment.

Icons fit inside the unit positions without changing the layout. In Size and
Fill modes, fractional boundaries clip each series' artwork into its portion, so a shared unit can
combine part of one icon with part of another. Partial fill and animations
also apply to icons. Sample looks keep your icon selections.

**Save Pad** prepares the selected artwork using the existing icon workflow.
Changed pad geometry regenerates artwork when needed; live value, color, and
unit-count bindings reuse the cached images. Missing artwork reports
**Progress icon unavailable**; reopen the pad and save it to prepare its icons.

For power consumption, stack solar power used locally and grid import, not
all solar production plus signed grid exchange. With positive grid readings
for import and negative readings for export, use these expressions:

* Grid import: `[expr:max(0,[ha:sensor.utility_meter_total_active_power])]`
* Solar used: `[expr:[ha:sensor.solar_power]-max(0,-[ha:sensor.utility_meter_total_active_power])]`
* Export, shown separately in a label: `[expr:max(0,-[ha:sensor.utility_meter_total_active_power]);%.2f] kW`

These expressions assume no battery or other power source. When production is
1 kW and grid power is -0.6 kW, the stack shows 0.4 kW of solar used and zero
grid import. Label the yellow contribution as solar used, not solar production.
Use a separate label for measured total consumption; the stack total comes
from its source values. Sensors updating at different times can temporarily
disagree. Do not hide inconsistent readings with a zero fallback.

## Stack signed contributions around zero

Set **Minimum** below zero and **Maximum / goal** above zero under **Scale**
to show opposing contributions without subtracting one from the other.
This automatically selects diverging progress, without a separate switch.
It suits income and expenses, stock received and dispatched, or consumption
and export. Keeping the default minimum of 0 retains ordinary Progress.

Turn inversion off and choose **Rows** or **Columns** for **Activation pattern**. The range
determines zero's position and how much of the total unit count belongs to each
sign. Zero is not rounded to a row or unit boundary; a fractional zero can
split one unit between the two signs.

The **Starting corner** is the minimum end of the field. Positive contributions
fill from zero toward the maximum; negative contributions fill from zero
toward the minimum. Each side stacks its sources in series-number order and
clips independently at its capacity. Contributions are never netted or
rescaled. Unavailable configured values still make the widget unavailable.

In a grid, both signs start each row from the same horizontal edge (Rows
order), or each column from the same vertical edge (Columns order), selected
by **Starting corner**. Negative values reverse the progression between rows
or columns, not the direction within them. In horizontal or vertical strips,
the signs extend in opposite directions from zero.

For a combined consumption/export display, keep the solar-used and grid-import
expressions above as the first two sources. Add a third, green source with
negative export:

```text
[expr:min(0,[ha:sensor.utility_meter_total_active_power])]
```

Set minimum `-3`, maximum `3`, unit count `60`, columns `5`, Rows order, and
Bottom left starting corner. Turn off **Auto-fit complete grid** to keep each
unit at exactly 0.1 kW. Consumption stacks
upward from zero and export fills downward, with capacity for 30 units on
each side. Use the same physical units for every source and the range.
This example assumes no battery or other source and consistent sensor readings.

## Mark reference values

Open **Reference boundaries** to configure up to three independent markers.
Each has a **Value**, **Color**, and **Pattern** (Solid, Dotted, or Dashed).
All are disabled by default; leave Value blank to disable a marker. Values
accept finite numbers or bindings, including negative values. Value and color
bindings may contain at most 63 bytes; use a named pad binding for a longer
expression. Auto color inherits the button foreground; the default reference
color follows the device's shared reference palette.

References work in ordinary and diverging Progress with Rows or Columns order.
They annotate the configured scale, never expand it, and disappear when their
value falls outside the range. Inversion also reverses reference placement.
A configured reference value or color that cannot resolve reports an error
rather than drawing at zero. Disabled references do not resolve their colors.

A boundary separates the unit positions up to the reference from the rest.
It is straight at complete row or column boundaries and steps when the
reference ends partway through a row or column. Fractional references cut
through the appropriate full-size unit footprint, following the within-unit
fill direction and the corresponding sign's activation order. The two-pixel
boundary is drawn above the units and remains visible while units are inactive,
grow, fill, or animate.

For the combined example, set one reference to `0` for a zero divider and
another to `2.5` for a consumption limit. The limit applies to the combined
positive stack, not to an individual source. A reference marks a value; it
does not imply that higher or lower is better and does not change series
colors. When references coincide, the later reference draws on top.

## Units and layout

* **Arrangement** places units in a grid, horizontal strip, or vertical stack.
  **Columns** applies to grids: choose Auto or a whole number from 1 to 1024.
  Auto-fit fills every grid position without stretching shapes; some outer
  margin can remain. Auto columns give it freedom to improve both dimensions.
  Auto density stays stable while the current value changes and adapts when
  the available region changes.
* With a range crossing zero, auto-fit uses even rows for Rows activation,
  even columns for Columns activation, or an even unit count for strips.
  Symmetric ranges put zero between complete rows or columns. Asymmetric
  ranges prefer an aligned zero when a nearby count permits it, but always
  preserve the range's proportions. Otherwise zero can still split a row,
  column, or unit. For Columns activation in a grid, an explicitly odd column
  count reports an error; choose Auto or an even number.
* **Shape** selects circles or blocks. For blocks in a grid, **Block width /
  height** sets the width-to-height ratio from 0.1 to 10; 1 is square.
  **Corner rounding** ranges from 0% for square corners to 50% for rounded ends.
  The percentage uses each drawn shape's smaller dimension, so partial,
  inactive, and animated blocks keep proportional corners as their size changes.
* **Strip thickness** controls the cross-axis size of block strips: Auto or
  1–100%. The setting does not affect circles.
* **Horizontal spacing** and **Vertical spacing** are Auto or 0–256 pixels
  between units. **Match horizontal and vertical spacing** copies the horizontal
  setting to the vertical setting and is off by default. With matching off and both spacings Auto,
  units spread independently across the available width and height. With either
  spacing numeric, that spacing stays fixed and the other Auto spacing uses the
  standard adaptive gap.

## Unit appearance

* Each series **Color** and the shared **Inactive color** accept a color or
  binding. Series 1 defaults to the button foreground; additional series use
  the shared series palette. Auto explicitly uses the button foreground.
  Inactive Auto uses a muted foreground or panel ink.
* **Inactive treatment** chooses Auto, Filled, Outline, or Hidden. Auto uses
  outlines in one-bit mode and filled units otherwise. Hidden leaves empty
  positions without moving other units.
* **Inactive size** is 1–100% of a full unit. It also influences the starting
  size of a partially active unit when partial mode is Size.
* **Outline width** is 1–10 pixels, defaulting to 2. It appears for Outline and
  Auto treatments; Auto uses it only in one-bit mode. The width stays fixed in
  pixels as units resize and is capped to the drawn shape's smaller dimension.

## Fill and order

* **Partial unit** chooses Whole, Size, or Fill. Whole rounds combined coverage
  to the nearest full unit (50% rounds up), using its largest contributor's
  full shape/icon and color; contributor ties go to the earlier series.
  Size scales a partial unit; Fill reveals
  part of its shape. Activation and deactivation animations still apply in
  every mode.
* **Activation pattern** orders units by rows, columns, alternating snake rows
  or columns, inward or outward spiral, center outward, edges inward, diagonal,
  or random. Decreases reverse the order. **Starting corner** orients the
  pattern. **Reshuffle** chooses a new repeatable random order.
* **Within-unit fill direction** controls color boundaries, partial Fill, and
  the Wipe effect.
  Choose left, right, up, or down; Auto follows the arrangement and starting
  corner. This is separate from the activation pattern.

## Animation

**Effect** chooses None, Fade, Grow, Pop, Wipe, or Flip. Grow scales a unit;
Pop also briefly overshoots its settled size when surrounding space permits.
Fade changes opacity, Wipe reveals the unit in the fill direction, and Flip
transitions between inactive and active faces. **Duration** is the time per
unit, from 0 to 5000 ms. **Stagger span** is the total spread between the
first and last unit starts, from 0 to 1000 ms, not a delay per unit.

Partial-unit appearance is independent of animation. None, duration 0, e-paper,
and device-wide animation disable update immediately without staggering.
In a stack, color boundaries move smoothly using the same duration. Changing
source proportions without changing the total does not reactivate filled units.

[Widget chooser](README.md) | [User guides](../README.md)
