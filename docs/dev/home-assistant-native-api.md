---
title: Home Assistant and ESPHome Native API
description: Architecture and boundaries for the ESPHome connection and optional HA URL/token features.
---

Every Wi-Fi board with Home Assistant support connects through HA's built-in
ESPHome integration. The ESPHome Native API exposes device entities, carries
live `[ha:...]` values, accepts Home Assistant actions from pad buttons, and
hosts the optional voice satellite and media player. The portal's Home
Assistant section manages the encrypted API key and connection status. Entity
definitions and callbacks belong in `ha_native_entities.*`; protocol handling
belongs in `ha_native*`.

The user guide documents [pairing through ESPHome](../user/integrations/home-assistant.md#pair-through-esphome),
[live bindings](../user/integrations/home-assistant.md#live-values-over-esphome),
and [service actions](../user/integrations/home-assistant.md#add-a-service-action).

## Compile-time flags

| Flag | Set by | Meaning |
|---|---|---|
| `HAS_HOME_ASSISTANT` | Board (default on) | ESPHome connection. With `HAS_DISPLAY`, also live bindings, device entities, and entity lookup; requires PSRAM on display boards. |
| `HAS_HA_VOICE` | Board (default off) | Assist satellite and its widget, actions, and bindings. Requires a touch display, microphone, and PSRAM. Speaker playback is optional; without it the satellite returns text only and does not advertise announcements or HA-started conversations. |
| `HAS_HA_MEDIA_PLAYER` | Derived from `HAS_HOME_ASSISTANT` and `HAS_SOUND_PLAYER` | ESPHome speaker media player. A board can turn it off. |
| `HAS_HA_HISTORY` | Derived from `HAS_HOME_ASSISTANT`, `HAS_DISPLAY`, and `HAS_PSRAM` | Recorder history backfill for sparklines. A board can turn it off. |

## ESPHome Native API

Add entities through the existing entity registry and gate device-specific
entities with their owning capability. Keep entity state reads and control
callbacks in the Native API entity layer; do not add portal polling or REST
endpoints for data already carried by this connection.

Pairing uses the API key configured in Home Assistant's ESPHome integration.
The general configuration response exposes only whether a key is set. The
portal uses the dedicated key endpoint for Copy and Reveal. Never log the key.
Native API connectivity is distinct from Wi-Fi connectivity.

The Home Assistant portal shows diagnostics only for available features.
Status polling is bounded and cancelled on navigation. Connections keeps
polling in a background tab so battery-powered devices can stay awake during
pairing; other sections skip polling in hidden tabs. The local portal server
uses deterministic fixtures and never contacts a Home Assistant instance.

### Incoming remote actions

With `HAS_DISPLAY || HAS_BUTTON`, the entity layer advertises three fixed
buttons, `remote_action_1` through `remote_action_3`, with stable native keys.
Their action lists are owned by `ha_remote_actions.*`, independently of pads.
The [component API](web-portal.md#home-assistant-actions-api) persists their
configuration and applies saves immediately.

The native API task only admits requests. Each slot has atomic busy/pending
flags and at most one admitted invocation. The main loop snapshots the saved
list and dispatches it non-interactively with explicit empty pad context.
The existing `ActionRunObserver.release` callback releases the busy slot when
the run's final reference is dropped, including continuation completion,
failure, cancellation, timeout, or dispatch allocation failure. Observer
support is compiled for Home Assistant even when MCP is disabled.

Different slots remain independent. Empty lists release their slot without
dispatch. OTA admission and epoch checks reject update-time requests and
discard pending work from before an update. There is no reconnect replay,
argument payload, or execution-result response to HA.

## Optional HA URL and token

Recorder history and the portal's entity lookup use the configured HA URL and
write-only token. Voice on devices with a speaker uses only the URL to fetch
reply and announcement media from that HTTP origin. Text-only satellites need
neither URL nor token. None of these are needed for pairing, live values, or
actions. Keep network requests in their existing workers, not in binding
resolution or display rendering. See the
[user security guidance](../user/integrations/home-assistant.md#configure-the-ha-url-and-token).
