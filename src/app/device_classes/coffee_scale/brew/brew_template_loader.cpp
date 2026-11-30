#include "brew_template_loader.h"

#if HAS_SCALE

#include "brew_template_dsl.h"
#include "brew_templates.h"
#include "log_manager.h"
#include "storage.h"
#include <atomic>
#include <string.h>

#define TAG "BrewLoad"

namespace {
std::atomic_flag s_template_store_busy = ATOMIC_FLAG_INIT;

struct TemplateStoreLock {
    bool acquired = !s_template_store_busy.test_and_set(std::memory_order_acquire);
    ~TemplateStoreLock() {
        if (acquired) s_template_store_busy.clear(std::memory_order_release);
    }
};

bool valid_store_name(const char* name) {
    return name && name[0] && strlen(name) < 24 &&
           !strstr(name, "..") && !strchr(name, '/') && !strchr(name, '\\');
}
}

static bool load_templates(BrewTemplateRegistry& registry, const char* excluded_file) {
    File dir = Storage.open(BREW_TEMPLATE_DIR);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        if (!Storage.exists(BREW_TEMPLATE_DIR)) return true;
        LOGE(TAG, "Cannot read template directory");
        return false;
    }

    uint8_t loaded = 0;
    File entry = dir.openNextFile();
    while (entry) {
        const char* name = entry.name();
        const char* base = name ? strrchr(name, '/') : nullptr;
        base = base ? base + 1 : name;
        const size_t base_len = base ? strlen(base) : 0;
        const bool backup = base_len > 9 && !strcmp(base + base_len - 9, ".json.bak");
        const bool regular = base_len > 5 && !strcmp(base + base_len - 5, ".json");
        char canonical[80] = {};
        if (backup) {
            const size_t canonical_len = base_len - 4;
            if (canonical_len >= sizeof(canonical) - sizeof(BREW_TEMPLATE_DIR) - 1) {
                LOGE(TAG, "Template backup filename too long");
                entry.close();
                dir.close();
                return false;
            }
            snprintf(canonical, sizeof(canonical), BREW_TEMPLATE_DIR "/%.*s",
                     static_cast<int>(canonical_len), base);
        }
        const bool excluded = excluded_file && base &&
            (regular ? !strcmp(base, excluded_file)
                     : backup && strlen(excluded_file) == base_len - 4 &&
                       !strncmp(base, excluded_file, base_len - 4));
        if (entry.isDirectory() || (!regular && !backup) || excluded ||
            (backup && Storage.exists(canonical))) {
            entry.close();
            entry = dir.openNextFile();
            continue;
        }
        if (backup) LOGW(TAG, "Loading preserved template backup '%s'", name);

        size_t size = entry.size();
        if (size == 0 || size > 8192) {
            LOGW(TAG, "Invalid size for '%s' (size=%u)", name, (unsigned)size);
            entry.close();
            dir.close();
            return false;
        }

        // Read file into temporary buffer
        char* buf = new (std::nothrow) char[size + 1];
        if (!buf) {
            LOGE(TAG, "Alloc failed for '%s'", name);
            entry.close();
            dir.close();
            return false;
        }
        size_t bytes_read = entry.readBytes(buf, size);
        buf[bytes_read] = '\0';
        if (bytes_read != size) {
            LOGE(TAG, "Short read for '%s'", name);
            delete[] buf;
            entry.close();
            dir.close();
            return false;
        }

        // Parse
        BrewTemplate* tmpl = nullptr;
        BrewStage* stages = nullptr;
        char err[80] = {};
        int rc = brew_dsl_parse(buf, bytes_read, &tmpl, &stages, err, sizeof(err));
        delete[] buf;

        if (rc != BREW_DSL_OK) {
            LOGW(TAG, "Parse error in '%s': %s (rc=%d)", name, err, rc);
            entry.close();
            dir.close();
            return false;
        } else if (brew_template_registry_register(registry, tmpl)) {
            loaded++;
        } else {
            LOGW(TAG, "Cannot register template '%s'", tmpl->name);
            delete[] stages;
            delete tmpl;
            entry.close();
            dir.close();
            return false;
        }

        entry.close();
        entry = dir.openNextFile();
    }
    dir.close();

    if (loaded > 0) {
        LOGI(TAG, "Loaded %u dynamic template(s) from " BREW_TEMPLATE_DIR, (unsigned)loaded);
    }
    return true;
}

bool brew_template_loader_load(BrewTemplateRegistry& registry) {
    return load_templates(registry, nullptr);
}

const char* brew_template_store_error(BrewTemplateStoreResult result) {
    switch (result) {
        case BrewTemplateStoreResult::Invalid: return "Invalid template";
        case BrewTemplateStoreResult::NotFound: return "Template file not found";
        case BrewTemplateStoreResult::BuiltIn: return "Cannot delete a built-in template";
        case BrewTemplateStoreResult::Busy: return "Template store or storage is busy";
        case BrewTemplateStoreResult::StorageError: return "Template write or cleanup failed; repair storage and retry";
        case BrewTemplateStoreResult::RegistryError: return "Template registry could not be loaded";
        case BrewTemplateStoreResult::Ok: return "";
    }
    return "Template operation failed";
}

BrewTemplateStoreResult brew_template_store_save(const char* json, size_t length,
                                                  char* name, size_t name_size,
                                                  char* error, size_t error_size) {
    if (!json || !length || length > 8192 || !name || !name_size)
        return BrewTemplateStoreResult::Invalid;
    if (error && error_size) error[0] = '\0';
    BrewTemplate* tmpl = nullptr;
    BrewStage* stages = nullptr;
    if (brew_dsl_parse(json, length, &tmpl, &stages, error, error_size) != BREW_DSL_OK)
        return BrewTemplateStoreResult::Invalid;
    if (!valid_store_name(tmpl->name) || strlen(tmpl->name) >= name_size) {
        delete[] stages;
        delete tmpl;
        return BrewTemplateStoreResult::Invalid;
    }
    strlcpy(name, tmpl->name, name_size);

    TemplateStoreLock lock;
    if (!lock.acquired) {
        delete[] stages;
        delete tmpl;
        return BrewTemplateStoreResult::Busy;
    }
    const StorageMutationGuard guard;
    if (!guard) {
        delete[] stages;
        delete tmpl;
        return BrewTemplateStoreResult::Busy;
    }

    char filename[32], path[80];
    snprintf(filename, sizeof(filename), "%s.json", name);
    snprintf(path, sizeof(path), BREW_TEMPLATE_DIR "/%s", filename);
    if (!Storage.exists(BREW_TEMPLATE_DIR) && !Storage.mkdir(BREW_TEMPLATE_DIR)) {
        LOGE(TAG, "Cannot create template directory");
        delete[] stages;
        delete tmpl;
        return BrewTemplateStoreResult::StorageError;
    }

    BrewTemplateRegistry replacement;
    brew_template_registry_init(replacement);
    if (!load_templates(replacement, filename) ||
        !brew_template_registry_register(replacement, tmpl)) {
        brew_template_registry_clear(replacement);
        delete[] stages;
        delete tmpl;
        return BrewTemplateStoreResult::RegistryError;
    }
    if (!storage_write_atomic(path, reinterpret_cast<const uint8_t*>(json), length)) {
        LOGE(TAG, "Cannot replace template %s", path);
        brew_template_registry_clear(replacement);
        return BrewTemplateStoreResult::StorageError;
    }
    brew_template_registry_publish(replacement);
    storage_publish_usage();
    return BrewTemplateStoreResult::Ok;
}

BrewTemplateStoreResult brew_template_store_delete(const char* name, bool& reset_to_default) {
    reset_to_default = false;
    if (!valid_store_name(name)) return BrewTemplateStoreResult::Invalid;
    TemplateStoreLock lock;
    if (!lock.acquired) return BrewTemplateStoreResult::Busy;
    const StorageMutationGuard guard;
    if (!guard) return BrewTemplateStoreResult::Busy;
    char filename[32], path[80], backup[88];
    snprintf(filename, sizeof(filename), "%s.json", name);
    snprintf(path, sizeof(path), BREW_TEMPLATE_DIR "/%s", filename);
    snprintf(backup, sizeof(backup), "%s.bak", path);
    if (Storage.exists(backup)) {
        const bool recovered = Storage.exists(path) ? Storage.remove(backup) : Storage.rename(backup, path);
        if (!recovered) {
            LOGE(TAG, "Cannot recover template backup %s", backup);
            return BrewTemplateStoreResult::StorageError;
        }
    }
    if (!Storage.exists(path)) {
        BrewTemplateSummary summary;
        return brew_template_summary_find(name, summary) && !summary.is_dynamic
            ? BrewTemplateStoreResult::BuiltIn : BrewTemplateStoreResult::NotFound;
    }

    BrewTemplateRegistry replacement;
    brew_template_registry_init(replacement);
    if (!load_templates(replacement, filename)) {
        brew_template_registry_clear(replacement);
        return BrewTemplateStoreResult::RegistryError;
    }
    for (uint8_t i = 0; i < replacement.count; ++i) {
        const BrewTemplate* entry = replacement.entries[i];
        if (!strcmp(entry->name, name)) {
            reset_to_default = !entry->is_dynamic;
            break;
        }
    }
    if (!Storage.remove(path)) {
        LOGE(TAG, "Cannot delete template %s", path);
        brew_template_registry_clear(replacement);
        return BrewTemplateStoreResult::StorageError;
    }
    brew_template_registry_publish(replacement);
    storage_publish_usage();
    return BrewTemplateStoreResult::Ok;
}

#endif // HAS_SCALE
