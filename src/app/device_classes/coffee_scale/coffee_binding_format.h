#pragma once

#include "binding_value.h"

#include <stdio.h>
#include <string.h>

static inline void coffee_binding_format_float(float value, const char* format,
                                               char* out, size_t out_len) {
    char raw[128];
    snprintf(raw, sizeof(raw), "%.54f", static_cast<double>(value));
    char* decimal = strchr(raw, '.');
    if (decimal) {
        char* end = raw + strlen(raw) - 1;
        while (end > decimal && *end == '0') *end-- = '\0';
        if (end == decimal) *end = '\0';
    }
    binding_value_format(raw, format, out, out_len);
}
