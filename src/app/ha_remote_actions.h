#pragma once

#include "board_config.h"

#if HAS_HOME_ASSISTANT && (HAS_DISPLAY || HAS_BUTTON)

#include <ArduinoJson.h>
#include <stddef.h>
#include <stdint.h>

constexpr uint8_t HA_REMOTE_ACTION_COUNT = 3;

void ha_remote_actions_init();
bool ha_remote_actions_to_json(JsonArray buttons, bool* config_reset = nullptr);
bool ha_remote_actions_save_raw(const uint8_t* json, size_t len);
// Thread-safe admission; an admitted slot stays busy through its final continuation.
bool ha_remote_actions_request(uint8_t index);
// Execute admitted requests on the main loop, never on the native API task.
void ha_remote_actions_loop();

#endif
