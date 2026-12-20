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

// Splits an absolute http:// URL into host, port, and request path. Rejects
// credentials, dot segments, encoded separators, and control characters.
// The returned path points into url.
const char* ha_media_parse_url(const char* url, char* host, size_t host_capacity, uint16_t& port);

bool ha_media_mp3_mime(const char* mime);
// Also accepts HA's ESPHome ffmpeg proxy, which serves MP3 as application/octet-stream.
bool ha_media_mp3_http_mime(const char* mime, const char* path, bool allow_ffmpeg_proxy);
