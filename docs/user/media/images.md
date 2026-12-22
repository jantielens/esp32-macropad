---
title: Button images and remote feeds
description: Upload JPEG/PNG backgrounds, follow the shared slideshow, and configure snapshot or MJPEG sources.
---

Images provide button backgrounds, shared slideshows, and views of remote
snapshots or streams. A local image is stored on the device, while a remote
source must be fetched over the network.

Local image storage, remote fetching, and the attached
[camera](camera.md) are separate firmware capabilities.
Use the controls available on your device.

For one static image behind the entire pad, use
[pad background images](../pads/appearance.md#set-a-pad-background-image).

## Upload a local background

1. Open **Display > Image Library**.
2. At the Image Library root, choose one JPEG or PNG and select **Upload**.
   Each file can be at most 4 MiB;
   PNGs are additionally limited to 2 million source pixels.
3. Wait for the operation dialog to finish, including **Finalizing...**, and
   check the refreshed file list. An existing filename is rejected, not replaced.
4. In **Pads > Pad Editor**, select a button and open **Content > Background
   image > Local Image**.
5. Choose the uploaded image, set **Image fit**, then **Save Pad**.

Fill scales proportionally to fill the button and crops any excess. Choose
center (the default), top, bottom, left, or right to keep that part visible.
Top/bottom matter when the image is too tall; left/right matter when it is
too wide. Letterbox preserves the whole image with bars matching the button's
background color. Neither mode stretches the image. The shared **Image fit**
control also applies to remote backgrounds.
Prepare images near the intended display size to reduce decoding/memory load.

> [!NOTE]
> If an existing button used Letterbox, reselect **Image fit > Letterbox** and
> choose **Save Pad**. The old setting is not migrated.

Delete unused files through Image Library. A pad referencing a deleted image
does not receive a replacement automatically.
Use the same [sorting, paging, download, and cancellation controls](../device/storage.md#browse-and-download)
as Storage. Image Library lists supported files beyond the slideshow's
128-image limit per folder. The slideshow uses the first 128 filenames in
case-sensitive order. Additional images stay on the device and can still be
selected individually, but do not appear in the slideshow. Adding or removing
images can change which filenames fall within the first 128.
You can browse one album-folder level, but uploads are available only at the
Image Library root. Use Storage to create folders or place files inside albums;
those raw changes do not reload the library automatically.

## Follow a slideshow

In Image Library, set the **Slideshow** interval to 0-3600 seconds and select
its **Save** control. Changes apply without reboot. Zero disables automatic
advancement; Image Next and Image Previous actions still work.

Set a button's **Local Image Binding** to:

```text
[image:current]
```

All buttons using that binding follow one shared cursor, each with its own
layout. A fixed image selection does not advance. Use Image Next/Previous
actions for manual controls and save the pad.
To inspect local image failures, place `[image:error]` in a label; it starts
as `ok` and reports the most recent upload/display failure since boot.

## Fetch a snapshot or stream

Open the button's **Background image > Camera Feed or Remote Image**.
Choose one intended source rather than leaving competing source settings.

* Enter an HTTP/HTTPS URL returning JPEG, PNG, or a multipart MJPEG stream.
  A browser dashboard URL or raw RTSP URL is not an image source.
* For a fixed URL, supply **Auth User** and **Auth Password** for Basic Authentication if needed.
  A blank password preserves one already saved; exports do not recover it.
* For a periodically fetched snapshot, set **Refresh Interval (ms)**, such as
  `5000` for five seconds.
* For continuous MJPEG, set the interval to `0`. The endpoint must serve
  `multipart/x-mixed-replace`. For a static image, zero means fetch once.
* Set **Image fit** to a Fill position or Letterbox and **Save Pad**.

For remote images, Letterbox leaves the bars transparent when the button's
[background opacity](../pads/editing.md#use-a-transparent-button-background)
is 0%. On an overlay button, the underlying buttons
remain visible through those bars. The image itself remains opaque; PNG
transparency is not preserved.

The device, not just your browser, must be able to reach and authenticate to
the URL. An RTSP camera can need an external image/MJPEG relay.
Start with a small snapshot and a moderate interval before enabling streams.
Multiple large sources increase network, decoding, and memory load; there is
no universal frame-rate guarantee.

At startup, remote image downloads pause while the initial
[Home Assistant history backfill](../widgets/sparkline.md#backfill-from-home-assistant)
batch runs. Downloads resume when the batch completes or must defer, so history
retry backoff does not keep images paused. An existing image remains visible;
the first image can appear after the initial backfill.

### Follow a changing URL

The **Image or Stream URL** also accepts [binding templates](../pads/bindings.md),
including a complete URL from `[pad:image_url]` or a mixed template such as:

```text
https://images.example/covers/[ha:sensor.player_cover_id].jpg
```

Leave **Auth User** and **Auth Password** empty for binding-based URLs.
Saving a binding-based URL drops any previously saved image password. Credentials
embedded in a resolved URL are not accepted either.

After **Save Pad**, the device reevaluates the source through its normal binding
updates. A changed URL loads even when the refresh interval is zero. An unchanged
URL follows the configured interval; zero means one snapshot attempt per source.
A failed attempt with zero interval is not automatically retried. Use a positive
interval when transient failures should recover without another URL change.

The previous image stays visible while a replacement loads and if fetching or
decoding fails. An empty or unavailable binding clears it. Unresolved, invalid,
or oversized results are not downloaded; the resolved URL must fit within 255
bytes, and individual values remain subject to the binding engine's limits.

Downloads run one at a time. Rapid changes retain only the latest requested
source; obsolete results cannot replace it. A slow request can still delay other
images until it reaches a cancellation checkpoint or times out. Avoid continuously
changing values such as timestamps in the URL: pending work is coalesced, but
there is no additional debounce or rate limit.

> [!WARNING]
> Keep private feeds on a trusted network. The remote-fetch HTTPS path does not
> validate server certificates; do not treat it as verified server identity.
> Do not embed secrets in a shared URL or exported pad.

## Check a missing image

Check the selected firmware capability, source format, URL reachability,
credentials, local file existence, and free [storage](../device/storage.md).
Try a smaller image or slower refresh. Verify the saved pad rather than only
the draft. [Diagnostics](../device/diagnostics.md) can help distinguish a
fetch/decode failure from a physical display problem.

The attached-camera **Camera Preview** widget has its own scale control.
See [camera](camera.md) for that workflow.

[Media tasks](README.md) | [User guides](../README.md)
