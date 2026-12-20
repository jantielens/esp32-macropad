#include "ha_media_http.h"

namespace {
bool read_line(const HaMediaHttpBody& body, char* line, size_t capacity) {
    size_t size = 0;
    for (;;) {
        uint8_t byte = 0;
        if (body.read(body.context, &byte, 1) != 1) return false;
        if (byte == '\r') {
            if (body.read(body.context, &byte, 1) != 1 || byte != '\n') return false;
            line[size] = '\0';
            return true;
        }
        if (byte < 0x20 || byte >= 0x7f || size + 1 >= capacity) return false;
        line[size++] = static_cast<char>(byte);
    }
}

bool chunk_size(const char* line, uint64_t& size) {
    size = 0;
    bool digit = false;
    for (const char* p = line; *p && *p != ';'; ++p) {
        unsigned value;
        if (*p >= '0' && *p <= '9') value = *p - '0';
        else if (*p >= 'a' && *p <= 'f') value = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') value = *p - 'A' + 10;
        else return false;
        if (size > (UINT64_MAX - value) / 16) return false;
        size = size * 16 + value;
        digit = true;
    }
    return digit;
}
} // namespace

bool ha_media_http_read_body(const HaMediaHttpBody& body, bool chunked, int64_t length) {
    if (!body.read || !body.write || length < -1 || (!chunked && length == 0)) return false;
    uint8_t buffer[1024];
    uint64_t remaining = length > 0 ? static_cast<uint64_t>(length) : 0;
    const bool known_length = length >= 0;
    bool received_any = false;
    for (;;) {
        if (chunked) {
            char line[128];
            if (!read_line(body, line, sizeof(line)) || !chunk_size(line, remaining)) return false;
            if (!remaining) {
                for (unsigned i = 0; i < 32; ++i) {
                    if (!read_line(body, line, sizeof(line))) return false;
                    if (!line[0]) return received_any;
                }
                return false;
            }
        } else if (known_length && !remaining) {
            return received_any;
        }
        while ((!chunked && !known_length) || remaining > 0) {
            size_t amount = sizeof(buffer);
            if ((chunked || known_length) && remaining < amount) amount = static_cast<size_t>(remaining);
            const int count = body.read(body.context, buffer, amount);
            if (count < 0 || static_cast<size_t>(count) > amount) return false;
            if (!count) return !chunked && !known_length && received_any;
            received_any = true;
            if (!body.write(body.context, buffer, static_cast<size_t>(count))) return false;
            if (chunked || known_length) remaining -= static_cast<size_t>(count);
        }
        if (chunked) {
            char line[2];
            if (!read_line(body, line, sizeof(line)) || line[0]) return false;
        }
    }
}
