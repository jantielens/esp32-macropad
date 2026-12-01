#include "board_config.h"

#if HAS_DISPLAY

#include "named_colors.h"
#include "bounded_psram_json_allocator.h"
#include "log_manager.h"
#include "storage.h"

#include <atomic>
#include <freertos/portmacro.h>
#include <string.h>

namespace {
constexpr const char* kPath = "/config/named_colors.json";
struct NamedColor {
    char name[NAMED_COLOR_NAME_MAX + 1];
    char color[8];
};
NamedColor* s_colors = nullptr;
size_t s_count = 0;
portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
std::atomic_flag s_writing = ATOMIC_FLAG_INIT;

bool valid_color(const char* text) {
    if (!text || strlen(text) != 7 || text[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i) {
        const char c = text[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

bool prepare(JsonDocument& document, NamedColor*& replacement) {
    if (const char* error = named_colors_validate(document.as<JsonObjectConst>())) {
        LOGW("Colors", "%s", error);
        return false;
    }
    replacement = nullptr;
    if (!document.size()) return true;
    replacement = static_cast<NamedColor*>(heap_caps_malloc(
        document.size() * sizeof(NamedColor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!replacement) {
        LOGE("Colors", "No PSRAM for named colors");
        return false;
    }
    size_t index = 0;
    for (JsonPairConst entry : document.as<JsonObjectConst>()) {
        strlcpy(replacement[index].name, entry.key().c_str(), sizeof(replacement[index].name));
        strlcpy(replacement[index].color, entry.value().as<const char*>(), sizeof(replacement[index].color));
        ++index;
    }
    return true;
}

void publish(NamedColor* replacement, size_t count) {
    portENTER_CRITICAL(&s_lock);
    NamedColor* previous = s_colors;
    s_colors = replacement;
    s_count = count;
    portEXIT_CRITICAL(&s_lock);
    heap_caps_free(previous);
}
}

const char* named_colors_validate(JsonObjectConst colors) {
    if (colors.isNull() || colors.size() > NAMED_COLOR_MAX_COUNT)
        return "Expected an object with at most 32 named colors";
    for (JsonPairConst entry : colors) {
        if (!named_color_name_valid(entry.key().c_str(), entry.key().size()) ||
            !valid_color(entry.value().as<const char*>()))
            return "Use names of 1-24 lowercase letters, digits, _ or -, and #RRGGBB values";
    }
    return nullptr;
}

bool named_colors_load(JsonDocument& document) {
    if (!Storage.exists(kPath)) {
        document.to<JsonObject>();
        return !document.overflowed();
    }
    File file = Storage.open(kPath, "r");
    if (!file || !file.size() || file.size() > 4096) {
        LOGE("Colors", "Cannot read named colors");
        return false;
    }
    const DeserializationError error = deserializeJson(document, file);
    file.close();
    if (error || !document.is<JsonObject>()) {
        LOGE("Colors", "Invalid named colors document");
        return false;
    }
    return true;
}

void named_colors_init() {
    BoundedPsramJsonAllocator allocator(NAMED_COLOR_JSON_BUDGET);
    JsonDocument document(&allocator);
    NamedColor* replacement = nullptr;
    if (named_colors_load(document) && prepare(document, replacement)) publish(replacement, document.size());
    else LOGE("Colors", "Named colors could not be loaded");
}

bool named_colors_save_raw(const uint8_t* data, size_t length) {
    if (s_writing.test_and_set()) {
        LOGW("Colors", "A palette save is already in progress");
        return false;
    }
    struct WriterRelease {
        ~WriterRelease() { s_writing.clear(); }
    } release;
    const StorageMutationGuard guard;
    if (!guard) return false;
    BoundedPsramJsonAllocator allocator(NAMED_COLOR_JSON_BUDGET);
    JsonDocument document(&allocator);
    const DeserializationError error = deserializeJson(document, data, length);
    NamedColor* replacement = nullptr;
    if (error || !prepare(document, replacement)) {
        LOGW("Colors", "Invalid palette or insufficient PSRAM");
        return false;
    }
    if (!storage_write_atomic(kPath, data, length)) {
        heap_caps_free(replacement);
        LOGE("Colors", "Failed to save named colors");
        return false;
    }
    publish(replacement, document.size());
    storage_publish_usage(false);
    return true;
}

bool named_color_get(const char* name, char* out, size_t capacity) {
    if (!name || !out || capacity < 8) return false;
    bool found = false;
    portENTER_CRITICAL(&s_lock);
    for (size_t i = 0; i < s_count; ++i) {
        if (strcmp(s_colors[i].name, name) != 0) continue;
        memcpy(out, s_colors[i].color, 8);
        found = true;
        break;
    }
    portEXIT_CRITICAL(&s_lock);
    return found;
}

#endif
