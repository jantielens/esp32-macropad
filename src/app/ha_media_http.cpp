#include "ha_media_http.h"

#include <string.h>
#include <strings.h>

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

int hex(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

bool safe_path(const char* path) {
    if (path[0] != '/' || !path[1] || path[1] == '/') return false;
    const char* segment = path + 1;
    bool query = false;
    for (const char* p = path + 1;; ++p) {
        const char c = *p;
        if (!query && (c == '/' || c == '?' || c == '\0')) {
            const size_t length = p - segment;
            if ((length == 1 && segment[0] == '.') || (length == 2 && segment[0] == '.' && segment[1] == '.'))
                return false;
            if (c == '/') segment = p + 1;
            if (c == '?') query = true;
        }
        if (!c) return true;
        const auto byte = static_cast<unsigned char>(c);
        if (byte <= 0x20 || byte >= 0x7f || c == '\\' || c == '#') return false;
        if (c == '%') {
            if (!p[1] || !p[2]) return false;
            const int high = hex(p[1]), low = hex(p[2]);
            if (high < 0 || low < 0) return false;
            const int decoded = high * 16 + low;
            if (decoded <= 0x20 || decoded == 0x7f || (!query && (decoded == '.' || decoded == '/' || decoded == '\\')))
                return false;
            p += 2;
        }
    }
}
} // namespace

const char* ha_media_parse_url(const char* url, char* host, size_t host_capacity, uint16_t& port) {
    constexpr size_t scheme_size = 7;
    if (!url || !host || !host_capacity || strncasecmp(url, "http://", scheme_size)) return nullptr;
    const char* authority = url + scheme_size;
    const char* path = strchr(authority, '/');
    if (!path || memchr(authority, '@', path - authority)) return nullptr;
    const char* colon = static_cast<const char*>(memchr(authority, ':', path - authority));
    const size_t host_size = (colon ? colon : path) - authority;
    if (!host_size || host_size >= host_capacity) return nullptr;
    uint32_t value = 80;
    if (colon) {
        if (colon + 1 == path || path - colon > 6) return nullptr;
        value = 0;
        for (const char* p = colon + 1; p < path; ++p) {
            if (*p < '0' || *p > '9') return nullptr;
            value = value * 10 + static_cast<uint32_t>(*p - '0');
        }
        if (!value || value > 65535) return nullptr;
    }
    for (const char* p = authority; p < authority + host_size; ++p)
        if (static_cast<unsigned char>(*p) <= 0x20 || static_cast<unsigned char>(*p) >= 0x7f) return nullptr;
    if (!safe_path(path)) return nullptr;
    memcpy(host, authority, host_size);
    host[host_size] = '\0';
    port = static_cast<uint16_t>(value);
    return path;
}

bool ha_media_mp3_mime(const char* mime) {
    if (!mime) return false;
    size_t len = strcspn(mime, ";");
    while (len && mime[len - 1] == ' ') --len;
    return (len == 10 && !strncasecmp(mime, "audio/mpeg", len)) || (len == 9 && !strncasecmp(mime, "audio/mp3", len));
}

bool ha_media_mp3_http_mime(const char* mime, const char* path, bool allow_ffmpeg_proxy) {
    if (ha_media_mp3_mime(mime)) return true;
    if (!allow_ffmpeg_proxy || !mime || !path) return false;
    constexpr char proxy[] = "/api/esphome/ffmpeg_proxy/";
    size_t mime_len = strcspn(mime, ";");
    while (mime_len && mime[mime_len - 1] == ' ') --mime_len;
    const size_t path_len = strcspn(path, "?");
    return mime_len == sizeof("application/octet-stream") - 1 &&
        !strncasecmp(mime, "application/octet-stream", mime_len) &&
        path_len > sizeof(proxy) - 1 + 4 &&
        !strncmp(path, proxy, sizeof(proxy) - 1) &&
        !strncmp(path + path_len - 4, ".mp3", 4);
}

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
