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

## Optional HA URL and token

Recorder history and the portal's entity lookup use the configured HA URL and
write-only token. Voice on devices with a speaker uses only the URL to fetch
reply and announcement media from that HTTP origin. Text-only satellites need
neither URL nor token. None of these are needed for pairing, live values, or
actions. Keep network requests in their existing workers, not in binding
resolution or display rendering. See the
[user security guidance](../user/integrations/home-assistant.md#configure-the-ha-url-and-token).
