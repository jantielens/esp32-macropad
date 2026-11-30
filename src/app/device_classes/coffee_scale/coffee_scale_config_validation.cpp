#include "coffee_scale_config_validation.h"
#include "coffee_scale_config.h"
#include "sensors/scale_smoothing.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static bool scale_config_string(JsonVariant value, const char*& text) {
    if (!value.is<const char*>()) return false;
    JsonString string = value.as<JsonString>();
    text = string.c_str();
    return text && string.size() > 0 && string.size() < COFFEE_SCALE_CAL_MAX_LEN &&
           strlen(text) == string.size() && !isspace(static_cast<unsigned char>(*text));
}

static bool scale_config_numeric_text(const char* text) {
    return text && text[0] && strlen(text) < COFFEE_SCALE_CAL_MAX_LEN &&
           !isspace(static_cast<unsigned char>(*text));
}

bool coffee_scale_parse_factor(const char* text, float& factor) {
    if (!scale_config_numeric_text(text)) return false;
    char* end = nullptr;
    float parsed = strtof(text, &end);
    if (end == text || *end != '\0' || !isfinite(parsed) || parsed == 0.0f) return false;
    factor = parsed;
    return true;
}

bool coffee_scale_parse_offset(const char* text, int32_t& offset) {
    if (!scale_config_numeric_text(text)) return false;
    errno = 0;
    char* end = nullptr;
    long long parsed = strtoll(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0' ||
        parsed < INT32_MIN || parsed > INT32_MAX) return false;
    offset = static_cast<int32_t>(parsed);
    return true;
}

const char* coffee_scale_config_validate(JsonObject& body) {
    if (body.containsKey("scale_cal_factor")) {
        const char* text = nullptr;
        if (!scale_config_string(body["scale_cal_factor"], text))
            return "scale_cal_factor must be a non-empty numeric string shorter than 32 bytes";
        float factor;
        if (!coffee_scale_parse_factor(text, factor))
            return "scale_cal_factor must be a finite nonzero number";
    }
    if (body.containsKey("scale_offset")) {
        const char* text = nullptr;
        if (!scale_config_string(body["scale_offset"], text))
            return "scale_offset must be a non-empty integer string shorter than 32 bytes";
        int32_t offset;
        if (!coffee_scale_parse_offset(text, offset))
            return "scale_offset must be a signed 32-bit integer";
    }
    if (body.containsKey("scale_smoothing")) {
        JsonVariant value = body["scale_smoothing"];
        int preset = -1;
        if (value.is<int>()) {
            preset = value.as<int>();
        } else if (value.is<const char*>()) {
            const char* text = nullptr;
            if (scale_config_string(value, text) && strlen(text) == 1 &&
                text[0] >= '0' && text[0] <= '9')
                preset = text[0] - '0';
        }
        if (preset < 0 || preset >= SCALE_PRESET_COUNT)
            return "scale_smoothing must be a valid integral preset";
    }
    return nullptr;
}
