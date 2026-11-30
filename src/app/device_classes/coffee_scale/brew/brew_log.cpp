#include "brew_log.h"

#if HAS_SCALE

#include "log_manager.h"
#include "storage.h"
#include "brew_history.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <atomic>
#include <math.h>
#include <stdarg.h>
#include <time.h>

#define TAG "BrewLog"

#define BREW_LOG_NVS_NAMESPACE  "brew_log"
#define BREW_LOG_NVS_KEY_NEXT   "next_id"

static Preferences s_prefs;
static SemaphoreHandle_t s_brew_log_mutex = nullptr;
static bool s_brew_log_ready = false;
static std::atomic<uint32_t> s_brew_log_revision{0};

// ============================================================================
// Helpers
// ============================================================================

class BrewLogLock {
public:
    BrewLogLock() : held_(s_brew_log_mutex && xSemaphoreTake(s_brew_log_mutex, portMAX_DELAY) == pdTRUE) {}
    ~BrewLogLock() { if (held_) xSemaphoreGive(s_brew_log_mutex); }
    explicit operator bool() const { return held_; }
private:
    bool held_;
};

class BrewLogWriter {
public:
    explicit BrewLogWriter(File& file) : file_(file) {}
    void write(const uint8_t* data, size_t length) {
        if (!ok_) return;
        if (file_.write(data, length) != length) { ok_ = false; return; }
        for (size_t i = 0; i < length; ++i) hash_ = (hash_ ^ data[i]) * 16777619u;
        size_ += length;
    }
    void print(const char* text) { write(reinterpret_cast<const uint8_t*>(text), strlen(text)); }
    void print(char ch) { write(reinterpret_cast<const uint8_t*>(&ch), 1); }
    void printf(const char* format, ...) {
        char buffer[192];
        va_list args;
        va_start(args, format);
        const int length = vsnprintf(buffer, sizeof(buffer), format, args);
        va_end(args);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(buffer)) { ok_ = false; return; }
        write(reinterpret_cast<const uint8_t*>(buffer), static_cast<size_t>(length));
    }
    bool verify(const char* path) {
        file_.flush();
        file_.close();
        if (!ok_) return false;
        File check = Storage.open(path, "r");
        if (!check || check.size() != size_) {
            if (check) check.close();
            return false;
        }
        uint8_t buffer[256];
        size_t remaining = size_;
        uint32_t hash = 2166136261u;
        while (remaining) {
            size_t wanted = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
            size_t n = check.readBytes(reinterpret_cast<char*>(buffer), wanted);
            if (n != wanted) { check.close(); return false; }
            for (size_t i = 0; i < n; ++i) hash = (hash ^ buffer[i]) * 16777619u;
            remaining -= n;
        }
        check.close();
        return hash == hash_;
    }
private:
    File& file_;
    size_t size_ = 0;
    uint32_t hash_ = 2166136261u;
    bool ok_ = true;
};

static void write_json_string(BrewLogWriter& f, const char* s) {
    f.print('"');
    while (*s) {
        const unsigned char ch = static_cast<unsigned char>(*s++);
        if (ch == '"' || ch == '\\') {
            f.print('\\');
            f.print(static_cast<char>(ch));
        } else if (ch < 0x20) {
            f.printf("\\u%04x", static_cast<unsigned>(ch));
        } else {
            f.print(static_cast<char>(ch));
        }
    }
    f.print('"');
}

static void brew_log_path(uint16_t id, char* buf, size_t len) {
    snprintf(buf, len, "%s/%04u.json", BREW_LOG_DIR, (unsigned)id);
}

static bool ensure_brew_log_dir() {
    if (Storage.exists(BREW_LOG_DIR)) return true;
    if (Storage.mkdir(BREW_LOG_DIR)) return true;
    LOGE(TAG, "Failed to create %s", BREW_LOG_DIR);
    return false;
}

static uint16_t next_id() {
    return s_prefs.getUShort(BREW_LOG_NVS_KEY_NEXT, 1);
}

void brew_log_init() {
    if (!s_brew_log_mutex) s_brew_log_mutex = xSemaphoreCreateMutex();
    if (!s_brew_log_mutex) {
        LOGE(TAG, "Failed to create brew log mutex");
        return;
    }
    const BrewLogLock lock;
    if (!lock) return;
    s_brew_log_ready = false;
    s_prefs.end();
    if (!s_prefs.begin(BREW_LOG_NVS_NAMESPACE, false)) {
        LOGE(TAG, "Failed to open NVS namespace");
        return;
    }
    s_brew_log_ready = true;
    const StorageMutationGuard guard;
    if (guard) ensure_brew_log_dir();
}

static bool brew_log_scan(uint16_t* count, uint16_t* oldest) {
    File dir = Storage.open(BREW_LOG_DIR);
    if (!dir || !dir.isDirectory()) {
        LOGE(TAG, "Cannot read brew directory");
        if (dir) dir.close();
        return false;
    }

    *count = 0;
    *oldest = 0;
    const uint16_t stored_next = next_id();
    const uint16_t next = stored_next ? stored_next : 1;
    uint32_t oldest_age = 0;
    File f = dir.openNextFile();
    while (f) {
        uint16_t id = 0;
        if (!f.isDirectory() && brew_history_parse_id(f.name(), &id)) {
            ++*count;
            const uint32_t age = (static_cast<uint32_t>(next) + UINT16_MAX - id) % UINT16_MAX;
            if (!*oldest || age > oldest_age) {
                *oldest = id;
                oldest_age = age;
            }
        }
        f = dir.openNextFile();
    }
    dir.close();
    return true;
}

static uint16_t brew_log_unused_id() {
    uint16_t id = next_id();
    if (!id) id = 1;
    for (unsigned i = 0; i <= BREW_LOG_MAX_BREWS; ++i) {
        char path[32];
        brew_log_path(id, path, sizeof(path));
        if (!Storage.exists(path)) return id;
        id = id == UINT16_MAX ? 1 : id + 1;
    }
    LOGE(TAG, "No available brew ID in bounded search");
    return 0;
}

static bool brew_log_remove_incomplete(const char* path) {
    if (Storage.exists(path) && !Storage.remove(path)) {
        LOGE(TAG, "Failed to remove incomplete file %s", path);
        return false;
    }
    return true;
}

static bool brew_log_commit(uint16_t id, const char* temporary, const char* path,
                            BrewLogWriter& writer) {
    if (!writer.verify(temporary)) {
        LOGE(TAG, "Brew %u write verification failed", (unsigned)id);
        brew_log_remove_incomplete(temporary);
        return false;
    }
    // Reserve before publication. Failed commits may leave an ID gap, but a
    // visible report never needs rollback for an NVS failure.
    const uint16_t following = id == UINT16_MAX ? 1 : id + 1;
    if (s_prefs.putUShort(BREW_LOG_NVS_KEY_NEXT, following) != sizeof(uint16_t)) {
        LOGE(TAG, "Brew %u ID update failed", (unsigned)id);
        brew_log_remove_incomplete(temporary);
        return false;
    }
    if (Storage.exists(path) || !Storage.rename(temporary, path)) {
        LOGE(TAG, "Brew %u commit failed", (unsigned)id);
        brew_log_remove_incomplete(temporary);
        return false;
    }
    s_brew_log_revision.fetch_add(1, std::memory_order_relaxed);
    return true;
}

static void brew_log_trim() {
    uint16_t count, oldest_id;
    while (brew_log_scan(&count, &oldest_id) && count > BREW_LOG_MAX_BREWS) {
        char oldest[32];
        brew_log_path(oldest_id, oldest, sizeof(oldest));
        if (!Storage.remove(oldest)) {
            LOGW(TAG, "Brew saved; retention cleanup failed for %u", (unsigned)oldest_id);
            return;
        }
        LOGI(TAG, "Evicted brew %u", (unsigned)oldest_id);
        s_brew_log_revision.fetch_add(1, std::memory_order_relaxed);
    }
}

// ============================================================================
// Save
// ============================================================================

uint16_t brew_log_save(uint32_t elapsed_ms, float final_weight,
                       const BrewTemplate* tmpl, float dose_weight,
                       const BrewSample* series, uint16_t sample_count,
                       const BrewMarker* markers, uint8_t marker_count,
                       const BrewCapture* captures, uint8_t capture_count, bool* deferred) {
    if (deferred) *deferred = false;
    const BrewLogLock lock;
    if (!lock || !s_brew_log_ready) {
        LOGE(TAG, "Brew log is not initialized");
        return 0;
    }
    const StorageMutationGuard guard;
    if (!guard) {
        if (deferred) *deferred = true;
        return 0;
    }
    if ((sample_count && !series) || (marker_count && !markers) || (capture_count && !captures) ||
        (tmpl && tmpl->stage_count && !tmpl->stages)) {
        LOGE(TAG, "Invalid brew report");
        return 0;
    }
    if (!isfinite(final_weight) || !isfinite(dose_weight) ||
        (dose_weight > 0.0f && !isfinite(final_weight / dose_weight))) {
        LOGE(TAG, "Non-finite brew measurements");
        return 0;
    }
    for (uint16_t i = 0; i < sample_count; ++i) {
        if (!isfinite(series[i].weight) || !isfinite(series[i].flow)) {
            LOGE(TAG, "Non-finite brew sample");
            return 0;
        }
    }
    for (uint8_t i = 0; i < capture_count; ++i) {
        if (!isfinite(captures[i].value)) {
            LOGE(TAG, "Non-finite brew capture");
            return 0;
        }
    }
    if (tmpl) {
        for (uint8_t i = 0; i < tmpl->stage_count; ++i) {
            if (!isfinite(tmpl->stages[i].target_weight) || !isfinite(tmpl->stages[i].target_flow_rate)) {
                LOGE(TAG, "Non-finite brew target");
                return 0;
            }
        }
    }
    const char* template_name = tmpl ? tmpl->name : "free_pour";
    if (!ensure_brew_log_dir()) return 0;

    uint16_t id = brew_log_unused_id();
    if (!id) return 0;
    char path[32], temporary[40];
    brew_log_path(id, path, sizeof(path));
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if (Storage.exists(temporary) && !Storage.remove(temporary)) {
        LOGE(TAG, "Cannot remove stale %s", temporary);
        return 0;
    }

    // Get timestamp (epoch seconds, 0 if NTP not synced)
    time_t now = 0;
    time(&now);
    // If time is before 2024, NTP hasn't synced
    uint32_t ts = (now > 1704067200) ? (uint32_t)now : 0;

    File file = Storage.open(temporary, "w");
    if (!file) {
        LOGE(TAG, "Failed to open %s for writing", temporary);
        return 0;
    }
    BrewLogWriter f(file);

    // Write JSON manually for memory efficiency (series can be large)
    f.print("{\"v\":2,\"fields\":[");
    if (template_name && template_name[0]) {
        f.print("{\"key\":\"template\",\"label\":\"Template\",\"value\":");
        write_json_string(f, template_name);
        f.print(",\"format\":\"text\"},");
    } else {
        f.print("{\"key\":\"template\",\"label\":\"Template\",\"value\":\"free_pour\",\"format\":\"text\"},");
    }
    f.printf("{\"key\":\"ts\",\"label\":\"Date\",\"value\":%lu,\"format\":\"datetime\"},", (unsigned long)ts);
    f.printf("{\"key\":\"duration\",\"label\":\"Duration\",\"value\":%lu,\"unit\":\"ms\",\"format\":\"duration\"},", (unsigned long)elapsed_ms);

    // Use integer part check for cleaner output
    f.printf("{\"key\":\"water\",\"label\":\"Water\",\"value\":%.1f,\"unit\":\"g\",\"format\":\"number\"}", final_weight);

    if (dose_weight > 0.0f) {
        f.printf(",{\"key\":\"dose\",\"label\":\"Dose\",\"value\":%.1f,\"unit\":\"g\",\"format\":\"number\"}", dose_weight);
        float ratio = final_weight / dose_weight;
        f.printf(",{\"key\":\"ratio\",\"label\":\"Ratio\",\"value\":%.1f,\"format\":\"number\"}", ratio);
    }

    // Write named captures as additional fields
    for (uint8_t i = 0; i < capture_count; i++) {
        const BrewCapture& c = captures[i];
        f.print(",{\"key\":");
        write_json_string(f, c.key);
        f.print(",\"label\":");
        write_json_string(f, c.label);
        f.printf(",\"value\":%.1f", c.value);
        if (c.unit[0]) {
            f.print(",\"unit\":");
            write_json_string(f, c.unit);
        }
        f.print(",\"format\":\"number\"}");
    }

    f.print("],");

    // Write markers
    f.print("\"markers\":[");
    for (uint8_t i = 0; i < marker_count; i++) {
        if (i > 0) f.print(',');
        f.printf("{\"t\":%u,\"label\":", (unsigned)markers[i].sample_index);
        write_json_string(f, markers[i].label);
        f.print('}');
    }
    f.print("],");

    // Write series
    f.print("\"series\":{\"interval_ms\":1000,\"weight\":[");

    for (uint16_t i = 0; i < sample_count; i++) {
        if (i > 0) f.print(',');
        f.printf("%.1f", series[i].weight);
    }

    f.print("],\"flow\":[");

    for (uint16_t i = 0; i < sample_count; i++) {
        if (i > 0) f.print(',');
        f.printf("%.2f", series[i].flow);
    }

    f.print("]}");

    // Write template snapshot (targets, display name, description)
    if (tmpl) {
        f.print(",\"template_info\":{\"display_name\":");
        write_json_string(f, tmpl->display_name);
        if (tmpl->description[0]) {
            f.print(",\"description\":");
            write_json_string(f, tmpl->description);
        }
        // Write per-stage targets (only stages with non-zero targets)
        bool has_targets = false;
        for (uint8_t i = 0; i < tmpl->stage_count; i++) {
            const BrewStage& st = tmpl->stages[i];
            if (st.target_weight > 0 || st.target_flow_rate > 0 || st.target_time_ms > 0) {
                has_targets = true;
                break;
            }
        }
        if (has_targets) {
            f.print(",\"targets\":{");
            bool first = true;
            for (uint8_t i = 0; i < tmpl->stage_count; i++) {
                const BrewStage& st = tmpl->stages[i];
                if (st.target_weight <= 0 && st.target_flow_rate <= 0 && st.target_time_ms == 0) continue;
                if (!first) f.print(',');
                first = false;
                write_json_string(f, st.name);
                f.print(":{");
                bool first_f = true;
                if (st.target_weight > 0) {
                    f.printf("\"weight\":%.1f", st.target_weight);
                    first_f = false;
                }
                if (st.target_flow_rate > 0) {
                    if (!first_f) f.print(',');
                    f.printf("\"flow_rate\":%.1f", st.target_flow_rate);
                    first_f = false;
                }
                if (st.target_time_ms > 0) {
                    if (!first_f) f.print(',');
                    f.printf("\"time_s\":%u", (unsigned)(st.target_time_ms / 1000));
                    first_f = false;
                }
                if (st.capture_key[0]) {
                    if (!first_f) f.print(',');
                    f.print("\"capture_key\":");
                    write_json_string(f, st.capture_key);
                }
                f.print('}');
            }
            f.print('}');  // close targets
        }

        // Write field_targets: flat map from field key → target weight.
        // Makes it trivial for the UI to show "actual vs target" per field.
        {
            f.print(",\"field_targets\":{");
            bool ft_first = true;
            float water_target = 0;
            for (uint8_t i = 0; i < tmpl->stage_count; i++) {
                const BrewStage& st = tmpl->stages[i];
                if (st.target_weight <= 0) continue;
                // Dose stage (legacy EFFECT_CAPTURE_DOSE)
                if (st.on_exit & EFFECT_CAPTURE_DOSE) {
                    if (!ft_first) f.print(',');
                    ft_first = false;
                    f.printf("\"dose\":%.1f", st.target_weight);
                }
                // Named capture stages (EFFECT_CAPTURE_WEIGHT with capture_key)
                if ((st.on_exit & EFFECT_CAPTURE_WEIGHT) && st.capture_key[0]) {
                    if (!ft_first) f.print(',');
                    ft_first = false;
                    write_json_string(f, st.capture_key);
                    f.printf(":%.1f", st.target_weight);
                }
                // Track highest weight target as the total water target
                if (st.target_weight > water_target) water_target = st.target_weight;
            }
            if (water_target > 0) {
                if (!ft_first) f.print(',');
                f.printf("\"water\":%.1f", water_target);
            }
            f.print('}');
        }

        f.print('}');  // close template_info
    }

    f.print("}");
    if (!brew_log_commit(id, temporary, path, f)) return 0;

    brew_log_trim();
    storage_publish_usage();

    LOGI(TAG, "Saved brew %u [%s]: %.1fg in %lums, %u samples",
         (unsigned)id, template_name ? template_name : "free_pour",
         final_weight, (unsigned long)elapsed_ms,
         (unsigned)sample_count);

    return id;
}

uint32_t brew_log_revision() {
    return s_brew_log_revision.load(std::memory_order_relaxed);
}

bool brew_log_list_ids(uint16_t* ids, uint16_t capacity, uint16_t* count, bool* truncated) {
    if (!ids || !capacity || !count || !truncated) return false;
    *count = 0;
    *truncated = false;
    const BrewLogLock lock;
    if (!lock || !s_brew_log_ready) {
        LOGE(TAG, "Brew log is not initialized");
        return false;
    }
    File dir = Storage.open(BREW_LOG_DIR);
    if (!dir || !dir.isDirectory()) {
        if (dir || Storage.exists(BREW_LOG_DIR)) {
            if (dir) dir.close();
            LOGE(TAG, "Cannot read brew directory");
            return false;
        }
        return true;
    }
    const uint16_t stored_next = next_id();
    const uint16_t next = stored_next ? stored_next : 1;
    File file = dir.openNextFile();
    while (file) {
        uint16_t id;
        if (!file.isDirectory() && brew_history_parse_id(file.name(), &id)) {
            const uint32_t age = (static_cast<uint32_t>(next) + UINT16_MAX - id) % UINT16_MAX;
            uint16_t pos = 0;
            while (pos < *count &&
                   (static_cast<uint32_t>(next) + UINT16_MAX - ids[pos]) % UINT16_MAX <= age) ++pos;
            if (*count == capacity) *truncated = true;
            else ++*count;
            if (pos < *count) {
                for (uint16_t i = *count - 1; i > pos; --i) ids[i] = ids[i - 1];
                ids[pos] = id;
            }
        }
        file = dir.openNextFile();
    }
    dir.close();
    return true;
}

static BrewLogDeleteResult brew_log_delete_locked(uint16_t id) {
    char path[32];
    brew_log_path(id, path, sizeof(path));
    if (!Storage.exists(path)) return BrewLogDeleteResult::NotFound;
    if (!Storage.remove(path)) {
        LOGE(TAG, "Failed to delete brew %u", (unsigned)id);
        return BrewLogDeleteResult::Failed;
    }
    s_brew_log_revision.fetch_add(1, std::memory_order_relaxed);
    return BrewLogDeleteResult::Ok;
}

BrewLogDeleteResult brew_log_delete(uint16_t id) {
    if (!id) return BrewLogDeleteResult::NotFound;
    const BrewLogLock lock;
    if (!lock || !s_brew_log_ready) {
        LOGE(TAG, "Brew log is not initialized");
        return BrewLogDeleteResult::Unavailable;
    }
    const StorageMutationGuard guard;
    if (!guard) return BrewLogDeleteResult::Unavailable;
    BrewLogDeleteResult result = brew_log_delete_locked(id);
    if (result == BrewLogDeleteResult::Ok) {
        storage_publish_usage();
    }
    return result;
}

BrewLogDeleteResult brew_log_clear(uint16_t* removed) {
    if (!removed) return BrewLogDeleteResult::Failed;
    *removed = 0;
    const BrewLogLock lock;
    if (!lock || !s_brew_log_ready) {
        LOGE(TAG, "Brew log is not initialized");
        return BrewLogDeleteResult::Unavailable;
    }
    const StorageMutationGuard guard;
    if (!guard) return BrewLogDeleteResult::Unavailable;
    if (!Storage.exists(BREW_LOG_DIR)) return BrewLogDeleteResult::Ok;
    for (;;) {
        File dir = Storage.open(BREW_LOG_DIR);
        if (!dir || !dir.isDirectory()) {
            if (dir) dir.close();
            LOGE(TAG, "Cannot read brew directory for deletion");
            return BrewLogDeleteResult::Failed;
        }
        uint16_t ids[BREW_LOG_MAX_BREWS];
        uint16_t count = 0;
        File f = dir.openNextFile();
        while (f && count < BREW_LOG_MAX_BREWS) {
            uint16_t id;
            if (!f.isDirectory() && brew_history_parse_id(f.name(), &id)) ids[count++] = id;
            f = dir.openNextFile();
        }
        if (f) f.close();
        dir.close();
        if (!count) break;
        for (uint16_t i = 0; i < count; ++i) {
            if (brew_log_delete_locked(ids[i]) != BrewLogDeleteResult::Ok) {
                storage_publish_usage();
                return BrewLogDeleteResult::Failed;
            }
            ++*removed;
        }
    }
    storage_publish_usage();
    return BrewLogDeleteResult::Ok;
}

// ============================================================================
// Import raw JSON
// ============================================================================

uint16_t brew_log_import_raw(const char* json, size_t json_len) {
    const BrewLogLock lock;
    if (!lock || !s_brew_log_ready) {
        LOGE(TAG, "Brew log is not initialized");
        return 0;
    }
    const StorageMutationGuard guard;
    if (!guard) return 0;
    if (!json || !json_len) {
        LOGE(TAG, "Import: empty input");
        return 0;
    }
    if (!ensure_brew_log_dir()) return 0;
    uint16_t count, oldest;
    if (!brew_log_scan(&count, &oldest)) return 0;
    if (count >= BREW_LOG_MAX_BREWS) {
        LOGW(TAG, "Import rejected: brew log is full");
        return 0;
    }

    uint16_t id = brew_log_unused_id();
    if (!id) return 0;
    char path[32], temporary[40];
    brew_log_path(id, path, sizeof(path));
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if (Storage.exists(temporary) && !Storage.remove(temporary)) {
        LOGE(TAG, "Import: cannot remove stale %s", temporary);
        return 0;
    }

    File file = Storage.open(temporary, "w");
    if (!file) {
        LOGE(TAG, "Import: failed to open %s", temporary);
        return 0;
    }
    BrewLogWriter writer(file);
    writer.write(reinterpret_cast<const uint8_t*>(json), json_len);
    if (!brew_log_commit(id, temporary, path, writer)) return 0;
    storage_publish_usage();
    LOGI(TAG, "Imported brew %u (%u bytes)", (unsigned)id, (unsigned)json_len);
    return id;
}

#endif // HAS_SCALE
