#pragma once

#include "board_config.h"

#if HAS_SCALE

#include <ArduinoJson.h>
#include "storage.h"

constexpr size_t BREW_HISTORY_SUMMARY_BYTES = 32 * 1024;

enum class BrewHistoryReadResult : uint8_t { Ok, Invalid, NoMemory };

bool brew_history_parse_id(const char* name, uint16_t* id);
BrewHistoryReadResult brew_history_read_summary(File& file, JsonDocument& document,
                                                bool include_markers = false);

#endif
