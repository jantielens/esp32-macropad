#pragma once

#include "board_config.h"

#if HAS_HA_NATIVE_API
#include <stddef.h>
#include <stdint.h>

struct DeviceConfig;
namespace ha_native_api { class Connection; }
namespace ha_native_proto { struct ActionField; }

// Encrypted ESPHome native API server used by Home Assistant's built-in ESPHome integration.
enum class HaNativeState : uint8_t { NotConfigured, Failed, Offline, Waiting, Connected };

// Captures this boot's encryption key and device name. Later config saves apply after reboot.
void ha_native_init(const DeviceConfig& config);
// Starts the server task when a key is configured.
void ha_native_start();
// Adds the _esphomelib._tcp record after MDNS.begin() when a key is configured.
void ha_native_add_mdns();
HaNativeState ha_native_state();
// Concise user-facing status for the current state.
const char* ha_native_status_text();
// Runs `fn` with the authenticated connection while holding the connection lock.
// Returns false without calling `fn` when Home Assistant is not connected.
bool ha_native_with_connection(bool (*fn)(ha_native_api::Connection& connection, void* context), void* context);
// Sends a "domain.service" action call. Returns false when Home Assistant is not connected
// and subscribed, or the call could not be sent. HA does not confirm that the action ran.
bool ha_native_call_action(const char* action, const ha_native_proto::ActionField* fields, size_t count);
#endif
