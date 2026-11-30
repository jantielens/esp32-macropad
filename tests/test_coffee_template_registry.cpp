#include "device_classes/coffee_scale/brew/brew_template_loader.h"
#include "device_classes/coffee_scale/brew/brew_templates.h"
#include "device_classes/coffee_scale/brew/brew_template_dsl.h"
#include "list_source.h"
#include "fs_health.h"
#include "ota_activity.h"

#include <LittleFS.h>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <thread>

FakeIndexedStorage LittleFS;
extern "C" void fs_health_get(FSHealthStats* out) { *out = {}; }
extern "C" void fs_health_set_storage_usage(uint64_t, uint64_t) {}
TEST(CoffeeTemplateRegistry, StorePreservesFileAndRegistryOnFailure) {
    LittleFS.files.clear();
    LittleFS.directories.clear();
    LittleFS.short_write = false;
    LittleFS.fail_rename = false;
    brew_templates_init();
    const char original[] =
        R"({"v":1,"name":"free_pour","display_name":"Original","stages":[{"name":"Ready","type":"manual"}]})";
    const char updated[] =
        R"({"v":1,"name":"free_pour","display_name":"Updated","stages":[{"name":"Ready","type":"manual"}]})";
    char name[24], error[80];
    const uint32_t initial_revision = brew_template_revision();
    ASSERT_TRUE(ota_activity_try_begin());
    EXPECT_EQ(brew_template_store_save(original, strlen(original), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Busy);
    EXPECT_FALSE(LittleFS.exists(BREW_TEMPLATE_DIR));
    EXPECT_EQ(brew_template_revision(), initial_revision);
    ota_activity_finish();
    ASSERT_EQ(brew_template_store_save(original, strlen(original), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Ok);
    const std::string path = std::string(BREW_TEMPLATE_DIR) + "/free_pour.json";
    const auto old_file = LittleFS.files[path];
    const uint32_t revision = brew_template_revision();

    LittleFS.short_write = true;
    EXPECT_EQ(brew_template_store_save(updated, strlen(updated), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::StorageError);
    LittleFS.short_write = false;
    EXPECT_EQ(LittleFS.files[path], old_file);
    EXPECT_EQ(brew_template_revision(), revision);

    LittleFS.fail_rename = true;
    EXPECT_EQ(brew_template_store_save(updated, strlen(updated), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::StorageError);
    LittleFS.fail_rename = false;
    EXPECT_EQ(LittleFS.files[path], old_file);
    EXPECT_EQ(brew_template_revision(), revision);

    bool reset = false;
    LittleFS.fail_remove_path = path;
    EXPECT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::StorageError);
    LittleFS.fail_remove_path.clear();
    EXPECT_EQ(LittleFS.files[path], old_file);
    EXPECT_EQ(brew_template_revision(), revision);
    BrewTemplateSummary summary;
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Original");

    ASSERT_TRUE(ota_activity_try_begin());
    EXPECT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::Busy);
    ota_activity_finish();
    EXPECT_EQ(LittleFS.files[path], old_file);
    EXPECT_EQ(brew_template_revision(), revision);
    ASSERT_EQ(brew_template_store_save(updated, strlen(updated), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Ok);
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Updated");
    ASSERT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::Ok);
    EXPECT_TRUE(reset);
    EXPECT_FALSE(LittleFS.exists(path.c_str()));
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_FALSE(summary.is_dynamic);
    EXPECT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::BuiltIn);
}

TEST(CoffeeTemplateRegistry, InterruptedReplacementLoadsAndRecoversBackup) {
    LittleFS.files.clear();
    LittleFS.directories.clear();
    ASSERT_TRUE(LittleFS.mkdir(BREW_TEMPLATE_DIR));
    const char original[] =
        R"({"v":1,"name":"free_pour","display_name":"Preserved","stages":[{"name":"Ready","type":"manual"}]})";
    const std::string backup = std::string(BREW_TEMPLATE_DIR) + "/free_pour.json.bak";
    LittleFS.files[backup] = std::vector<uint8_t>(original, original + strlen(original));
    brew_templates_init();
    BrewTemplateSummary summary;
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Preserved");
    char name[24], error[80];
    ASSERT_EQ(brew_template_store_save(original, strlen(original), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Ok);
    EXPECT_FALSE(LittleFS.exists(backup.c_str()));
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Preserved");
}

TEST(CoffeeTemplateRegistry, BackupCleanupFailureCanBeRetried) {
    LittleFS.files.clear();
    LittleFS.directories.clear();
    LittleFS.fail_remove_path.clear();
    brew_templates_init();
    const char original[] =
        R"({"v":1,"name":"free_pour","display_name":"Override","stages":[{"name":"Ready","type":"manual"}]})";
    const char updated[] =
        R"({"v":1,"name":"free_pour","display_name":"Updated","stages":[{"name":"Ready","type":"manual"}]})";
    char name[24], error[80];
    ASSERT_EQ(brew_template_store_save(original, strlen(original), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Ok);
    const std::string backup = std::string(BREW_TEMPLATE_DIR) + "/free_pour.json.bak";
    LittleFS.fail_remove_path = backup;
    EXPECT_EQ(brew_template_store_save(updated, strlen(updated), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::StorageError);
    EXPECT_TRUE(LittleFS.exists(backup.c_str()));
    BrewTemplateSummary summary;
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Override");
    LittleFS.fail_remove_path.clear();
    ASSERT_EQ(brew_template_store_save(updated, strlen(updated), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Ok);
    EXPECT_FALSE(LittleFS.exists(backup.c_str()));
    brew_templates_init();
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Updated");
    bool reset = false;
    ASSERT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::Ok);
    EXPECT_TRUE(reset);
    brew_templates_init();
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_FALSE(summary.is_dynamic);
}

TEST(CoffeeTemplateRegistry, DeletionRecoversPreservedBackup) {
    LittleFS.files.clear();
    LittleFS.directories.clear();
    LittleFS.fail_rename = false;
    const char original[] =
        R"({"v":1,"name":"free_pour","display_name":"Preserved","stages":[{"name":"Ready","type":"manual"}]})";
    LittleFS.mkdir(BREW_TEMPLATE_DIR);
    const std::string backup = std::string(BREW_TEMPLATE_DIR) + "/free_pour.json.bak";
    LittleFS.files[backup] = std::vector<uint8_t>(original, original + strlen(original));
    brew_templates_init();
    bool reset = false;
    EXPECT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::Ok);
    EXPECT_FALSE(LittleFS.exists(backup.c_str()));
    BrewTemplateSummary summary;
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_FALSE(summary.is_dynamic);
    brew_templates_init();
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_FALSE(summary.is_dynamic);
}

void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
void* heap_caps_realloc(void* ptr, size_t size, uint32_t) { return realloc(ptr, size); }
void heap_caps_free(void* ptr) { free(ptr); }
void display_manager_lock_if_needed(bool* locked) { *locked = false; }
void display_manager_request_binding_refresh() {}
void display_manager_unlock_if_needed(bool) {}
void list_source_brew_templates_init();

TEST(CoffeeTemplateRegistry, RestoresBuiltinsAndRejectsOverflow) {
    LittleFS.files.clear();
    const char override_json[] =
        R"({"v":1,"name":"free_pour","display_name":"Override","stages":[{"name":"Ready","type":"manual"}]})";
    LittleFS.mkdir(BREW_TEMPLATE_DIR);
    LittleFS.files[std::string(BREW_TEMPLATE_DIR) + "/free_pour.json"] =
        std::vector<uint8_t>(override_json, override_json + strlen(override_json));
    brew_templates_init();
    BrewTemplateSummary summary;
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    ASSERT_STREQ(summary.display_name, "Override");

    char name[24], error[80];
    const char invalid[] = "{";
    LittleFS.files[std::string(BREW_TEMPLATE_DIR) + "/bad.json"] =
        std::vector<uint8_t>(invalid, invalid + strlen(invalid));
    EXPECT_EQ(brew_template_store_save(override_json, strlen(override_json), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::RegistryError);
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Override");
    ASSERT_TRUE(LittleFS.remove(BREW_TEMPLATE_DIR "/bad.json"));
    LittleFS.short_read_path = BREW_TEMPLATE_DIR "/free_pour.json";
    const char other[] = R"({"v":1,"name":"other","stages":[{"name":"Ready","type":"manual"}]})";
    EXPECT_EQ(brew_template_store_save(other, strlen(other), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::RegistryError);
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_STREQ(summary.display_name, "Override");
    LittleFS.short_read_path.clear();

    bool reset = false;
    ASSERT_EQ(brew_template_store_delete("free_pour", reset), BrewTemplateStoreResult::Ok);
    ASSERT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_FALSE(summary.is_dynamic);
    EXPECT_STRNE(summary.display_name, "Override");
    EXPECT_EQ(brew_template_count(), 3);
    EXPECT_FALSE(brew_template_summary_find("", summary));
    EXPECT_TRUE(brew_template_summary_find("free_pour", summary));
    EXPECT_FALSE(summary.is_dynamic);
    EXPECT_FALSE(brew_template_summary_find("missing", summary));

    BrewTemplateRegistry staging;
    brew_template_registry_init(staging);
    static BrewTemplate templates[14] = {};
    for (unsigned i = 0; i < 13; ++i) {
        snprintf(templates[i].name, sizeof(templates[i].name), "extra_%u", i);
        ASSERT_TRUE(brew_template_registry_register(staging, &templates[i]));
    }

    snprintf(templates[13].name, sizeof(templates[13].name), "overflow");
    EXPECT_FALSE(brew_template_registry_register(staging, &templates[13]));
    EXPECT_EQ(staging.count, 16);
    brew_template_registry_clear(staging);
}

TEST(CoffeeTemplateRegistry, CollectionKeepsSnapshotsAcrossReload) {
    LittleFS.files.clear();
    LittleFS.mkdir(BREW_TEMPLATE_DIR);
    brew_templates_init();
    BrewTemplateRegistry full;
    brew_template_registry_init(full);
    static BrewTemplate extras[13] = {};
    for (unsigned i = 0; i < 13; ++i) {
        snprintf(extras[i].name, sizeof(extras[i].name), "extra_%u", i);
        ASSERT_TRUE(brew_template_registry_register(full, &extras[i]));
    }
    brew_template_registry_publish(full);
    list_source_brew_templates_init();
    const ListSourceDescriptor* source = list_source_find("[brew:templates]");
    ASSERT_NE(source, nullptr);
    ListSourceHandle* handle = list_source_acquire(source);
    ASSERT_NE(handle, nullptr);
    for (unsigned i = 0; i < 20; ++i) list_source_loop();
    ListSourceSnapshot* old = nullptr;
    ASSERT_EQ(list_source_read(handle, &old, nullptr, nullptr), ListSourceState::Ready);
    ASSERT_NE(old, nullptr);
    ASSERT_EQ(old->items().size(), 16u);
    EXPECT_STREQ(old->items()[0]["id"], "free_pour");
    EXPECT_STREQ(old->items()[15]["id"], "extra_12");
    const std::string old_title = old->items()[0]["title"].as<const char*>();

    const char override_json[] =
        R"({"v":1,"name":"free_pour","display_name":"Changed","stages":[{"name":"Ready","type":"manual"}]})";
    char name[24], error[80];
    ASSERT_EQ(brew_template_store_save(override_json, strlen(override_json), name, sizeof(name), error, sizeof(error)),
              BrewTemplateStoreResult::Ok);
    for (unsigned i = 0; i < 20; ++i) list_source_loop();
    ListSourceSnapshot* current = nullptr;
    ASSERT_EQ(list_source_read(handle, &current, nullptr, nullptr), ListSourceState::Ready);
    ASSERT_NE(current, nullptr);
    EXPECT_STREQ(current->items()[0]["id"], "free_pour");
    EXPECT_STREQ(current->items()[0]["title"], "Changed");
    EXPECT_STREQ(old->items()[0]["title"], old_title.c_str());
    current->release();
    old->release();
    list_source_release(handle);
    list_source_loop();
}

TEST(CoffeeTemplateRegistry, SummaryCopiesSurviveConcurrentReplacement) {
    LittleFS.files.clear();
    LittleFS.mkdir(BREW_TEMPLATE_DIR);
    brew_templates_init();
    std::atomic<bool> done{false};
    std::thread writer([&]() {
        for (unsigned i = 0; i < 500; ++i) {
            BrewTemplateRegistry replacement;
            brew_template_registry_init(replacement);
            auto* t = new BrewTemplate{};
            auto* stages = new BrewStage[1]{};
            snprintf(t->name, sizeof(t->name), "free_pour");
            snprintf(t->display_name, sizeof(t->display_name), "Version %u", i);
            snprintf(stages[0].name, sizeof(stages[0].name), "Version %u", i);
            t->stages = stages;
            t->stage_count = 1;
            t->is_dynamic = true;
            if (!brew_template_registry_register(replacement, t)) {
                delete[] stages;
                delete t;
                brew_template_registry_clear(replacement);
                ADD_FAILURE() << "cannot stage template";
                break;
            }
            brew_template_registry_publish(replacement);
        }
        done.store(true);
    });
    do {
        BrewTemplateSummary summary;
        if (brew_template_summary_copy(0, summary))
            EXPECT_STREQ(summary.name, "free_pour");
        else
            ADD_FAILURE() << "template summary unavailable";
        BrewTemplate snapshot;
        BrewStage stages[BREW_DSL_MAX_STAGES];
        BrewTemplateCopyResult result = brew_template_copy("free_pour", snapshot, stages, BREW_DSL_MAX_STAGES);
        if (result == BrewTemplateCopyResult::Ok) {
            EXPECT_STREQ(snapshot.name, "free_pour");
            if (strncmp(snapshot.display_name, "Version ", 8) == 0) {
                EXPECT_EQ(snapshot.stage_count, 1);
                if (snapshot.stage_count == 1) {
                    EXPECT_STREQ(snapshot.display_name, snapshot.stages[0].name);
                }
            }
        } else {
            EXPECT_EQ(result, BrewTemplateCopyResult::Changed);
        }
    } while (!done.load());
    writer.join();

    BrewTemplate snapshot;
    BrewStage stages[BREW_DSL_MAX_STAGES];
    ASSERT_EQ(brew_template_copy("free_pour", snapshot, stages, BREW_DSL_MAX_STAGES), BrewTemplateCopyResult::Ok);
    EXPECT_EQ(brew_template_copy("missing", snapshot, stages, BREW_DSL_MAX_STAGES), BrewTemplateCopyResult::NotFound);
    EXPECT_EQ(brew_template_copy("free_pour", snapshot, nullptr, 0), BrewTemplateCopyResult::InsufficientCapacity);
    brew_templates_init();
    EXPECT_STREQ(snapshot.display_name, "Version 499");
    EXPECT_STREQ(snapshot.stages[0].name, "Version 499");
}
