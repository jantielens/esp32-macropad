---
title: Install a recipe
description: Add a partial layout or replace complete pads with a recipe, and recover from interrupted installation.
---

A recipe installs a prepared setup and can also configure related features.
A partial recipe adds buttons to Main on one pad without changing existing
buttons, Overlay, or pad settings. A full recipe replaces one or more complete
pads, including both layers, grid sizes, appearance, actions, and bindings.
Recipes are working starting points, not full-device backups.

## Prepare the catalog

The device starts with an empty catalog. Open **Pads > Recipe Catalog** and
save a complete catalog, using the [repository samples](../../samples/recipe-catalog.json)
or your own [authored catalog](recipe-authoring.md).
Then open **Pads > Recipes**.

Recipes can install buttons, named bindings, fonts, and feature settings.
Inspect those changes and back up the target before installing an unfamiliar
catalog. Font URLs require browser access and trusted source files.

## Place a partial recipe

1. Select a recipe and check its requirements.
2. Fill in its parameters and choose the target saved pad.
3. Select an available position in the placement grid. The clicked position is
   always the top-left anchor of the full footprint.
4. Confirm any provisioning prompt and wait for all installation steps.
5. Use **Show Pad** to inspect the result, or **Navigate to Pad Editor** to edit it.
6. Follow any completion links to finish separate feature configuration.

Normal placement never overwrites existing buttons.
Adaptive recipes can choose a smaller forward-fitting footprint near an edge.
On an empty grid that is too small, the portal can offer the smallest supported
grid increase that fits.

When Main buttons block every placement, **Clear Main Buttons** confirms and
saves an empty Main button list. It retains Overlay buttons and other pad
settings and does not itself install the recipe. This is an immediate write,
not just an editor draft.

## Install complete pads

1. Select a full recipe and fill in its parameters.
2. Review the destinations, preselected as Pad 1 onward in recipe order.
   Choose a distinct destination for each declared pad. Existing names appear
   in the selectors to help identify pads you want to keep.
3. Select **Install Recipe** and review the replacement confirmation.
   All settings and both layers on those destination pads will be replaced.
4. Wait for shared setup and each pad save to complete.
5. Choose an **Installed pad**, then use **Show Pad** or
   **Navigate to Pad Editor**. Test navigation between the installed pads.

Full recipes use their declared grids without a placement step or automatic
resizing. Internal links follow your selected destination mapping. Other pads
are not replaced, but shared settings such as named colors can affect them.
Conflicting named colors are listed before installation; confirming replaces
those definitions wherever they are used.

## Review feature changes

For example, the Alarm Clock sample requires alarm/audio support and a free
5 x 5 area. It asks before replacing the alarm's ring/stop actions and disables
the alarm while preserving its schedule/durations/lateness.
After installation, open Alarm Schedule, choose time/days, enable, and save.
Fonts requested by the sample can need downloading; unavailable fonts affect
appearance and carry the [normal font risks](../media/fonts.md).
After successful installation, the portal offers its pending-reboot banner
if it uploaded a font or changed the default font or base text size.
Use **Reboot Now** when ready to activate typography changes; recipes never
reboot automatically. Reusing an installed font with unchanged typography
does not create a new reboot offer.

## Recover from failure

Installation stops on failure and does not roll back completed writes.
An OTA update or disconnect between steps can leave an incomplete setup.
Existing per-write storage protections still apply.

For a full recipe, fonts and shared settings install first, followed by pads in
declaration order. Read the failed step, fix the problem, and apply the recipe
again with the same destinations. This replaces those pads rather than adding
duplicate buttons; edits made to them after installation will also be replaced.

For a partial recipe, the pad saves before component changes. Inspect the target
pad and affected settings before retrying. Do not repeatedly install into an
already occupied area.
Use your [backup](../device/backup-and-restore.md) if you need to restore it.

[Pad tasks](README.md) | [User guides](../README.md)
