#pragma once

#include "board_config.h"

#if HAS_SCALE

#include "brew_manager.h"
#include <stdint.h>
#include <stdbool.h>

// ============================================================================
// Brew Log — persistent storage for brew reports
// ============================================================================
// Files stored at /brews/NNNN.json (zero-padded 4-digit ID).
// Next ID tracked in NVS via Preferences (uint16_t).
// Auto-evicts oldest brew when count exceeds BREW_LOG_MAX_BREWS.

#define BREW_LOG_MAX_BREWS      200
#define BREW_LOG_DIR            "/brews"

#ifdef __cplusplus
extern "C" {
#endif

// Initialize the Coffee Scale brew-log NVS counter and its storage directory.
// Call once after the Storage facade has mounted.
void brew_log_init();

// Save a completed brew.
// tmpl is the active template at brew time (snapshot of targets is embedded
// in the report so it stays self-contained). May be nullptr for free-pour.
// dose_weight is written as the "dose" field when > 0 (omitted otherwise).
// markers and captures are written as additional JSON arrays/fields.
// Returns the assigned brew ID, or 0 on failure. When deferred is supplied,
// denied storage admission sets it to true so the owner can retry later.
// The caller retains ownership of every supplied buffer.
uint16_t brew_log_save(uint32_t elapsed_ms, float final_weight,
                       const BrewTemplate* tmpl, float dose_weight,
                       const BrewSample* series, uint16_t sample_count,
                       const BrewMarker* markers, uint8_t marker_count,
                       const BrewCapture* captures, uint8_t capture_count,
                       bool* deferred = nullptr);

// Collect the newest IDs first, including across 16-bit ID wrap.
bool brew_log_list_ids(uint16_t* ids, uint16_t capacity, uint16_t* count, bool* truncated);
uint32_t brew_log_revision();

enum class BrewLogDeleteResult : uint8_t {
    Ok,
    NotFound,
    Unavailable,
    Failed,
};

// Delete operations are serialized with report saves and imports.
BrewLogDeleteResult brew_log_delete(uint16_t id);
BrewLogDeleteResult brew_log_clear(uint16_t* removed);

// Import a raw brew JSON blob (from export). Assigns a new ID and writes it to persistent storage.
// Returns the assigned brew ID, or 0 on failure.
uint16_t brew_log_import_raw(const char* json, size_t json_len);

#ifdef __cplusplus
}
#endif

#endif // HAS_SCALE
