#include "board_config.h"

#if IS_COFFEE_SCALE && HAS_SCALE && HAS_DISPLAY && HAS_PSRAM

#include "brew_templates.h"
#include "list_source.h"
#include "log_manager.h"

#include <esp_heap_caps.h>
#include <new>
#include <string.h>

namespace {
struct BrewTemplatesJob {
    uint8_t count;
    uint8_t index;
};

ListSourceLoadStep brew_templates_step(void** opaque, ListSourceSnapshot* snapshot,
                                       const char** error) {
    auto* job = static_cast<BrewTemplatesJob*>(*opaque);
    if (!job) {
        void* memory = heap_caps_malloc(sizeof(BrewTemplatesJob), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) {
            *error = "template list allocation failed";
            return ListSourceLoadStep::Failed;
        }
        job = new (memory) BrewTemplatesJob{brew_template_count(), 0};
        *opaque = job;
        if (!job->count) return ListSourceLoadStep::Complete;
    }

    BrewTemplateSummary item;
    if (!brew_template_summary_copy(job->index, item)) {
        *error = "template list changed";
        return ListSourceLoadStep::Failed;
    }
    const char* title = item.display_name[0] ? item.display_name : item.name;
    size_t title_length, description_length;
    if (!list_source_preview_length(title, strlen(title), LIST_SOURCE_MAX_TEXT_BYTES, &title_length) ||
        !list_source_preview_length(item.description, strlen(item.description),
                                    LIST_SOURCE_MAX_TEXT_BYTES, &description_length)) {
        *error = "invalid template text";
        return ListSourceLoadStep::Failed;
    }
    BoundedPsramJsonAllocator allocator(LIST_SOURCE_DOCUMENT_BYTES);
    JsonDocument row(&allocator);
    row["id"] = item.name;
    row["title"] = JsonString(title, title_length, JsonString::Copied);
    row["description"] = JsonString(item.description, description_length, JsonString::Copied);
    row["stage_count"] = item.stage_count;
    if (row.overflowed()) {
        *error = "template metadata allocation failed";
        return ListSourceLoadStep::Failed;
    }
    if ((*error = snapshot->append(row.as<JsonObjectConst>()))) return ListSourceLoadStep::Failed;
    return ++job->index == job->count ? ListSourceLoadStep::Complete : ListSourceLoadStep::Pending;
}

void brew_templates_finish(void* opaque) {
    auto* job = static_cast<BrewTemplatesJob*>(opaque);
    if (!job) return;
    job->~BrewTemplatesJob();
    heap_caps_free(job);
}

const ListSourceField brew_template_fields[] = {
    {"id", "Stable template name", ListSourceFieldType::String, false},
    {"title", "Template display name", ListSourceFieldType::String, false},
    {"description", "Template description", ListSourceFieldType::String, false},
    {"stage_count", "Number of stages", ListSourceFieldType::Number, false},
};
const ListSourceDescriptor brew_templates_source{
    "[brew:templates]", "Brew templates", brew_template_fields,
    sizeof(brew_template_fields) / sizeof(brew_template_fields[0]),
    brew_template_revision, brew_templates_step, brew_templates_finish
};
}

void list_source_brew_templates_init() {
    if (!list_source_register(&brew_templates_source))
        LOGE("ListSource", "Cannot register brew templates");
}

#endif
