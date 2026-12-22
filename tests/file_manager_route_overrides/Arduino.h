#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using std::min;

class String : public std::string {
public:
    using std::string::string;
    String() = default;
    String(const std::string& value) : std::string(value) {}
    String substring(size_t start) const { return substr(start); }
    String substring(size_t start, size_t end) const { return substr(start, end - start); }
    int indexOf(char value, size_t start) const {
        const auto position = find(value, start);
        return position == npos ? -1 : static_cast<int>(position);
    }
    size_t write(uint8_t value) { push_back(static_cast<char>(value)); return 1; }
    size_t write(const uint8_t* value, size_t size) {
        append(reinterpret_cast<const char*>(value), size);
        return size;
    }
};

inline size_t strlcpy(char* destination, const char* source, size_t capacity) {
    const size_t length = strlen(source);
    if (capacity) {
        const size_t copied = min(length, capacity - 1);
        memcpy(destination, source, copied);
        destination[copied] = '\0';
    }
    return length;
}
