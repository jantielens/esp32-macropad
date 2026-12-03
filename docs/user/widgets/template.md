---
title: Template widget
description: Reuse saved layouts and live values in a button with the Template widget.
ms.date: 2026-12-02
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
3. Check the JSON syntax and authored-node counts shown below the editor.
   These are draft feedback, not device validation. The device validates the
   complete catalog when you save it.
4. In **Pads > Pad Editor**, select a button and choose **Template** under
   **Content**.
5. Choose a catalog entry by its display name and ID. A button stores
   `widget_type: "template"` and `widget_template_id: "<id>"`.
6. Configure the button's ordinary tap and hold actions under **Actions**.
   The Template widget does not take over button input.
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
  "schema": 1,
  "templates": [
    {
      "id": "health_overview",
      "name": "Device health",
      "view": {
        "type": "column",
        "children": [
          {"type": "label", "text": "Device health"}
        ]
      }
    }
  ]
}
```

The `schema` value must be the integer `1`. Each template has exactly `id`,
`name`, and `view`. IDs are case-sensitive, unique, and 1-32 ASCII letters,
digits, underscores, or hyphens. Names are nonempty UTF-8 strings of at most
64 bytes. Unknown properties, unsupported node types, invalid types, malformed
bindings, and trailing non-whitespace input are rejected.

The root `view` must be a `row` or `column`. Supported nodes are:

| Node     | Required properties                         | Optional properties                 |
|----------|---------------------------------------------|-------------------------------------|
| `row`    | Nonempty `children`                          | Boolean `wrap`, defaults to `false` |
| `column` | Nonempty `children`                          | `scroll: "vertical"`                |
| `label`  | String `text`                                | None                                |
| `box`    | Fixed `height`                               | Zero only as an overlay child       |
| `repeat` | Exact collection `source` token and `item`   | Static `empty_text`                 |
| `overlay` | Definite `height` and nonempty `children`   | Positioned children                 |

Render nodes other than `repeat` accept `width`, `height`, `min_width`,
`min_height`, and `style`. Width is `"fill"` or an integer from 1 to 4096.
Height is `"auto"`, `"fill"`, or an integer from 1 to 4096. Minimum dimensions
are integers from 0 to 4096. Non-root nodes default to fill width and auto
height; the root fills the button's available content area.
Fill height is supported only for a direct child of a definite-height column.
It is not supported inside repeated items or within a scrollable content area.

A repeat is inserted directly into its parent column without adding a wrapper.
Its `item` is one non-repeat render node, and repeats cannot contain another
repeat or a scroll viewport. A scroll viewport must be a definite-height column;
keep its header outside the viewport.

The `style` object supports:

| Property       | Accepted values                                         | Allowed nodes       |
|----------------|---------------------------------------------------------|---------------------|
| `padding`      | Integer 0-32                                            | Render nodes         |
| `gap`          | Integer 0-32                                            | Rows and columns     |
| `align`        | `"start"`, `"center"`, or `"end"`                       | Rows and columns     |
| `background`   | `#RRGGBB`, `"transparent"`, or a scalar binding         | Render nodes         |
| `border_color` | `#RRGGBB` or a scalar binding                           | Render nodes         |
| `border_width` | Integer 0-8                                             | Render nodes         |
| `radius`       | Integer 0-64                                            | Render nodes         |
| `text_color`   | `#RRGGBB` or a scalar binding                           | Labels and containers |
| `text_align`   | `"left"`, `"center"`, or `"right"`                      | Labels               |
| `font_size`    | 12, 14, 18, 24, 32, or 36                               | Labels and containers |

Bindings are supported in label `text`, overlay child geometry, and
`style.background`, `style.border_color`, and `style.text_color`. Use the normal binding syntax,
including an optional fallback such as `[var:status|Ready]`. A repeat source
must be a registered collection binding such as `[health:metrics]` or
`[pad:pads]`; it cannot be an expression or a scalar binding. Its item fields
must match the selected collection's declared fields. `empty_text` is static
text, not a binding. Bindable strings and `empty_text` are limited to 191
UTF-8 bytes each.

The device limits a catalog to 32 KiB, 16 templates, 64 authored nodes per
template and 256 across the catalog. A template can have at most 16 children
per container, 4 non-nested repeats, and depth 8. JSON parser nesting is limited
to 24. A repeat displays the source's supported items, up to 20 items. These
are input and complexity limits, not memory quotas.

Rows and columns reserve fixed sizes, gaps, and fill minima before sharing
remaining space. Add an integer `weight` from 1 to 255 to a fill-width child
of a row or a fill-height child of a column to change its share. The default
weight is 1, so existing siblings retain equal shares. Rounding leftovers go
to earlier children in order. Weight is not allowed on other children.

### Position overlay children

An overlay places children over one another without changing the size of its
parent. Give the overlay a fixed or permitted fill height. Its direct children
can use `x` and `y`, which default to zero, in addition to the usual size and
style properties. Coordinates start at the overlay's inner top-left corner,
after its padding and border. Later children draw above earlier children.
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

An overlay may contain rows, columns, labels, and boxes, but not another
overlay, a repeat, or a scroll viewport. An overlay inside the existing
vertical viewport scrolls with the content. The existing limit of one
definite-height vertical viewport remains; horizontal and nested scrolling,
Flex/Grid, and intrinsic auto-width are not supported. An authored repeat
item counts once in the editor, not once per displayed item.

## Understand missing and error states

The button editor keeps an ID that is not in the current catalog and labels it
**Missing: `<id>`**. The device shows **Template not found** until that ID is
available again. A catalog that is loading or cannot be read is shown as
**Loading** or **Catalog unavailable**; it is not treated as an empty catalog.

Invalid binding context can show **Binding error**. Invalid or overflowing
geometry shows **Layout does not fit**. Collection nodes report loading, source
errors, or the configured empty text. On firmware without touch input, content
that overflows its viewport shows **Layout does not fit** because it cannot be
scrolled.

Saving a valid catalog does not check every pad that references it. A binding
or layout may be valid in one pad and invalid in another; correct that button's
pad bindings or template layout if its rendered state reports an error.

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
