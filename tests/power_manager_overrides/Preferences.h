#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

inline std::map<std::string, bool> test_power_preferences;
inline std::map<std::string, std::vector<uint8_t>> test_power_byte_preferences;
inline bool test_power_write_fails = false;

class Preferences {
public:
    bool begin(const char*, bool) { return true; }
    void end() {}
    bool isKey(const char* key) const {
        return test_power_preferences.count(key) != 0 ||
               test_power_byte_preferences.count(key) != 0;
    }
    bool remove(const char* key) {
        if (test_power_write_fails) return false;
        return test_power_preferences.erase(key) + test_power_byte_preferences.erase(key) != 0;
    }
    size_t getBytesLength(const char* key) const {
        const auto entry = test_power_byte_preferences.find(key);
        return entry == test_power_byte_preferences.end() ? 0 : entry->second.size();
    }
    size_t getBytes(const char* key, void* output, size_t capacity) const {
        const auto entry = test_power_byte_preferences.find(key);
        if (entry == test_power_byte_preferences.end() || entry->second.size() > capacity) return 0;
        std::memcpy(output, entry->second.data(), entry->second.size());
        return entry->second.size();
    }
    size_t putBytes(const char* key, const void* input, size_t length) {
        if (test_power_write_fails) return 0;
        const auto* bytes = static_cast<const uint8_t*>(input);
        test_power_byte_preferences[key] = std::vector<uint8_t>(bytes, bytes + length);
        return length;
    }
    bool getBool(const char* key, bool fallback = false) {
        const auto entry = test_power_preferences.find(key);
        return entry == test_power_preferences.end() ? fallback : entry->second;
    }
    size_t putBool(const char* key, bool value) {
        if (test_power_write_fails) return 0;
        test_power_preferences[key] = value;
        return 1;
    }
};
