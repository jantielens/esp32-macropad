#include "board_config.h"

#if IS_COFFEE_SCALE && HAS_SCALE && HAS_DISPLAY && HAS_PSRAM

#include "brew_history.h"
#include "brew_log.h"
#include "list_source.h"
#include "log_manager.h"
#include "storage.h"

#include <esp_heap_caps.h>
#include <math.h>
#include <new>
#include <string.h>

namespace {
struct RecentBrewsJob {
    uint16_t ids[LIST_SOURCE_MAX_ITEMS];
    uint16_t count;
    uint16_t index;
};

ListSourceLoadStep recent_brews_step(void** opaque, ListSourceSnapshot* snapshot, const char** error) {
    auto* job = static_cast<RecentBrewsJob*>(*opaque);
    if (!job) {
        void* memory = heap_caps_malloc(sizeof(RecentBrewsJob), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) {
            *error = "recent brew allocation failed";
            return ListSourceLoadStep::Failed;
        }
        job = new (memory) RecentBrewsJob{};
        *opaque = job;
        bool truncated = false;
        if (!brew_log_list_ids(job->ids, LIST_SOURCE_MAX_ITEMS, &job->count, &truncated)) {
            *error = "cannot list recent brews";
            return ListSourceLoadStep::Failed;
        }
        return job->count ? ListSourceLoadStep::Pending : ListSourceLoadStep::Complete;
    }

    char path[32], id[8];
    snprintf(id, sizeof(id), "%u", static_cast<unsigned>(job->ids[job->index]));
    snprintf(path, sizeof(path), BREW_LOG_DIR "/%04u.json", static_cast<unsigned>(job->ids[job->index]));
    File file = Storage.open(path, "r");
    if (!file) {
        *error = "cannot open recent brew";
        return ListSourceLoadStep::Failed;
    }
    BoundedPsramJsonAllocator allocator(BREW_HISTORY_SUMMARY_BYTES);
    JsonDocument summary(&allocator);
    BrewHistoryReadResult read = brew_history_read_summary(file, summary);
    file.close();
    if (read != BrewHistoryReadResult::Ok) {
        *error = read == BrewHistoryReadResult::NoMemory
            ? "recent brew allocation failed" : "invalid recent brew";
        return ListSourceLoadStep::Failed;
    }

    BoundedPsramJsonAllocator row_allocator(LIST_SOURCE_DOCUMENT_BYTES);
    JsonDocument row(&row_allocator);
    row["id"] = id;
    const char* title = summary["template_info"]["display_name"] | "";
    JsonArrayConst fields = summary["fields"].as<JsonArrayConst>();
    for (JsonObjectConst field : fields) {
        const char* key = field["key"] | "";
        JsonVariantConst value = field["value"];
        if (!title[0] && !strcmp(key, "template") && value.is<const char*>()) title = value.as<const char*>();
        if (!value.is<double>()) continue;
        const double number = value.as<double>();
        if (!isfinite(number)) continue;
        if (!strcmp(key, "duration")) row["duration_ms"] = number;
        else if (!strcmp(key, "water")) row["water_g"] = number;
        else if (!strcmp(key, "dose")) row["dose_g"] = number;
        else if (!strcmp(key, "ratio")) row["ratio"] = number;
        else if (!strcmp(key, "ts") && number > 0 && number <= UINT32_MAX && floor(number) == number)
            row["recorded_at"] = number;
    }
    char fallback[24];
    if (!title[0]) {
        snprintf(fallback, sizeof(fallback), "Brew %s", id);
        title = fallback;
    }
    size_t title_length = 0;
    if (!list_source_preview_length(title, strlen(title), LIST_SOURCE_MAX_TEXT_BYTES, &title_length)) {
        *error = "invalid recent brew title";
        return ListSourceLoadStep::Failed;
    }
    row["title"] = JsonString(title, title_length, JsonString::Copied);
    if (row.overflowed()) {
        *error = "recent brew metadata allocation failed";
        return ListSourceLoadStep::Failed;
    }
    if ((*error = snapshot->append(row.as<JsonObjectConst>()))) return ListSourceLoadStep::Failed;
    return ++job->index == job->count ? ListSourceLoadStep::Complete : ListSourceLoadStep::Pending;
}

void recent_brews_finish(void* opaque) {
    auto* job = static_cast<RecentBrewsJob*>(opaque);
    if (!job) return;
    job->~RecentBrewsJob();
    heap_caps_free(job);
}

const ListSourceField recent_brew_fields[] = {
    {"id", "Stable brew ID", ListSourceFieldType::String, false},
    {"title", "Brew template name", ListSourceFieldType::String, false},
    {"duration_ms", "Brew duration in milliseconds", ListSourceFieldType::Number, true},
    {"water_g", "Water weight in grams", ListSourceFieldType::Number, true},
    {"dose_g", "Coffee dose in grams", ListSourceFieldType::Number, true},
    {"ratio", "Water-to-dose ratio", ListSourceFieldType::Number, true},
    {"recorded_at", "Recording time as UTC Unix seconds", ListSourceFieldType::Number, true},
};
const ListSourceDescriptor recent_brews_source{
    "[brew:recent_brews]", "Recent brews", recent_brew_fields,
    sizeof(recent_brew_fields) / sizeof(recent_brew_fields[0]),
    brew_log_revision, recent_brews_step, recent_brews_finish
};
}

void list_source_recent_brews_init() {
    if (!list_source_register(&recent_brews_source))
        LOGE("ListSource", "Cannot register recent brews");
}

#endif
