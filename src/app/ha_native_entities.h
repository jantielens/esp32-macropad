#pragma once

#include "board_config.h"

#include "board_config.h"

#if HAS_HOME_ASSISTANT
#include <stddef.h>
#include <stdint.h>

namespace ha_native_api { class Connection; }

// Device entities on the shared ESPHome connection. All functions run on the native API server task.
bool ha_native_entities_list(ha_native_api::Connection& connection);
bool ha_native_entities_send_states(ha_native_api::Connection& connection);
// Records a switch, select, or button command. Sets `handled` for entity commands;
// returns false only for a malformed command.
bool ha_native_entities_on_message(uint16_t type, const uint8_t* payload, size_t size, bool& handled);
// Runs recorded commands. Call without the connection lock, because commands take display locks.
void ha_native_entities_run_commands();
// Sends changed states to a subscribed connection; call with the connection lock held.
bool ha_native_entities_update(ha_native_api::Connection& connection);
#if IS_EPAPER_FRAME
void ha_native_entities_set_epaper_refresh_result(bool available, uint8_t result);
#endif
#endif
