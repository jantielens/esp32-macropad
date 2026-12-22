#pragma once

#include "board_config.h"

#if HAS_SOUND_PLAYER

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// Maximum sound filename length (without path or extension)
#define SOUND_NAME_MAX_LEN 32

// Maximum file size accepted for upload (512 KB)
#define SOUND_MAX_FILE_SIZE (512 * 1024)

#ifdef __cplusplus
extern "C" {
#endif

// Initialize the sound store. Creates /sounds/ directory if needed.
void sound_store_init();

// Check if a sound file exists by name (without extension).
bool sound_store_exists(const char* name);

// Build the full filesystem path for a sound file.
// out must be at least 48 bytes. Returns out for convenience.
char* sound_store_path(const char* name, char* out, size_t out_len);

// Validate a sound name: alphanumeric, underscore, hyphen, 1..SOUND_NAME_MAX_LEN-1
bool sound_store_validate_name(const char* name);

#ifdef __cplusplus
}
#endif

#endif // HAS_SOUND_PLAYER
