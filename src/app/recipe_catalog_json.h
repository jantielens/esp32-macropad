#pragma once

#include <ArduinoJson.h>

inline DeserializationError recipe_catalog_deserialize(JsonDocument& document,
                                                       const uint8_t* data, size_t length) {
    // Full pads add containers around actions and their dynamic argument objects.
    return deserializeJson(document, data, length, DeserializationOption::NestingLimit(16));
}
