#pragma once

#include "board_config.h"
#if HAS_HOME_ASSISTANT && HAS_DISPLAY
#include <ArduinoJson.h>

// Compact attribute suggestions for the existing dotted-object-path resolver.
const char* ha_lookup_describe_entity(ArduinoJson::JsonObjectConst state,
                                     const char* entity,
                                     ArduinoJson::JsonDocument& detail);
#endif
