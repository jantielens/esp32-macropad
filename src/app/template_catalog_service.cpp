#include "template_catalog_service.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "log_manager.h"
#include "storage.h"

#include <atomic>
#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

#if defined(TEMPLATE_CATALOG_HOST_TEST)
#include <mutex>
namespace {
std::mutex catalog_mutex;
using CatalogLock = std::lock_guard<std::mutex>;
}
#else
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
namespace {
portMUX_TYPE catalog_mutex = portMUX_INITIALIZER_UNLOCKED;
class CatalogLock {
public:
    explicit CatalogLock(portMUX_TYPE& mutex) : mutex_(mutex) { portENTER_CRITICAL(&mutex_); }
    ~CatalogLock() { portEXIT_CRITICAL(&mutex_); }
private:
    portMUX_TYPE& mutex_;
};
}
#endif

struct TemplateCatalogGeneration {
    std::atomic<uint32_t> references{1};
    TemplateCatalog* catalog;
    uint32_t id;
};

namespace {
constexpr const char* catalog_path = "/config/templates.json";
constexpr const char* backup_path = "/config/templates.json.bak";
constexpr char empty_catalog[] = "{\"schema\":1,\"templates\":[]}";

TemplateCatalogState state = TemplateCatalogState::Initializing;
TemplateCatalogGeneration* active = nullptr;
TemplateCatalogGeneration* retiring = nullptr;
bool save_admitted = false;
bool save_executing = false;
uint32_t admission_id = 0;
bool selected_backup = false;
TemplateCatalogServiceResult unavailable_reason = TemplateCatalogServiceResult::Unavailable;

class SaveExecution {
public:
    ~SaveExecution() {
        CatalogLock lock(catalog_mutex);
        save_executing = false;
    }
};

TemplateCatalogGeneration* make_generation(TemplateCatalog* catalog, uint32_t id) {
    void* memory = heap_caps_malloc(sizeof(TemplateCatalogGeneration), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) return nullptr;
    return new (memory) TemplateCatalogGeneration{{1}, catalog, id};
}

void release_generation(TemplateCatalogGeneration* generation) {
    if (!generation) return;
    if (generation->references.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        template_catalog_destroy(generation->catalog);
        generation->~TemplateCatalogGeneration();
        heap_caps_free(generation);
    }
}

TemplateCatalogGeneration* detach_retired() {
    CatalogLock lock(catalog_mutex);
    if (!retiring || retiring->references.load(std::memory_order_acquire) != 1) return nullptr;
    TemplateCatalogGeneration* result = retiring;
    retiring = nullptr;
    return result;
}

enum class ReadResult : uint8_t { Missing, Invalid, OutOfMemory, Valid };

ReadResult read_catalog(const char* path, TemplateCatalog** output) {
    *output = nullptr;
    if (!Storage.exists(path)) return ReadResult::Missing;
    File file = Storage.open(path, "r");
    if (!file) return ReadResult::Invalid;
    const size_t length = file.size();
    if (!length || length > TEMPLATE_CATALOG_MAX_BYTES) {
        file.close();
        return ReadResult::Invalid;
    }
    char* data = static_cast<char*>(heap_caps_malloc(length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!data) {
        file.close();
        return ReadResult::OutOfMemory;
    }
    const size_t read = file.readBytes(data, length);
    file.close();
    if (read != length) {
        heap_caps_free(data);
        return ReadResult::Invalid;
    }
    TemplateCatalogError error;
    *output = template_catalog_prepare(data, length, &error);
    heap_caps_free(data);
    if (*output) return ReadResult::Valid;
    if (!strcmp(error.code, "out_of_memory")) return ReadResult::OutOfMemory;
    LOGW("Templates", "Invalid catalog at %s: %s (%s)", path, error.message, error.path);
    return ReadResult::Invalid;
}
}

void template_catalog_service_init() {
    if (!storage_mount()) {
        LOGE("Templates", "Catalog storage is unavailable");
        CatalogLock lock(catalog_mutex);
        state = TemplateCatalogState::Unavailable;
        return;
    }
    TemplateCatalog* catalog = nullptr;
    ReadResult primary = read_catalog(catalog_path, &catalog);
    bool backup_selected = false;
    if (primary != ReadResult::Valid && primary != ReadResult::OutOfMemory) {
        const ReadResult backup = read_catalog(backup_path, &catalog);
        if (backup == ReadResult::Valid) backup_selected = true;
        else if (backup == ReadResult::OutOfMemory) primary = ReadResult::OutOfMemory;
        else if (primary == ReadResult::Missing && backup == ReadResult::Missing) {
            TemplateCatalogError error;
            catalog = template_catalog_prepare(empty_catalog, sizeof(empty_catalog) - 1, &error);
            if (!catalog && !strcmp(error.code, "out_of_memory")) primary = ReadResult::OutOfMemory;
        }
    }
    if (!catalog) {
        LOGE("Templates", "Catalog unavailable%s", primary == ReadResult::OutOfMemory ? ": out of memory" : "");
        CatalogLock lock(catalog_mutex);
        state = TemplateCatalogState::Unavailable;
        unavailable_reason = primary == ReadResult::OutOfMemory
            ? TemplateCatalogServiceResult::OutOfMemory : TemplateCatalogServiceResult::Unavailable;
        return;
    }
    TemplateCatalogGeneration* generation = make_generation(catalog, 1);
    if (!generation) {
        template_catalog_destroy(catalog);
        LOGE("Templates", "Cannot allocate catalog generation");
        CatalogLock lock(catalog_mutex);
        state = TemplateCatalogState::Unavailable;
        unavailable_reason = TemplateCatalogServiceResult::OutOfMemory;
        return;
    }
    {
        CatalogLock lock(catalog_mutex);
        active = generation;
        selected_backup = backup_selected;
        state = TemplateCatalogState::Ready;
    }
}

void template_catalog_service_loop() { release_generation(detach_retired()); }

TemplateCatalogState template_catalog_service_state() {
    CatalogLock lock(catalog_mutex);
    return state;
}

uint32_t template_catalog_service_generation() {
    CatalogLock lock(catalog_mutex);
    return active ? active->id : 0;
}

TemplateCatalogGeneration* template_catalog_service_acquire() {
    CatalogLock lock(catalog_mutex);
    if (!active || state != TemplateCatalogState::Ready) return nullptr;
    active->references.fetch_add(1, std::memory_order_relaxed);
    return active;
}

void template_catalog_service_release(TemplateCatalogGeneration* generation) {
    release_generation(generation);
}

const TemplateCatalog* template_catalog_service_catalog(const TemplateCatalogGeneration* generation) {
    return generation ? generation->catalog : nullptr;
}

uint32_t template_catalog_service_generation_id(const TemplateCatalogGeneration* generation) {
    return generation ? generation->id : 0;
}

TemplateCatalogServiceResult template_catalog_service_begin_save(uint32_t* admission) {
    if (!admission) return TemplateCatalogServiceResult::Invalid;
    *admission = 0;
    release_generation(detach_retired());
    CatalogLock lock(catalog_mutex);
    if (state == TemplateCatalogState::Initializing) return TemplateCatalogServiceResult::Unavailable;
    if (save_admitted || retiring) return TemplateCatalogServiceResult::Busy;
    save_admitted = true;
    if (!++admission_id) ++admission_id;
    *admission = admission_id;
    return TemplateCatalogServiceResult::Ok;
}

bool template_catalog_service_end_save(uint32_t admission) {
    CatalogLock lock(catalog_mutex);
    if (!save_admitted || admission != admission_id || save_executing) return false;
    save_admitted = false;
    return true;
}

TemplateCatalogSaveResult template_catalog_service_save(uint32_t admission, const char* data, size_t length,
                                                         TemplateCatalogError* error) {
    bool recover_backup;
    uint32_t next;
    {
        CatalogLock lock(catalog_mutex);
        if (!save_admitted || admission != admission_id || save_executing || retiring)
            return {TemplateCatalogServiceResult::Busy, 0, false};
        save_executing = true;
        recover_backup = selected_backup;
        next = active ? active->id + 1 : 1;
        if (!next) next = 1;
    }
    SaveExecution execution;
    TemplateCatalogError local_error;
    TemplateCatalogError* detail = error ? error : &local_error;
    TemplateCatalog* catalog = template_catalog_prepare(data, length, detail);
    if (!catalog) {
        const bool out_of_memory = !strcmp(detail->code, "out_of_memory");
        return {out_of_memory ? TemplateCatalogServiceResult::OutOfMemory : TemplateCatalogServiceResult::Invalid, 0, false};
    }
    TemplateCatalogGeneration* candidate = make_generation(catalog, next);
    if (!candidate) {
        template_catalog_destroy(catalog);
        snprintf(detail->code, sizeof(detail->code), "%s", "out_of_memory");
        snprintf(detail->message, sizeof(detail->message), "%s", "Cannot allocate catalog generation");
        return {TemplateCatalogServiceResult::OutOfMemory, 0, false};
    }
    bool recovered = false;
    size_t prepared_length;
    const char* prepared_text = template_catalog_text(catalog, &prepared_length);
    const StorageReplaceResult result = storage_write_atomic_detailed(catalog_path,
        reinterpret_cast<const uint8_t*>(prepared_text), prepared_length, recover_backup, &recovered);
    if (recovered) {
        CatalogLock lock(catalog_mutex);
        selected_backup = false;
    }
    if (result != StorageReplaceResult::Committed && result != StorageReplaceResult::CommittedCleanupPending) {
        release_generation(candidate);
        if (result == StorageReplaceResult::ActivityBusy) return {TemplateCatalogServiceResult::ActivityBusy, 0, false};
        if (result == StorageReplaceResult::RecoveryFailed) return {TemplateCatalogServiceResult::RecoveryFailed, 0, false};
        return {TemplateCatalogServiceResult::StorageFailed, 0, false};
    }
    {
        CatalogLock lock(catalog_mutex);
        retiring = active;
        active = candidate;
        selected_backup = false;
        state = TemplateCatalogState::Ready;
    }
    return {TemplateCatalogServiceResult::Ok, next, result == StorageReplaceResult::CommittedCleanupPending};
}

TemplateCatalogServiceResult template_catalog_service_copy_document(char** data, size_t* length) {
    if (!data || !length) return TemplateCatalogServiceResult::Invalid;
    *data = nullptr;
    *length = 0;
    TemplateCatalogGeneration* generation = template_catalog_service_acquire();
    if (!generation) {
        CatalogLock lock(catalog_mutex);
        return state == TemplateCatalogState::Unavailable ? unavailable_reason
                                                          : TemplateCatalogServiceResult::Unavailable;
    }
    size_t size;
    const char* source = template_catalog_text(generation->catalog, &size);
    char* copy = static_cast<char*>(heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (copy) {
        memcpy(copy, source, size + 1);
        *data = copy;
        *length = size;
    }
    release_generation(generation);
    return copy ? TemplateCatalogServiceResult::Ok : TemplateCatalogServiceResult::OutOfMemory;
}

#if defined(TEMPLATE_CATALOG_HOST_TEST)
void template_catalog_service_reset_for_test() {
    TemplateCatalogGeneration* old_active;
    TemplateCatalogGeneration* old_retiring;
    {
        CatalogLock lock(catalog_mutex);
        old_active = active;
        old_retiring = retiring;
        active = retiring = nullptr;
        state = TemplateCatalogState::Initializing;
        save_admitted = false;
        save_executing = false;
        admission_id = 0;
        selected_backup = false;
        unavailable_reason = TemplateCatalogServiceResult::Unavailable;
    }
    release_generation(old_active);
    release_generation(old_retiring);
}
#endif

#endif
