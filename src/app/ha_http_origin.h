#pragma once

#include <stdint.h>
#include <string.h>

// Shared HTTP origin syntax for the direct Home Assistant clients.
template<size_t N>
const char* ha_parse_http_origin(const char* url, char (&host)[N], uint16_t& port) {
    if (strncmp(url, "http://", 7)) return "Live HA requires local HTTP; HTTPS is not downgraded";
    if (strlen(url) >= N) return "HA URL too long";
    strcpy(host, url + 7);
    size_t length = strlen(host);
    if (length && host[length - 1] == '/') host[length - 1] = '\0';
    uint32_t value = 80;
    if (char* colon = strchr(host, ':')) {
        *colon++ = '\0';
        value = 0;
        if (!*colon) return "Empty HA port";
        for (const char* p = colon; *p; ++p) {
            if (*p < '0' || *p > '9' || value > 6553) return "Invalid HA port";
            value = value * 10 + unsigned(*p - '0');
        }
    }
    if (!host[0] || !value || value > 65535) return "Invalid HA host/port";
    for (const char* p = host; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '-' || *p == '.'))
            return "Use a hostname/IPv4 URL without path, credentials or query";
    port = uint16_t(value);
    return nullptr;
}
