---
title: Labels, icons, colors, and appearance
description: Style a button with inherited defaults, label syntax, patterned fills, conditional state, and dynamic colors.
---

Appearance settings control how pads and buttons look: their labels, icons,
colors, and spacing. Shared defaults provide a consistent starting point,
while pad and button settings let you customize individual parts of the layout.

## Choose the level to change

Set shared background and layout under **Pads > Pad defaults**, and shared
button surfaces, labels, icons, and shadows under **Pads > Button defaults**.
A button's explicit field overrides device defaults, which override firmware
defaults. Pad backgrounds have their own pad override and device default.
Use the reset link beside an overridden field to inherit again.

Label styles are selected as whole strings, not merged property by property.
Within that effective style, omitted font family and size independently inherit
device typography. Appearance changes apply to inheriting pads live; device
font/base-size changes require reboot. Manage files in [Fonts](../media/fonts.md).
Template pads fill buttons/bindings, not a second appearance cascade.

Select **Save changes** in the section you edited. Saving one section does not
change the others. Manage device typography under **Display > Fonts and typography**.
Changes that
affect icon sizing can regenerate images and save multiple pads. The progress
dialog shows the current pad and preparation, upload, and save stages; wait for
it to finish before editing or navigating. If regeneration fails after defaults
are saved, the dialog reports that partial result.

## Add labels and icons

Button **Content** provides Top, Center, and Bottom labels.
Mix text and [bindings](bindings.md); enter `\n` for a line break.
Use **fx** to search the device's Binding reference and insert a token.

Choose an icon in the button editor. **From** offers **All icons**, **Symbols**
(Material Symbols), **Emoji** (Noto), or **Image file**. Search and category
filters narrow the icon library; fetching new library artwork requires an
internet connection. Catalog results show artwork on the button's background
color. **Image file** accepts one static PNG, JPEG, or WebP from
the file chooser, a drop, or an image paste. Inputs can be up to 5 MiB and
8 million pixels.

Local images are normalized to PNG before they are retained on the device.
**Downscale to** limits the longest side: Compact (128 px), Standard (256 px,
the default), Large (512 px), or Maximum (720 px). Aspect ratio is preserved,
small images are never enlarged, and the normalized PNG must fit within 512 KiB.
The preview shows the actual dimensions and file size. You can change resolution
from the original file while the dialog stays open. After closing it, choose the
original image again to change resolution. Pad exports include the normalized
artwork, not the original file. This setting does not change the button's layout
or its **Icon Size %**.

After a pad is saved, its retained source can regenerate icons offline when you
resize or copy buttons. Material Symbols follow the button's text color by
default; Noto emoji and local images keep their original colors. Set **Material
icon color** to a color or binding to change a Material icon independently.
You can set a device-wide default under **Pads > Button defaults** or
override it on a button. Use `auto` to follow the button text color.
Generated icons center
their visible artwork without resizing it; the retained source is unchanged.
Save a pad to regenerate icons created before this behavior was added.
**Apply** updates the button draft; **Cancel** leaves it unchanged.
Remove icon clears the editor
draft, and **Save Pad** persists the change. Icon Size 0 is automatic; 1-250%
overrides it.
**Icon position** places the icon above, below, left, or right of the labels.
The default is left; buttons can inherit or override the device-wide position.

### Add an icon badge

Set **Badge padding (px)** in the button's **Content > Icon** controls.
The default is 0, which disables the badge. Set a positive value, such as 8 px,
to add padding on each side of the icon.
**Badge background** defaults to `auto`, a subtle blend of the Material icon
color and button background. For Noto emoji and local images, it uses the text
color instead. Choose a color or use **fx** for a color binding.
The existing foreground color and Icon Size controls still style the icon.

The layout reserves the whole circle and centers the icon inside it. The icon
shrinks to preserve the padding when space is limited; extremely small spaces
can constrain the padding too.
It follows every icon position and UI offset, does not intercept touch, and
disappears when the icon or button is hidden or removed.

Set shared padding and a background under **Pads > Button defaults**,
or override them on a button. Setting padding to 0 overrides a shared default.
Existing saved defaults and button overrides remain in effect.
Removing an icon leaves no circle; its badge settings remain available when
you choose another icon. **Save Pad** persists button changes.
The pad preview shows the icon without its badge.
On e-paper, use a contrasting background if a pale tint is not visible.

### Arrange button content

The top, center, and bottom labels form a group with the icon. For a button
with a widget, **Widget, labels and icon layout** places the widget above, below,
left, or right of that group; right is the default. Choose an **Overlaid**
position to place the group over the widget instead. The widget uses the full
button content area, and the group sizes itself to its content. Adjust the
position, colors, or existing offsets if the group obscures the widget.
Enable **Overlay backdrop** to fade content behind the labels and icon using
the button background color. It is off by default and can remain visible over
images or patterns. Rocker
and Numeric Rocker center the group by default; see
[Rocker layout](../widgets/rockers.md#arrange-labels-and-icon).
For other widgets and rockers placed beside the group, **Labels and icon size %** controls the group's share of
the width for a side-by-side layout or the height for a vertical layout. Use
0 for Auto, which measures the content and limits the group to half the
available space, or 10-90 for a fixed percentage. This setting does not affect
overlaid groups. Without a widget, the group uses the whole button.

By default, the configured labels form a compact, centered group. The layout
uses representative font metrics to keep them close without moving them as
values change. Actual characters and font styles can affect the visible
spacing or overlap.

Enable **Reserve space for empty labels** in the button's **Labels** controls
to keep all three positions when a label is empty and keep the center label
centered. Each slot reserves one font line; wrapped or multiline text can be
clipped. Without this option, missing labels use no space. A configured binding
that resolves to empty retains its
label space. Auto group width can still change with the text; use **Labels and
icon size %** for a fixed group width when a widget is beside the labels.
Label styles, including per-label colors and offsets, still apply. UI offset and style
offsets nudge the resulting content. Small buttons compress or clip content
instead of changing layouts. Enlarge the button or reduce content and font
sizes if necessary. The editor may warn about a likely fit problem, but its font
measurements are approximate and the grid is not a layout preview; check the device.

Auto sizing follows resolved label text, even when the current label is shown
with an ellipsis. If a widget region changes during a gesture, that gesture is
canceled until you release; held input on other widgets is unaffected.

Existing button configurations and layouts can change after updating; review
and adjust them as needed.

Material Symbols are distributed under the [Apache License 2.0](https://github.com/google/material-design-icons/blob/master/LICENSE).
Noto Emoji artwork is distributed under the [SIL Open Font License 1.1](https://github.com/googlefonts/noto-emoji/blob/main/LICENSE).

## Use label style syntax

Open **Aa** beside a label and enter `key:value;key:value`.
The field holds 127 characters; use a named binding for long color expressions.

| Property       | Supported input                                                               |
| -------------- | ----------------------------------------------------------------------------- |
| `font`         | Uploaded ID or `@builtin`; omit to inherit                                    |
| `font_size`    | Whole pixels, 1-65535; absolute, not proportional                             |
| `font_metrics` | `bounds` or multiplier 1-65535, including decimals; TTF vertical metrics only |
| `font_upscale` | 1.0-2.0; bitmap transformation, including TTF fallback                        |
| `align`        | `left`, `center`, `right`                                                     |
| `x`, `y`       | Pixel offsets, -999 to 999                                                    |
| `mode`         | `clip`, `scroll`, `dot`, `wrap`                                               |
| `color`        | `#RGB`, `#RRGGBB`, or a binding                                               |

```text
font_size:24;align:left;mode:dot
x:10;y:-4;align:right
color:[expr:[net:any]?"#22c55e":"#94a3b8"]
```

Per-label color wins over button text color. Without an override, labels are
centered with automatic size and clipped overflow. Large text does not
automatically fit; check wrapping and font [memory limitations](../media/fonts.md).

## Set geometry and colors

In **Appearance**, set background, text/icon, and border colors.
The shared picker accepts literal hex or a binding where supported and can
generate a [threshold expression](expressions.md#map-thresholds-to-colors).
Set a neutral fallback/default color for startup or unavailable data.
Selecting a palette or recently used color keeps the picker open. Choose
**Apply** to update the draft; closing the picker without applying discards its
selection. Still **Save Pad** to keep your changes.

Border width accepts 0-10 px, radius 0-50 px, and padding 0-50 px.
Content padding also sets the gap between the icon or its badge and the labels.
UI offset is `x;y` pixels, for example `20;-10`.
Button shadow can inherit/enable/disable; type and sizing are device-wide.
Grid spacing, edge insets, and burn-in movement are device-wide layout settings.
Do not use pad-local named bindings in a shared device background default.

## Reuse named colors

Named colors are device-wide references, not presets that copy a hex value.
Use them when several pads, buttons, or widgets should share the same color.

1. Open **Pads > Named colors** and select **Add color**.
2. Enter a name such as `media-bg` and choose a literal color.
3. Select **Save named colors**.
4. Open a supported color picker, select the name under **Named colors**, and
   choose **Apply**. Save the pad or defaults section you edited.

Changing the definition updates references on the next normal display binding
refresh, without a reboot. Other pads use the new color when shown. The current
portal session reloads definitions when you open the editor or defaults, and
updates swatches when you save the palette. Other browser tabs need a reload.

Names use 1-24 lowercase letters, digits, `_`, or `-`; up to 32 colors can be
saved. Names are fixed after saving. Definitions accept `#RRGGBB` literals only.
For raw configuration or a nested expression, reference a color with
`[color:media-bg]`. For example:

```text
[expr:[health:cpu] > 80 ? [color:warning] : [color:media-bg]]
```

Button and pad background colors support references, as do widget color fields
that already accept bindings, such as gauge arcs and sparkline lines. Literal-only
fields, including slider/toggle colors and rocker indicators, remain literal-only.
Short fields disable names whose references do not fit; waveform colors allow
names up to three characters. Existing field buffers are not enlarged.

Choose a literal or dynamic binding to replace a reference, or reset an override
to inherit again. Deleting a definition does not rewrite consumers: missing names
display bright magenta (`#FF00FF`), and the picker shows a warning. Pad import
keeps references without importing definitions; recreate the names on the target
device. Device configuration export includes the palette.

An AI assistant connected through MCP can read and replace the palette using
`get_component_config` and `set_component_config` with component `named-colors`.
Read the current palette before changing it: writes replace all definitions,
so keep any names that should remain available. The assistant can then use
`[color:media-bg]` in supported pad, button, and widget color fields.

Palette storage and parsing use PSRAM without an internal-memory fallback.
If PSRAM or persistent storage is unavailable, saving reports an error.

## Set a pad background image

A pad background sits behind all its buttons. Upload a JPEG or PNG in
**Display > Image Library**, then choose it under **Pad > Appearance >
Background Image** in the Pad Editor and select **Save Pad**.
Choose **None** and save to remove it.

The editor recommends the current screen resolution. Prepare artwork at that
size to reduce decode memory; other sizes are scaled proportionally and
center-cropped to fill the screen. There are no fit or positioning settings.
Opaque buttons hide the image; reduce
[button background opacity](editing.md#use-a-transparent-button-background)
where you want it visible.

The background color remains visible while loading or if loading fails.
Backgrounds are pad-local, do not follow the slideshow, and are not inherited
from template pads. Only one decoded pad background is retained; consecutive
pads selecting the same file reuse it. Different images reload on navigation.
Pad exports preserve the file reference, not the image itself. When moving a
pad to another device, copy its image to the same Image Library path.
See [local image uploads and limits](../media/images.md#upload-a-local-background).

## Add a pattern

Supported background/bar pickers offer None, Diagonal stripes, Reverse diagonal
stripes, Crosshatch, Dots, and Checkerboard with separate base/pattern colors.
Spacing is 2-64 logical px; stroke is 1-8 px, no greater than spacing.
Dots use stroke as diameter; Checkerboard uses spacing and ignores stroke.
Geometry is static while supported colors can be live-bound.

Images normally cover these fills, including letterbox bands; do not assume PNG
transparency reveals a pattern. Remote images with button background opacity
set to 0% leave letterbox bands undrawn, revealing the content underneath.
See [remote images](../media/images.md#fetch-a-snapshot-or-stream).
Gauge fills are unpatterned.
Track outlines and bar corner radius belong to their widget's Content controls.
Color badges are representative previews, not a live device simulation.

## Press feedback

On displays with animations enabled, ordinary buttons and buttons containing a
gauge, sparkline, bar chart, or camera preview respond visually when pressed if
they have a tap or long-press action. Feedback uses a short transition and a
contrasting tint chosen from the button's background. Your configured colors,
labels, images, and actions remain unchanged; no additional setting is required.

Rockers highlight the activated zone, list rows highlight while pressed, and
gamepad buttons highlight while held. Their feedback uses short fades without
changing when actions run. Toggles, joysticks, and mouse/scroll surfaces retain
their specialized feedback. Displays configured without animations do not gain
these transitions.

## Set button state

Button State accepts `enabled`, `disabled`, or `hidden`, including a binding:

```text
[expr:[ha:binary_sensor.printer_online;state]=="on"?"enabled":"hidden"]
```

Disabled buttons are visible but not interactive. Hidden buttons leave their
grid positions empty. Unresolved/error state defaults to enabled, so this is
not an authorization control or safety interlock.
Save and test both available and missing-data states.

[Pad tasks](README.md) | [User guides](../README.md)
