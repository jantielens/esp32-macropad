---
title: Audio, alerts, and Music
description: Configure audio feedback, manage sounds, and control Music playback.
---

Audio provides button feedback, alerts, and Music playback. These uses share
audio resources, so playback
priority matters when more than one feature requests sound.

To record and browse microphone input, see [Voice Notes](voice-notes.md).
Use **Audio > Microphone** to configure and test shared microphone input.

Audio controls appear only when supported by the installed firmware.
Speaker output, MP3 playback, microphone input, and music analysis are distinct
capabilities. Check the [hardware reference](../hardware.md) for connections.

## Configure and test the microphone

On microphone-capable firmware, open **Audio > Microphone**. Set **Input gain
(digital)** from -12 to +24 dB and optionally enable **Low-cut filter**. Select
**Save settings** to retain the changes across restarts without rebooting.
Gain applies when you release the slider; the filter applies when toggled.
**Applied, not saved** means the current input differs from your saved settings.
**Revert to saved** reapplies the saved settings. **Reset to factory values**
applies 0 dB and disables the filter without saving. Select **Save settings**
afterward to keep those factory values across restarts.

Leaving the section does not undo applied changes. Restarting the device
restores the saved settings. No settings are written to flash while dragging.

The settings apply to all microphone capture, including a recording already in
progress. Existing saved recordings do not change. Digital gain also amplifies
noise and cannot recover input that is already clipped. The low-cut filter
reduces rumble and handling noise below approximately 80 Hz but can reduce bass.

Turn on **Test microphone**, speak normally at the intended distance, then speak
loudly. The peak meter shows processed input on a logarithmic -60 to 0 dBFS
scale. Red means peaks within 1 dB of full scale; reduce gain if peaks turn red.
The peak number holds for two seconds. **Input reached full scale** signals a raw digital rail sample;
**Digital gain clipped** indicates processing saturated. Neither warning detects
every kind of distortion. When another feature owns the microphone, the test
shows its current input if recent samples are available; it does not interrupt
that feature. Turn off **Test microphone** or leave the section to stop testing.

Where **Hear microphone** is available, enable it during the same test in a
desktop Chrome browser to hear input without saving a recording. Use headphones
to avoid feedback. Uncheck it to continue with metering only, or
turn off **Test microphone** to stop both metering and listening. Leaving the section also
stops the test.
Only one browser can listen at a time. If another feature is using the
microphone, stop that feature before trying to listen.

The browser shows when listening is active; the device does not show a
listening indicator. Audio is not saved by this feature and travels unencrypted.
Use a trusted local network and enable portal authentication when needed.
Listening requires available PSRAM and reports an error if it cannot
allocate the stream buffers or capture task.
A lost connection ends capture when the device detects the disconnect, which
may take longer than closing the browser normally.

## Set volume and amplifier behavior

Open **Audio > Volume** and adjust the slider from 0-100%. The change applies
immediately; select **Save** to retain the current volume across reboots.
The device volume applies to feedback, alerts, and Music.
On a fresh device, volume starts at 50% unless the board defines another
default. Existing saved volume settings, including 0%, are preserved.
Volume actions and Home Assistant volume commands change the current volume without
saving it. Add a **Save volume** action to retain it across reboots. Each save
action stores only its own level.

When an amplifier section is shown, **Mute amplifier when idle** defaults on
to reduce hiss. Turning it off keeps playback enabled but can restore idle
hiss. **Amplifier wake delay** accepts 0-1000 ms, default 120 ms.
Lower delay reduces latency but can clip the beginning of a short sound.
Zero skips the wait.

The delay is editable only with idle muting enabled. Its saved value is retained
when disabled and can still apply after startup/update when the amplifier
actually needs to wake. Already-awake playback has no extra wake delay.
Save both settings; no reboot is required.

## Write a tone pattern

A tone pattern is a space-separated sequence of `frequency:duration` pairs.
Frequency is in Hz; duration is in milliseconds. A bare duration is silence:

```text
800:80
600:40 40 600:40
1000:100 200 1200:100
```

The last example plays 100 ms, pauses 200 ms, then plays 100 ms.
Use this language for feedback, Tone Alerts, and Alarm Loop Tone patterns.
Bindable tone fields can resolve a pattern from live data.

In **Audio > Button Feedback**, enter Tap Feedback and Long-Press Feedback
patterns, then **Save**. Empty disables that feedback.
Fresh devices use `500:40` for taps and `500:40 60 1000:40` for long presses.
Saved patterns, including disabled feedback, are preserved across restarts.
Feedback is limited to one second total, including gaps; longer patterns are
truncated. Explicit tone alerts do not use this feedback limit.

A button without actions for an interaction does not flash or beep for it.
A Sound alert action suppresses that interaction's default beep.
Swipe feedback uses the same suppression rule.

## Upload an alert sound

Open **Audio > Alert Sounds**, select **Upload**, and choose an MP3. Check or
edit its suggested asset ID (sound name), then select **Upload** in the dialog.
Names use letters, digits, hyphens, and underscores.
Each alert file is limited to 512 KiB and its MP3 header is validated on upload.
Names are case-sensitive and contain at most 31 characters, without `.mp3`.
Use the Play icon to test on the device, Download to save, and Delete to remove it.
Existing names are rejected; delete an old sound before uploading a replacement.
See the [shared file controls](../device/storage.md#browse-and-download) for
sorting, paging, transfer progress, and cancellation.

In a button, swipe, or boot action, choose **Sound alert > MP3 Alert** and
select the uploaded sound. Tone Alert uses the pattern syntax above.
Where offered, a volume override applies to that action.
Save the pad or action host separately from the file upload.

Use **Alarm > Loop Tone** or **Loop MP3** for a repeating alarm source.
Pair it with stop controls and review [alarm behavior](../device/alarms.md);
a one-shot sound alert is not a scheduled alarm.

## Manage a Music library

Open **Audio > Music Library** to manage MP3 tracks under `/media`.
The shared file list shows filenames, supports nested folders, and pages through
all eligible files. Uploads go into `/media` only; use Storage to create folders
or upload into a subfolder. Duplicate names are rejected.
Music plays the first 32 eligible MP3 files across all folders, sorted by full
path with uppercase letters before lowercase letters. Extra files stay on the
device and can be managed or downloaded, but do not play through Music. Adding
or removing files can change which 32 are selected.
ID3 title/artist metadata and duration estimates remain available to playback
bindings, rather than the file list.

The library view manages files; it does not provide playback, seek, reorder,
or track-selection controls. Upload/delete is blocked while Music is playing,
paused, or interrupted, or while an MP3 Alert is active.
Stop those sources first. Tone Alerts alone do not block library management.
The list refreshes after successful changes.
Upload success confirms stored bytes, not a full decode of the track.

Add **Music** actions to a pad for Play/Pause, Next track, Previous track,
and Stop. Save the pad and test it on the device.
Next/Previous change the selected track without forcing playback.
After an ordinary alert, Music restarts the selected track from the beginning
if its desired state is still Playing; it is not sample-accurate resume.
Home Assistant Assist and announcements pause Music instead, so restart it
manually.

## Understand sound priority

Scheduled alarm audio has priority over ordinary alerts, then Music.
Ordinary alerts cannot replace an alarm. On PCM audio devices, short
tap/confirmation feedback can overlay the active source. Single-pitch buzzer
devices discard feedback while an alert is active and clear any current
feedback when an alert starts.

**Stop alerts** leaves Music intent and scheduled ringing ownership unchanged.
**Stop all audio** also clears Music intent and feedback, but does not disable
future scheduled alarms. Use Alarm Cancel/Snooze to end a scheduled ringing
session. Firmware updates stop playback without automatic Music restart.

## Put playback state on a pad

Useful label bindings include:

```text
[music:title]
[music:artist]
[music:index] / [music:count]
[music:status]
[music:elapsed_s] / [music:total_s]
```

Status distinguishes playing, interrupted, paused, stopped, empty, unavailable,
and error. Track count/duration can be unavailable; use the Binding reference
before treating negative sentinel values as valid measurements.

On firmware with music analysis, `[music:analysis.rms]`,
`[music:analysis.peak]`, and `[music:analysis.band.0]` through band `7` report
0-100 pre-volume levels. Analysis is demand-driven by configured bindings.
It analyzes track audio, not microphone capture.

Keep MP3 originals in a [separate backup](../device/backup-and-restore.md).
Deleting a file can leave action references pointing to a missing sound.

[Media tasks](README.md) | [User guides](../README.md)
