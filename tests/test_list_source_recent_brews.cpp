#include "list_source.h"
#include "device_classes/coffee_scale/brew/brew_log.h"

#include <LittleFS.h>
#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>

FakeIndexedStorage LittleFS;
void storage_publish_usage(bool) {}
void* heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
void* heap_caps_realloc(void* ptr, size_t size, uint32_t) { return realloc(ptr, size); }
void heap_caps_free(void* ptr) { free(ptr); }
void display_manager_lock_if_needed(bool* locked) { *locked = false; }
void display_manager_request_binding_refresh() {}
void display_manager_unlock_if_needed(bool) {}
bool ota_activity_is_active() { return false; }
void list_source_recent_brews_init();

TEST(RecentBrewsSource, LoadsNewestRecordsAndRetainsRevisedSnapshots) {
    brew_log_init();
    list_source_recent_brews_init();
    const ListSourceDescriptor* source = list_source_find("[brew:recent_brews]");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(list_source_field(source, "recorded_at"), nullptr);
    const char report[] =
        "{\"v\":2,\"fields\":[{\"key\":\"template\",\"value\":\"V60\"},"
        "{\"key\":\"duration\",\"value\":1234},{\"key\":\"water\",\"value\":240.5},"
        "{\"key\":\"dose\",\"value\":15},{\"key\":\"ratio\",\"value\":16},"
        "{\"key\":\"ts\",\"value\":0}],\"series\":{\"weight\":[],\"flow\":[]}}";
    for (unsigned i = 1; i <= 200; ++i)
        ASSERT_EQ(brew_log_import_raw(report, strlen(report)), i);

    ListSourceHandle* handle = list_source_acquire(source);
    ASSERT_NE(handle, nullptr);
    for (unsigned i = 0; i < 30; ++i) list_source_loop();
    ListSourceSnapshot* old = nullptr;
    const char* error = nullptr;
    ASSERT_EQ(list_source_read(handle, &old, nullptr, &error), ListSourceState::Ready)
        << (error ? error : "no error");
    ASSERT_NE(old, nullptr);
    JsonArrayConst rows = old->items();
    ASSERT_EQ(rows.size(), 20u);
    EXPECT_STREQ(rows[0]["id"], "200");
    EXPECT_STREQ(rows[0]["title"], "V60");
    EXPECT_EQ(rows[0]["duration_ms"].as<int>(), 1234);
    EXPECT_DOUBLE_EQ(rows[0]["water_g"].as<double>(), 240.5);
    EXPECT_TRUE(rows[0]["recorded_at"].isNull());
    EXPECT_STREQ(rows[19]["id"], "181");

    const char dated_report[] =
        "{\"v\":2,\"fields\":[{\"key\":\"ts\",\"value\":1704067201}],\"series\":{}}";
    const char fractional_timestamp[] =
        "{\"v\":2,\"fields\":[{\"key\":\"ts\",\"value\":1704067201.5}],\"series\":{}}";
    ASSERT_EQ(brew_log_delete(1), BrewLogDeleteResult::Ok);
    ASSERT_EQ(brew_log_import_raw(dated_report, strlen(dated_report)), 201);
    for (unsigned i = 0; i < 4; ++i) list_source_loop();
    ASSERT_EQ(brew_log_delete(2), BrewLogDeleteResult::Ok);
    ASSERT_EQ(brew_log_import_raw(fractional_timestamp, strlen(fractional_timestamp)), 202);
    for (unsigned i = 0; i < 30; ++i) list_source_loop();
    ListSourceSnapshot* current = nullptr;
    ASSERT_EQ(list_source_read(handle, &current, nullptr, nullptr), ListSourceState::Ready);
    ASSERT_NE(current, nullptr);
    EXPECT_STREQ(current->items()[0]["id"], "202");
    EXPECT_TRUE(current->items()[0]["recorded_at"].isNull());
    EXPECT_EQ(current->items()[1]["recorded_at"].as<uint32_t>(), 1704067201u);
    EXPECT_STREQ(old->items()[0]["id"], "200");
    current->release();
    old->release();

    ASSERT_EQ(brew_log_delete(3), BrewLogDeleteResult::Ok);
    ASSERT_EQ(brew_log_import_raw(report, strlen(report)), 203);
    list_source_loop();
    LittleFS.fail_open_path = "/brews/0203.json";
    list_source_loop();
    error = nullptr;
    EXPECT_EQ(list_source_read(handle, nullptr, nullptr, &error), ListSourceState::Error);
    EXPECT_STREQ(error, "cannot open recent brew");
    LittleFS.fail_open_path.clear();
    ASSERT_EQ(brew_log_delete(203), BrewLogDeleteResult::Ok);
    for (unsigned i = 0; i < 30; ++i) list_source_loop();
    current = nullptr;
    ASSERT_EQ(list_source_read(handle, &current, nullptr, nullptr), ListSourceState::Ready);
    ASSERT_NE(current, nullptr);
    EXPECT_STREQ(current->items()[0]["id"], "202");
    current->release();
    list_source_release(handle);
    list_source_loop();
}
