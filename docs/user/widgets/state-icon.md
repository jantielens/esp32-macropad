---
title: State icon
description: Show one icon matching a live value, without adding a separate button for each state.
---

A State icon shows one icon inside a button, selected by the value reported by a
binding. Use it for a lamp's on/off state, an appliance mode, or an exact numeric
status. Unlike an Option selector, it has no individual choices to tap: ordinary
button labels, tap actions, and long-press actions remain available.

It requires firmware with the State icon widget, a display, and PSRAM.

## Match a reported value

1. In **Pads > Pad Editor**, select a button and choose **State icon** in
   **Content**.
2. Enter **Value source**, for example `[ha:light.desk]` or
   `[mqtt:home/appliance/state;mode]`. Use an unformatted source when matching
   numbers. See [bindings](../pads/bindings.md) for source setup.
3. In each mapping, enter **Matching value(s)** and select **Choose icon**
   for that row. For a lamp, map `on` to a lit lamp icon and `off` to an unlit one.
4. Use **Add mapping** and **Remove mapping** to change the list. There can be
   1–16 mappings, each with up to 191 UTF-8 bytes of matching values. Every row
   needs an icon and at least one value.
5. Under **State icon appearance**, optionally set **Icon size (%)**. Zero fits
   the assigned widget region; a smaller percentage leaves space around the
   icon. **Icon color** inherits the button foreground when blank or Auto; a
   hex color or binding overrides monochrome icons. Use its reset button to
   restore inheritance. Color artwork keeps its original colors.
6. Select **Save Pad**. No reboot is needed. Inspect the device; the editor grid
   shows a widget symbol, not the live selected icon.

Unavailable or unmatched values show no icon but keep the widget's space.
There are no rules, captions, fallback icons, or per-mapping style/action
overrides. Standard binding fallbacks can mask an unavailable source, so omit
them when the empty region should indicate a missing report.

## Enter several matching values

Use commas to separate exact values in one row:

```text
on, active, 1
```

Whitespace around values is trimmed. Finite decimal numbers, including
exponents, compare numerically: `1`, `1.0`, and `1e0` match the same value.
Other strings compare without ASCII letter case; `ON` matches `on`.
`12px` is a string, not the number `12`. Nonfinite numbers are strings.
There are no implicit aliases: list every distinct value you want to match.

Double quotes protect commas; doubled quotes escape a quote:

```text
"red,green", "say ""Hello"""
```

These match `red,green` and `say "Hello"`. Quotes do not force string matching:
`"1"` still compares numerically. Empty values, malformed quotes, and overlapping
values anywhere in the list are rejected, including `on, ON` or separate rows
containing `1` and `1.0`.

## Show Open-Meteo weather conditions

Show a weather icon using Open-Meteo's numeric `current.weather_code`. The widget
matches exact values, so use an expression to group numeric ranges into names
such as `rain` or `snow`, then assign an icon to each name.

1. In **Connectivity > External Data**, configure a source named `weather` and
   select **Save**. Replace the coordinates with your location:

   ```json
   [
     {
       "name": "weather",
       "url": "https://api.open-meteo.com/v1/forecast?latitude=51.05&longitude=3.72&current=weather_code&timezone=auto",
       "refresh_seconds": 1800
     }
   ]
   ```

   If `weather` already exists, add `weather_code` to its URL's comma-separated
   `current` variables instead of adding another source with the same name.
   See [external JSON sources](../pads/data-sources.md#read-external-json) for
   fetch requirements and stale-data behavior.
2. Choose **State icon** for your button and paste this into **Value source**:

   ```text
   [expr:threshold([ext:weather;current.weather_code],"sun",1,"cloud",45,"fog",51,"rain",71,"snow",80,"rain",85,"snow",95,"storm")]
   ```

   `threshold()` switches to the following text at each boundary. For example,
   codes from 51 up to, but not including, 71 return `rain`; codes from 71 up to
   80 return `snow`. At 80 it switches back to `rain` for rain showers.
   See [threshold expressions](../pads/expressions.md#map-thresholds-to-colors);
   their output strings can be state names, not just colors.
3. Add these six mappings. Enter the text in **Matching value(s)**, then use
   **Choose icon** to select suitable artwork:

   | Matching value(s) | Suggested icon | Open-Meteo weather codes grouped here |
   | --- | --- | --- |
   | `sun` | Sun | 0: clear sky |
   | `cloud` | Cloud | 1–3: mainly clear, partly cloudy, overcast |
   | `fog` | Fog | 45, 48 |
   | `rain` | Rain | 51–67: drizzle and rain; 80–82: rain showers |
   | `snow` | Snow | 71–77: snowfall and snow grains; 85–86: snow showers |
   | `storm` | Thunderstorm | 95 and above: thunderstorms, including hail |

   These are deliberately broad groups: drizzle and freezing rain share the
   rain icon. Not every number within a range is a defined weather code.
   Check the [Open-Meteo WMO code reference](https://open-meteo.com/en/docs)
   when choosing different groups.
4. Select **Save Pad**. After the first successful weather fetch, the device
   displays the matching icon. For example, code `63` produces `rain` and selects
   your rain icon. Before data is available, it shows no icon.

Do not enter `51-70` or `<71` in **Matching value(s)**: those are literal strings,
not range rules. The expression handles the ranges; the widget only matches its
result. This example also leaves out a binding fallback so unavailable data
does not masquerade as a weather state.

## Icon storage and sizing

All configured icons, including currently inactive mappings, are retained for
save, copy/paste, and import/export. Save prepares their artwork again when the
grid, content layout, or icon sizing changes; unchanged artwork is reused.
The complete pad still has a 48 KiB save limit, and cached icon images consume
PSRAM. Reduce mappings or icon size if memory is tight.

[Widget chooser](README.md) | [Button appearance](../pads/appearance.md) | [User guides](../README.md)
