#pragma once

#include <stddef.h>

inline bool utf8_continuation(char byte) {
    return (static_cast<unsigned char>(byte) & 0xc0) == 0x80;
}

// Largest byte count no greater than limit that ends on a code point boundary.
inline size_t utf8_fit(const char* text, size_t length, size_t limit) {
    if (length <= limit) return length;
    while (limit && utf8_continuation(text[limit])) --limit;
    return limit;
}
