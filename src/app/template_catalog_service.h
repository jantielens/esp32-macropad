#pragma once

#include "template_catalog.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include <stdint.h>

enum class TemplateCatalogState : uint8_t { Initializing, Ready, Unavailable };
enum class TemplateCatalogServiceResult : uint8_t {
    Ok, Busy, ActivityBusy, Invalid, OutOfMemory, Unavailable, StorageFailed, RecoveryFailed
};

struct TemplateCatalogGeneration;
struct TemplateCatalogSaveResult {
    TemplateCatalogServiceResult result = TemplateCatalogServiceResult::Unavailable;
    uint32_t generation = 0;
    bool backup_cleanup_pending = false;
};

void template_catalog_service_init();
void template_catalog_service_loop();
TemplateCatalogState template_catalog_service_state();
uint32_t template_catalog_service_generation();

// Each successful acquire must be released, including repeated acquisitions.
TemplateCatalogGeneration* template_catalog_service_acquire();
void template_catalog_service_release(TemplateCatalogGeneration* generation);
const TemplateCatalog* template_catalog_service_catalog(const TemplateCatalogGeneration* generation);
uint32_t template_catalog_service_generation_id(const TemplateCatalogGeneration* generation);

// Admission is retained by the caller through validation, commit, and cleanup.
TemplateCatalogServiceResult template_catalog_service_begin_save(uint32_t* admission);
bool template_catalog_service_end_save(uint32_t admission);
TemplateCatalogSaveResult template_catalog_service_save(uint32_t admission, const char* data, size_t length,
                                                         TemplateCatalogError* error);
// The caller owns the returned PSRAM allocation and frees it with heap_caps_free.
TemplateCatalogServiceResult template_catalog_service_copy_document(char** data, size_t* length);

#if defined(TEMPLATE_CATALOG_HOST_TEST)
void template_catalog_service_reset_for_test();
#endif

#endif
