#include "state_icon_config.h"
#if HAS_DISPLAY && HAS_STATE_ICON_WIDGET
#include "../pad_validate.h"
#include <esp_heap_caps.h>
#include <atomic>
#include <new>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace state_icon_config_impl {
struct Storage {
    std::atomic<uint32_t> references;
    StateIconConfig config;
};
static_assert(sizeof(Storage) == offsetof(Storage, config) + sizeof(StateIconConfig),
              "Mapping array must immediately follow configuration");
static_assert(sizeof(Storage) + STATE_ICON_MAX_MAPPINGS * sizeof(StateIconMapping) < 4096,
              "State icon configuration PSRAM budget");

Storage* storage(const uint8_t* data) {
    Storage* result = nullptr;
    memcpy(&result, data, sizeof(result));
    return result;
}

bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

bool number(const char* value, double& result) {
    const char* p = value;
    if (*p == '+' || *p == '-') ++p;
    unsigned digits = 0;
    while (*p >= '0' && *p <= '9') { ++p; ++digits; }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') { ++p; ++digits; }
    }
    if (!digits) return false;
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        const char* exponent = p;
        while (*p >= '0' && *p <= '9') ++p;
        if (p == exponent) return false;
    }
    if (*p) return false;
    result = strtod(value, nullptr);
    return isfinite(result);
}

bool equal(const char* left, const char* right) {
    double a, b;
    if (number(left, a) && number(right, b)) return a == b;
    // Match ASCII without depending on the device/browser locale.
    while (*left && *right) {
        const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
        if (fold(*left++) != fold(*right++)) return false;
    }
    return *left == *right;
}

bool decode(const char* input, StateIconMapping& row) {
    char* output = row.matches;
    row.token_count = 0;
    const char* p = input;
    do {
        while (space(*p)) ++p;
        char* start = output;
        if (*p == '"') {
            ++p;
            bool closed = false;
            while (*p) {
                if (*p == '"') {
                    if (p[1] == '"') { *output++ = '"'; p += 2; }
                    else { ++p; closed = true; break; }
                } else *output++ = *p++;
            }
            if (!closed) return false;
            while (space(*p)) ++p;
            if (*p && *p != ',') return false;
        } else {
            while (*p && *p != ',') {
                if (*p == '"') return false;
                *output++ = *p++;
            }
        }
        while (output > start && space(output[-1])) --output;
        char* trimmed = start;
        while (trimmed < output && space(*trimmed)) ++trimmed;
        const size_t length = output - trimmed;
        if (!length) return false;
        memmove(start, trimmed, length);
        output = start + length;
        *output++ = '\0';
        ++row.token_count;
        if (!*p) break;
        ++p;
    } while (true);
    return true;
}

const char* load(JsonObjectConst button, Storage** result) {
    *result = nullptr;
    JsonVariantConst entries = button["widget_state_icon_mappings"];
    if (!entries.is<JsonArrayConst>() || entries.size() < 1 || entries.size() > STATE_ICON_MAX_MAPPINGS)
        return "State icon requires 1 to 16 icon mappings";
    if (button.containsKey("widget_state_icon_size_pct") &&
        (!button["widget_state_icon_size_pct"].is<unsigned>() ||
         button["widget_state_icon_size_pct"].as<unsigned>() > 100U))
        return "State icon size is out of range";
    for (const char* name : {"widget_data_binding", "widget_state_icon_color"}) {
        if (button.containsKey(name) && (!button[name].is<const char*>() ||
            button[name].as<JsonString>().size() >= CONFIG_LABEL_MAX_LEN ||
            strlen(button[name].as<const char*>()) != button[name].as<JsonString>().size()))
            return "State icon source and color must be strings of at most 191 bytes";
    }
    const char* color = button["widget_state_icon_color"] | "";
    uint32_t rgb;
    if (*color && strcmp(color, "auto") && !strchr(color, '[') && !parse_hex_color(color, &rgb))
        return "State icon color must be auto, hex or a binding";
    void* memory = heap_caps_malloc(sizeof(Storage) + entries.size() * sizeof(StateIconMapping),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) return "State icon PSRAM allocation failed";
    auto* owner = new (memory) Storage{};
    *result = owner;
    owner->references.store(1, std::memory_order_relaxed);
    auto& config = owner->config;
    config.count = entries.size();
    config.size_pct = button["widget_state_icon_size_pct"] | 0;
    strlcpy(config.color, color, sizeof(config.color));
    auto* rows = reinterpret_cast<StateIconMapping*>(&config + 1);
    for (uint8_t i = 0; i < config.count; ++i) {
        new (&rows[i]) StateIconMapping{};
        JsonObjectConst mapping = entries[i].as<JsonObjectConst>();
        if (mapping.size() != 2 || !mapping.containsKey("values") || !mapping.containsKey("icon"))
            return "State icon mappings contain only values and icon";
        const JsonString text = mapping["values"].as<JsonString>();
        if (!mapping["values"].is<const char*>() || text.size() >= STATE_ICON_MATCH_BYTES ||
            strlen(text.c_str()) != text.size() || !decode(text.c_str(), rows[i]))
            return "Matching values contain empty tokens, malformed quotes or exceed 191 bytes";
        if (!mapping["icon"].is<JsonObjectConst>()) return "Each State icon mapping requires an icon";
        JsonObjectConst icon = mapping["icon"];
        const char* error = pad_validate_icon_metadata(icon);
        if (error) return error;
        strlcpy(rows[i].source, icon["source_id"] | "", sizeof(rows[i].source));
        rows[i].mono = !strcmp(icon["kind"] | "", "mono");
        const char* token = rows[i].matches;
        for (uint8_t t = 0; t < rows[i].token_count; ++t) {
            for (uint8_t previous = 0; previous <= i; ++previous) {
                const char* other = rows[previous].matches;
                const uint8_t count = previous == i ? t : rows[previous].token_count;
                for (uint8_t n = 0; n < count; ++n) {
                    if (equal(token, other)) return "Matching values must not overlap within or across mappings";
                    other += strlen(other) + 1;
                }
            }
            token += strlen(token) + 1;
        }
    }
    return nullptr;
}

void free_storage(Storage* owner) {
    if (owner) { owner->~Storage(); heap_caps_free(owner); }
}
}

const char* state_icon_validate(JsonObjectConst button) {
    state_icon_config_impl::Storage* owner;
    const char* error = state_icon_config_impl::load(button, &owner);
    state_icon_config_impl::free_storage(owner);
    return error;
}

bool state_icon_parse(const JsonObject& button, uint8_t* data) {
    state_icon_config_impl::Storage* owner;
    if (state_icon_config_impl::load(button, &owner)) {
        state_icon_config_impl::free_storage(owner);
        return false;
    }
    memcpy(data, &owner, sizeof(owner));
    return true;
}

void state_icon_retain(uint8_t* data) {
    auto* owner = state_icon_config_impl::storage(data);
    if (owner) owner->references.fetch_add(1, std::memory_order_relaxed);
}

void state_icon_release(uint8_t* data) {
    auto* owner = state_icon_config_impl::storage(data);
    memset(data, 0, sizeof(owner));
    if (owner && owner->references.fetch_sub(1, std::memory_order_acq_rel) == 1)
        state_icon_config_impl::free_storage(owner);
}

const StateIconConfig* state_icon_config(const uint8_t* data) {
    const auto* owner = state_icon_config_impl::storage(data);
    return owner ? &owner->config : nullptr;
}

int state_icon_match(const StateIconConfig* config, const char* value) {
    if (!config || !value) return -1;
    while (state_icon_config_impl::space(*value)) ++value;
    const size_t length = strlen(value);
    if (length >= STATE_ICON_MATCH_BYTES) return -1;
    char trimmed[STATE_ICON_MATCH_BYTES];
    memcpy(trimmed, value, length + 1);
    size_t end = length;
    while (end && state_icon_config_impl::space(trimmed[end - 1])) trimmed[--end] = '\0';
    if (!end) return -1;
    for (uint8_t i = 0; i < config->count; ++i) {
        const auto& row = config->mappings()[i];
        const char* token = row.matches;
        for (uint8_t t = 0; t < row.token_count; ++t) {
            if (state_icon_config_impl::equal(trimmed, token)) return i;
            token += strlen(token) + 1;
        }
    }
    return -1;
}

void state_icon_visit(const uint8_t* data, WidgetResourceVisitor visitor, void* context) {
    const auto* config = state_icon_config(data);
    if (!config || !visitor) return;
    visitor(WidgetResourceKind::Binding, "widget_state_icon_color", 0, config->color, context);
    for (uint8_t i = 0; i < config->count; ++i) {
        const auto& mapping = config->mappings()[i];
        visitor(mapping.mono ? WidgetResourceKind::MonoIcon : WidgetResourceKind::ColorIcon,
                "widget_state_icon_mappings", i + 1, mapping.source, context);
    }
}

void state_icon_visit_metadata(JsonObjectConst button, WidgetIconMetadataVisitor visitor, void* context) {
    JsonArrayConst rows = button["widget_state_icon_mappings"];
    for (uint8_t i = 0; i < rows.size() && i < STATE_ICON_MAX_MAPPINGS; ++i)
        if (rows[i]["icon"].is<JsonObjectConst>()) visitor(i + 1, rows[i]["icon"], context);
}
#endif
