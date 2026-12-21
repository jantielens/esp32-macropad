---
title: Set up Home Assistant
description: Pair through ESPHome, display live Home Assistant state, configure service actions, and send BTHome events.
---

Home Assistant integration works in both directions: HA can monitor or control
the device, while the device can display HA state and call HA services. The
ESPHome Native API, direct HA access, and BTHome Bluetooth serve different
purposes and can be configured independently.

## Choose a connection path

On firmware that shows **ESPHome integration**, HA's built-in ESPHome
integration can read live entity values on the device. Pad actions can call HA
services, and [`[ha:...]` bindings](#live-values-over-esphome) read HA states
through the same connection. Supported boards can also expose device controls
and diagnostics. Pairing
uses an encryption key and does not require an HA URL or access token.

Sparkline history and the HA entity picker use HA URL/token settings. On
boards without the ESPHome connection, live bindings and service actions use
them too. These direct-access features are separate from ESPHome pairing.

BTHome broadcasts button events over Bluetooth. It needs HA's Bluetooth and
BTHome integrations, but no HA URL/token or BLE keyboard pairing.

## Pair through ESPHome

1. Connect the device to Wi-Fi and open **Home Assistant > Connections**
   in the device portal. For battery-powered devices, keep this page open
   while adding the device in another Home Assistant tab.
2. Select **Copy** beside the encryption key. The device creates and saves
   its key automatically on first boot. **Reveal** displays the saved key.
   No initial key save or restart is needed. Keep the key private.
3. In HA, go to **Settings > Devices & services** and add the discovered
   ESPHome device. If it isn't listed, add **ESPHome** using the device's IP
   address and port `6053`. Enter the same encryption key.
4. Open the paired device and check **Wi-Fi signal** under Diagnostics. The
   firmware reports the signal strength recorded when Wi-Fi last connected.
   It sends this cached reading when HA subscribes and checks for changes
   once a minute; the reading is refreshed when Wi-Fi reconnects.

The connection status updates automatically, including while the Connections
tab is in the background. Browser suspension or lost connectivity can still
allow a battery-powered device's setup timeout to expire; re-enter setup to retry.
If HA cannot connect, confirm the device is on Wi-Fi, HA can reach port `6053`,
and both are using the same key. Use a trusted local network and don't expose
the port to the internet.

Anyone with portal access can retrieve the key. Enable a portal password on
shared networks. To replace the key, choose **Generate new key**, confirm,
then **Save new key** and restart. Update the device's ESPHome integration in
HA with the replacement key; the old key will no longer connect.

The Overview shows the ESPHome connection separately from **Home Assistant
API** settings. API **Configured** means the URL and token are saved, not that
access has been verified. ESPHome can work without those settings. URL/token
access alone does not provide native live values, button actions, or device
entities on native-enabled builds.

To let pad buttons run HA actions, open the device's ESPHome entry in HA,
select **Configure**, and turn on **Allow the device to perform Home Assistant
actions**. HA ignores action calls from the device until this is enabled.

### ESPHome entities

Every ESPHome-capable board reports **Wi-Fi signal** (Diagnostics), the
signal strength in dBm. The standard JC4880P433 and Darkroom Timer firmwares
add these entities. The JC4880P433 SD variant exposes Wi-Fi diagnostics but
omits screen and speaker controls.

| Entity | Type | Behavior |
|---|---|---|
| **Screen** | Switch | Turns the display on or puts it to sleep, like the screen saver. |
| **Active screen** | Select | Shows a pad (`pad_0` to `pad_15`) or a system screen and wakes the display. |
| **Speaker** | Media player | Plays MP3 media from HA. See [Play media on the speaker](#play-media-on-the-speaker). |
| **Restart** | Button (Diagnostics) | Restarts the device. |
| **Internal heap free** | Sensor (Diagnostics) | Free internal RAM in bytes. Disabled by default; enable it in HA when troubleshooting. |

Camera firmware, currently the standard JC4880P433, also adds these entities:

| Entity | Type | Behavior |
|---|---|---|
| **Camera presence** | Binary sensor | Motion-derived presence, using the device's hold time. Unknown while motion sensing is off. See [motion detection](../media/camera.md#detect-motion). |
| **Save snapshot** | Button | Saves `latest.jpg` and a camera-roll copy. Failures appear only in device logs. |

HA shows the state the device reports. Touch, the screen saver, and other
controls update **Screen** and **Active screen** too. While the device shows
a screen outside the list, such as Wi-Fi setup, **Active screen** is unknown.
Diagnostic sensors are checked once a minute.

Boards with battery measurements report **Battery voltage** and/or **Battery**
diagnostic sensors when those readings are supported.
E-Paper Frame firmware reports **E-paper refresh result** during an online
wake. Offline outcomes are not replayed, and Frame values can be stale while
the device sleeps. See [Frame status](../specialized/epaper-frame/status.md)
for refresh-result meanings.

### Play media on the speaker

The **Speaker** media player is available on the standard JC4880P433, its Darkroom
Timer variant, and boards with satellite mode. It needs no microphone or
voice assistant. Use `media_player.play_media` for a supported local file or
live radio source, or use `tts.speak` with the speaker as the media player.
Home Assistant must convert the source to MP3 through its ESPHome FFmpeg
proxy.

Play, replace, stop, and set volume are supported. Pause, seek, queue, and
mute controls are not available. The volume control changes the device master
volume immediately; it does not save that value as the default. Playback does
not show title or artist metadata, wake the screen, or switch pads.

The speaker appears in Home Assistant's Media browser. The browser
shows Home Assistant audio sources, not a media library stored on the device.

The latest ordinary play request between Home Assistant media and local Music
stops the other. Neither resumes automatically. Alarms, Assist, satellite
announcements, and local alerts take priority over ordinary Home Assistant
media. A media-player announcement, such as `tts.speak`, pauses local Music and
interrupts an active Assist conversation and ordinary playback or alerts, but
not an alarm or a satellite announcement.
The announcement waits for an interrupted Assist session to release its
microphone; if that does not happen, playback fails. Stop all audio also cancels
pending and active Home Assistant media. Wake-word detection pauses while Home
Assistant media plays and resumes when playback ends; you can still start
Assist by touch to interrupt it.

The device downloads the plain `http://` URL that Home Assistant sends over
the encrypted connection; no HA URL or token is needed. HTTPS, embedded
credentials, unsafe paths, redirects, and non-MP3 responses are not supported.

## Send a BTHome button event

On BLE-capable firmware, choose **Connectivity > Send BTHome event** in a
button's action dropdown. This sends a logical remote-control event; it does
not call an HA service directly.

Open the portal's **Connectivity > Bluetooth** section. **Bluetooth Transmit
Power** is shared by BTHome button events, Bluetooth keyboard/mouse/gamepad
HID, and sensor duty-cycle telemetry. It defaults to **+9 dBm**; choose -12
to +9 dBm in 3 dBm steps. Higher power can improve reception but uses more
energy. Choose **Save Transmit Power**, then reboot to apply it. Saving alone
does not change the running radio. Hosted Bluetooth backends leave power
under co-processor control and disable this selector.

In **BTHome Button Event Publishing**, burst duration defaults to **350 ms**
and accepts 100-1000 ms.
Under **Advanced**, advertising interval defaults to **100 ms** and accepts
20-300 ms. Duration must be at least three intervals. Longer bursts add
reception opportunities but delay queued events; neither duration nor interval
guarantees a packet count or delivery.

Choose **Save Event Settings** to apply timing to the next event burst without
reboot. A burst already running retains its original timing. These timing
controls do not change sensor duty-cycle telemetry or HID. Each section saves
only its own controls.

1. Select **Button number** from **Button 1** through **Button 10**.
   Numbers are device-wide, not pad/grid positions. Reusing the same number
   and event on another pad deliberately triggers the same HA automation.
2. Select **Event**: **Press**, **Double press**, or **Long press**.
   The configured event is sent immediately when the action runs. Selecting
   Long press does not require physically holding the button; put the action
   in the pad button's Long-press list if you want that gesture.
3. Choose **Save Pad**. No reboot is required for action changes.
4. Ensure HA has a working Bluetooth adapter or Bluetooth proxy in range.
   Activate the action, then add the discovered **BTHome** device under
   **Settings > Devices & services**.
5. Activate each logical button number you intend to use so HA discovers its
   events. Create an automation with that device as the trigger, selecting the
   matching button number and event. HA can list additional standard events;
   this firmware sends only the three offered above.
6. For example, match **Button 4 / Long press**, choose a harmless action such
   as activating a scene, save the automation, and activate the pad action again.

The ten button numbers and three event types give 30 combinations. Button
numbering stays stable regardless of which pad is active. The action works
with keyboard transport Off, USB, or BLE. BLE keyboard advertising pauses
briefly for each event burst; an established HID connection stays connected.

Events use short, unencrypted, repeated advertisements with packet IDs for
duplicate filtering. They are best-effort: a queued or advertised event is not
confirmation that HA received or executed it. Nearby devices can observe or
spoof broadcasts, so do not use them for security-sensitive operations.
Four events can wait behind the active burst. A full queue rejects the newest
action, logs a warning, and stops its remaining action list. OTA cancels
pending event work; rejected or cancelled events are not retried.

## Use BTHome with Offline boot

On supported interactive BLE firmware, configure pad or
[physical-button actions](../device/triggers.md#physical-buttons) to send the
events above. Set up the matching HA automations, then select **Offline** under
**Device > Operating Mode**, save, and reboot. The device starts local controls
without a Wi-Fi connection attempt or automatic AP and can broadcast BTHome
events without direct HA URL/token settings.

HA still needs a Bluetooth adapter or proxy within range; the receiver's own
network requirements are separate. Input feedback or event queue acceptance
does not confirm that HA received or executed an automation. BTHome supplies
remote-control events, not acknowledgement or the actual state of the target.

Configure a **Set access point** action with **Access point** enabled before
switching modes if you want direct portal access for maintenance. Wi-Fi and AP
commands leave BTHome publishing
available and do not change the saved boot mode. See
[network access](../device/network-and-access.md#enable-network-access-from-an-action)
for password, login, and recovery behavior.

## Use ESPHome entities

After pairing, open the device in **Settings > Devices & services > ESPHome**.
Available entities depend on firmware capabilities. Use their actual names and
entity IDs in dashboards and automations; do not assume every board exposes the
same set. See [Home Assistant controls](home-assistant-control.md) for the
supported device controls and their behavior.

## Configure direct HA access

Open **Home Assistant > Connections > Home Assistant API**, or
**Connectivity > Home Assistant** on firmware without ESPHome support.
Enter the base URL including scheme/port, such as `http://192.168.1.50:8123`,
and a long-lived access token created in the HA user profile's Security area.
On ESPHome-enabled firmware, the **Open Home Assistant: Security** link opens
that page in a new tab using the URL you entered. Under **Long-lived access
tokens**, choose **Create token**, then copy and paste the token into the portal.
Select **Save API settings** (**Save** on firmware without ESPHome support).
The settings apply without reboot.
Blank token input preserves the saved token; it cannot be retrieved by export.
An empty URL disables direct HA access.

> [!WARNING]
> Use a trusted network and a suitably restricted HA account. HTTP exposes the
> bearer credential and entity data on the network in plaintext. Live bindings
> support HTTP/plain WebSocket only; HTTPS is rejected, never downgraded.
> REST actions and history retain their existing HTTPS behavior (server
> certificates are not verified). Do not expose this path as an internet endpoint.

## Home Assistant Voice Assistant

The **Home Assistant Voice Assistant** widget sends a spoken request to your
Home Assistant Assist pipeline and shows the transcript and reply. It does not
support satellite timers or room context. Boards with
wake word support can start it hands-free; see [Wake word](#wake-word).

The widget requires firmware with a touch display, PSRAM, microphone input,
and HA Live support. Check your board's firmware support in the
[hardware index](../hardware.md). Sound output is optional.
Firmware without speech playback shows the transcript and text reply without
requesting a spoken response. Tone-capable output can still play listening
and thinking cues.

> [!WARNING]
> Use this widget only on a trusted local network. The HA token,
> microphone audio, and conversation text travel in plaintext.
> The widget accepts local HTTP only and never downgrades HTTPS.

1. Set up an Assist pipeline with speech-to-text and a conversation agent
   in Home Assistant. Test that the pipeline can answer a spoken request.
2. [Configure direct HA access](#configure-direct-ha-access) with the local
   HTTP URL and token, then select **Save**.
3. In **Pads > Pad Editor**, choose **Home Assistant Voice Assistant** in a
   button's **Content**. Listening cues, thinking cues, and spoken replies
   each default to 100% of master volume. Select **Save Pad**.
4. Tap the widget and wait for **Listening** before speaking. Pause at the
   end of your request so Home Assistant can detect that you have finished.

Tap the widget again while a session is active to cancel. Cancel does not undo
an action that Home Assistant already performed. You can leave the originating
pad without ending the conversation. The widget keeps the result for 20 seconds.
Assist widgets share one conversation, with context for up to five minutes
after the last successful turn.

To use a specific assistant, enter its **Pipeline ID** in the widget settings.
Enter the ID, not the assistant's name. Leave it empty to use Home Assistant's
preferred pipeline. Home Assistant's
[Assist pipeline WebSocket API](https://contributors.home-assistant.io/core/internals/assist-pipelines/)
can list pipeline names and IDs using `assist_pipeline/pipeline/list`.

Widgets show the shared conversation only when their Pipeline ID matches the ID
that started it. An empty ID matches another empty ID, even if an explicit ID
selects the same preferred pipeline. Switching IDs clears conversation context.
Changing Home Assistant's preferred pipeline while the ID remains empty does
not clear context. Tapping any Assist widget during a conversation cancels it,
even if that widget is idle because its Pipeline ID does not match.

### Use satellite mode

Firmware that supports satellite mode can join Home Assistant as an Assist
satellite through the ESPHome integration instead of running Assist with your
token. Home Assistant then lists the device with its own satellite entity, and
you choose the assistant on that device's page in Home Assistant. The widget,
actions, bindings, wake word, cues, and volumes work the same way. Satellite
mode is a prototype; check your board's firmware support in the
[hardware index](../hardware.md).

> [!WARNING]
> The ESPHome connection is encrypted with your key, but the device downloads
> spoken replies, announcements, chimes, and media over plain local HTTP from
> the configured HA URL. Audio and conversation text can be observed on that
> network. Use satellite mode only on a trusted local network.

1. Set the Home Assistant URL in [direct HA access](#configure-direct-ha-access).
   Satellite mode uses only the URL, to download audio; it does not need the
   token. Downloads must come from that local HTTP address and port.
2. Open **Home Assistant > Connections** and copy the saved encryption key.
   The device creates it automatically; **Reveal** displays it again.
3. Open **Home Assistant > Voice Assistant**, set **Connection method** to
   **ESPHome satellite**, select **Save**, and restart when prompted.
   The method, replacement keys, and the **Allow Home
   Assistant to start conversations** option apply only after a restart; the
   status line shows the active transport until then.
4. In Home Assistant, add the discovered ESPHome device, or add the ESPHome
   integration manually with the device's IP address and port `6053`. Enter
   the same key when asked for the encryption key.
5. On the new device's page in Home Assistant, select the assistant to use.
   The device ignores **Pipeline ID** in satellite mode, so every Assist widget
   shows the conversation.

Select a TTS provider that returns MP3. The status line under **Connection method** reports
whether Home Assistant is connected. If a request fails because Home Assistant
is not connected, check the ESPHome integration and the key. To return to the
token-based connection, select **Direct Assist**, save, and restart.
Satellite mode does not support satellite timers or room context.

### Announce or start a conversation from Home Assistant

Use the satellite entity with Home Assistant's **Announce** or **Start
conversation** action. Announcements play the optional pre-announcement chime
and then the MP3 announcement at master volume, including master mute. A
start-conversation prompt plays before the microphone opens for one utterance.
The usual Assist silence detection and timeouts apply.

**Allow Home Assistant to start conversations** defaults to enabled. To prevent
Home Assistant from opening the microphone this way, turn it off under
**Home Assistant > Voice Assistant**, save, and restart. Announcements remain
available. The device does not wake the screen or switch pads for either
action. An Assist widget already on the current pad can display announcement
text.

Announcements interrupt Assist, Music, and ordinary alerts, but not active
alarms. Local Music stays paused, and Home Assistant media stops; neither
resumes automatically. A newer announcement replaces the previous one when
received, although Home Assistant normally rejects concurrent satellite actions
and its protocol does not identify individual completion responses. Avoid
overlapping actions; an unsuccessful completion is not necessarily surfaced by
Home Assistant. Stop another microphone recording before retrying a
start-conversation request. Announcements without a follow-up do not need the
microphone.

Both audio URLs must be relative paths or HTTP URLs on the configured HA host
and port. HTTPS, other origins, embedded credentials, and non-MP3 audio are
not supported. Check the HA URL, TTS provider, satellite connection, and master
volume if an announcement fails or is silent.

### Customize an Assist control

The Home Assistant Voice Assistant widget is the ready-made tap-to-talk control.
For a custom layout, use the Assist bindings in button labels or other
binding-enabled fields. Add them with the [binding editor](../pads/bindings.md), then use the
[button action editor](../pads/editing.md) to place Home Assistant Voice
Assistant actions on separate buttons:

* `[assist:phase]` returns `idle`, `connecting`, `listening`, `thinking`,
  `answering`, `reply`, or `error`.
* `[assist:active]` returns `true` while Assist is connecting, listening,
  thinking, or answering. `[assist:speaking]` returns `true` while a spoken
  reply is playing. These values are the text `true` or `false`.
* `[assist:transcript]` shows the recognized request,
  `[assist:reply]` shows the response, and `[assist:message]` shows a busy or
  error message. Use a Text reader for full long replies. Text values are empty
  when unavailable and remain available for the widget's 20-second result period.
* `[assist:source]` returns `conversation` or `announcement`. It is unavailable
  when idle, so a binding fallback applies. The source remains with a result
  until the result expires or is cleared.

Use the **Home Assistant Voice Assistant** actions on separate buttons to
create controls for **Start conversation**, **Cancel conversation**, or
**Start or cancel conversation**. The toggle operation matches the widget's
tap behavior. Starting while a conversation is active does not restart it.
Cancelling abandons the current turn but cannot undo an action Home Assistant
already performed. Each start/toggle action has independent **Listening cue
volume (%)**, **Thinking cue volume (%)**, and **Replies volume (%)** settings,
all defaulting to `100` and accepting whole numbers from `0` to `500`.
These are percentages of master volume, not absolute output volumes.
`100` matches master; higher values can make an item louder, with final output
capped at 100%. For example, master at 70% and replies at 140% gives 98% output.
`0` disables the item; master mute applies to all three, including during playback.
Start and toggle actions also accept an optional **Pipeline ID**, with the same
empty default as the widget. This applies to actions started by the wake word
as well. If no visible widget has the matching ID, use the Assist bindings to
show the conversation.

The stock widget has Pipeline, Volume, Appearance, and Labels groups.
The Volume group has the same three volume settings.
Replies volume is disabled when the firmware cannot play speech; text replies
remain available.

Volumes belong to whatever starts the conversation: the widget uses its own
Volume settings, and a start or toggle action uses the volumes set on that
action. A matching widget on screen displays a conversation started elsewhere
without changing its volumes. To get the same sound levels from
every starting point, set the same values on the widget and on each action.

Under Appearance, **Text size (px)** accepts `0` to `512` and defaults to
`0`, which inherits the button's font. Bitmap fonts use the nearest available
size; uploaded TTF fonts use the requested size. **Icon size (%)** defaults to
`0` for automatic sizing; `10` to `100` scales the icon disc against the
button's shorter side. The widget keeps the icon readable and caps its size
to leave room for the status and conversation.

**Header layout** offers two choices. **Centered stack** (the default) centers
the icon above a centered, single-line status. **Left-aligned row** puts the
icon and status beside each other at the left, leaving more height for replies.
Both keep the icon fixed as the status changes, with the conversation anchored
below the header.

The Labels group customizes idle (`Ask Home Assistant`), connecting (`Connecting...`), listening
(`Listening...`), thinking (`Thinking...`), answering (`Answering...`),
reply (`Reply`), and error (`Couldn't help`) text. Leave a field empty to use
its default. Each label accepts up to 64 UTF-8 bytes.

Your recognized request appears in a left-aligned outlined chat bubble.
Home Assistant's answer appears in a right-aligned filled bubble. Request
bubbles have a minimum width of 50% of the available space, and answer bubbles
have a minimum width of 65%.
Longer messages can expand to 90%. Answers reserve two text lines when space
allows. These minimum sizes remain when short text arrives, avoiding a sudden
shrink from the placeholder. Bubbles leave padding around the text; smaller
buttons reduce the padding and reserved answer height to preserve conversation
space.

The conversation starts at a fixed position below the header, so adding an
answer does not move the request up or down. While listening, only the header
indicates activity; no placeholder bubble appears. After speech ends, the
request bubble shows centered `...` while waiting for the transcript. Once the
request is recognized, the answer bubble shows centered `...` until the answer
starts appearing.

Long answers receive space before the request, which uses at most two lines
and shortens to one when needed. Text that still does not fit ends in an
ellipsis; very small buttons or large text may leave room only for the answer.
Use a larger button, a smaller **Text size (px)**, or a Text reader with
`[assist:reply]` for longer responses. On animated displays, the answer is
revealed during speech without resizing the bubble. E-paper shows the full
available text immediately, with black-and-white bubbles and no animation.
On color displays, the widget uses the button's foreground and background colors.
Busy messages and errors appear outside the conversation bubbles.

Treat transcript and reply text as private. If you use either binding in an
outgoing action, that action may send the conversation text to another service.

Assist needs exclusive use of the microphone. Stop any recording or live
microphone stream before retrying if it is busy. If Music is playing, Assist
pauses it and does not resume it automatically. On tone-only devices, the
widget still shows the reply and can play the listening and thinking cues.
If the microphone audio buffer fills, the request stops rather than sending
incomplete speech. Check the Wi-Fi and Home Assistant connection, then retry.
For spoken replies, select a TTS provider that returns MP3, set
**Replies volume (%)** above `0`, and use a device with MP3 playback. Playback
starts while the reply downloads from the configured HA origin. Unavailable
speech leaves the text reply intact. If the request fails, check the URL,
token, and the pipeline's speech-to-text configuration, then start a new
session.

The visual design follows the
[Tessera Voice Assist plugin](https://github.com/MaxGramser/tessera-plugins/tree/83952baaee92dc5d828d866fb8577b7f3e93c653/plugins/voice_assist)
by Max Gramser (MIT), using this project's own rendering and audio.


### Wake word

Firmware with wake word support can listen locally for "Okay Computer" or
"Okay Nabu" using microWakeWord models, and run up to three actions when it
hears the selected phrase. "Okay Computer" is the default for new settings;
the experimental model may miss phrases or activate unexpectedly.
Existing saved selections remain unchanged. Add a Home Assistant Assist
**start** action to start a voice request hands-free.

1. Open **Wake word** in the portal's Actions group.
2. Turn on **Listen for the wake word**.
3. Choose a phrase under **Wake word**.
4. Add an Assist start action under **Actions on Wake Word Detected** and save.

The conversation uses the cue and reply volumes set on that action, not the
widget's. Match them if you want hands-free and tap-started conversations to
sound the same.

Detection runs on the device; no audio leaves it until Assist starts. While
listening, the device holds the microphone, so voice notes and live microphone
streaming are unavailable until you turn wake word off. Detection pauses during
Assist, Home Assistant media playback, and firmware updates. Only the bundled
models are supported.

To turn wake word on or off from a button, use the **Wake word** action with
**Enable**, **Disable**, or **Toggle**. By default the change lasts until the
next restart; turn on **Save as default** to also save it as the portal setting.
Saving the Wake word page in the portal also sets the live state. Disabling
releases the microphone and unloads the model. Enabling it again reloads the
model before listening resumes.

Show the state with the `[wakeword:key]` binding. Keys: `state` (disabled,
listening, paused, microphone busy, or error), `enabled` (true or false),
`detections`, `last_detection` (seconds), and `load` (detector CPU percent):

```text
[wakeword:state]
```

## Display live entity state

On ESPHome-enabled firmware, **Home Assistant > Overview** shows the ESPHome
connection state separately from API configuration. A connected integration
does not guarantee that a particular entity exists or is readable.

Use entity IDs directly in Pad Editor bindings, or use the HA binding builder
described below. To create a complete value button or a toggle button for a light
or switch at an empty position, use the
[Button Builder](../pads/editing.md#create-a-button-from-a-source) with the
Home Assistant provider.
To display a temperature with a fallback while unavailable:

```text
[ha:sensor.living_room_temperature;;%.1f C|---]
```

The syntax is `[ha:entity_id;path;format]`. An empty path or `.` reads the state.
Explicit `state` and dotted paths read from the entity's state document:

```text
[ha:light.living_room;state;|---]
[ha:light.living_room;attributes.brightness;%.0f|---]
```

Formatting and pipe fallbacks follow the standard binding rules. HA states
`unknown` and `unavailable` are treated as unavailable, so the fallback is shown
instead of an ordinary value. Removed entities and missing/disconnected data
are also unavailable. A connected entity's value does not expire merely
because it has not changed.

Live access requires PSRAM and supports at most 64 referenced entities, a
2048-byte serialized snapshot per entity (including its terminating NUL), and
full reassembled messages up to 15 KiB. Large
attribute sets can exceed these bounds even with few entities. Inspect the
card's error before assuming a blank value is valid; verify the entity ID,
token permissions, and local HTTP URL. The connection pauses during competing
OTA activity and reconnects after transient network failures.
Authentication rejection and terminal protocol/frame/JSON errors stop automatic
retries until you reapply the HA configuration. Correct the reported problem
before saving again; testing another binding does not reset these errors.

References in all saved pads count toward the limit, including named bindings
and nested expression bindings, not just the pad currently on screen. Testing
an unsaved HA binding adds its entity on the existing live connection without
reconnecting saved-pad subscriptions or clearing their values. Preview
references expire after 60 seconds unless referenced again; expiry unsubscribes
only entities no longer owned by saved pads. An authenticated connection may
remain open with no referenced entities. Resources are allocated only when HA
is configured and an entity is referenced.

ESPHome bindings read current entity state, not Recorder history. For
historical data, use Sparkline backfill below.

### Live values over ESPHome

On firmware with the ESPHome connection, HA forwards live binding values over
that connection, and no URL or token is needed. The device subscribes to each
referenced value when a pad first shows it. Only these paths are supported:

* An empty path, `.`, or `state` reads the entity state.
* `attributes.<name>` reads one top-level attribute.

HA sends values as text. Boolean attributes read `on` or `off`. Lists, nested
paths, and values longer than 255 characters are not supported. An unsupported
path shows a binding error instead of the fallback. The Live Entity State card
counts up to 64 subscribed states or attributes. A value unused for a minute
can be replaced when that limit is reached. Values are unavailable until HA
connects and after it disconnects. Formatting, fallbacks, and the treatment of
`unknown` and `unavailable` states follow the rules above. The limits, errors,
and preview expiry described above apply only to the URL and token connection.

## Build an HA binding

The portal's [shared binding workflow](../pads/bindings.md#build-a-token-from-a-source)
includes a **Home Assistant** source in the Binding editor.
Browsing HA lookup results does not subscribe to additional live entities.
Selecting a value or listed attribute shows the already-fetched **Lookup sample**.
Formatting changes update that sample locally; it is not continuously refreshed.
Use the refresh icon (**Test on device**) to read live data or test a custom path.
Typing and applying do not request a device test.

Open **Binding tools > Edit binding...**. Empty fields open in source selection;
for an existing binding, choose **Change source**. Choose **Home Assistant**
to look up an entity.
The source picker explains missing setup; unsupported integrations are hidden.
An **idle** live-binding status is normal when no entities are subscribed.
Lookup works independently; saved pads and temporary previews subscribe
automatically when they reference HA entities.

1. Open the Binding editor for the field you want to fill, then select
   **Home Assistant** in source selection.
2. Type at least three characters of an entity ID or
   friendly name and select a match. Search shows up to 20 matches; keep typing
   to narrow the list. Alternatively, enter an exact ID and press Enter.
3. State is selected by default. **Attribute or path** opens automatically; click a value
   in the compact list, which shows available attributes and sample values.
   Expand **Custom path** to enter a dotted path in **Value / attribute path**.
   New numeric values default to one decimal place and their known unit.
   Thermostat temperature attributes use HA's temperature unit; unrelated
   numeric attributes do not inherit it. Defaults follow value changes until
   you edit the formatting. Choose **Display as** to change
   formatting and unit text, or expand **When unavailable** for fallback text.
   Widget data bindings and other raw-value widget fields, such as gauge limits,
   automatically omit formatting and units.
   For display text, choose **Number** with 0 to 6 decimal places, or **Text**.
   Edit **Unit (optional)**;
   spacing is automatic. Expand **When unavailable** to set fallback text.
4. Check **Field value** and **Lookup sample**. Use the refresh icon
   (**Test on device**) when you want a live test result.
   The test can start a temporary live subscription; test again after the
   source becomes available if needed. Choose **Apply**, then save your changes
   using the editor's normal Save control.

The field's Binding tools menu also opens **Binding Reference**.
Use **Change source** to select a different source. Selecting an entity fetches its
details automatically; a failed lookup offers Retry. Manual binding entry and
the `ha` syntax reference remain available without a successful lookup.

Entity search uses HA's template API and requires an administrator user's
token. A non-admin token can still load readable entities by exact ID, generate
bindings, and supply normal live HA values. Search permission failures explain
this distinction; invalid credentials and connection failures are reported
separately. Manual binding generation remains available even when lookup fails.

The unit is suggested for the entity's state and cleared when selecting an
attribute. Units are display text, not conversion: adding `kW` does not divide a
value in watts. Percent suffixes are escaped automatically. Samples reflect the
fetched snapshot, not continuous live updates, and may be truncated. Attribute
suggestions include up to 32 scalar dotted paths, not array indices.
Large entity responses can exceed the lookup limit; enter the ID and path
manually in that case. Successful lookup does not waive the live snapshot limits
above.

## Add a service action

In a supported action host, choose **Call Home Assistant service**.
Enter a domain-qualified Entity ID, a bare Service name, and optional
Service Data containing a JSON object:

| Goal           | Entity ID           | Service      | Service Data            |
| -------------- | ------------------- | ------------ | ----------------------- |
| Toggle light   | `light.kitchen`     | `toggle`     | Empty                   |
| Set brightness | `light.kitchen`     | `turn_on`    | `{"brightness_pct":75}` |
| Run scene      | `scene.movie_night` | `turn_on`    | Empty                   |
| Open cover     | `cover.garage`      | `open_cover` | Empty                   |

The domain comes from the entity prefix. Service names use lowercase letters,
digits, and underscores, not `light.turn_on`.
Entity ID, service name, and Service Data accept the action editor's supported
value templates. Use the ESPHome connection for live values and service calls.
Save the host/pad, test a harmless call, and inspect the HA result/log.

On boards with the ESPHome connection, the device sends the call through it
and needs no HA URL or token. HA must be connected and allow device actions
(see [Pair through ESPHome](#pair-through-esphome)); otherwise the action
fails. Service Data values must be strings, numbers, or booleans; nested
objects, arrays, and `null` are rejected when saved. A successful button means
the call reached HA, not that the service ran. Check the HA log for service
errors. Other boards call HA's REST API with the HA URL and token.

Requests can be queued; a displayed button response is not a remote completion
receipt. MCP can track eligible calls with
[execution-result lookup](ai-assistants.md#verify-effects).
Confirmation/continuation paths have different tracking limits.
For history access, follow [Sparkline backfill](../widgets/sparkline.md#backfill-from-home-assistant).

[Integration tasks](README.md) | [User guides](../README.md)
