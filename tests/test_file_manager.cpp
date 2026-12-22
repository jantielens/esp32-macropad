#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

#include <gtest/gtest.h>

#include <esp_heap_caps.h>
#include "file_manager.h"
#include "file_manager_worker.h"
#include "font_store.h"
#include "rtos_task_utils.h"
#include "sound_store.h"
#include "LittleFS.h"

FakeIndexedStorage LittleFS;

namespace {

const uint8_t valid_font[] = {
#include "fixtures/BebasNeue.inc"
};

bool ota_active = false;
bool image_mutating = false;
bool image_reload_ok = true;
unsigned image_reloads = 0;
std::string image_upload_error;
bool music_catalog_available = true;
bool music_admission_available = true;
bool music_refresh_ok = true;
bool music_mutating = false;
unsigned music_refreshes = 0;
unsigned music_mutation_ends = 0;
unsigned active_mutations = 0;
bool active_publication = false;
bool fail_page_allocation = false;
bool page_psram_available = true;
uint32_t last_allocation_caps = 0;
unsigned mount_calls = 0;
bool fail_task_allocation = true;
TaskFunction_t pending_task_function = nullptr;
FileManagerFakeTask fake_task;
void* fake_task_tcb = nullptr;
void* fake_task_stack = nullptr;
unsigned reclaimed_task_allocations = 0;

void reset_storage() {
    LittleFS.files.clear();
    LittleFS.directories.clear();
    LittleFS.modified.clear();
    LittleFS.opens.clear();
    LittleFS.directories.insert("/");
    ota_active = false;
    image_mutating = false;
    image_reload_ok = true;
    image_reloads = 0;
    image_upload_error.clear();
    music_catalog_available = true;
    music_admission_available = true;
    music_refresh_ok = true;
    music_mutating = false;
    music_refreshes = 0;
    music_mutation_ends = 0;
    active_mutations = 0;
    active_publication = false;
    fail_page_allocation = false;
    page_psram_available = true;
    last_allocation_caps = 0;
    mount_calls = 0;
    fail_task_allocation = true;
    pending_task_function = nullptr;
    fake_task = {};
    fake_task_tcb = nullptr;
    fake_task_stack = nullptr;
    reclaimed_task_allocations = 0;
}

void add_file(const std::string& path, time_t modified = 0) {
    LittleFS.files[path] = {1};
    if (modified) LittleFS.modified[path] = modified;
}

const FileManagerProvider& storage_provider() {
    const FileManagerProvider* provider = file_manager_provider_find("storage");
    EXPECT_NE(provider, nullptr);
    return *provider;
}

const FileManagerProvider& image_provider() {
    const FileManagerProvider* provider = file_manager_provider_find("images");
    EXPECT_NE(provider, nullptr);
    return *provider;
}

FileManagerResult read_all(size_t expected, std::chrono::milliseconds* elapsed) {
    const FileManagerProvider& provider = storage_provider();
    char cursor[FILE_MANAGER_CURSOR_MAX_BYTES] = {};
    size_t count = 0;
    const auto started = std::chrono::steady_clock::now();
    do {
        FileManagerPage page = {};
        const FileManagerResult result = file_manager_list_page(
            provider, "/", FileManagerSort::Name, false, cursor[0] ? cursor : nullptr, &page);
        if (result != FileManagerResult::Ok) return result;
        count += page.count;
        cursor[0] = '\0';
        if (page.has_more) {
            memcpy(cursor, page.next_cursor, sizeof(cursor));
        }
        const bool more = page.has_more;
        file_manager_page_release(&page);
        if (!more) break;
    } while (true);
    *elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    EXPECT_EQ(count, expected);
    return FileManagerResult::Ok;
}

std::chrono::milliseconds read_first_page(size_t expected) {
    FileManagerPage page = {};
    const auto started = std::chrono::steady_clock::now();
    const FileManagerResult result = file_manager_list_page(
        storage_provider(), "/", FileManagerSort::Name, false, nullptr, &page);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    EXPECT_EQ(result, FileManagerResult::Ok);
    EXPECT_EQ(page.count, std::min(expected, FILE_MANAGER_PAGE_SIZE));
    EXPECT_EQ(page.has_more, expected > FILE_MANAGER_PAGE_SIZE);
    file_manager_page_release(&page);
    return elapsed;
}

} // namespace

bool storage_mount() { ++mount_calls; return true; }
bool ota_activity_is_active() { return ota_active; }
bool ota_activity_try_begin_config_write() {
    if (ota_active || active_publication) return false;
    ++active_mutations;
    return true;
}
void ota_activity_finish_config_write() { --active_mutations; }
bool ota_activity_begin_background_config_write() {
    return ota_activity_try_begin_config_write();
}
bool image_library_mutation_begin() {
    if (image_mutating || !ota_activity_try_begin_config_write()) return false;
    image_mutating = true;
    return true;
}
void image_library_mutation_end() {
    image_mutating = false;
    ota_activity_finish_config_write();
}
bool image_library_runtime_reload() {
    ++image_reloads;
    return image_reload_ok;
}
bool audio_get_music_catalog_count(uint8_t* count) {
    if (count) *count = 0;
    return music_catalog_available;
}
bool audio_music_storage_mutation_begin() {
    if (!music_admission_available || music_mutating) return false;
    music_mutating = true;
    return true;
}
void audio_music_storage_mutation_end(bool) {
    music_mutating = false;
    ++music_mutation_ends;
}
bool audio_music_refresh_catalog(uint32_t) {
    ++music_refreshes;
    return music_refresh_ok;
}
void image_binding_set_error(const char* stage, const char* detail) {
    image_upload_error = std::string(stage) + ":" + detail;
}
bool ota_activity_try_begin_config_publication() {
    if (active_publication || active_mutations != 1) return false;
    active_publication = true;
    return true;
}
void ota_activity_finish_config_publication() { active_publication = false; }
bool rtos_create_task_internal_stack(TaskFunction_t function, const char*, uint32_t stack_bytes, void*,
                                     UBaseType_t, TaskHandle_t* task, RtosTaskInternalAlloc* allocation) {
    if (fail_task_allocation) return false;
    fake_task = {};
    pending_task_function = function;
    fake_task_tcb = malloc(sizeof(StaticTask_t));
    fake_task_stack = malloc(stack_bytes);
    if (!fake_task_tcb || !fake_task_stack) {
        free(fake_task_tcb);
        free(fake_task_stack);
        fake_task_tcb = nullptr;
        fake_task_stack = nullptr;
        pending_task_function = nullptr;
        return false;
    }
    allocation->tcb = static_cast<StaticTask_t*>(fake_task_tcb);
    allocation->stack = static_cast<StackType_t*>(fake_task_stack);
    allocation->stackDepthBytes = stack_bytes;
    *task = &fake_task;
    return true;
}
void* heap_caps_malloc(size_t size, uint32_t caps) {
    last_allocation_caps = caps;
    return fail_page_allocation ? nullptr : malloc(size);
}
void heap_caps_free(void* memory) {
    if (memory == fake_task_tcb || memory == fake_task_stack) ++reclaimed_task_allocations;
    free(memory);
}
bool psramFound() { return page_psram_available; }
size_t heap_caps_get_total_size(uint32_t) { return page_psram_available ? 8 * 1024 * 1024 : 0; }
size_t heap_caps_get_free_size(uint32_t) { return 1024 * 1024; }
size_t heap_caps_get_largest_free_block(uint32_t) { return 1024 * 1024; }
void storage_publish_usage(bool) {}

namespace {

void run_pending_task() {
    ASSERT_NE(pending_task_function, nullptr);
    file_manager_current_fake_task = &fake_task;
    try {
        pending_task_function(nullptr);
    } catch (const FileManagerTaskSuspended&) {
    }
    file_manager_current_fake_task = nullptr;
    pending_task_function = nullptr;
}

} // namespace

TEST(FileManager, ValidatesProviderPathsAndEffectiveUploadScope) {
    reset_storage();
    const FileManagerProvider& provider = storage_provider();
    EXPECT_TRUE(file_manager_directory_is_allowed(provider, "/"));
    EXPECT_FALSE(file_manager_directory_is_allowed(provider, "/../secret"));
    EXPECT_FALSE(file_manager_directory_is_allowed(provider, "/a//b"));
    EXPECT_FALSE(file_manager_directory_is_allowed(provider, "/folder/"));
    EXPECT_FALSE(file_manager_file_is_allowed(provider, "/folder\\file"));
    EXPECT_TRUE(file_manager_file_is_allowed(provider, "/folder/file.txt"));

    FileManagerOperations operations = {};
    file_manager_effective_operations(provider, "/", &operations);
    EXPECT_TRUE(operations.upload);
    file_manager_effective_operations(provider, "/folder", &operations);
    EXPECT_TRUE(operations.upload);
}

TEST(FileManager, SortsFoldersFirstAndPagesWithIdentityBoundCursor) {
    reset_storage();
    LittleFS.directories.insert("/folder");
    add_file("/zeta.txt");
    add_file("/alpha.txt");
    for (unsigned index = 0; index < 103; ++index) {
        char path[32];
        snprintf(path, sizeof(path), "/entry-%03u.txt", index);
        add_file(path);
    }

    const FileManagerProvider& provider = storage_provider();
    FileManagerPage first = {};
    ASSERT_EQ(file_manager_list_page(provider, "/", FileManagerSort::Name, false, nullptr, &first),
              FileManagerResult::Ok);
    ASSERT_EQ(first.count, FILE_MANAGER_PAGE_SIZE);
    EXPECT_EQ(first.total_entries, 106U);
    EXPECT_EQ(first.total_files, 105U);
    ASSERT_TRUE(first.has_more);
    EXPECT_TRUE(first.entries[0].directory);
    EXPECT_STREQ(first.entries[0].name(), "folder");
    EXPECT_STREQ(first.entries[1].name(), "alpha.txt");

    char cursor[FILE_MANAGER_CURSOR_MAX_BYTES];
    memcpy(cursor, first.next_cursor, sizeof(cursor));
    FileManagerPage second = {};
    ASSERT_EQ(file_manager_list_page(provider, "/", FileManagerSort::Name, false, cursor, &second),
              FileManagerResult::Ok);
    EXPECT_FALSE(second.has_more);
    EXPECT_EQ(second.count, 6U);
    EXPECT_EQ(second.total_entries, 106U);
    EXPECT_EQ(second.total_files, 105U);
    file_manager_page_release(&second);

    FileManagerPage mismatch = {};
    EXPECT_EQ(file_manager_list_page(provider, "/", FileManagerSort::Modified, false, cursor, &mismatch),
              FileManagerResult::InvalidCursor);
    EXPECT_EQ(file_manager_list_page(provider, "/folder", FileManagerSort::Name, false, cursor, &mismatch),
              FileManagerResult::InvalidCursor);
    EXPECT_EQ(file_manager_list_page(provider, "/", FileManagerSort::Name, false, "not-a-cursor", &mismatch),
              FileManagerResult::InvalidCursor);
    file_manager_page_release(&first);
}

TEST(FileManager, ModifiedSortKeepsMissingTimesLastAndUsesStableNameTies) {
    reset_storage();
    add_file("/beta.txt", 50);
    add_file("/gamma.txt", 50);
    add_file("/alpha.txt", 100);
    add_file("/missing.txt");

    FileManagerPage page = {};
    ASSERT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Modified, true, nullptr, &page),
              FileManagerResult::Ok);
    ASSERT_EQ(page.count, 4U);
    EXPECT_STREQ(page.entries[0].name(), "alpha.txt");
    EXPECT_STREQ(page.entries[1].name(), "beta.txt");
    EXPECT_STREQ(page.entries[2].name(), "gamma.txt");
    EXPECT_STREQ(page.entries[3].name(), "missing.txt");
    EXPECT_FALSE(page.entries[3].has_modified);
    file_manager_page_release(&page);

    ASSERT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Modified, false, nullptr, &page),
              FileManagerResult::Ok);
    EXPECT_STREQ(page.entries[0].name(), "beta.txt");
    EXPECT_STREQ(page.entries[1].name(), "gamma.txt");
    EXPECT_STREQ(page.entries[2].name(), "alpha.txt");
    EXPECT_STREQ(page.entries[3].name(), "missing.txt");
    file_manager_page_release(&page);

    ASSERT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Name, true, nullptr, &page),
              FileManagerResult::Ok);
    EXPECT_STREQ(page.entries[0].name(), "missing.txt");
    EXPECT_STREQ(page.entries[1].name(), "gamma.txt");
    EXPECT_STREQ(page.entries[2].name(), "beta.txt");
    EXPECT_STREQ(page.entries[3].name(), "alpha.txt");
    file_manager_page_release(&page);
}

TEST(FileManager, AllSortOrdersRemainStableAcrossPages) {
    reset_storage();
    for (unsigned index = 0; index < 205; ++index) {
        char path[32];
        snprintf(path, sizeof(path), "/track-%03u.mp3", index);
        add_file(path, index % 3 ? index % 7 + 1 : 0);
    }

    for (const FileManagerSort sort : {FileManagerSort::Name, FileManagerSort::Modified}) {
        for (const bool descending : {false, true}) {
            std::vector<unsigned> expected(205);
            for (unsigned index = 0; index < expected.size(); ++index) expected[index] = index;
            std::sort(expected.begin(), expected.end(), [sort, descending](unsigned left, unsigned right) {
                if (sort == FileManagerSort::Modified) {
                    const bool left_missing = left % 3 == 0;
                    const bool right_missing = right % 3 == 0;
                    if (left_missing != right_missing) return !left_missing;
                    if (!left_missing && left % 7 != right % 7)
                        return descending ? left % 7 > right % 7 : left % 7 < right % 7;
                    return left < right;
                }
                return descending ? left > right : left < right;
            });

            char cursor[FILE_MANAGER_CURSOR_MAX_BYTES] = {};
            size_t seen = 0;
            bool more;
            do {
                FileManagerPage page = {};
                ASSERT_EQ(file_manager_list_page(storage_provider(), "/", sort, descending,
                                                 cursor[0] ? cursor : nullptr, &page),
                          FileManagerResult::Ok);
                EXPECT_EQ(page.total_entries, expected.size());
                EXPECT_EQ(page.total_files, expected.size());
                for (size_t index = 0; index < page.count; ++index) {
                    ASSERT_LT(seen, expected.size());
                    char name[32];
                    snprintf(name, sizeof(name), "track-%03u.mp3", expected[seen++]);
                    EXPECT_STREQ(page.entries[index].name(), name);
                }
                more = page.has_more;
                if (more) memcpy(cursor, page.next_cursor, sizeof(cursor));
                file_manager_page_release(&page);
            } while (more);
            EXPECT_EQ(seen, expected.size());
        }
    }
}

TEST(FileManager, TraversesThousandAndTenThousandEntriesWithinBoundedPages) {
    reset_storage();
    for (unsigned index = 0; index < 1000; ++index) {
        char path[32];
        snprintf(path, sizeof(path), "/file-%05u.txt", index);
        add_file(path);
    }
    std::chrono::milliseconds elapsed_1000{};
    std::chrono::milliseconds elapsed_10000{};
    const auto first_1000 = read_first_page(1000);
    ASSERT_EQ(read_all(1000, &elapsed_1000), FileManagerResult::Ok);

    reset_storage();
    for (unsigned index = 0; index < 10000; ++index) {
        char path[32];
        snprintf(path, sizeof(path), "/file-%05u.txt", index);
        add_file(path);
    }
    const auto first_10000 = read_first_page(10000);
    ASSERT_EQ(read_all(10000, &elapsed_10000), FileManagerResult::Ok);
    std::cout << "file manager host listing: 1,000 first/full " << first_1000.count() << '/'
              << elapsed_1000.count() << "ms; 10,000 first/full " << first_10000.count() << '/'
              << elapsed_10000.count() << "ms\n";
}

TEST(FileManager, RejectsListingDuringOtaActivity) {
    reset_storage();
    ota_active = true;
    FileManagerPage page = {};
    EXPECT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Name, false, nullptr, &page),
              FileManagerResult::Busy);
    EXPECT_EQ(page.entries, nullptr);
    ota_active = false;
}

TEST(FileManager, CancelsBeforeScanningSmallDirectories) {
    reset_storage();
    add_file("/one.txt");
    const std::atomic<bool> cancelled{true};
    FileManagerPage page = {};
    EXPECT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Name, false,
                                     nullptr, &page, &cancelled),
              FileManagerResult::Cancelled);
    EXPECT_EQ(page.entries, nullptr);
}

TEST(FileManager, StorageMutationsProtectRootsAndRequireExistingParents) {
    reset_storage();
    using Mutation = FileManagerStorageMutation;
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteDirectory, "/"), FileManagerResult::InvalidPath);
    EXPECT_EQ(file_manager_storage_mutate(Mutation::CreateDirectory, "/missing/child"), FileManagerResult::NotFound);
    EXPECT_EQ(file_manager_storage_mutate(Mutation::CreateDirectory, "/folder"), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_storage_mutate(Mutation::CreateDirectory, "/folder"), FileManagerResult::Conflict);
    add_file("/folder/one.txt");
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/folder"), FileManagerResult::InvalidPath);
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/folder/one.txt"), FileManagerResult::Ok);
    EXPECT_FALSE(LittleFS.exists("/folder/one.txt"));
}

TEST(FileManager, StorageDirectoryDeletionIsBoundedAndReportsFailures) {
    reset_storage();
    using Mutation = FileManagerStorageMutation;
    LittleFS.directories.insert("/folder");
    LittleFS.directories.insert("/folder/nested");
    add_file("/folder/nested/file.txt");
    add_file("/folder/other.txt");
    LittleFS.fail_remove_path = "/folder/nested/file.txt";
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteDirectory, "/folder"), FileManagerResult::IoError);
    EXPECT_TRUE(LittleFS.exists("/folder/nested/file.txt"));
    LittleFS.fail_remove_path.clear();
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteDirectory, "/folder"), FileManagerResult::Ok);
    EXPECT_FALSE(LittleFS.exists("/folder"));
    EXPECT_FALSE(LittleFS.exists("/folder/nested/file.txt"));

    LittleFS.directories.insert("/tree");
    std::string path = "/tree";
    for (unsigned index = 0; index < 16; ++index) {
        path += "/d";
        LittleFS.directories.insert(path);
    }
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteDirectory, "/tree"), FileManagerResult::TraversalLimit);
    EXPECT_TRUE(LittleFS.exists(path.c_str()));
    const std::atomic<bool> cancelled{true};
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteDirectory, "/tree", &cancelled),
              FileManagerResult::Cancelled);
}

TEST(FileManager, StorageUploadStreamsAndRejectsDuplicatePublication) {
    reset_storage();
    FileManagerUpload* upload = nullptr;
    ASSERT_EQ(file_manager_upload_begin("/new.txt", 5, &upload), FileManagerResult::Ok);
    EXPECT_EQ(active_mutations, 1U);
    const uint8_t bytes[] = {'h', 'e', 'l', 'l', 'o'};
    EXPECT_EQ(file_manager_upload_write(upload, bytes, 2, 0, 5), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_write(upload, bytes + 2, 3, 2, 5), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Ok);
    EXPECT_EQ(LittleFS.files["/new.txt"], std::vector<uint8_t>(bytes, bytes + 5));
    EXPECT_EQ(active_mutations, 0U);
    EXPECT_EQ(file_manager_upload_begin("/new.txt", 0, &upload), FileManagerResult::Conflict);
    EXPECT_EQ(active_mutations, 0U);

    ASSERT_EQ(file_manager_upload_begin("/empty.txt", 0, &upload), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Ok);
    EXPECT_TRUE(LittleFS.files["/empty.txt"].empty());
    EXPECT_EQ(active_mutations, 0U);

    ASSERT_EQ(file_manager_upload_begin("/raced.txt", 1, &upload), FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, bytes, 1, 0, 1), FileManagerResult::Ok);
    add_file("/raced.txt");
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Conflict);
    EXPECT_EQ(LittleFS.files["/raced.txt"], std::vector<uint8_t>({1}));
    EXPECT_EQ(active_mutations, 0U);
}

TEST(FileManager, StorageUploadCleansUpAfterErrorsAndCancellation) {
    reset_storage();
    FileManagerUpload* upload = nullptr;
    const uint8_t byte = 42;
    ASSERT_EQ(file_manager_upload_begin("/invalid.txt", 1, &upload), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_write(upload, &byte, 1, 1, 1), FileManagerResult::InvalidPath);
    EXPECT_EQ(file_manager_upload_abort(upload), FileManagerResult::Ok);
    EXPECT_TRUE(LittleFS.files.empty());
    EXPECT_EQ(active_mutations, 0U);

    ASSERT_EQ(file_manager_upload_begin("/short.txt", 1, &upload), FileManagerResult::Ok);
    LittleFS.short_write = true;
    EXPECT_EQ(file_manager_upload_write(upload, &byte, 1, 0, 1), FileManagerResult::IoError);
    LittleFS.short_write = false;
    EXPECT_EQ(file_manager_upload_abort(upload), FileManagerResult::Ok);
    EXPECT_TRUE(LittleFS.files.empty());
    EXPECT_EQ(active_mutations, 0U);

    ASSERT_EQ(file_manager_upload_begin("/cancel.txt", 0, &upload), FileManagerResult::Ok);
    const std::atomic<bool> cancelled{true};
    EXPECT_EQ(file_manager_upload_finish(upload, &cancelled), FileManagerResult::Cancelled);
    EXPECT_TRUE(LittleFS.files.empty());
    EXPECT_EQ(active_mutations, 0U);
}

TEST(FileManager, StorageUploadRequiresExclusivePublicationAndCanBeRetried) {
    reset_storage();
    FileManagerUpload* upload = nullptr;
    ASSERT_EQ(file_manager_upload_begin("/new.txt", 0, &upload), FileManagerResult::Ok);
    ASSERT_TRUE(ota_activity_try_begin_config_write());
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Busy);
    EXPECT_TRUE(LittleFS.files.empty());
    EXPECT_EQ(active_mutations, 1U);
    ota_activity_finish_config_write();

    ASSERT_EQ(file_manager_upload_begin("/new.txt", 0, &upload), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Ok);
    EXPECT_EQ(active_mutations, 0U);
    EXPECT_FALSE(active_publication);
}

TEST(FileManager, ImageUploadValidatesContentScopeAndPreservesCommittedWarnings) {
    reset_storage();
    FileManagerUpload* upload = nullptr;
    EXPECT_EQ(file_manager_upload_begin("/images/album/photo.jpg", 8, &upload, "images"),
              FileManagerResult::Unsupported);
    EXPECT_EQ(file_manager_upload_begin("/images/photo.jpg", 0, &upload, "images"),
              FileManagerResult::InvalidContent);
    EXPECT_EQ(file_manager_upload_begin("/images/photo.jpg", 4 * 1024 * 1024 + 1, &upload, "images"),
              FileManagerResult::TooLarge);
    ASSERT_EQ(file_manager_upload_begin("/images/photo.jpg", 3, &upload, "images"), FileManagerResult::Ok);
    const uint8_t invalid[] = {1, 2, 3};
    ASSERT_EQ(file_manager_upload_write(upload, invalid, 3, 0, 3), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::InvalidContent);
    EXPECT_EQ(image_upload_error.find("upload:"), 0U);
    EXPECT_TRUE(LittleFS.files.empty());
    EXPECT_FALSE(image_mutating);
    EXPECT_EQ(active_mutations, 0U);

    const uint8_t jpeg[] = {0xff, 0xd8, 0xff, 0x01, 0xff, 0xd9};
    ASSERT_EQ(file_manager_upload_begin("/images/photo.jpg", sizeof(jpeg), &upload, "images"),
              FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, jpeg, 2, 0, sizeof(jpeg)), FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, jpeg + 2, sizeof(jpeg) - 2, 2, sizeof(jpeg)),
              FileManagerResult::Ok);
    image_reload_ok = false;
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::CommittedWarning);
    EXPECT_EQ(LittleFS.files["/images/photo.jpg"], std::vector<uint8_t>(jpeg, jpeg + sizeof(jpeg)));
    EXPECT_FALSE(image_mutating);
    EXPECT_EQ(image_reloads, 1U);
    EXPECT_EQ(active_mutations, 0U);
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteFile, "/images/photo.jpg",
                                         nullptr, "images"), FileManagerResult::CommittedWarning);
    EXPECT_TRUE(LittleFS.files.empty());
    EXPECT_EQ(active_mutations, 0U);
}

TEST(FileManager, PngValidationRejectsOversizeAndTruncatedImages) {
    reset_storage();
    const uint8_t png[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13,
        'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 0xae, 0x42, 0x60, 0x82};
    auto publish = [&](const uint8_t* bytes, size_t count) {
        FileManagerUpload* upload = nullptr;
        EXPECT_EQ(file_manager_upload_begin("/images/photo.png", count, &upload, "images"),
                  FileManagerResult::Ok);
        EXPECT_EQ(file_manager_upload_write(upload, bytes, count, 0, count), FileManagerResult::Ok);
        return file_manager_upload_finish(upload, nullptr);
    };
    EXPECT_EQ(publish(png, sizeof(png) - 1), FileManagerResult::InvalidContent);
    uint8_t oversize[sizeof(png)];
    memcpy(oversize, png, sizeof(png));
    oversize[16] = 1;
    EXPECT_EQ(publish(oversize, sizeof(oversize)), FileManagerResult::InvalidContent);
    EXPECT_EQ(publish(png, sizeof(png)), FileManagerResult::Ok);
}

TEST(FileManager, FailsExplicitlyWhenPsramPageAllocationFails) {
    reset_storage();
    fail_page_allocation = true;
    FileManagerPage page = {};
    EXPECT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Name, false, nullptr, &page),
              FileManagerResult::AllocationFailure);
    EXPECT_EQ(page.entries, nullptr);
    EXPECT_EQ(mount_calls, 0U);
    EXPECT_EQ(last_allocation_caps, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

TEST(FileManager, UsesSmallInternalPageWhenPsramIsUnavailable) {
    reset_storage();
    page_psram_available = false;
    FileManagerPage page = {};
    ASSERT_EQ(file_manager_list_page(storage_provider(), "/", FileManagerSort::Name, false, nullptr, &page),
              FileManagerResult::Ok);
    EXPECT_EQ(last_allocation_caps, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    file_manager_page_release(&page);
}

TEST(FileManager, ReopensWorkerSlotWhenInternalTaskAllocationFails) {
    reset_storage();
    const FileManagerProvider& provider = storage_provider();
    EXPECT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::AllocationFailure);
    EXPECT_FALSE(file_manager_worker_complete());
    EXPECT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::AllocationFailure);
}

TEST(FileManager, ReclaimsCompletedTaskBeforeResponseReleaseAndReopensWorker) {
    reset_storage();
    add_file("/one.txt");
    fail_task_allocation = false;
    const FileManagerProvider& provider = storage_provider();
    ASSERT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Ok);
    ASSERT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Busy);
    run_pending_task();
    ASSERT_TRUE(file_manager_worker_complete());
    ASSERT_NE(file_manager_worker_page(), nullptr);
    file_manager_poll();
    EXPECT_EQ(reclaimed_task_allocations, 2U);
    EXPECT_EQ(fake_task.state, eDeleted);
    EXPECT_NE(file_manager_worker_page(), nullptr);

    file_manager_worker_release();
    file_manager_poll();
    EXPECT_FALSE(file_manager_worker_complete());
    EXPECT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Ok);
    file_manager_worker_release();
    run_pending_task();
    file_manager_poll();
    EXPECT_EQ(reclaimed_task_allocations, 4U);
}

TEST(FileManager, DisconnectCancelsBeforeWorkerCompletionThenReclaimsResources) {
    reset_storage();
    add_file("/one.txt");
    fail_task_allocation = false;
    const FileManagerProvider& provider = storage_provider();
    ASSERT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Ok);
    file_manager_worker_release();
    file_manager_poll();
    EXPECT_EQ(fake_task.state, eReady);
    EXPECT_EQ(reclaimed_task_allocations, 0U);

    run_pending_task();
    EXPECT_TRUE(file_manager_worker_complete());
    file_manager_poll();
    EXPECT_EQ(fake_task.state, eDeleted);
    EXPECT_EQ(reclaimed_task_allocations, 2U);
    EXPECT_FALSE(file_manager_worker_complete());
    EXPECT_EQ(file_manager_worker_list_start(provider, "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Ok);
    file_manager_worker_release();
    run_pending_task();
    file_manager_poll();
}

TEST(FileManager, StorageMutationUsesWorkerSlotAndRespectsDisconnect) {
    reset_storage();
    fail_task_allocation = false;
    LittleFS.directories.insert("/folder");
    add_file("/folder/one.txt");
    ASSERT_EQ(file_manager_worker_storage_mutation_start(FileManagerStorageMutation::DeleteDirectory, "/folder"),
              FileManagerResult::Ok);
    EXPECT_EQ(file_manager_worker_list_start(storage_provider(), "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Busy);
    file_manager_worker_release();
    run_pending_task();
    EXPECT_EQ(file_manager_worker_result(), FileManagerResult::Cancelled);
    EXPECT_TRUE(LittleFS.exists("/folder/one.txt"));
    file_manager_poll();
    EXPECT_EQ(reclaimed_task_allocations, 2U);
    EXPECT_FALSE(file_manager_worker_complete());
}

TEST(FileManager, UploadWorkerOwnsCleanupAfterDisconnect) {
    reset_storage();
    fail_task_allocation = false;
    ASSERT_EQ(file_manager_worker_upload_reserve(), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_worker_list_start(storage_provider(), "/", FileManagerSort::Name, false, nullptr),
              FileManagerResult::Busy);
    FileManagerUpload* upload = nullptr;
    ASSERT_EQ(file_manager_upload_begin("/upload.txt", 1, &upload), FileManagerResult::Ok);
    const uint8_t byte = 42;
    ASSERT_EQ(file_manager_upload_write(upload, &byte, 1, 0, 1), FileManagerResult::Ok);
    ASSERT_EQ(file_manager_worker_upload_finish_start(upload), FileManagerResult::Ok);
    file_manager_worker_release();
    file_manager_poll();
    EXPECT_EQ(active_mutations, 1U);
    run_pending_task();
    EXPECT_EQ(file_manager_worker_result(), FileManagerResult::Cancelled);
    EXPECT_EQ(active_mutations, 0U);
    EXPECT_TRUE(LittleFS.files.empty());
    file_manager_poll();
    EXPECT_EQ(reclaimed_task_allocations, 2U);
    EXPECT_EQ(file_manager_worker_upload_reserve(), FileManagerResult::Ok);
    file_manager_worker_release();
    file_manager_poll();
}

TEST(FileManager, UploadWorkerAllocationFailureReturnsOwnershipToCaller) {
    reset_storage();
    ASSERT_EQ(file_manager_worker_upload_reserve(), FileManagerResult::Ok);
    FileManagerUpload* upload = nullptr;
    ASSERT_EQ(file_manager_upload_begin("/upload.txt", 0, &upload), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_worker_upload_finish_start(upload), FileManagerResult::AllocationFailure);
    EXPECT_EQ(active_mutations, 1U);
    EXPECT_EQ(file_manager_upload_abort(upload), FileManagerResult::Ok);
    EXPECT_EQ(active_mutations, 0U);
    EXPECT_TRUE(LittleFS.files.empty());
    file_manager_worker_release();
    file_manager_poll();
    EXPECT_EQ(file_manager_worker_upload_reserve(), FileManagerResult::Ok);
    file_manager_worker_release();
    file_manager_poll();
}

TEST(FileManager, FiltersImageEntriesAndLimitsNavigationToOneAlbumLevel) {
    reset_storage();
    LittleFS.directories.insert("/images");
    LittleFS.directories.insert("/images/album");
    LittleFS.directories.insert("/images/album/nested");
    add_file("/images/cover.jpg");
    add_file("/images/album/photo.png");
    add_file("/images/album/nested/hidden.jpg");
    add_file("/images/readme.txt");

    const FileManagerProvider& provider = image_provider();
    EXPECT_TRUE(file_manager_directory_is_allowed(provider, "/images"));
    EXPECT_TRUE(file_manager_directory_is_allowed(provider, "/images/album"));
    EXPECT_FALSE(file_manager_directory_is_allowed(provider, "/images/album/nested"));
    EXPECT_TRUE(file_manager_file_is_allowed(provider, "/images/album/photo.png"));
    EXPECT_FALSE(file_manager_file_is_allowed(provider, "/images/album/nested/hidden.jpg"));

    FileManagerPage page = {};
    ASSERT_EQ(file_manager_list_page(provider, "/images", FileManagerSort::Name, false, nullptr, &page),
              FileManagerResult::Ok);
    ASSERT_EQ(page.count, 2U);
    EXPECT_EQ(page.total_entries, 2U);
    EXPECT_EQ(page.total_files, 1U);
    EXPECT_TRUE(page.entries[0].directory);
    EXPECT_STREQ(page.entries[0].name(), "album");
    EXPECT_STREQ(page.entries[1].name(), "cover.jpg");
    file_manager_page_release(&page);

    ASSERT_EQ(file_manager_list_page(provider, "/images/album", FileManagerSort::Name, false, nullptr, &page),
              FileManagerResult::Ok);
    ASSERT_EQ(page.count, 1U);
    EXPECT_STREQ(page.entries[0].name(), "photo.png");
    file_manager_page_release(&page);
}

TEST(FileManager, SnapshotProviderListsAndDeletesLatestAlongsideDatedFolders) {
    reset_storage();
    LittleFS.directories.insert("/camera");
    LittleFS.directories.insert("/camera/20260101");
    add_file("/camera/latest.jpg");
    add_file("/camera/20260101/123456.jpg");

    const FileManagerProvider* provider = file_manager_provider_find("snapshots");
    ASSERT_NE(provider, nullptr);
    EXPECT_TRUE(file_manager_file_is_allowed(*provider, "/camera/latest.jpg"));
    EXPECT_FALSE(file_manager_file_is_allowed(*provider, "/camera/other.jpg"));
    EXPECT_FALSE(file_manager_file_is_allowed(*provider, "/camera"));
    EXPECT_FALSE(file_manager_directory_is_allowed(*provider, "/camera/not-a-date"));
    EXPECT_TRUE(file_manager_file_is_allowed(*provider, "/camera/20260101/123456.jpg"));

    FileManagerPage page = {};
    ASSERT_EQ(file_manager_list_page(*provider, "/camera", FileManagerSort::Name, true, nullptr, &page),
              FileManagerResult::Ok);
    ASSERT_EQ(page.count, 2U);
    EXPECT_TRUE(page.entries[0].directory);
    EXPECT_STREQ(page.entries[0].name(), "20260101");
    EXPECT_FALSE(page.entries[1].directory);
    EXPECT_STREQ(page.entries[1].path, "/camera/latest.jpg");
    file_manager_page_release(&page);
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteFile,
                                          "/camera/latest.jpg", nullptr, "snapshots"),
              FileManagerResult::Ok);
    EXPECT_FALSE(LittleFS.exists("/camera/latest.jpg"));
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteDirectory,
                                          "/camera", nullptr, "snapshots"),
              FileManagerResult::InvalidPath);
}

TEST(FileManager, MusicProviderUsesMutationAdmissionAndReportsCommittedRefreshFailure) {
    reset_storage();
    const FileManagerProvider* provider = file_manager_provider_find("music");
    ASSERT_NE(provider, nullptr);
    EXPECT_TRUE(provider->operations.upload);
    EXPECT_TRUE(provider->operations.browse_folders);
    EXPECT_EQ(file_manager_upload_begin("/media/track.mp3", 1, nullptr, "music"),
              FileManagerResult::InvalidPath);
    FileManagerUpload* upload = nullptr;
    music_catalog_available = false;
    ASSERT_EQ(file_manager_upload_begin("/media/track.mp3", 1, &upload, "music"), FileManagerResult::Ok);
    const uint8_t byte = 0xff;
    ASSERT_EQ(file_manager_upload_write(upload, &byte, 1, 0, 1), FileManagerResult::Ok);
    music_refresh_ok = false;
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::CommittedWarning);
    EXPECT_TRUE(LittleFS.exists("/media/track.mp3"));
    EXPECT_EQ(music_refreshes, 1U);
    EXPECT_EQ(music_mutation_ends, 1U);
    EXPECT_FALSE(music_mutating);

    music_refresh_ok = true;
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteFile, "/media/track.mp3",
                                          nullptr, "music"), FileManagerResult::Ok);
    EXPECT_FALSE(LittleFS.exists("/media/track.mp3"));
    EXPECT_EQ(music_refreshes, 2U);
    EXPECT_EQ(music_mutation_ends, 2U);
    EXPECT_FALSE(music_mutating);
}

TEST(FileManager, MusicAndSoundDeletionPreserveAdmissionAndFailureHandling) {
    reset_storage();
    using Mutation = FileManagerStorageMutation;
    add_file("/media/track.mp3");
    add_file("/sounds/Alert.mp3");
    music_admission_available = false;
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/media/track.mp3", nullptr, "music"),
              FileManagerResult::Busy);
    EXPECT_TRUE(LittleFS.exists("/media/track.mp3"));
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/sounds/Alert.mp3", nullptr, "sounds"),
              FileManagerResult::Ok);
    EXPECT_EQ(music_mutation_ends, 0U);

    music_admission_available = true;
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/media/missing.mp3", nullptr, "music"),
              FileManagerResult::NotFound);
    LittleFS.fail_remove_path = "/media/track.mp3";
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/media/track.mp3", nullptr, "music"),
              FileManagerResult::IoError);
    EXPECT_FALSE(music_mutating);
    EXPECT_EQ(music_refreshes, 0U);
    EXPECT_EQ(music_mutation_ends, 2U);
    LittleFS.fail_remove_path.clear();
    music_refresh_ok = false;
    EXPECT_EQ(file_manager_storage_mutate(Mutation::DeleteFile, "/media/track.mp3", nullptr, "music"),
              FileManagerResult::CommittedWarning);
    EXPECT_FALSE(LittleFS.exists("/media/track.mp3"));
    EXPECT_EQ(music_refreshes, 1U);
    EXPECT_EQ(music_mutation_ends, 3U);
    EXPECT_EQ(active_mutations, 0U);
}

TEST(FileManager, FontProviderUsesStoreValidationGenerationAndActiveCoordination) {
    reset_storage();
    const FileManagerProvider* provider = file_manager_provider_find("fonts");
    ASSERT_NE(provider, nullptr);
    EXPECT_EQ(provider->name_mode, FileManagerNameMode::AssetId);
    EXPECT_STREQ(provider->required_extension, ".ttf");
    EXPECT_STREQ(provider->name_pattern, "^[a-z0-9_-]{1,31}$");
    EXPECT_EQ(provider->max_name_bytes, FONT_NAME_MAX_LEN - 1);
    EXPECT_FALSE(file_manager_file_is_allowed(*provider, "/fonts/Upper.ttf"));

    FileManagerUpload* upload = nullptr;
    ASSERT_EQ(file_manager_upload_begin("/fonts/fixture.ttf", sizeof(valid_font), &upload, "fonts"),
              FileManagerResult::Ok);
    const size_t split = sizeof(valid_font) / 2;
    ASSERT_EQ(file_manager_upload_write(upload, valid_font, split, 0, sizeof(valid_font)),
              FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, valid_font + split, sizeof(valid_font) - split,
                                        split, sizeof(valid_font)), FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Ok);
    const uint32_t generation = font_store_generation();
    EXPECT_EQ(generation, 1U);
    EXPECT_EQ(file_manager_upload_begin("/fonts/fixture.ttf", 1, &upload, "fonts"),
              FileManagerResult::Conflict);

    FileManagerPage page = {};
    ASSERT_EQ(file_manager_list_page(*provider, "/fonts", FileManagerSort::Name, false, nullptr, &page),
              FileManagerResult::Ok);
    ASSERT_EQ(page.count, 1U);
    EXPECT_STREQ(page.entries[0].name(), "fixture.ttf");
    file_manager_page_release(&page);

    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteFile, "/fonts/fixture.ttf",
                                          nullptr, "fonts"), FileManagerResult::Ok);
    EXPECT_EQ(font_store_generation(), generation + 1);
    EXPECT_FALSE(LittleFS.exists("/fonts/fixture.ttf"));
    EXPECT_EQ(active_mutations, 0U);
}

TEST(FileManager, SoundProviderStreamsValidatesAndPublishesCreateOnly) {
    reset_storage();
    const FileManagerProvider* provider = file_manager_provider_find("sounds");
    ASSERT_NE(provider, nullptr);
    EXPECT_TRUE(provider->operations.play);
    EXPECT_STREQ(provider->required_extension, ".mp3");
    EXPECT_STREQ(provider->name_pattern, "^[a-zA-Z0-9_-]{1,31}$");
    EXPECT_FALSE(file_manager_file_is_allowed(*provider, "/sounds/with space.mp3"));

    const uint8_t invalid[] = {'n', 'o', 'p', 'e'};
    FileManagerUpload* upload = nullptr;
    ASSERT_EQ(file_manager_upload_begin("/sounds/bad.mp3", sizeof(invalid), &upload, "sounds"),
              FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, invalid, sizeof(invalid), 0, sizeof(invalid)),
              FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::InvalidContent);
    EXPECT_FALSE(LittleFS.exists("/sounds/bad.mp3"));
    EXPECT_EQ(active_mutations, 0U);

    const uint8_t valid[] = {'I', 'D', '3', 4, 0};
    ASSERT_EQ(file_manager_upload_begin("/sounds/Mix_1.mp3", sizeof(valid), &upload, "sounds"),
              FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, valid, 2, 0, sizeof(valid)), FileManagerResult::Ok);
    ASSERT_EQ(file_manager_upload_write(upload, valid + 2, sizeof(valid) - 2, 2, sizeof(valid)),
              FileManagerResult::Ok);
    EXPECT_EQ(file_manager_upload_finish(upload, nullptr), FileManagerResult::Ok);
    EXPECT_EQ(LittleFS.files["/sounds/Mix_1.mp3"], std::vector<uint8_t>(valid, valid + sizeof(valid)));
    EXPECT_EQ(file_manager_upload_begin("/sounds/Mix_1.mp3", sizeof(valid), &upload, "sounds"),
              FileManagerResult::Conflict);
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteFile, "/sounds/Mix_1.mp3",
                                          nullptr, "sounds"), FileManagerResult::Ok);
    EXPECT_FALSE(LittleFS.exists("/sounds/Mix_1.mp3"));
    EXPECT_EQ(active_mutations, 0U);
}

TEST(FileManager, SnapshotFoldersDeleteRecursivelyWithinDatedScope) {
    reset_storage();
    const FileManagerProvider* provider = file_manager_provider_find("snapshots");
    ASSERT_NE(provider, nullptr);
    EXPECT_TRUE(file_manager_directory_is_allowed(*provider, "/camera/20261219"));
    EXPECT_FALSE(file_manager_directory_is_allowed(*provider, "/camera/not-a-date"));
    LittleFS.directories.insert("/camera");
    LittleFS.directories.insert("/camera/20261219");
    LittleFS.directories.insert("/camera/20261219/nested");
    add_file("/camera/20261219/112233.jpg");
    add_file("/camera/20261219/nested/445566.jpg");
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteDirectory,
                                          "/camera/20261219", nullptr, "snapshots"),
              FileManagerResult::Ok);
    EXPECT_FALSE(LittleFS.exists("/camera/20261219"));
    EXPECT_FALSE(LittleFS.exists("/camera/20261219/112233.jpg"));
    EXPECT_EQ(file_manager_storage_mutate(FileManagerStorageMutation::DeleteDirectory,
                                          "/camera/not-a-date", nullptr, "snapshots"),
              FileManagerResult::InvalidPath);
}
