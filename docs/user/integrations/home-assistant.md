---
title: Set up Home Assistant
description: Pair through ESPHome with Home Assistant, display live state, and configure service and event actions.
---

Home Assistant integration works in both directions: HA can monitor or control
the device, while the device can display HA state and send actions and events.
Every Wi-Fi firmware with Home Assistant support connects through HA's built-in
ESPHome integration. BTHome Bluetooth is separate and can be configured
independently.

## Choose a connection path

HA's built-in ESPHome integration reads the device's entities. Pad actions call
HA services, and [`[ha:...]` bindings](#live-values-over-esphome) read HA states
through the same connection. Display boards also expose device controls and
diagnostics. Home Assistant 2026.9 or later can create and send the device's
encryption key during pairing. ESPHome pairing does not require an HA URL or
access token.

A few optional features also use [HA URL and token settings](#configure-the-ha-url-and-token):
sparkline history and the HA entity picker use both, and voice replies use the
URL only. Live values and service actions never use them.

BTHome broadcasts button events over Bluetooth. It needs HA's Bluetooth and
BTHome integrations, but no HA URL/token or BLE keyboard pairing.

## Pair through ESPHome

Overview shows your progress through **Sign in**, **Add device**, and
**Connected**. Completed steps have checkmarks. Reconnection happens
automatically within the Add device step.

1. Connect the device to Wi-Fi and open **Home Assistant > Overview**
   in the device portal.
2. Enter your **Home Assistant URL** and select **Sign in to Home Assistant**.
   Sign in on a trusted network. You return to Overview, where access is saved
   automatically. Keep the page open; if saving fails, select **Try again**
   without signing in again.
3. Select **Open Home Assistant**, which opens **Devices & services** in a new
   tab. Add the discovered device using the name shown in the portal.
   Home Assistant 2026.9 or later sets up encryption automatically.
4. The device restarts after pairing. Keep the portal open while it reconnects.
   Overview shows **This device is connected to Home Assistant.** once access is saved and
   the ESPHome connection is established. This does not test device-side API
   access. Firmware without API-dependent features does not create an
   unnecessary long-lived token.
5. The completion screen includes a tip for button actions. To let buttons
   control Home Assistant, open the device's ESPHome entry in HA,
   select **Configure**, and enable **Allow the device to perform Home Assistant
   actions**. The portal does not verify this permission.
6. Open the paired device and check **Wi-Fi signal** under Diagnostics. The
   firmware reports the signal strength recorded when Wi-Fi last connected.
   It sends this cached reading when HA subscribes and checks for changes
   once a minute; the reading is refreshed when Wi-Fi reconnects.

For individual connection settings, open **Home Assistant > Connections**.
If you need to pair manually, expand **Set up manually**. Choose **Create key**,
then **Save key** and restart the device. Copy the key from the portal, add the
ESPHome integration using the device's IP address and port `6053`, and paste
the key when Home Assistant asks for it.

If the device is in a duty-cycle mode, use its
[recovery procedure](../device/updates-and-recovery.md) to enter **Config**
mode while connected to Wi-Fi, or switch it to **Always-On** if available.
Scheduled wakes only report state over an existing pairing; they do not
advertise an unpaired device or accept key changes. Restore duty-cycle mode
after pairing.

The connection status updates automatically on Overview and Connections,
including while the tab is in the background. Browsers may suspend background
tabs; returning to the portal refreshes the status. If HA cannot connect,
confirm the device is on Wi-Fi
and HA can reach port `6053`. Use a trusted local network and don't expose the
port to the internet.

Anyone with portal access can retrieve the key. Enable a portal password on
shared networks. To reset an automatically provisioned key, delete the device
in Home Assistant. To reset a manually created key, choose **Reset pairing** in
the portal. The device restarts and can then be added again. If you reset
pairing from the portal while the device is still listed in Home Assistant,
delete that entry first.

Connections shows the ESPHome connection separately from **Home Assistant
API** settings. API **Configured** means the URL and token are saved, not that
access has been verified. ESPHome works without those settings. Changing HA
instances may require manually reconfiguring both connections.

### ESPHome entities

Every ESPHome-capable board reports **Wi-Fi signal** (Diagnostics), the
signal strength in dBm. Display boards add the screen entities below. Boards
with a speaker add **Speaker**.

Boards with local sensors also expose registered fields that have a compatible
ESPHome mapping for their key and unit. Other fields remain available to local
bindings but do not appear as Home Assistant entities. Environmental and
battery measurements report numeric changes only after the configured minimum
change and interval; their current minimum interval is one minute, with a
15-minute heartbeat. Scale measurements report changes at most once per second.
These limits affect ESPHome reporting only, not local sampling or bindings.
Changes to or from unavailable, and changes to on/off, text, or timestamp
values, are sent immediately.

| Entity | Type | Behavior |
|---|---|---|
| Registered local sensor fields | Sensor, binary sensor, or text sensor | Exposes compatible fields from the device's shared sensor cache. Changing a provider's instance ID or measurement key can create a new entity, without transferring its Recorder history. |
| **Screen** | Switch | Turns the display on or puts it to sleep, like the screen saver. |
| **Active screen** | Select | Shows a pad (`pad_0` to `pad_15`) or a system screen and wakes the display. |
| **Speaker** | Media player | Plays MP3 media from HA. See [Play media on the speaker](#play-media-on-the-speaker). |
| **Restart** | Button (Diagnostics) | Restarts the device. |
| **Internal heap free** | Sensor (Diagnostics) | Free internal RAM in bytes. Disabled by default; enable it in HA when troubleshooting. |

Firmware with a display or physical buttons also exposes **Remote action 1**,
**Remote action 2**, and **Remote action 3** button entities. Configure their
device-wide action lists under **Actions > Home Assistant Actions** and invoke
them from HA automations. See [Run configured actions](home-assistant-control.md#run-configured-actions).

Firmware with camera support also exposes these entities:

| Entity | Type | Behavior |
|---|---|---|
| **Camera presence** | Binary sensor | Motion-derived presence, using the device's hold time. Unknown while motion sensing is off. See [motion detection](../media/camera.md#detect-motion). |
| **Save snapshot** | Button | Saves `latest.jpg` and a camera-roll copy. Failures appear only in device logs. |

HA shows the state the device reports. Touch, the screen saver, and other
controls update **Screen** and **Active screen** too. While the device shows
a screen outside the list, such as Wi-Fi setup, **Active screen** is unknown.
Diagnostic sensors are checked once a minute.

Boards with battery measurements report supported battery fields as diagnostic
entities, including voltage, percentage, current, power, status, external-power
presence, or runtime estimates. The available fields depend on the provider.
E-Paper Frame firmware reports **E-paper refresh result** during an online
wake. Offline outcomes are not replayed, and Frame values can be stale while
the device sleeps. See [Frame status](../specialized/epaper-frame/status.md)
for refresh-result meanings.

### Play media on the speaker

The **Speaker** media player is available on boards with MP3 speaker playback.
It needs no microphone or voice assistant. Use `media_player.play_media` for a supported local file or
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

## Trigger Home Assistant automations

On interactive firmware with Home Assistant support, pair through ESPHome and
add either event action in the button action editor. These actions use the
ESPHome connection; they do not need an HA URL or token. Save the pad after
editing it; action changes do not need a reboot.

### Send a named event

Choose **Connectivity > Send Home Assistant event**. Enter an **Event name**,
such as `door_opened`, and optionally enter **Event data (JSON object)**, such
as `{"room":"office","count":2}`. The HA event type is always
`esphome.macropad`; the name you enter is its `event_name` data field. This
HA automation displays a notification when it receives the example event:

```yaml
alias: Test macropad event
triggers:
  - trigger: event
    event_type: esphome.macropad
    event_data:
      event_name: door_opened
actions:
  - action: persistent_notification.create
    data:
      title: Macropad event received
      message: >-
        Source: {{ trigger.event.data.source_id }},
        room: {{ trigger.event.data.room }},
        count: {{ trigger.event.data.count }}
mode: queued
```

Save the automation in HA, then activate the button to check for the
notification.

The firmware also includes `source_id`, the device's full Wi-Fi MAC address
in lowercase without separators. Use it to distinguish devices or filter
events in HA. HA supplies `device_id`. The event data cannot override
`event_name`, `source_id`, or `device_id`. Event data must be a flat JSON
object with nonempty keys and string, finite number, or boolean values; arrays,
nested objects, null, and NUL characters are not supported. The name is limited to
63 UTF-8 bytes and the JSON text to 127 UTF-8 bytes.

Both fields support **Dynamic** bindings. Substitution is textual, not JSON
escaping: a quote or backslash in a substituted value can make the resulting
JSON invalid. The resolved name and data must still meet the limits and rules
above.

### Trigger an event entity

Choose **Connectivity > Trigger Home Assistant event entity**, then select
**Event 01** through **Event 20**. These are device-wide logical events, not
physical gestures. The same choice on different buttons triggers the same event
type. **Dynamic** accepts exactly `event_01` through `event_20`.

The device exposes one **Automation event** entity through ESPHome. In a recent
HA version, add an automation trigger for that event entity and select the
matching event type. Event entities require HA 2024.5 or later; the available
automation editor options depend on the HA version. Event entities do not
carry custom data; use the named event action when an automation needs data.

Both event actions are best-effort: queue acceptance does not confirm that HA
received the event or ran an automation. Up to three events can wait; a full
queue, an unavailable subscription, invalid values, or OTA rejects an action
and stops its remaining action list. Events queued before a disconnect or OTA
are discarded, not replayed. A later delivery failure cannot stop actions that
have already run. Event actions share their queue, but their order relative to
separately queued HA service actions is not guaranteed. Check device logs and
the ESPHome integration if an event does not arrive.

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
events without HA URL/token settings.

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

## Configure the HA URL and token

The guided setup under **Home Assistant > Overview** saves the API settings
needed by your firmware. To configure them separately, open **Home Assistant >
Connections > Home Assistant API** and enter the HA URL. The device must be able
to reach the URL you use, including remote URLs.
Sign-in does not test device reachability or remove feature-specific limits:
entity search requires an administrator token, while voice audio uses local
HTTP.

Choose one of two ways to configure the token:

1. Select **Sign in and create token automatically**. Sign in to HA in the
   browser; the portal creates a uniquely named 10-year token, saves it with
   the URL, and shows progress. If a token is already saved on the device, the
   button offers to replace it. The token field remains empty because tokens
   cannot be retrieved from the device. Its status note confirms when a token
   is saved. Creating a replacement does not remove older tokens from HA; you
   can remove them from your HA profile.
2. Expand **Enter a token manually**. In your HA profile's Security area,
   choose **Create token** under **Long-lived access tokens**, then paste it
   into the portal and select **Save URL and token**. The **Open Home
   Assistant: Security** link opens that page in a new tab using the URL you
   entered. Leave the token field empty to keep the saved token.

For manual setup, enter the base URL without credentials, query parameters, or
a fragment, including scheme and port, such as
`http://192.168.1.50:8123`. An empty URL disables these optional features.
Token setup appears only on firmware with features that require an API token.
On voice-only firmware, enter the URL and select **Save Home Assistant URL**.

> [!WARNING]
> Sign in only on a trusted network. The device portal uses HTTP, so someone
> on the network could observe the temporary authorization code. A portal
> password does not encrypt this connection. HTTP HA URLs also expose the
> bearer credential and API traffic in plaintext. History and entity lookup
> keep their existing HTTPS behavior, but server certificates are not
> verified. Do not expose this path as an internet endpoint.

Keep the device active until settings are saved. The portal may time out while
you are signing in; if that happens, return to **Home Assistant > Overview**
and start again. Sign-in does not keep a device awake during duty-cycle sleep.
If Home Assistant created a token but the device could not save it, retry the
save before leaving or reloading the portal. Reloading discards the unsaved
token from the page; remove any unused token from your HA profile.

## Home Assistant Voice Assistant

The **Home Assistant Voice Assistant** widget sends a spoken request to Home
Assistant and shows the transcript and reply. The device joins Home Assistant
as an Assist satellite through the ESPHome connection; you choose the assistant
on the device's page in Home Assistant. It does not support satellite timers or
room context. Boards with wake word support can start it hands-free; see
[Wake word](#wake-word).

Voice requires firmware with a touch display, PSRAM, and microphone input.
Without a speaker, the satellite shows the transcript and reply as text.
It does not play audio or support announcements or Home Assistant-started
conversations. Check your board's firmware support in the
[hardware index](../hardware.md).

> [!WARNING]
> The ESPHome connection is encrypted with your key. On devices with a speaker,
> the device downloads spoken replies, announcements, chimes, and media over
> plain local HTTP from the configured HA URL. Anyone on that network can
> observe the downloaded audio. Use voice only on a trusted local network.

1. [Pair through ESPHome](#pair-through-esphome).
2. On devices with a speaker, set the Home Assistant URL in
   [HA URL and token settings](#configure-the-ha-url-and-token). Voice uses
   only the URL to download audio; it does not need the token. Downloads must
   come from that local HTTP address and port. Text-only satellites do not need
   the URL.
3. On the device's page in Home Assistant, select the assistant to use. On
   devices with a speaker, choose a TTS provider that returns MP3.
4. In **Pads > Pad Editor**, choose **Home Assistant Voice Assistant** in a
   button's **Content**. Listening and thinking cues default to 100% of master
   volume. On devices with a speaker, spoken replies also default to 100%.
   Select **Save Pad**.
5. Tap the widget and wait for **Listening** before speaking. Pause at the
   end of your request so Home Assistant can detect that you have finished.

Tap the widget again while a session is active to cancel. Cancel does not undo
an action that Home Assistant already performed. You can leave the originating
pad without ending the conversation. The widget keeps the result for 20 seconds.
Assist widgets share one conversation, with context for up to five minutes
after the last successful turn.

**Home Assistant > Voice Assistant** reports whether Home Assistant is
connected. If a request fails because Home Assistant is not connected, check
the ESPHome integration and the key.

### Speaker-only satellite controls

These controls are available only on devices with a speaker.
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
If no Assist widget is visible, use the Assist bindings to show the
conversation.

The stock widget has Volume, Appearance, and Labels groups.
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
the ESPHome connection, and the assistant's speech-to-text configuration, then
start a new session.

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

**Home Assistant > Overview** shows the device's connection state after setup.
**Connections** shows ESPHome and API configuration separately. A connected integration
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

The syntax is `[ha:entity_id;path;format]`. An empty path, `.`, or `state`
reads the state; `attributes.<name>` reads one top-level attribute:

```text
[ha:light.living_room;state;|---]
[ha:light.living_room;attributes.brightness;%.0f|---]
```

Formatting and pipe fallbacks follow the standard binding rules. HA states
`unknown` and `unavailable` are treated as unavailable, so the fallback is shown
instead of an ordinary value. Removed entities and missing/disconnected data
are also unavailable. A connected entity's value does not expire merely
because it has not changed.

ESPHome bindings read current entity state, not Recorder history. For
historical data, use Sparkline backfill below.

### Live values over ESPHome

HA forwards live binding values over the ESPHome connection, and no URL or
token is needed. The device subscribes to each referenced value when a pad
first shows it. Live values require PSRAM.

HA sends values as text. Boolean attributes read `on` or `off`. Lists, nested
paths, and values longer than 255 characters are not supported. An unsupported
path shows a binding error instead of the fallback. The Live Entity State card
counts up to 64 subscribed states or attributes. A value unused for a minute
can be replaced when that limit is reached. Values are unavailable until HA
connects and after it disconnects. Formatting, fallbacks, and the treatment of
`unknown` and `unavailable` states follow the rules above.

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
and bindings. Search permission failures explain
this distinction; invalid credentials and connection failures are reported
separately. Manual binding generation remains available even when lookup fails.

The unit is suggested for the entity's state and cleared when selecting an
attribute. Units are display text, not conversion: adding `kW` does not divide a
value in watts. Percent suffixes are escaped automatically. Samples reflect the
fetched snapshot, not continuous live updates, and may be truncated. Attribute
suggestions include up to 32 scalar dotted paths, not array indices.
Large entity responses can exceed the lookup limit; enter the ID and path
manually in that case. Lookup can suggest nested paths that live values over
ESPHome do not support; use the state or a top-level `attributes.<name>` path.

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
value templates.
Save the host/pad, test a harmless call, and inspect the HA result/log.

The device sends the call through the ESPHome connection and needs no HA URL
or token. HA must be connected and allow device actions
(see [Pair through ESPHome](#pair-through-esphome)); otherwise the action
fails. Service Data values must be strings, numbers, or booleans; nested
objects, arrays, and `null` are rejected when saved. A successful button means
the call reached HA, not that the service ran. Check the HA log for service
errors.

Requests can be queued; a displayed button response is not a remote completion
receipt. MCP can track eligible calls with
[execution-result lookup](ai-assistants.md#verify-effects).
Confirmation/continuation paths have different tracking limits.
For history access, follow [Sparkline backfill](../widgets/sparkline.md#backfill-from-home-assistant).

[Integration tasks](README.md) | [User guides](../README.md)
