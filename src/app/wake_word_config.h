#pragma once

#include "board_config.h"

#if HAS_WAKE_WORD

#include <ArduinoJson.h>
#include <stddef.h>

constexpr uint8_t WAKE_WORD_MAX_ACTIONS = 3;

void wake_word_config_init();
bool wake_word_config_enabled();
// Copies the stored model ID; returns false when the configuration is unavailable.
bool wake_word_config_model(char* out, size_t out_len);
bool wake_word_config_to_json(JsonObject root);
// Persists only the enabled flag, keeping the model and actions. Arduino loop or portal task.
bool wake_word_config_set_enabled(bool enabled);
bool wake_word_config_save_raw(const uint8_t* json, size_t len);
// Arduino loop only: runs the configured actions for one detection.
void wake_word_config_dispatch();

#endif // HAS_WAKE_WORD
