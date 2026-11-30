#include "brew_history.h"

#if HAS_SCALE

#include <errno.h>
#include <stdlib.h>
#include <string.h>

bool brew_history_parse_id(const char* name, uint16_t* id) {
    if (!name || !id || *name < '0' || *name > '9') return false;
    errno = 0;
    char* end = nullptr;
    unsigned long value = strtoul(name, &end, 10);
    if (errno == ERANGE || value == 0 || value > UINT16_MAX || strcmp(end, ".json")) return false;
    *id = static_cast<uint16_t>(value);
    return true;
}

BrewHistoryReadResult brew_history_read_summary(File& file, JsonDocument& document,
                                                bool include_markers) {
    document.clear();
    JsonDocument filter;
    filter["v"] = true;
    filter["fields"] = true;
    filter["template_info"] = true;
    if (include_markers) filter["markers"] = true;
    if (filter.overflowed()) return BrewHistoryReadResult::NoMemory;
    DeserializationError error = deserializeJson(document, file, DeserializationOption::Filter(filter));
    if (error == DeserializationError::NoMemory || document.overflowed())
        return BrewHistoryReadResult::NoMemory;
    if (error || !document["fields"].is<JsonArray>())
        return BrewHistoryReadResult::Invalid;
    return BrewHistoryReadResult::Ok;
}

#endif
