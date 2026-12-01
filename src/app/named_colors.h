#pragma once

#include <ArduinoJson.h>
#include <stddef.h>

constexpr size_t NAMED_COLOR_MAX_COUNT = 32;
constexpr size_t NAMED_COLOR_NAME_MAX = 24;
constexpr size_t NAMED_COLOR_JSON_BUDGET = 12288;
constexpr const char* NAMED_COLOR_MISSING = "#FF00FF";

inline bool named_color_name_valid(const char* name, size_t length) {
    if (!name || !length || length > NAMED_COLOR_NAME_MAX) return false;
    for (size_t i = 0; i < length; ++i) {
        const char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}
void named_colors_init();
const char* named_colors_validate(JsonObjectConst colors);
bool named_colors_load(JsonDocument& document);
bool named_colors_save_raw(const uint8_t* data, size_t length);
bool named_color_get(const char* name, char* out, size_t capacity);
