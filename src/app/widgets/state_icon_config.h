#pragma once
#include "../board_config.h"

#if HAS_DISPLAY && HAS_STATE_ICON_WIDGET
#include "widget_registry.h"

// Sixteen rows cost <4 KiB of PSRAM/config and bound the number of cached PNGs.
constexpr uint8_t STATE_ICON_MAX_MAPPINGS = 16;
constexpr size_t STATE_ICON_MATCH_BYTES = 192;

struct StateIconMapping {
    char matches[STATE_ICON_MATCH_BYTES]; // Decoded, trimmed, NUL-separated CSV tokens.
    char source[CONFIG_ICON_SOURCE_ID_MAX_LEN];
    uint8_t token_count;
    bool mono;
};

struct alignas(4) StateIconConfig {
    char color[CONFIG_COLOR_MAX_LEN];
    uint8_t count;
    uint8_t size_pct;
    const StateIconMapping* mappings() const {
        return reinterpret_cast<const StateIconMapping*>(this + 1);
    }
};

const char* state_icon_validate(JsonObjectConst button);
bool state_icon_parse(const JsonObject& button, uint8_t* data);
void state_icon_retain(uint8_t* data);
void state_icon_release(uint8_t* data);
const StateIconConfig* state_icon_config(const uint8_t* data);
int state_icon_match(const StateIconConfig* config, const char* value);
void state_icon_visit(const uint8_t* data, WidgetResourceVisitor visitor, void* context);
void state_icon_visit_metadata(JsonObjectConst button, WidgetIconMetadataVisitor visitor, void* context);
#endif
