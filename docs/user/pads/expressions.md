---
title: Calculate values and dynamic colors
description: Use the complete expression language, nested bindings, thresholds, formatting, and safe missing-data handling.
---

Expressions turn literal values and other bindings into calculated numbers,
text, or colors. Use them to combine readings, compare a value with a limit,
or choose different feedback for different states.

Use `[expr:expression;format]`. The format is optional and follows the outer
expression, not an inner token. Numeric inner results become numbers;
non-numeric results are quoted as strings automatically.
An unresolved inner value makes the expression unavailable.

## Use the portal Binding editor

In a field's **Binding tools**, choose **Edit binding...**. Choose a value,
then expand **Add logic...** and choose **Calculation**, **If / then / else**,
or **Thresholds**. You can also start with these options before choosing a value.
Enter the expression
body without the outer `[expr:...]` wrapper.

Use **Insert value** to add a raw binding token, **Insert function** to add a
supported function or conditional snippet, and **Insert color** to add a
quoted hex color at the current selection. Use **Binding reference**
for expression basics and the bindings available on the device. Enable
**Numeric formatting** to show the decimal-place and unit-suffix controls.
Formatting sets 0 through 6 decimal places and a display-only unit suffix.
A literal percent suffix is escaped as `%%`; units are not converted.

The editor reopens a supported standalone expression and its numeric format.
Mixed text, multiple expressions, expression fallbacks, and unfamiliar formats
open as complete field syntax instead. Existing text and whitespace are preserved
until explicitly edited. **Edit syntax** switches to the complete field value.
**Back to guided editing** restores the expression controls when they can
represent the current syntax, without changing its text. Validation errors
appear beside the relevant input.

Use the refresh icon (**Test on device**) to evaluate handwritten expressions.
Inserting a selected value or committing numeric formatting also tests a locally
valid draft automatically. There is no automatic evaluation while typing.
The previous result becomes stale after an edit;
unavailable values or failed tests do not block valid syntax from being applied.
Portal checks do not prove that the firmware accepts every expression.
Check **Field value**, then choose **Apply** and **Save Pad**.
**Cancel** leaves the field unchanged.

## Operators and values

| Precedence, highest first        | Meaning                                  |
| -------------------------------- | ---------------------------------------- |
| `(expression)`                   | Grouping                                 |
| Unary `-`, `+`                   | Numeric negation/positive                |
| `*`, `/`, `%`                    | Multiply, divide, remainder              |
| `+`, `-`                         | Add/subtract numbers                     |
| `>`, `<`, `>=`, `<=`, `==`, `!=` | Comparisons; result is 1 or 0            |
| `condition ? value : value`      | Conditional selection; right-associative |

Use decimal numbers or double-quoted strings. String equality is case-sensitive.
Arithmetic and ordered comparisons require numbers; `+` is not string
concatenation. This is not JavaScript: do not assume `&&`, `||`, assignments,
or functions beyond those listed here are accepted.
Expressions support up to 12 nested groups/unary/conditional/function levels.

```text
[expr:[health:heap_free]/1024;%.1f KB]
[expr:[ha:sensor.solar_power]-[ha:sensor.grid_power];%.0f W]
[expr:[ha:binary_sensor.device;state]=="on"?"Running":"Stopped"]
```

## Show a value and unit only when a condition is true

Return a number when you want to display a value, or `""` to show nothing.
Put the unit inside the format suffix so an empty result hides both the
number and its unit. A unit written outside the binding remains visible.

For example, on a device with Voice Notes, show the duration only while
recording:

```text
[expr:[voice_note:recording.state]=="recording" ? [voice_note:recording.duration_s] : "";%.0f s]
```

While recording, a duration of 12 seconds displays `12 s`; zero displays
`0 s`. When not recording, the result is empty, with no stray space or unit.

To build this in the portal:

1. Open a field's **Binding tools**, choose **Edit binding...**, and start an
   expression using **Add logic... > If / then / else**.
2. Under **Insert function**, choose **if / then / else**.
3. Replace the comparison and both results so the Expression reads:

   ```text
   [voice_note:recording.state]=="recording" ? [voice_note:recording.duration_s] : ""
   ```

4. Enable **Numeric formatting**, set **Decimals** to **0**, and **Unit suffix**
   to `s`.
5. Check **Field value**, choose **Test on device** when ready, then
   **Apply**. Choose **Save Pad** to persist the change.

The empty branch hides a known value; it does not protect against unavailable
inner bindings. Both branches still evaluate, as explained under
[unavailable and invalid inputs](#handle-unavailable-and-invalid-inputs).

## Update runtime state

The **Set variable** action can use an expression as its Value. A counter
starts at zero when unset and increments on each activation:

```text
[expr:[var:counter|0] + 1]
```

Set the same Name to the literal `0` to reset it. A toggle can switch a
numeric variable between zero and one:

```text
[expr:[var:enabled|0] == 0 ? 1 : 0]
```

Runtime variables store strings, while expressions interpret numeric text
using the same numeric rules as other bindings. See
[Set a runtime variable](actions.md#set-a-runtime-variable) for the complete
button workflow and reboot behavior.

## Use numeric functions

Numeric functions accept numbers and return numbers. `round()` rounds halfway
values away from zero. `floor()` rounds toward negative infinity, and `ceil()`
rounds toward positive infinity. `clamp()` requires `low` to be less than or
equal to `high`.

| Function | Result |
| -------- | ------ |
| `abs(x)` | Absolute value |
| `min(a, b)` | Smaller of two values |
| `max(a, b)` | Larger of two values |
| `clamp(x, low, high)` | `x` limited to the inclusive range from `low` to `high` |
| `round(x)` | Nearest integer, with halfway values away from zero |
| `floor(x)` | Integer at or below `x` |
| `ceil(x)` | Integer at or above `x` |

```text
[expr:abs([ha:sensor.solar_power]-[ha:sensor.grid_power]);%.0f W]
[expr:clamp([ha:sensor.room_humidity],0,100);%.0f%%]
[expr:floor([ha:sensor.room_temperature])]
```

## Format dates and durations

`datetime(timestamp, format, timezone)` formats Unix seconds. The optional
format defaults to `%Y-%m-%d %H:%M`; the optional timezone defaults to the
device timezone. Use standard `strftime` codes and a supported timezone name
or POSIX rule. Whole-second timestamps display zeros for `%ms`, `%cs`, and
`%ds`; `%ums` is not supported. An unknown timestamp, fractional timestamp,
invalid timezone, or failed formatting makes the expression unavailable.
Formatting a known timestamp does not require the current clock to be synced.

`datetime()` also accepts ISO strings in the form `YYYY-MM-DDTHH:MM`, with
optional `:SS` and optional `Z` or `+HH:MM` / `-HH:MM` offset. Fractional
seconds are not supported. An offset identifies an instant, which is formatted
in the device timezone or the specified timezone. Without an offset, the input
is a wall time: it is formatted unchanged and an explicit timezone is rejected.
Offset-free values support `%Y`, `%m`, `%d`, `%H`, `%M`, `%S`, `%F`, `%T`,
`%R`, `%a`, `%A`, `%b`, `%B`, `%j`, `%w`, `%u`, and `%%`. Other codes are
unavailable rather than assuming a timezone. Invalid dates, unsupported forms,
and formatting failures use the expression fallback.

```text
[expr:datetime([item:created_at])|Time unavailable]
[expr:datetime([item:hour.time],"%H:%M")|--:--]
[expr:datetime([voice_note:loaded.created_at],"%d %b %Y %H:%M")]
[expr:datetime([alarm:1_next_at],"%H:%M","Europe/Amsterdam")|No alarm]
```

`duration(value, unit, format)` formats a duration. Choose `"s"` or `"ms"`
explicitly. The default format is `mm:ss`; other formats are `hh:mm:ss`,
`mm:ss.d`, `ss`, and `ss.d`. Values can be fractional or negative. Results
truncate to the displayed precision; `mm:ss` counts total minutes.

```text
[expr:duration([item:duration_ms],"ms")|Unknown]
[expr:duration([timer:1],"s","hh:mm:ss")]
[expr:duration([timer:1],"s","mm:ss.d")]
```

For manual suffixes, calculate whole units with existing numeric formatting.
These examples assume a nonnegative duration:

```text
[expr:floor([item:duration_ms]/60000);%.0f] minute(s)
[expr:floor([item:duration_ms]/60000);%.0f] min and [expr:floor([item:duration_ms]/1000)%60;%.0f] sec
[expr:floor([item:duration_ms]/3600000);%.0f] hour(s) and [expr:floor([item:duration_ms]/60000)%60;%.0f] minute(s)
```

## Map thresholds to colors

Use `threshold()` to map a number to a color:

```text
threshold(value, color0, threshold1, color1, ..., thresholdN, colorN)
```

Thresholds must be strictly ascending numbers; colors are quoted strings.
Below the first threshold, use color0. At a threshold, switch to its following
color; at/above the last, use the last color.

```text
[expr:threshold([ha:sensor.room_temperature],"#4CAF50",28,"#FF9800",35,"#FF0000")]
```

This is green below 28, orange from 28 to below 35, and red from 35.
Enter the expression in the color picker's **Color or expression** input for
supported button, label, and widget color fields.

## Handle unavailable and invalid inputs

Use a neutral outer fallback, such as:

```text
[expr:[ha:sensor.room_temperature]>30?"#FF4444":"#4CAF50"|#333333]
```

> [!IMPORTANT]
> Both ternary branches are evaluated, and inner bindings resolve before branch
> selection. A condition does not short-circuit an invalid division or missing
> token in its unselected branch.

To avoid division by zero, make the denominator itself safe, rather than
putting an unsafe division in a supposedly unused branch. For an optional
ratio display that returns zero when capacity is zero:

```text
[expr:[ha:sensor.tank_capacity]==0?0:[ha:sensor.tank_level]/([ha:sensor.tank_capacity]==0?1:[ha:sensor.tank_capacity])*100;%.0f%%]
```

For consequential controls, reject bad upstream data instead of inventing a
usable reading. Fix depth, numeric-type, syntax, and divide/modulo-by-zero errors;
a fallback alone does not make an invalid control calculation correct.

## Check the result

Test below, exactly at, and above each threshold. Check the disconnected/startup
state too. Expressions must fit their destination field; use
[named pad bindings](bindings.md#name-a-source-on-the-pad) to keep short color
fields readable. Refresh cadence and physical e-paper updates are not
guarantees that every intermediate value appears on the panel.

[Pad tasks](README.md) | [User guides](../README.md)
