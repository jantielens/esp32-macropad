---
title: Author a recipe catalog
description: Craft partial or full-pad recipes, link their destinations, substitute parameters, and provision shared settings.
---

A recipe catalog is a collection of reusable pad setups that users can install
and adapt. Craft recipes manually as either a partial button layout or one or
more complete pads, with user inputs and optional setup of related features.

**Pads > Recipe Catalog** accepts one complete JSON document, up to 64 KiB.
Saving replaces the device catalog; preserve your source copy.
This is the recipe authoring language, not a full-device configuration format.
Partial recipes install `layout.buttons` into Main, leaving existing Overlay
buttons and pad settings unchanged. Full recipes replace the chosen pads,
including both layers and all pad settings. Both modes enforce the device's
combined Main and Overlay button limit.

## Start with a complete recipe

```json
{
  "schema": 1,
  "catalog_version": "my-catalog-1",
  "recipes": [{
    "id": "hello",
    "name": "Hello button",
    "description": "Show a configurable notification.",
    "requires": ["display"],
    "parameters": [{
      "id": "message",
      "label": "Message",
      "type": "string",
      "default": "Hello"
    }],
    "layout": {
      "buttons": [{
        "col_offset": 0,
        "row_offset": 0,
        "label_center": "Hello",
        "actions": [{
          "op": "dialog.notify",
          "args": {
            "message": "${message}",
            "duration_ms": 3000
          }
        }]
      }]
    },
    "post_install": {"message": "Tap the saved button to test it."}
  }]
}
```

Each recipe needs a unique lowercase letter/digit/hyphen ID beginning with a
letter or digit and nonempty name/description. Omitted `mode` means `partial`;
explicit `mode: "partial"` is also accepted. Partial recipes need a nonempty
`layout.buttons` array and cannot declare `pads`.
Buttons use the running device's supported button/action fields. Recipe
positions and overlap checks apply to Main; an Overlay button may share their
grid coordinates.
Use its live authoring metadata or adapt the
[complete samples](../../samples/recipe-catalog.json), not an unrelated
firmware's field catalog.

## Define complete pads

Use `mode: "full"` and a nonempty `pads` array instead of `layout`.
Each entry has a unique recipe-local `id` beginning with a lowercase letter,
then lowercase letters, digits, or underscores. Its `config` is a complete pad
configuration using the running firmware's fields, not a patch of the destination.
Declare a fixed `layout: "grid"`, integer `cols`/`rows`, and `buttons`.
Optional `overlay_buttons` may overlap Main, but buttons within a layer cannot
overlap or extend outside the declared grid.

This complete catalog installs two connected pads:

```json
{
  "schema": 1,
  "catalog_version": "linked-1",
  "recipes": [{
    "id": "linked",
    "name": "Linked pads",
    "description": "An overview and details pad.",
    "mode": "full",
    "pads": [{
      "id": "overview",
      "config": {
        "name": "Overview",
        "layout": "grid",
        "cols": 2,
        "rows": 2,
        "row_heights_px": [60, 0],
        "button_shadow": "disabled",
        "action_format_version": 1,
        "buttons": [{
          "col": 0, "row": 0, "col_span": 2,
          "label_center": "Details",
          "actions": [{
            "op": "screen.open",
            "args": {"target": "${pad_details}"}
          }]
        }]
      }
    }, {
      "id": "details",
      "config": {
        "name": "Details",
        "layout": "grid",
        "cols": 1,
        "rows": 1,
        "action_format_version": 1,
        "buttons": [{
          "col": 0, "row": 0,
          "label_center": "Overview",
          "actions": [{
            "op": "screen.open",
            "args": {"target": "${pad_overview}"}
          }]
        }]
      }
    }]
  }]
}
```

The user chooses a distinct destination slot for each entry.
`${pad_details}` expands to that entry's chosen screen ID, for example `pad_5`.
These references work in actions, bindings, and shared provisioning.
Unknown references reject installation. Use an ordinary parameter for external
destinations such as Home; literal screen IDs are not automatically relocated.

Full recipes preserve their declared grids and track sizes; there is no packing,
placement, or automatic resizing. Set names, backgrounds, shadows, bindings, and
pad actions directly in each `config`. Omitted settings reset to normal pad
defaults; they do not carry over from the destination. Fixed pixel track sizes
must fit the destination display, so inspect them before installing elsewhere.
Do not use `provision.pad` for full recipes.

## Add a catalog icon

Recipe buttons can declare a Material Symbol or Noto emoji without embedding
artwork or a device-specific source ID:

```json
{
  "col_offset": 0,
  "row_offset": 0,
  "icon": { "catalog_id": "material-symbols:timer", "kind": "mono" }
}
```

Use `kind: "mono"` for `material-symbols:` IDs and `kind: "color"` for `noto:`
IDs. The recipe installer fetches new artwork in the browser and retains it on
the device when the pad is saved. New catalog icons require an internet
connection during installation.

## Choose partial layout syntax

A fixed layout uses nonnegative whole-number col_offset/row_offset per button,
with optional positive col_span/row_span. Buttons cannot overlap and the
footprint must fit within 10 x 10 and the destination device's actual limits.

An adaptive layout instead sets layout.flow to `row` or `column`.
Every button specifies shape `square`, `wide`, `tall`, `very_wide`, or `very_tall`,
and size `S`, `M`, or `L`; omit fixed positions/spans.
Packing follows declaration order from the selected anchor and considers
rendered button aspect ratio. A square is not necessarily equal row/column spans.
Adaptive recipes need an existing pad to know its grid.

## Substitute parameters

Each parameter needs a unique lowercase ID starting with a letter, then letters,
digits, or underscores; a label; type `string` or `number`; and a default.
An optional description supplies guidance.
`${id}` alone preserves the parameter's type. Embedded `${id}` becomes text.
Unknown references fail installation.
`${target_pad}` is reserved and expands to the chosen screen ID in partial
recipes. Full recipes instead reserve parameter IDs starting with `pad_` for
their destination references; `target_pad` has no value in full recipes.

## Declare prerequisites and fonts

Optional requires entries are `display`, `mqtt`, `audio`, `alarm`,
`sound_player`, and `ttf_fonts`. Unsupported recipes cannot install.
Optional `device_classes` is a nonempty array of allowed device-class slugs,
such as `["SCALE"]`. It matches the running device's `device_class_slug`
exactly, including case, not its board name. Omit it for recipes usable across
device classes.
Optional fonts is an array of objects with name and url: IDs use 1-31 lowercase
letters/digits/underscores/hyphens; URLs must be HTTPS without embedded credentials.
IDs must be unique. Trust and licensing still matter; downloading is not a
font sandbox. Existing matching font IDs can be reused.

## Provision settings deliberately

For partial recipes, optional provision.pad.bindings maps names to binding strings.
Names begin with a lowercase letter and contain lowercase letters, digits, or
underscores. An existing different value for the same name rejects installation.
Pad provisioning supports only named bindings.

Optional provision.components maps component IDs to config patches.
Objects merge recursively; arrays replace, not append.
For example, replacing an alarm hook list removes the old list.
Use the running feature's current contract and state, not a speculative JSON
shape. Explain changes in a nonempty confirmation string before destructive
provisioning. The samples show timer/alarm component use.

Use `provision.components["named-colors"]` to declare literal named colors:

```json
{"provision":{"components":{"named-colors":{"example-accent":"#F4B860"}}}}
```

Unrelated device colors remain. Identical colors are reused; conflicting
definitions are listed in a confirmation prompt. Confirming replaces those
definitions everywhere they are used, including unrelated pads. The merged
palette must fit the normal limit of 32 colors. There is no automatic renaming.

Optional post_install requires a nonempty message and can include links with
nonempty label and an internal fragment ID, such as `alarm-schedule`.
It appears only on successful completion; it is not a rollback hook.

## Verify installation

Save the catalog, install into disposable destinations, test parameter expansion,
and inspect every affected setting. Partial recipes save the pad before writing
components. Full recipes install fonts and shared components first, then save
pads in declaration order. Both stop on failure without rollback.
Re-run checks for layout, prerequisites, font loading, bindings, and navigation
on each destination device.
See [installation and failure handling](recipes.md).

[Pad tasks](README.md) | [User guides](../README.md)
