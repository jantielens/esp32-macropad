---
title: Browse device storage
description: Check storage capacity and browse, upload, download, or delete files with the shared file manager.
---

Device storage keeps saved pads, other configuration files, and uploaded media
available between restarts. Depending on the firmware, these files live in
internal flash or on an SD card. The Storage page lets you browse files and
check available space.

## Check capacity and mount status

Open **Device > Storage** when available. Check the active backend, whether
it mounted, total capacity, and used/free space. A card-backed primary
filesystem also reports its card type.
The header's [health overlay](diagnostics.md#check-device-health) provides a
storage summary too.

Optional image caches are not necessarily primary storage.
Use your [hardware reference](../hardware.md) for the exact requirement.
Changing backend does not migrate existing files.

## Browse and download

Select a folder, marked with a folder icon, to list its direct contents. Use
the breadcrumb or **Up** icon to return to a parent folder. Folders always
appear first. Choose **Name** or
**Modified** and an ascending or descending order; missing dates appear last.
The list shows the number loaded and the total file count in the current folder.
Use **Load more** for the next page, or **Refresh** to restart the current list
and update storage usage.

Use the **Open** icon to view supported media in your browser and the
**Download** icon to save a file. Hover over an action icon for its label.
Downloads can contain private configuration or captured images; keep backups
and shared diagnostic attachments appropriately protected.

## Upload or delete raw files

> [!WARNING]
> Storage is unmanaged. Changing configuration, media, or indexed record files
> here can break features, and a reboot may be needed. Prefer the owning feature's
> controls, which update its catalogs and indexes. Back up files first.

Select **Upload**, then choose one file. Wait for the operation dialog to finish,
including **Finalizing...** after the transfer reaches 100%. Existing names are
rejected rather than replaced. Empty files are allowed in Storage.
**Cancel** is best-effort: a file already published is not rolled back.
Check the refreshed list before retrying a cancelled or interrupted upload.
A busy response requires a later manual retry.

Use **New folder** to create a folder in the current location. Use **Delete**
on a file or folder and confirm the operation. Folder deletion removes all its
contents recursively and can stop after partially deleting them if an error
occurs. The storage root cannot be deleted. There is no rename, move, or format
operation.

## Manage files through their feature

Music, Images, Fonts, Sounds, Snapshots, and Storage share the same list and
transfer controls. Feature libraries restrict file types and upload locations;
only Storage creates folders. Font and sound uploads use an asset ID instead of
the original filename. Use the feature's controls to preserve its runtime updates.

* Use [Image Library](../media/images.md) for button background images.
* Use [Alert Sounds and Music Library](../media/audio.md) for MP3 files.
* Use [Voice Notes](../media/voice-notes.md#record-and-manage-voice-notes) for local
  recordings. They share the selected storage capacity and can also be opened
  through Storage.
* Use [Fonts](../media/fonts.md) for uploaded typefaces.
* Use [Camera > Snapshots](../media/camera.md#save-and-manage-snapshots)
  for the latest capture and dated camera roll.
* Use [Extensions](../media/extensions.md) for packages and slot state.

Deleting an asset can break pads or actions that still reference it.
The Storage browser is not a complete export/restore tool; plan
[backups](backup-and-restore.md) before deleting or changing firmware.

If storage fails to mount, fix the required card/backend before continuing.
Do not use factory reset as the first diagnostic step. Firmware without a
filesystem does not expose file-management features.

[Device tasks](README.md) | [User guides](../README.md)
