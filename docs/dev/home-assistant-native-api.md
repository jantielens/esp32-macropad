---
title: Home Assistant and ESPHome Native API
description: Architecture and boundaries for ESPHome entities and direct Home Assistant access.
---

The firmware supports two independent Home Assistant paths:

* **ESPHome Native API** exposes device entities and accepts supported Home
  Assistant actions on boards built with `HAS_HA_NATIVE_API`. The portal's
  Home Assistant section manages the encrypted API key and connection status.
  Entity definitions and callbacks belong in `ha_native_entities.*`; protocol
  handling belongs in `ha_native*`.
* **Direct Home Assistant access** lets the device read live HA entity state,
  query history, and call services using its configured HA URL and token. It is
  separate from ESPHome pairing and remains available to supported builds
  without `HAS_HA_NATIVE_API`.

The user guide documents [pairing through ESPHome](../user/integrations/home-assistant.md#pair-through-esphome),
[live bindings](../user/integrations/home-assistant.md#live-values-over-esphome),
and [service actions](../user/integrations/home-assistant.md#add-a-service-action).

## ESPHome Native API

`HAS_HA_NATIVE_API` controls whether a build exposes the Native API. Add
entities through the existing entity registry and gate device-specific entities
with their owning capability. Keep entity state reads and control callbacks in
the Native API entity layer; do not add portal polling or REST endpoints for
data already carried by this connection.

Pairing uses the API key shown in the portal and configured in Home Assistant's
ESPHome integration. Keep the key write-only in the portal API and do not log
it. Native API connectivity is distinct from Wi-Fi connectivity and from the
direct HA client's connection status.

## Direct Home Assistant access

The direct client serves live `[ha:entity_id;path;format]` bindings and
supports service actions only on builds without the ESPHome Native API. It uses
the HA URL and write-only token from configuration; Recorder history is an
independent optional feature. Keep
network requests and socket ownership in the worker, not in binding resolution
or display rendering. Saved and temporary entity references are reconciled by
the existing worker without reconnecting the socket for each change.

The live client uses HTTP/plain WebSocket only. An HTTPS URL is rejected and
never downgraded; REST service actions and history retain their separate
transport behavior. Entity data and bearer credentials therefore require a
trusted local network. See the [user security guidance](../user/integrations/home-assistant.md#configure-direct-ha-access).

The Home Assistant portal fragment exposes diagnostics only when the relevant
capability is present. Polling is bounded, skipped in hidden tabs, and cancelled
on navigation. The local portal server uses deterministic fixtures and never
contacts a Home Assistant instance.
