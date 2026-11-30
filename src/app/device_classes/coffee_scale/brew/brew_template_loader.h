#pragma once

#include "board_config.h"
#include <stddef.h>

#if HAS_SCALE

struct BrewTemplateRegistry;

// Load all dynamic brew templates from /config/brew_templates/*.json on persistent storage.
// Each valid JSON file is parsed with brew_dsl_parse() and registered via
// the staging registry. Failure leaves ownership with the staging registry.
bool brew_template_loader_load(BrewTemplateRegistry& registry);

enum class BrewTemplateStoreResult {
    Ok,
    Invalid,
    NotFound,
    BuiltIn,
    Busy,
    StorageError,
    RegistryError
};

// Serialized, guarded filesystem changes followed by a thread-safe registry swap.
// Active brews retain their own template snapshots.
BrewTemplateStoreResult brew_template_store_save(const char* json, size_t length,
                                                  char* name, size_t name_size,
                                                  char* error, size_t error_size);
BrewTemplateStoreResult brew_template_store_delete(const char* name, bool& reset_to_default);
const char* brew_template_store_error(BrewTemplateStoreResult result);

// Persistent-storage directory used for template storage.
#define BREW_TEMPLATE_DIR "/config/brew_templates"

#endif // HAS_SCALE
