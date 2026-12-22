#pragma once

#include "board_config.h"

#if HAS_HOME_ASSISTANT && HAS_DISPLAY
#include <stddef.h>
#include <stdint.h>

namespace ha_native_api { class Connection; }

// Native API server task hooks. The caller holds the connection lock for the first two.
// Sends state subscriptions not yet sent on this link; false means the send failed.
bool ha_live_native_send_subscriptions(ha_native_api::Connection& connection);
// Stores one forwarded HA state; false means the message is malformed.
bool ha_live_native_on_state(const uint8_t* payload, size_t size);
void ha_live_native_link_closed();
#endif
