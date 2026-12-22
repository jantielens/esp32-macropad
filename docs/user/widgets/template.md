---
title: Template widget
description: Reuse saved layouts and live values in a button with the Template widget.
ms.date: 2026-12-15
ms.topic: how-to
---

The Template widget renders a reusable, catalog-defined layout inside a button.
Use it to share a dashboard or collection view across pads without copying its
layout into each button. The button stores a catalog ID, not a copy of the
template.

## Choose and save a template

1. Open **Pads > Widget Templates** and select **Download Saved Catalog** if you
   want to edit the current catalog. This downloads the complete saved JSON.
2. Edit the JSON and select **Save Catalog**. The save replaces the complete
   catalog on this device. An empty `templates` array clears it.
3. Use **Draft checks** below the editor to check JSON syntax, schema, compact
   upload size, and the total authored-node count. Expand **Nodes per view**
   for each base view and responsive variant's count. These are draft feedback,
   not device validation. The device validates the complete catalog when you save it.
4. In **Pads > Pad Editor**, select a button and choose **Template** under
   **Content**.
5. Choose a catalog entry by its display name and ID. A button stores
   `widget_type: "template"` and `widget_template_id: "<id>"`.
6. Configure the button's ordinary tap and hold actions under **Actions**.
   Template button nodes can select either action group. Views with button
   nodes ignore background taps and holds; views without them retain
   full-widget tap and hold actions.
7. Select **Save Pad**. Catalog and pad saves apply without rebooting.

The catalog entry ID is distinct from the widget type. The widget type is
always `template`; `widget_template_id` selects one entry's `id` in the
device-wide catalog. Renaming an entry's `name` keeps existing selections.
Changing its `id` does not migrate buttons; it leaves them referring to the
old ID.

## Author catalog JSON

The catalog is one JSON document with this envelope:

```json
{
  "schema": 2,
  "templates": [
    {
      "id": "health_overview",
      "name": "Device health",
      "view": {
        "type": "column",
        "children": [
          {"type": "repeat", "source": "[health:metrics]", "as": "metric",
           "item": {"type": "label", "text": "[item:metric.title]"}}
        ]
      }
    }
  ]
}
```

For a device-side visual/layout check, use the
[week calendar stress catalog](../../samples/week-calendar-stress.json). It is
a standalone schema-2 catalog, so saving it replaces the device's current
catalog. Its event boxes are authored statically; it does not exercise nested
collection data because the built-in sources do not provide calendar events.

For all device-ready examples in one catalog, copy
[all template samples](../../samples/template-all-samples.json). Saving it
replaces the device's current catalog. It requires firmware with the 512-node
catalog limit, drawing primitives, responsive sizing, and inherited drawing
colors; back up or merge your existing catalog first.

The [launcher, timer, and health catalog](../../samples/pad-launcher-timer-health.json)
shows responsive layouts, pad navigation, timer actions, and live health values.
It is also a complete catalog and replaces the saved catalog on upload. Its
compact layouts are designed for content areas from 180 by 140 pixels; actual
fit also depends on the device font and displayed values. Larger health layouts
show CPU on a gauge and internal RAM and PSRAM usage as bars.

The [graphics catalog](../../samples/template-graphics.json) contains five analog
clocks, a gauge with a target zone, and a supplied-point line chart. The clocks
fit the largest square inside their available content area; the gauge scales its
dial to the space between its labels. The gauge fits a 120 by 120 pixel content
area with its demonstration values and built-in font; fit depends on the device
font and displayed values. The chart stretches horizontally. These are complete catalogs: merge entries
with your saved catalog before uploading if you want to retain existing entries.
They require firmware with the drawing primitives and responsive sizing described below.

The clocks use the device's local time; they require a synchronized clock.
An unavailable numeric time binding produces a binding diagnostic rather than
hands indicating a made-up time. The gauge uses runtime variables `temperature`
and `target`, with demonstration defaults of 68 and 75. Replace these with
your own bindings or set the variables with actions. Its example range is
0-100. The line chart contains explicitly authored points and a deliberate gap;
it does not collect samples or use Sparkline history.

The clocks inherit the enclosing button's background and foreground colors.
Their colored accents remain fixed; edit them if they lack contrast with your
background.

For **Pad launcher**, add a **Navigate to screen** Tap action to the enclosing
button. Set its **Screen** to **Dynamic** and enter `[event:value]`. Each card
passes the selected pad ID to that action. Scroll to reach additional pads.

For **Timer**, add **Toggle count-up timer** for timer 1 to the enclosing
button's Tap actions, and **Reset timer** for timer 1 to its Long-press actions.
The Template's Start/Pause/Resume and Reset controls respond to a normal tap;
Reset routes that tap to the Long-press action group. The moving blue segment
indicates activity, not elapsed or remaining progress.

The launcher, timer, and health samples inherit the enclosing button's
background and text colors. Their blue accents demonstrate explicit colors;
edit those colors to match your theme. The weather dashboard and calendar use
explicit palettes to demonstrate color styling.

For live external data, use the
[weather dashboard catalog](../../samples/weather-dashboard.json). Configure an
External Data source named `weather` with the current, hourly, and daily fields
shown in this
[Open-Meteo forecast URL](https://api.open-meteo.com/v1/forecast?latitude=51.05&longitude=3.72&current=temperature_2m,relative_humidity_2m,weather_code&hourly=temperature_2m,precipitation_probability&daily=weather_code&timezone=UTC&timeformat=unixtime&forecast_days=3),
then save the catalog and select **Weather dashboard** in your Template
button. Back up or merge your existing catalog first: saving this standalone
sample replaces it.
Its forecast scrollbar uses an explicit accent color, width, and opacity.

The dashboard uses the button's available content dimensions, not the panel
size. It shows compact conditions from 180 by 140 pixels, adds a summary at
280 by 240, and selects the full dashboard at 520 by 580. Below the compact
size, content may not fit. Temperature and humidity text scale with the
available width. The full view centers its three daily cards and limits their
width on larger buttons. It shows humidity and a three-day outlook, and reports the
provider observation time and cache state. The next-hours repeat selects six
instants beginning at the first forecast timestamp at or after `current.time`.
It maps the parallel `hourly.time`, `temperature_2m`, and
`precipitation_probability` arrays into typed item fields. The source URL uses
UTC Unix seconds for unambiguous identity and selection. Set the device timezone
to `Europe/Brussels` or `Europe/Berlin` to display hourly and observation times
in CET or CEST. During the autumn clock change, two distinct instants can both
display `02:00`; their IDs remain different. During the spring change, the
skipped local hour does not appear. The three daily summaries are labeled UTC
because the provider aggregates them over UTC days, not local days.

Change latitude and longitude for another location. Save the updated URL under
**Connectivity > External Data**; updating the catalog does not update the
source. The rolling selection uses the provider's observation time, not the
device clock. Forecast temperatures display one decimal
place rather than exposing floating-point representation noise. Each forecast
row includes a bar on a fixed -20 to 40 C scale. Temperatures outside that
range remain visible as numbers while their bars stop at the scale's edge.

The full view includes interactive forecast summaries alongside their bars.
Tap an hourly summary to run the enclosing button's tap action group with an
event value such as `Forecast 13:00: 6.7 C, 33% rain chance`. Long-tapping an hourly
summary runs neither group. Tap or long-tap the **CURRENT CONDITIONS** control
to run the hold action group with a value such as
`Current: 6.6 C, humidity 88%`. A normal tap deliberately selects the hold
group, so you can test routing separately from physical gestures.

To display these values:

1. In **Pads > Pad Editor**, open the enclosing Template button's **Actions**.
2. Add **Display > Show notification** to its Tap actions. Select **Dynamic**
   for **Message** and enter `[event:value]`.
3. Add **Show notification** to its Long-press actions. Select **Dynamic**
   for **Message** and enter `Current conditions selected: [event:value]`.
4. Choose a three-second duration for both notifications and select **Save Pad**.

The catalog does not configure these actions for you. Dismiss each notification
before testing another gesture; dismissal does not activate the control beneath
it. See [notifications](../pads/dialogs-and-alerts.md#show-a-notification).
The taller hourly buttons scroll within the forecast area; dragging cancels a
press rather than selecting an hour. Compact and summary variants have no
Template buttons and retain full-widget tap and hold actions, without a
Template button event value. On firmware without touch, the full view shows
**Layout does not fit** if its forecast list needs scrolling.

See [external JSON](../pads/data-sources.md#read-external-json) for source setup,
stale-cache behavior, and response limits.

### Preview a template locally

The host preview uses the production Template renderer with offline fixtures.
It requires the host-test CMake prerequisites; no device or firmware build is
needed. From the repository root, build the renderer and start watch mode:

```bash
cmake -S . -B build/host-tests
cmake --build build/host-tests --target test_template_widget --parallel
python3 tools/template-preview.py docs/samples/template-preview-nested.json \
  --id preview_schedule --size 320x240 \
  --fixtures docs/samples/template-preview-fixtures.json \
  --output build/template-preview.png --watch
```

For a fixed-time graphics preview, use:

```bash
python3 tools/template-preview.py docs/samples/template-graphics.json \
  --id clock_classic --size 320x320 \
  --fixtures docs/samples/template-graphics-fixtures.json \
  --output build/template-clock-classic.png
```

Select `clock_modern`, `clock_station`, `clock_bauhaus`, `clock_aviation`,
`gauge_target`, or `line_chart` with `--id` to render the other examples.
The same fixtures can preview `device_health` from the launcher, timer, and
health catalog. Edit the fixture strings to inspect different times and
readings. This uses the production renderer, not a graphics mockup.

Open the JSON and PNG side by side in VS Code. Save changes to the catalog or
fixture file to rerender. The terminal reports errors; an existing PNG remains
the last successful render and is stale until the next successful update. Stop
watch mode with Ctrl+C. Omit `--watch` for one render and a nonzero exit on
failure.

The example uses a **preview-only** `[preview:groups]` collection to illustrate
nested repeats. It cannot be uploaded unchanged: current device collection
sources do not expose the nested fields used by this example. For a real
device, choose a source whose metadata declares the required collection field.

Fixtures are a JSON object with optional sections:

* `variables`: string values for `[var:name]`
* `values`: string values keyed by the parameter of the host's `health` and
  `timer` binding doubles, for example `"cpu": "37"`
* `time`: fixed strings keyed by the exact `time` binding parameters, for
  example `{"%H": "10", "%M": "08", "%S": "30"}`. Compound formats and
  timezone-qualified parameters need their own entries. Values do not advance
  or derive from one another; unprovided formats remain unavailable.
* `collections`: arrays keyed by `[health:metrics]`, `[pad:pads]`, or the
  preview-only `[preview:groups]`. Supply `[]` for an empty source or
  `{"error": "Offline"}` to render its source-error state. When an error is
  simulated, inspect the preview for additional source errors too.
* `external`: source-name keys containing cached JSON objects for `[ext:...]`
  and external collection mappings

An unprovided collection or invalid item fails the preview rather than
pretending it is empty. The host uses built-in fonts and a neutral background;
it does not simulate device fonts, panel rendering, touch, live data, Home
Assistant, or a running clock. Health and timer fixture keys share one namespace.
Other device-only bindings can resolve to their fallback or be unavailable.
The host fixture's available schemes and sources differ from each board, so
successful local validation does not replace a device save and visual check.
See the [preview script reference](../../dev/scripts.md#toolstemplate-previewpy)
for the fixture and command details.

The `schema` value must be the integer `2`. Schema 1 catalogs are rejected
without migration. Each template has `id`, `name`, and `view`, with optional
responsive `variants`. IDs are case-sensitive, unique, and 1-32 ASCII letters,
digits, underscores, or hyphens. Names are nonempty UTF-8 strings of at most
64 bytes. Unknown properties, unsupported node types, invalid types, malformed
bindings, and trailing non-whitespace input are rejected.

The root `view` and each variant view must be a `row` or `column`. A template
may have up to eight variants; each variant sets `min_width`, `min_height`, or
both. Put more specific, larger layouts first. The first variant whose minimum
dimensions both fit the available content size is selected. If none match, the
base `view` is used.
Breakpoints are inclusive.

Supported nodes are:

| Node     | Required properties                         | Optional properties                 |
|----------|---------------------------------------------|-------------------------------------|
| `row`    | Nonempty `children`                          | Boolean `wrap`, defaults to `false` |
| `column` | Nonempty `children`                          | `scroll: "vertical"`                |
| `label`  | String `text`                                | `overflow`, `visible_if`, `visibility` |
| `button` | String `text` or one layout in `children`     | `tap`, `long_tap`, `value`, text-form label options |
| `box`    | Fixed `height`                               | Zero only as an overlay child       |
| `repeat` | Collection `source`, item scope `as`, and `item` | Static `empty_text`             |
| `overlay` | Definite `height` and nonempty `children`      | Positioned children and repeats |
| `line` | Two `points` | Drawing properties below |
| `arc` | `center`, `radius`, `start`, and `sweep` | Drawing properties below |
| `polygon` | 3-16 convex `points` | Drawing properties below |
| `polyline` | 2-16 ordered `points` | Drawing properties below |

Render nodes other than `repeat` accept `width`, `height`, `min_width`,
`min_height`, `max_width`, and `style`. Width is `"fill"` or an integer from 1 to 4096.
Height is `"auto"`, `"fill"`, or an integer from 1 to 4096. Minimum dimensions
are integers from 0 to 4096. Non-root nodes default to fill width and auto
height; the root fills the button's available content area.
Optional `max_width` is an integer from 1 to 4096, at least `min_width`, and
applies only to fill-width children outside overlays. It does not apply to
the root or fixed-width children.
Fill height is supported only for a direct child of a definite-height column.
It is not supported inside repeated items or within a scrollable content area.

For a fill-width, fill-height child of a column, `aspect_ratio` sets a numeric
width-to-height ratio from 0.01 to 100. The child fits inside its allocated
slot without changing the slot's height or the space given to siblings. The
column's `align` and `justify` position it within the slot. For example, an
overlay with `"height": "fill", "aspect_ratio": 1` fits a square; `width`
defaults to `"fill"`. Padding and borders are inside that fitted rectangle.
Minimum dimensions still apply, and a fit that cannot satisfy them is a layout
error. `max_width` limits the available width before fitting.

A repeat expands each collection item into its `item` render node without
adding a wrapper. The required `as` value names that item scope. Use
`[item:scope.field]` for the current item and name an ancestor scope explicitly
inside nested repeats. Nested sources use a collection field on the current
item, for example `[item:metric.events]`; that field must be declared as a
typed child collection by its source. Nested repeats are limited to three
levels. Repeats may be children of rows, columns, and overlays. A scroll
viewport must be a definite-height column; keep its header outside the viewport.
Each item needs a stable `id`, unique within its collection. Registered sources
use string IDs; external mappings may also declare integer IDs, which are
converted to decimal strings. Items render in source order. Missing or duplicate
IDs reject the complete source snapshot;
nested identity follows the ancestor IDs and the local item ID. Reordering or
changing unrelated item values keeps matching renderer objects where possible.

An external JSON collection can be used as a repeat source with an explicit
typed schema and a bounded window. `layout` is `objects` for an array of objects
or `parallel` for an object containing same-length arrays. Each field maps a
source `path` to `string`, `integer`, `number`, `boolean`, or `scalar`; `id`
must be a required string or integer. Integers must be JSON integer values
from -9223372036854775808 through 9223372036854775807, inclusive; numeric
strings, fractions and out-of-range values are rejected. Integer IDs become
canonical decimal strings without loss, for example `-42` or `0`. Map an
integer separately if it is also needed as a numeric item field.

`window` requires exactly one `offset` or `from` plus a `count` from 1 to 20.
For `from`, `order_by` names a required mapped string or integer field, and
`from` names a same-typed anchor path in the same response. The first ordering
value greater than or equal to the anchor starts the window. Without `order_by`,
the existing behavior compares string IDs. Integer-ID rolling windows must
specify `order_by`. For example:

```json
{
  "type": "repeat",
  "source": {
    "source": "weather",
    "path": "hourly",
    "layout": "parallel",
    "window": {"from": "current.time", "order_by": "time", "count": 6},
    "fields": {
      "id": {"path": "time", "type": "integer"},
      "time": {"path": "time", "type": "integer"},
      "temperature": {"path": "temperature_2m", "type": "number"},
      "rain": {"path": "precipitation_probability", "type": "number"}
    }
  },
  "as": "hour",
  "item": {"type": "label", "text": "[expr:datetime([item:hour.time],\"%H:%M\")|--:--]"}
}
```

The source must provide items in ascending ordering-field order for a
chronological rolling window. Selection scans in source order; it neither
sorts nor verifies that order. The selected items are consecutive, even if a
later ordering value is below the anchor. Strings use bytewise lexical
comparison, so use consistently formatted values. The anchor and ordering
values encountered during the search must have the declared type and range.
String anchors and ordering values cannot contain NUL characters. Selected
ordering values and IDs must also be valid. Missing or invalid values fail the
collection rather than being skipped.

For Unix-second instants, `datetime()` formats numeric values in the device
timezone when no timezone is supplied. Numeric values must be exactly
representable integers between -9007199254740991 and 9007199254740991 and
fit the platform `time_t` range. Offset-free local timestamp strings cannot
distinguish a repeated daylight-saving hour; use unambiguous instants for IDs
and ordering, and format them separately for display.

The explicit window selects at most `count` entries; it does not change the
20-item source limit or authorize implicit tail truncation. Mismatched parallel
array lengths, a missing non-optional field, null or wrongly typed values,
invalid or duplicate IDs, an unavailable source, a changed source generation,
or allocation failure makes the whole collection unavailable and reports a
source error. Field/ID checks apply to selected items; parallel arrays must
have matching lengths. Optional missing/null fields are omitted. Stale last-good
source data remains usable and its source status remains stale. Each mapping
uses one immutable response generation; refresh/reconfiguration cannot mix its
fields. External mapping is deferred during OTA. Source removal or URL change
clears the old cache, so the repeat returns to loading/error until the new
source is ready.

Labels and button text wrap by default. Set `overflow` to `"wrap"`, `"clip"`, or `"ellipsis"`
to choose the policy explicitly. A node may use `visible_if` with a binding
that resolves strictly to `"true"` or `"false"`. `visibility` is `"hidden"`
(the default, preserving its layout space) or `"collapsed"` (removed from
layout). Invalid condition values produce a binding error rather than being
treated as truthy.

The `style` object supports:

| Property       | Accepted values                                         | Allowed nodes       |
|----------------|---------------------------------------------------------|---------------------|
| `padding`      | Integer 0-32                                            | Render nodes         |
| `gap`          | Integer 0-32                                            | Rows and columns     |
| `align`        | `"start"`, `"center"`, or `"end"`                       | Rows and columns     |
| `justify`      | `"start"`, `"center"`, `"end"`, or `"space-between"`    | Rows and columns     |
| `background`   | `#RRGGBB`, `"transparent"`, or a scalar binding         | Render nodes         |
| `border_color` | `#RRGGBB` or a scalar binding                           | Render nodes         |
| `border_width` | Integer 0-8                                             | Render nodes         |
| `radius`       | Integer 0-64                                            | Render nodes         |
| `text_color`   | `#RRGGBB` or a scalar binding                           | Labels and containers |
| `scrollbar_color` | `#RRGGBB` or a scalar binding                        | Scroll viewport      |
| `scrollbar_width` | Integer 1-16 pixels                                   | Scroll viewport      |
| `scrollbar_opacity` | Integer 0-100 percent                               | Scroll viewport      |
| `text_align`   | `"left"`, `"center"`, or `"right"`                      | Labels and text-form buttons |
| `font`         | Uploaded font ID or `"@builtin"`                         | Labels, buttons, and containers |
| `font_size`    | Whole pixels from 1 to 65535, or a bounded relative size | Labels, buttons, and containers |
| `pressed_background` | `#RRGGBB`, `"transparent"`, or a scalar binding   | Buttons              |
| `pressed_text_color` | `#RRGGBB` or a scalar binding                    | Buttons              |

Buttons also accept `text_color`. Bindings are supported in
label and button `text`, button `value`, overlay child geometry, and the color
properties in `style`. Use the normal binding syntax,
including an optional fallback such as `[var:status|Ready]`. A repeat source
is either a registered collection binding such as `[health:metrics]` or
`[pad:pads]`, or an external JSON collection definition as described above;
expressions and scalar bindings are not collection sources. Registered-source
item fields must match the selected collection's declared fields. `empty_text`
is static text, not a binding. Bindable strings and `empty_text` are limited to
191 UTF-8 bytes each.

Font family and size inherit independently from the enclosing container.
Without either property, Template text uses the device-default family and
the Template's small text role, including device base-size scaling.
For example, set `"font": "my-font"` on a column and `"font_size": 21`
on one label to change its size without changing its family. Use
`"font": "@builtin"` to select Montserrat while inheriting the size.
An explicit size alone now inherits the family instead of forcing Montserrat;
add `"font": "@builtin"` to retain the previous appearance.

For a size that scales with the enclosing button's content area, set
`font_size` to an object with all four properties:

```json
{
  "relative_to": "height",
  "scale": 0.3,
  "min": 24,
  "max": 100
}
```

`relative_to` is `"width"` or `"height"` for the full Template content area.
For a label directly inside an overlay, it can also be `"overlay"`, which uses
the overlay's shorter inner dimension after padding and border. `scale` is
greater than zero and at most 4. `min` and `max` are whole pixels from 1 to
4096, with `min` no greater than `max`. The requested size is the chosen
dimension multiplied by `scale`, rounded to the nearest pixel, and clamped to
the bounds. Font size and family still inherit independently.

The size changes when the content area changes, not when a binding's text
changes. This keeps a timer stable while it counts, but does not guarantee text
fits: use suitable bounds and an `overflow` policy, or choose another variant
for very small areas. A TrueType font can use each requested size. Built-in
bitmap fallback uses the nearest available size, which can be outside the
requested bounds. Each distinct size can consume a font-cache entry; the
device-default font cache has a limit and uses bitmap fallback when full.

Montserrat and unavailable or failed TrueType requests use the nearest built-in
bitmap size (12, 14, 18, 24, 32, or 36), with ties rounded up and endpoints
clamped. TrueType fonts use the requested pixel size. Each distinct cached
family and size can consume additional memory. Font allocation can hang or
crash the device, especially with large sizes or many combinations. See
[Fonts and device typography](../media/fonts.md) for upload, caching, and
recovery guidance.

### Add interactive buttons

A Template `button` is an interactive control inside the enclosing pad button.
It displays either text or one passive child layout, and does not have its own
action lists. Configure the enclosing button's tap and hold action groups in
the Pad Editor, then select which group each Template button gesture runs:

```json
{
  "type": "button",
  "text": "Select [item:metric.title]",
  "value": "[item:metric.id]",
  "tap": "tap",
  "long_tap": "hold",
  "height": 44,
  "style": {
    "padding": 8,
    "background": "#245080",
    "text_color": "#FFFFFF",
    "pressed_background": "#183858",
    "pressed_text_color": "#FFFFFF",
    "radius": 6,
    "text_align": "center"
  }
}
```

Use this example as the `item` of a repeat named `metric`, whose source
provides `title` and `id`. For a standalone button, replace those bindings
with static strings or ordinary scalar bindings.

For a card with separately styled title and value labels, replace `text` with
exactly one `row` or `column` in `children`:

```json
{
  "type": "button",
  "height": 124,
  "tap": "hold",
  "long_tap": "hold",
  "value": "Current: [ext:weather;current.temperature_2m;%.1f] C",
  "style": {
    "padding": 12,
    "background": "#14263A",
    "pressed_background": "#245080",
    "radius": 16
  },
  "children": [
    {
      "type": "column",
      "style": {"gap": 6},
      "children": [
        {
          "type": "label",
          "text": "CURRENT CONDITIONS",
          "style": {"font_size": 12, "text_color": "#93A6BD"}
        },
        {
          "type": "label",
          "text": "[ext:weather;current.temperature_2m;%.1f C|-- C]",
          "style": {"font_size": 36}
        }
      ]
    }
  ]
}
```

This example uses the `weather` source configured above. Do not provide both
`text` and `children`. The child layout uses normal Template sizing and binding
rules; place its labels, boxes, rows, columns, overlays, and repeats as usual.
Nested buttons and scroll viewports are rejected anywhere inside the button.
Put `text_align` and `overflow` on individual child labels, not on the outer
layout-form button.

The entire card, including labels, decorations, and padding, is one input
target. Its descendants do not run separate actions. The outer background
provides pressed feedback. A child's explicit text color stays intact;
`pressed_text_color` affects descendants that inherit the button's text color.
Changes to descendant content, colors, visibility, layout, or collection data
cancel an unfinished press just as changes to the button itself do.

Both `tap` and `long_tap` accept `"tap"`, `"hold"`, or `"none"`. Their defaults
are `"tap"` and `"hold"`, respectively. These names select action lists, not
physical gestures: `"long_tap": "tap"` runs the tap action group on a long tap.
A long tap never also runs the short-tap route. A gesture on a Template button
never activates its enclosing button, including when its route is `"none"`.
On touch devices, a view containing any authored button nodes accepts actions
only through those buttons; tapping or holding its background does nothing.
Hidden buttons and buttons inside empty repeats still count. A view without
button nodes retains full-widget tap and hold actions. This rule follows the
selected responsive view, so a compact summary can keep full-widget actions
while a larger view uses individual buttons.

On devices with audio, accepted gestures reuse the device's configured button
sounds. A short tap uses the tap sound and a long tap uses the long-tap sound,
regardless of which action group it selects. Default feedback is suppressed
when the selected group contains an audio action, has no configured actions,
or the gesture is cancelled or routed to `"none"`. Empty or `"none"` feedback
patterns remain silent.

The optional `value` string supplies `[event:value]` to either action group.
It can be static, an ordinary binding, or a binding to the current or an
ancestor repeat item. Actions can ignore it. For example, a **Set Variable**
action can use `[event:value]` as its dynamic value. If the value is absent,
unavailable, or too long after resolution, actions requiring it fail normally;
no value is invented. Catalog saves do not check whether actions need a value.
An accepted asynchronous action sequence retains its captured value even if
the template changes or the pad closes.

Moving or scrolling cancels an unfinished press. Changes to the target's
content, value, visibility, layout, catalog, or repeat data also cancel it.
Lift and press again after a cancellation. Buttons provide local pressed
feedback; the optional pressed colors support the same scalar color bindings
as their normal counterparts. On firmware without touch, they render but do
not add physical-button navigation targets. The enclosing pad button's
existing controls remain available.

The device limits a catalog to 128 KiB (131,072 bytes), 16 templates, 64 authored nodes in each
view (the base view and every responsive variant are counted independently),
and 512 authored nodes across the whole catalog, including all variants.
Firmware with the older 256-node limit cannot load larger catalogs after a downgrade.
The portal keeps the editor readable but uploads compact JSON, so indentation
and formatting whitespace do not count toward the displayed upload size.
Whitespace inside string values is preserved. Direct API uploads count the
complete request body, including formatting whitespace. Firmware with the
older 32 KiB limit cannot load a catalog exceeding that limit after a downgrade.
Portal node counts are draft feedback only; firmware validation is authoritative.
A template can have at most 16 children per container, four non-nested repeats,
and authored depth 8. JSON parser
nesting is limited to 24. Each source collection contains at most 20 items,
with an aggregate limit of 256 items across nested collections. The renderer
also limits an expanded view to 512 nodes, 512 LVGL objects, and 256 KiB of
renderer node storage. Exceeding a runtime limit fails the whole render with a
**Template resource limit** diagnostic; it does not silently truncate the view.
Text-form buttons use two LVGL objects. Layout-form buttons use one surface
object plus the normal objects and nodes for their authored descendants.

Rows and columns reserve fixed sizes, gaps, and fill minima before sharing
remaining space. Add an integer `weight` from 1 to 255 to a fill-width child
of a row or a fill-height child of a column to change its share. The default
weight is 1, so existing siblings retain equal shares. Rounding leftovers go
to earlier children in order. Weight is not allowed on other children. When a
fill-width child reaches `max_width`, its unused share goes to other
fill-width children until they reach their limits.

### Make layouts responsive

These patterns use the Template button's content area, not the display size.
For three equal-width buttons, put fill-width children in a row:

```json
{
  "type": "row",
  "style": {"gap": 8},
  "children": [
    {"type": "button", "width": "fill", "text": "One", "value": "one"},
    {"type": "button", "width": "fill", "text": "Two", "value": "two"},
    {"type": "button", "width": "fill", "text": "Three", "value": "three"}
  ]
}
```

All three share the available width after gaps. Their `value` can be used as
`[event:value]` by the enclosing button's action group. Use `weight` when
some buttons should receive a larger share.

For cards that wrap as the area changes, combine `wrap`, fill, and minimum and
maximum widths:

```json
{
  "type": "row",
  "wrap": true,
  "style": {"gap": 8, "justify": "center"},
  "children": [
    {
      "type": "repeat",
      "source": "[pad:pads]",
      "as": "pad",
      "item": {
        "type": "button",
        "width": "fill",
        "min_width": 120,
        "max_width": 180,
        "height": 48,
        "text": "[item:pad.title]",
        "value": "[item:pad.id]"
      }
    }
  ]
}
```

Each row fits as many cards as their minimum widths and gaps permit, then
shares its remaining width up to each card's maximum. A short last row is
centered instead of stretching its cards. If the area is narrower than one
card's minimum, the layout does not fit. Place the row inside a definite-height
scrollable column if the cards can exceed the available height.

`align` positions children across the main axis: vertically in a row, or
horizontally in a column. `justify` positions unused space along the main
axis, after fill children have received their shares. Its default is `start`;
`center` and `end` move the group, while `space-between` distributes extra space
between children in addition to `gap`. Wrapped rows justify each line
independently. A single child with `space-between` stays at the start. In an
auto-height column there is no extra vertical space to distribute.

For a timer or other prominent value, combine a bounded relative font size
with a fill-height label in a definite-height column:

```json
{
  "type": "label",
  "height": "fill",
  "text": "[timer:1]",
  "overflow": "clip",
  "style": {
    "font_size": {"relative_to": "height", "scale": 0.3, "min": 24, "max": 100}
  }
}
```

Fill height remains unavailable inside repeated items or scrollable content.

### Position overlay children

An overlay places children over one another without changing the size of its
parent. Give the overlay a fixed or permitted fill height. Its direct children
can use `x` and `y`, which default to zero, in addition to the usual size and
style properties. Repeated overlay children can bind geometry, text, and style
to the current or an explicitly named ancestor item. Coordinates start at the
overlay's inner top-left corner, after its padding and border. Later children
draw above earlier children.
Children are clipped to that inner rectangle and never expand the overlay or
the surrounding scroll extent.

For direct overlay children, positions and dimensions can be pixel numbers,
numeric binding results, or percentage strings such as `"50%"` and
`"[var:progress]%"`. Percentages use the corresponding inner width or height.
Numeric JSON values are whole pixels; strings may have decimal fractions.
Pixel values must be between -4096 and 4096 for positions, or 0 and 4096 for
dimensions. Percentages must be between -1000% and 1000% for positions, or 0%
and 1000% for dimensions. Resolved pixel coordinates and dimensions must also
fit these pixel bounds. Values round to the nearest pixel, with halves away
from zero. A zero width or height hides that child.

For example, use a named color and a pad binding for a progress fill:

```json
{
  "type": "overlay",
  "height": 12,
  "style": { "background": "[color:track]" },
  "children": [
    {
      "type": "box",
      "x": 0,
      "y": 0,
      "width": "[expr:clamp([pad:progress],0,100);%.0f]%",
      "height": 12,
      "style": { "background": "[color:accent]" }
    }
  ]
}
```

Define `progress` as a numeric pad binding and create `track` and `accent`
in Named colors. Insert the overlay beneath a row or column root.

To mark the current time on a seven-day grid, place the grid row and a dot
box in an overlay inside the vertical scroll viewport. Align the overlay's
width to the seven day columns, excluding any separate time-label column.
For a grid starting at 09:00 with 48 pixels per hour, a dot can use:

```json
{
  "type": "box",
  "x": "[expr:([time:%u]-1)*100/7;%.2f]%",
  "y": "[expr:(([time:%H]*60+[time:%M])-540)*48/60;%.0f]",
  "width": 8,
  "height": 8,
  "style": { "background": "[color:accent]", "radius": 4 }
}
```

Place the dot after the grid so it draws on top. Outside the displayed time
range, clipping hides it. If a geometry binding is unavailable, invalid,
non-finite, or outside the bounds, the affected child and its subtree are
hidden until the value is valid again. A numeric binding fallback is accepted.
Invalid static geometry is rejected when saving.

An overlay may contain rows, columns, labels, buttons, boxes, and repeats, but not
another overlay or a scroll viewport. An overlay inside the existing vertical
viewport scrolls with the content. The existing limit of one
definite-height vertical viewport remains; horizontal and nested scrolling,
Flex/Grid, and intrinsic auto-width are not supported. An authored repeat
item counts once in the editor, not once per displayed item.
When content overflows, the viewport reserves space for a narrow scrollbar in
its inherited text color. Set `scrollbar_color`, `scrollbar_width`, or
`scrollbar_opacity` in the viewport's `style` to change it. The defaults are
the inherited text color, 3 pixels, and 70 percent opacity. Zero opacity hides
the scrollbar without reserving space. Content can reflow as the scrollbar
appears or disappears. If a fixed-width child cannot fit beside the scrollbar,
the device shows **Layout does not fit**; use a fill width or allow room for
the scrollbar. On firmware without touch, overflowing content also shows
**Layout does not fit**.

For example, set the style on the scrollable column:

```json
{
  "type": "column",
  "height": 120,
  "scroll": "vertical",
  "style": {
    "scrollbar_color": "#74DCCB",
    "scrollbar_width": 4,
    "scrollbar_opacity": 80
  },
  "children": [{"type": "label", "text": "Scrollable content"}]
}
```

### Draw lines, arcs, and shapes

Drawing nodes must be direct overlay children, including repeat items expanded
into an overlay. Each drawing uses the whole overlay's inner rectangle, with
the same clipping and child order as other overlay content. Drawing nodes do
not accept `x`, `y`, `width`, `height`, or `style`; put coordinates on their
points instead. They are decorations, not independent input targets.

Each point is a two-element `[x, y]` array. Numbers are pixels, and percentage
strings use the overlay's inner width for X and height for Y. Numeric strings
may include fractions. Coordinates can be scalar bindings. For example:

```json
{
  "type": "line",
  "points": [["50%", "50%"], ["50%", "12%"]],
  "color": "#64D6C1",
  "stroke": 4,
  "rounded": true,
  "pivot": ["50%", "50%"],
  "angle": "[expr:[time:%M]*6+[time:%S]/10]"
}
```

This line starts pointing upward; `angle` rotates it clockwise around `pivot`
in degrees. The pivot defaults to the overlay's center. Rotation happens in
pixel coordinates after percentage conversion. A line uses exactly two points.
A polyline connects its points in authored order. Use separate polylines for
disconnected runs; invalid or missing values are errors, not gap markers.
A polygon closes and fills its convex outline; concave and degenerate shapes
are unsupported. Do not repeat the first vertex at the end. Its color is a fill,
not a stroke.

Lines, polylines, and polygons accept `angle`, `pivot`, an integer `repeat`
from 1 to 60, and `step` in degrees. Each copy rotates by
`angle + copy_index * step`. This is bounded rotational repetition, not a
collection or a new item scope. For 60 dial marks:

```json
{
  "type": "line",
  "points": [["50%", "5%"], ["50%", "8%"]],
  "repeat": 60,
  "step": 6,
  "color": "#8194A8",
  "stroke": 1
}
```

An arc uses a two-coordinate `center`, a positive `radius`, `start`, and
`sweep`. A percentage radius uses the smaller inner dimension so it stays
circular. Start angles follow the Gauge convention: 0 points right, 90 down,
180 left, and 270 up. Sweep runs clockwise from 0 to 360 degrees; zero draws
nothing and 360 draws a complete circle.

```json
{
  "type": "arc",
  "center": ["50%", "50%"],
  "radius": "42%",
  "start": 135,
  "sweep": "[expr:clamp([var:temperature|68],0,100)*2.7]",
  "stroke": 12,
  "color": "#64D6C1"
}
```

Line, polyline, and arc `stroke` defaults to 1 pixel. It accepts a number from
1 to 64 pixels or a percentage from `"0.01%"` to `"64%"` of the overlay's
shorter inner dimension. A scalar binding may provide either form. The resulting
width is rounded to the nearest pixel and clamped to 1-64 pixels. Their optional
Boolean `rounded` defaults to false. `color` accepts a `#RRGGBB` color or scalar
binding. When omitted, a drawing inherits the enclosing text color, which
defaults to the button's foreground color and can be overridden by a container's
`text_color`. Angles, arc radius, and point
coordinates accept scalar bindings; angles are limited to -3600 through 3600
degrees, and sweep to 0-360. `repeat` and `rounded` are static values.
All drawing nodes support the usual `visible_if` and `visibility` properties.
Pixel coordinates are limited to -4096 through 4096; percentages to -1000%
through 1000%. Resolved and rotated coordinates must also fit the pixel limits.
The overlay clips drawing outside its visible rectangle.

A drawing has at most 16 points. The expanded widget has a 512-operation budget:
one per arc, one per line segment, and `point_count - 2` per filled polygon,
multiplied by rotational repetition. Drawings also count toward the existing
node, object, and storage limits. Keep dense charts as a bounded set of points
rather than expanding every segment into an LVGL object.
For history sampling, automatic range selection, smoothing, or Home Assistant
backfill, use the [Sparkline widget](sparkline.md); these drawing primitives
do not add a second history pipeline.

## Understand missing and error states

The button editor keeps an ID that is not in the current catalog and labels it
**Missing: `<id>`**. The device shows **Template not found** until that ID is
available again. A catalog that is loading or cannot be read is shown as
**Loading** or **Catalog unavailable**; it is not treated as an empty catalog.

Invalid binding context can show **Binding error**. Invalid or overflowing
layout geometry shows **Layout does not fit**. Unsupported drawing geometry,
such as a non-convex polygon, shows **Invalid drawing geometry**. Invalid
drawing bindings show **Binding error**. Collection nodes report loading, source
errors, or the configured empty text. On firmware without touch input, content
that overflows its viewport shows **Layout does not fit** because it cannot be
scrolled.

Saving a valid catalog does not check every pad that references it. A binding
or layout may be valid in one pad and invalid in another; correct that button's
pad bindings or template layout if its rendered state reports an error.

## Check renderer health

The authenticated `GET /api/health` response includes a `template_renderer`
snapshot after a Template widget has run. It reports the latest update and
layout durations in microseconds, current and peak expanded nodes/objects/items
and repeat depth, collection-state counts, error count and context, and current
and minimum free PSRAM/internal heap. Error context includes the template ID,
node path, binding and property path when applicable, and `item_path` for nested
item IDs. Serial logs report diagnostic transitions and a rate-limited renderer
summary; these timings exclude panel flush and full-frame time.

## Back up and restore separately

Use **Download Saved Catalog** to keep a separate copy of the catalog. Restore
it by opening **Pads > Widget Templates**, pasting the saved JSON, and selecting
**Save Catalog**. This replaces the catalog on the destination device and does
not reboot it.

Pad export/import preserves each button's `widget_template_id`, but does not
include the catalog. Restore the catalog separately before or after importing
the pad. Until the matching ID is present, the button keeps the missing ID and
shows the missing-template state. Uploaded font files and other media remain
separate backup items.

[Widget index](README.md) | [Back up and restore](../device/backup-and-restore.md)
