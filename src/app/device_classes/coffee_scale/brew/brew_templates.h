#pragma once

#include "board_config.h"

#if HAS_SCALE

#include "brew_manager.h"

#define BREW_TEMPLATE_REGISTRY_MAX 16

struct BrewTemplateRegistry {
    const BrewTemplate* entries[BREW_TEMPLATE_REGISTRY_MAX];
    uint8_t count;
};

struct BrewTemplateSummary {
    char name[24];
    char display_name[48];
    char description[128];
    uint8_t stage_count;
    bool is_dynamic;
};

enum class BrewTemplateCopyResult : uint8_t {
    Ok,
    NotFound,
    Changed,
    InsufficientCapacity,
};

// ============================================================================
// Brew Template Registry
// ============================================================================
// Built-in templates are registered at startup via brew_templates_init().
// Staging registries own dynamic entries until published or cleared.
// On registration failure, the caller retains ownership.
void brew_template_registry_init(BrewTemplateRegistry& registry);
bool brew_template_registry_register(BrewTemplateRegistry& registry, const BrewTemplate* t);
void brew_template_registry_clear(BrewTemplateRegistry& registry);
// Thread-safe swap. Existing brews use independent copies of their templates.
void brew_template_registry_publish(BrewTemplateRegistry& registry);

// Iteration helpers for REST API / UI.
uint8_t brew_template_count();
bool brew_template_summary_copy(uint8_t index, BrewTemplateSummary& summary);
bool brew_template_summary_find(const char* name, BrewTemplateSummary& summary);
// Copies into caller-owned storage. Changed means the registry was replaced
// during the copy; the caller must discard the partial result.
BrewTemplateCopyResult brew_template_copy(const char* name, BrewTemplate& out,
                                          BrewStage* stages, uint8_t capacity);
uint32_t brew_template_revision();

// Register all built-in templates and load dynamic templates from persistent storage.
// Call once at startup.
void brew_templates_init();

#endif // HAS_SCALE
