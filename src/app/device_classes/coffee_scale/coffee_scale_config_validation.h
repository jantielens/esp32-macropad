#pragma once

#include <ArduinoJson.h>
#include <stdint.h>

const char* coffee_scale_config_validate(JsonObject& body);
bool coffee_scale_parse_factor(const char* text, float& factor);
bool coffee_scale_parse_offset(const char* text, int32_t& offset);
