#pragma once

#include <stddef.h>
#include <stdint.h>

struct HaMediaHttpBody {
    void* context;
    // Returns bytes read, zero on EOF, or a negative value on failure.
    int (*read)(void* context, uint8_t* data, size_t capacity);
    bool (*write)(void* context, const uint8_t* data, size_t size);
};

// length is -1 when no Content-Length is known. Chunked framing takes precedence.
bool ha_media_http_read_body(const HaMediaHttpBody& body, bool chunked, int64_t length);
