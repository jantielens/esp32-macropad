#pragma once
#include <stdint.h>

struct esp_partition_t {
    const char* label;
    uint32_t size;
};
constexpr int ESP_PARTITION_TYPE_DATA = 1;
constexpr int ESP_PARTITION_SUBTYPE_DATA_SPIFFS = 2;
inline const esp_partition_t* esp_partition_find_first(int, int, const char*) {
    static const esp_partition_t partition{"littlefs", 1048576};
    return &partition;
}
