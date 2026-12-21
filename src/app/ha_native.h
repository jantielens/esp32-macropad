#pragma once

#include "board_config.h"

#if HAS_HOME_ASSISTANT
#include <stddef.h>
#include <stdint.h>

struct DeviceConfig;
namespace ha_native_api { class Connection; }
namespace ha_native_proto { struct ActionField; }

// ESPHome native API server used by Home Assistant's built-in ESPHome integration.
enum class HaNativeState : uint8_t { NotConfigured, Failed, Offline, Waiting, Connected };

// Captures this boot's encryption key and device name. Later config saves apply after reboot.
void ha_native_init(const DeviceConfig& config);
// Starts the server task with or without a configured key.
void ha_native_start();
// Runs the native API until HA subscribes and current states have been sent, or timeout.
bool ha_native_start_duty_cycle(uint32_t timeout_ms);
#if IS_EPAPER_FRAME
void ha_native_set_epaper_refresh_result(bool available, uint8_t result);
#endif
// Persists a newly paired dial-back address from the main task, outside the API task.
void ha_native_loop();
// Adds the _esphomelib._tcp record after MDNS.begin().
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
#if HAS_DISPLAY || HAS_BUTTON
// Enqueues a best-effort event for the current subscribed connection without network I/O.
bool ha_native_enqueue_event(bool entity, const char* name, const char* data);
#endif
#endif
