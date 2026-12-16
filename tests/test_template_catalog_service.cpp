#include "template_catalog_service.h"
#include "web_portal_templates.h"
#include "fs_health.h"
#include "ota_activity.h"
#include "storage.h"
#include "pad_binding.h"
#include "pad_composition.h"

#include "widgets/template_config.h"

#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

FakeIndexedStorage LittleFS;

bool portal_auth_gate(AsyncWebServerRequest* request) {
    if (request->authorized) return true;
    request->send(401, "application/json", "{\"success\":false,\"message\":\"Authentication required\"}");
    return false;
}

namespace {
constexpr const char* primary = "/config/templates.json";
constexpr const char* backup = "/config/templates.json.bak";
constexpr const char* temporary = "/config/templates.json.tmp";
constexpr const char* first = "{\"schema\":2,\"templates\":[]}";
constexpr const char* second = "{\"schema\":2,\"templates\": []}";
size_t live_allocations = 0;
size_t fail_at = 0;
size_t allocation_calls = 0;
bool fail_all = false;
bool fail_backup_rename = false;
bool fail_final_rename = false;
bool fail_rollback = false;
bool fail_after_commit = false;
bool check_guard = false;

void check_writer() {
    if (!check_guard) return;
    EXPECT_TRUE(ota_activity_is_busy());
    EXPECT_FALSE(ota_activity_try_begin());
}

void rename_hook(const char* from, const char* to) {
    check_writer();
    LittleFS.fail_rename =
        (fail_backup_rename && !strcmp(from, primary) && !strcmp(to, backup)) ||
        (fail_final_rename && !strcmp(from, temporary) && !strcmp(to, primary)) ||
        (fail_rollback && !strcmp(from, backup) && !strcmp(to, primary));
    if (fail_after_commit && !strcmp(from, temporary) && !strcmp(to, primary)) fail_all = true;
}

void write_hook(const char*, size_t) {
    check_writer();
}
void remove_hook(const char*) { check_writer(); }
void read_hook(const char*, size_t) { check_writer(); }

void put(const char* path, const char* value) {
    LittleFS.files[path] = std::vector<uint8_t>(value, value + strlen(value));
}
std::string disk(const char* path) {
    const auto& data = LittleFS.files.at(path);
    return std::string(data.begin(), data.end());
}
std::string active_text() {
    TemplateCatalogGeneration* generation = template_catalog_service_acquire();
    if (!generation) return {};
    size_t length;
    const char* text = template_catalog_text(template_catalog_service_catalog(generation), &length);
    std::string result(text, length);
    template_catalog_service_release(generation);
    return result;
}
std::string response_text(AsyncWebServerRequest& request) {
    return request.response ? request.response->read_all() : request.response_body;
}
void post_chunk(AsyncWebServerRequest& request, const char* text, size_t length,
                size_t index, size_t total) {
    request.body_length = total;
    handlePostTemplateCatalogBody(&request,
        length ? reinterpret_cast<uint8_t*>(const_cast<char*>(text)) : nullptr, length, index, total);
}
TemplateCatalogSaveResult save(const char* value) {
    uint32_t admission;
    const auto result = template_catalog_service_begin_save(&admission);
    EXPECT_EQ(result, TemplateCatalogServiceResult::Ok);
    if (result != TemplateCatalogServiceResult::Ok) return {};
    TemplateCatalogError error;
    check_guard = true;
    auto saved = template_catalog_service_save(admission, value, strlen(value), &error);
    check_guard = false;
    EXPECT_TRUE(template_catalog_service_end_save(admission));
    return saved;
}

class TemplateCatalogService : public ::testing::Test {
protected:
    void SetUp() override {
        template_catalog_service_reset_for_test();
        LittleFS = FakeIndexedStorage{};
        LittleFS.rename_hook = rename_hook;
        LittleFS.write_hook = write_hook;
        LittleFS.read_hook = read_hook;
        LittleFS.remove_hook = remove_hook;
        fail_at = allocation_calls = 0;
        fail_all = fail_backup_rename = fail_final_rename = fail_rollback = fail_after_commit = false;
        check_guard = false;
        ASSERT_EQ(live_allocations, 0u);
    }
    void TearDown() override {
        fail_all = false;
        fail_at = 0;
        template_catalog_service_reset_for_test();
        EXPECT_EQ(live_allocations, 0u);
    }
};
}

void* heap_caps_malloc(size_t size, uint32_t caps) {
    EXPECT_TRUE(caps & MALLOC_CAP_SPIRAM);
    if (fail_all || ++allocation_calls == fail_at) return nullptr;
    void* memory = malloc(size);
    if (memory) ++live_allocations;
    return memory;
}
void* heap_caps_realloc(void* pointer, size_t size, uint32_t caps) {
    EXPECT_TRUE(caps & MALLOC_CAP_SPIRAM);
    if (!size) {
        if (pointer) --live_allocations;
        free(pointer);
        return nullptr;
    }
    if (fail_all || ++allocation_calls == fail_at) return nullptr;
    void* result = realloc(pointer, size);
    if (result && !pointer) ++live_allocations;
    return result;
}
void heap_caps_free(void* pointer) {
    if (pointer) --live_allocations;
    free(pointer);
}
bool psramFound() { return true; }
size_t heap_caps_get_total_size(uint32_t) { return 1024 * 1024; }
extern "C" void mqtt_sub_store_ensure_binding_subscribed(const char*) {}
extern "C" void fs_health_get(FSHealthStats* stats) { *stats = {}; }
extern "C" void fs_health_set_storage_usage(uint64_t, uint64_t) {}

TEST_F(TemplateCatalogService, EmptyAndTempOnlyBoot) {
    put(temporary, second);
    EXPECT_EQ(template_catalog_service_state(), TemplateCatalogState::Initializing);
    template_catalog_service_init();
    EXPECT_EQ(template_catalog_service_state(), TemplateCatalogState::Ready);
    EXPECT_EQ(template_catalog_service_generation(), 1u);
    EXPECT_EQ(active_text(), first);
    EXPECT_FALSE(LittleFS.exists(primary));
    EXPECT_EQ(disk(temporary), second);
}

TEST_F(TemplateCatalogService, ValidatedBackupRecoveryPreservesLastGoodOnFailure) {
    put(primary, "broken");
    put(backup, first);
    template_catalog_service_init();
    ASSERT_EQ(active_text(), first);
    EXPECT_EQ(disk(primary), "broken");
    EXPECT_EQ(disk(backup), first);
    LittleFS.short_write = true;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::StorageFailed);
    LittleFS.short_write = false;
    EXPECT_EQ(disk(primary), first);
    EXPECT_EQ(active_text(), first);
    EXPECT_EQ(template_catalog_service_generation(), 1u);
    auto result = save(second);
    EXPECT_EQ(result.result, TemplateCatalogServiceResult::Ok);
    EXPECT_EQ(result.generation, 2u);
    EXPECT_EQ(disk(primary), second);
    EXPECT_EQ(active_text(), second);
}

TEST_F(TemplateCatalogService, CorruptAndUnreadableFilesAreUnavailable) {
    put(primary, "broken");
    put(backup, "broken too");
    template_catalog_service_init();
    EXPECT_EQ(template_catalog_service_state(), TemplateCatalogState::Unavailable);
    EXPECT_EQ(template_catalog_service_generation(), 0u);
    EXPECT_EQ(disk(primary), "broken");
    EXPECT_EQ(disk(backup), "broken too");
    template_catalog_service_reset_for_test();
    put(primary, first);
    LittleFS.fail_open_path = primary;
    template_catalog_service_init();
    EXPECT_EQ(template_catalog_service_state(), TemplateCatalogState::Unavailable);
}

TEST_F(TemplateCatalogService, BackupPromotionFailureLeavesBackupIntact) {
    put(primary, "broken");
    put(backup, first);
    template_catalog_service_init();
    fail_rollback = true;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::RecoveryFailed);
    EXPECT_EQ(disk(backup), first);
    EXPECT_EQ(active_text(), first);
    EXPECT_EQ(template_catalog_service_generation(), 1u);
    fail_rollback = false;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::Ok);
    EXPECT_EQ(disk(primary), second);
}

TEST_F(TemplateCatalogService, MissingPrimarySelectsValidatedBackup) {
    put(backup, first);
    template_catalog_service_init();
    ASSERT_EQ(active_text(), first);
    EXPECT_FALSE(LittleFS.exists(primary));
    EXPECT_EQ(disk(backup), first);
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::Ok);
    EXPECT_EQ(disk(primary), second);
}

TEST_F(TemplateCatalogService, RetainedReadersAndBusyAdmission) {
    template_catalog_service_init();
    auto* a = template_catalog_service_acquire();
    auto* b = template_catalog_service_acquire();
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(save(second).generation, 2u);
    uint32_t admission = 0;
    EXPECT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Busy);
    EXPECT_EQ(template_catalog_service_generation_id(a), 1u);
    template_catalog_service_release(a);
    EXPECT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Busy);
    template_catalog_service_release(b);
    ASSERT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Ok);
    EXPECT_FALSE(template_catalog_service_end_save(admission + 1));
    EXPECT_TRUE(template_catalog_service_end_save(admission));
}

TEST_F(TemplateCatalogService, TemporaryDiscoveryReferenceDoesNotPinRetiringGeneration) {
    constexpr const char* referenced =
        "{\"schema\":2,\"templates\":[{\"id\":\"used\",\"name\":\"Used\","
        "\"view\":{\"type\":\"column\",\"children\":[{\"type\":\"label\",\"text\":\"Ready\"}]}}]}";
    put(primary, referenced);
    template_catalog_service_init();
    TemplateCatalogGeneration* generation = template_catalog_service_acquire();
    ASSERT_NE(generation, nullptr);
    const TemplateCatalog* catalog = template_catalog_service_catalog(generation);
    const TemplateDefinition* definition = template_catalog_find(catalog, "used");
    ASSERT_NE(definition, nullptr);
    unsigned visited = 0;
    ASSERT_TRUE(template_catalog_visit_bindings(catalog, definition,
        [](const char*, const ListSourceDescriptor*, const ItemBindingScopeSpec*,
           const char*, void* context) {
            ++*static_cast<unsigned*>(context);
        }, &visited));
    EXPECT_EQ(visited, 1u);
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::Ok);
    uint32_t admission;
    EXPECT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Busy);
    template_catalog_service_release(generation);
    template_catalog_service_loop();
    ASSERT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Ok);
    EXPECT_TRUE(template_catalog_service_end_save(admission));
}

TEST_F(TemplateCatalogService, RecoverableWriteAndRenameFailuresKeepLastGood) {
    put(primary, first);
    template_catalog_service_init();
    LittleFS.fail_open_path = temporary;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::StorageFailed);
    LittleFS.fail_open_path.clear();
    LittleFS.short_write = true;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::StorageFailed);
    LittleFS.short_write = false;
    LittleFS.short_read_path = temporary;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::StorageFailed);
    LittleFS.short_read_path.clear();
    fail_backup_rename = true;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::StorageFailed);
    fail_backup_rename = false;
    fail_final_rename = true;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::StorageFailed);
    fail_final_rename = false;
    EXPECT_EQ(disk(primary), first);
    EXPECT_EQ(active_text(), first);
    EXPECT_EQ(template_catalog_service_generation(), 1u);
}

TEST_F(TemplateCatalogService, RollbackFailureIsExplicitAndBackupSurvives) {
    put(primary, first);
    template_catalog_service_init();
    fail_final_rename = fail_rollback = true;
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::RecoveryFailed);
    EXPECT_EQ(disk(backup), first);
    EXPECT_EQ(active_text(), first);
    EXPECT_EQ(template_catalog_service_generation(), 1u);
}

TEST_F(TemplateCatalogService, CleanupWarningPublishesAndLegacyBoolRemainsFalse) {
    put(primary, first);
    template_catalog_service_init();
    LittleFS.fail_remove_path = backup;
    const auto result = save(second);
    EXPECT_EQ(result.result, TemplateCatalogServiceResult::Ok);
    EXPECT_TRUE(result.backup_cleanup_pending);
    EXPECT_EQ(result.generation, 2u);
    EXPECT_EQ(disk(primary), second);
    EXPECT_EQ(disk(backup), first);
    EXPECT_EQ(active_text(), second);
    LittleFS.fail_remove_path.clear();
    ASSERT_TRUE(LittleFS.remove(backup));
    LittleFS.fail_remove_path = backup;
    EXPECT_FALSE(storage_write_atomic(primary, reinterpret_cast<const uint8_t*>(first), strlen(first)));
    EXPECT_EQ(disk(primary), first);
    EXPECT_EQ(disk(backup), second);
}

TEST_F(TemplateCatalogService, AllocationAndPostCommitBehavior) {
    put(primary, first);
    template_catalog_service_init();
    char* copy = nullptr;
    size_t length = 0;
    fail_all = true;
    EXPECT_EQ(template_catalog_service_copy_document(&copy, &length), TemplateCatalogServiceResult::OutOfMemory);
    EXPECT_EQ(copy, nullptr);
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::OutOfMemory);
    fail_all = false;
    EXPECT_EQ(disk(primary), first);
    fail_after_commit = true;
    auto result = save(second);
    fail_all = false;
    EXPECT_EQ(result.result, TemplateCatalogServiceResult::Ok);
    EXPECT_EQ(result.generation, 2u);
    EXPECT_EQ(active_text(), second);
    EXPECT_EQ(template_catalog_service_copy_document(&copy, &length), TemplateCatalogServiceResult::Ok);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(std::string(copy, length), second);
    heap_caps_free(copy);
}

TEST_F(TemplateCatalogService, EveryCandidateAllocationFailureLeavesLastGood) {
    put(primary, first);
    template_catalog_service_init();
    allocation_calls = 0;
    ASSERT_EQ(save(second).result, TemplateCatalogServiceResult::Ok);
    const size_t total = allocation_calls;
    template_catalog_service_reset_for_test();
    put(primary, first);
    template_catalog_service_init();
    for (size_t failure = 1; failure <= total; ++failure) {
        allocation_calls = 0;
        fail_at = failure;
        const auto result = save(second);
        fail_at = 0;
        EXPECT_EQ(result.result, TemplateCatalogServiceResult::OutOfMemory) << failure;
        EXPECT_EQ(template_catalog_service_generation(), 1u) << failure;
        EXPECT_EQ(disk(primary), first) << failure;
        EXPECT_EQ(active_text(), first) << failure;
    }
}

TEST_F(TemplateCatalogService, CopiedDocumentDoesNotPinRetiringGenerations) {
    template_catalog_service_init();
    char* copy = nullptr;
    size_t length = 0;
    ASSERT_EQ(template_catalog_service_copy_document(&copy, &length), TemplateCatalogServiceResult::Ok);
    EXPECT_EQ(save(second).generation, 2u);
    EXPECT_EQ(save(first).generation, 3u);
    EXPECT_EQ(std::string(copy, length), first);
    heap_caps_free(copy);
}

TEST_F(TemplateCatalogService, ActiveOtaRejectsMutation) {
    put(primary, first);
    template_catalog_service_init();
    ASSERT_TRUE(ota_activity_try_begin());
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::ActivityBusy);
    ota_activity_finish();
    EXPECT_EQ(disk(primary), first);
    EXPECT_EQ(active_text(), first);
}

TEST_F(TemplateCatalogService, TemplateWidgetConfigPreservesValidMissingIds) {
    JsonDocument document;
    JsonObject button = document.to<JsonObject>();
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    for (const char* id : {"missing", "ABCDEFGHIJKLMNOPQRSTUVWXYZ123456", "a-b_1"}) {
        button["widget_template_id"] = id;
        EXPECT_EQ(template_widget_impl::validate(button), nullptr);
        ASSERT_TRUE(template_widget_impl::parse(button, data));
        EXPECT_STREQ(reinterpret_cast<const char*>(data), id);
    }
    for (const char* id : {"", "a b", "ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567"}) {
        button["widget_template_id"] = id;
        EXPECT_NE(template_widget_impl::validate(button), nullptr);
        EXPECT_FALSE(template_widget_impl::parse(button, data));
    }
    ASSERT_FALSE(deserializeJson(document, R"({"widget_template_id":"good\u0000bad"})"));
    EXPECT_NE(template_widget_impl::validate(document.as<JsonObjectConst>()), nullptr);
}

TEST_F(TemplateCatalogService, TemplateWidgetVisitsAndValidatesOnlyReferencedDefinitions) {
    pad_binding_init();
    constexpr const char* input =
        R"({"schema":2,"templates":[{"id":"used","name":"Used","view":{"type":"column","children":[{"type":"label","text":"[pad:missing]","style":{"text_color":"#112233"}}]}},{"id":"unused","name":"Unused","view":{"type":"column","children":[{"type":"label","text":"Other"}]}}]})";
    put(primary, input);
    template_catalog_service_init();
    ASSERT_EQ(template_catalog_service_state(), TemplateCatalogState::Ready);
    JsonDocument document;
    JsonObject pad = document.to<JsonObject>();
    JsonObject button = pad["buttons"].to<JsonArray>().add<JsonObject>();
    button["widget_type"] = "template";
    button["widget_template_id"] = "used";
    PadComposedContext context;
    ASSERT_EQ(pad_compose_context(pad, JsonObjectConst(), context), nullptr);
    const char* error = template_widget_impl::validate_context(pad, context);
    ASSERT_NE(error, nullptr);
    EXPECT_NE(strstr(error, "used"), nullptr);
    EXPECT_NE(strstr(error, ".text"), nullptr);

    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(template_widget_impl::parse(button, data));
    std::vector<std::string> values;
    template_widget_impl::visit_resources(data,
        [](WidgetResourceKind kind, const char*, uint8_t, const char* value, void* opaque) {
            if (kind == WidgetResourceKind::Binding)
                static_cast<std::vector<std::string>*>(opaque)->emplace_back(value);
        }, &values);
    ASSERT_EQ(values.size(), 2u);
    EXPECT_EQ(values[0], "[pad:missing]");
    EXPECT_EQ(values[1], "#112233");

    JsonDocument inherited;
    inherited["bindings"]["missing"] = "Available";
    ASSERT_EQ(pad_compose_context(pad, inherited.as<JsonObjectConst>(), context), nullptr);
    EXPECT_EQ(template_widget_impl::validate_context(pad, context), nullptr);
    ASSERT_EQ(save(first).result, TemplateCatalogServiceResult::Ok);
    values.clear();
    template_widget_impl::visit_resources(data,
        [](WidgetResourceKind, const char*, uint8_t, const char* value, void* opaque) {
            static_cast<std::vector<std::string>*>(opaque)->emplace_back(value);
        }, &values);
    EXPECT_TRUE(values.empty());
    EXPECT_EQ(template_widget_impl::validate_context(pad, context), nullptr);
    uint32_t admission;
    ASSERT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Ok);
    EXPECT_TRUE(template_catalog_service_end_save(admission));
    button["widget_template_id"] = "deleted";
    ASSERT_TRUE(template_widget_impl::parse(button, data));
    values.clear();
    template_widget_impl::visit_resources(data,
        [](WidgetResourceKind, const char*, uint8_t, const char* value, void* opaque) {
            static_cast<std::vector<std::string>*>(opaque)->emplace_back(value);
        }, &values);
    EXPECT_TRUE(values.empty());
    EXPECT_EQ(template_widget_impl::validate_context(pad, context), nullptr);
}

TEST_F(TemplateCatalogService, TemplateCatalogTransportAuthenticationAndGetOwnership) {
    template_catalog_service_init();
    AsyncWebServerRequest denied;
    denied.authorized = false;
    handleGetTemplateCatalog(&denied);
    EXPECT_EQ(denied.response_code, 401);

    AsyncWebServerRequest unauthorized_post;
    unauthorized_post.authorized = false;
    post_chunk(unauthorized_post, first, strlen(first), 0, strlen(first));
    EXPECT_EQ(unauthorized_post.response_code, 401);

    AsyncWebServerRequest get;
    handleGetTemplateCatalog(&get);
    ASSERT_EQ(get.response_code, 200);
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::Ok);
    EXPECT_EQ(response_text(get), first);
    get.disconnect();
}

TEST_F(TemplateCatalogService, TemplateCatalogTransportPostChunksAndExactResponses) {
    template_catalog_service_init();
    AsyncWebServerRequest post;
    const size_t split = strlen(first) / 2;
    post_chunk(post, first, split, 0, strlen(first));
    ASSERT_FALSE(post.isSent());
    post_chunk(post, first + split, strlen(first) - split, split, strlen(first));
    ASSERT_EQ(post.response_code, 200);
    EXPECT_EQ(response_text(post), "{\"success\":true,\"generation\":2}");
    EXPECT_EQ(active_text(), first);
    post.disconnect();

    LittleFS.fail_remove_path = backup;
    AsyncWebServerRequest warning;
    post_chunk(warning, second, strlen(second), 0, strlen(second));
    EXPECT_EQ(warning.response_code, 200);
    EXPECT_EQ(response_text(warning),
        "{\"success\":true,\"generation\":3,\"warning\":{\"code\":\"backup_cleanup_pending\","
        "\"message\":\"Catalog saved; backup cleanup is pending\"}}");
    EXPECT_EQ(active_text(), second);
    warning.disconnect();

    LittleFS.fail_remove_path.clear();
    const std::string maximum = first + std::string(TEMPLATE_CATALOG_MAX_BYTES - strlen(first), ' ');
    AsyncWebServerRequest boundary;
    const size_t boundary_split = maximum.size() / 2;
    post_chunk(boundary, maximum.data(), boundary_split, 0, maximum.size());
    ASSERT_FALSE(boundary.isSent());
    post_chunk(boundary, maximum.data() + boundary_split, maximum.size() - boundary_split,
        boundary_split, maximum.size());
    ASSERT_EQ(boundary.response_code, 200);
    EXPECT_EQ(active_text(), maximum);
    EXPECT_EQ(disk(primary), maximum);
    boundary.disconnect();

    template_catalog_service_reset_for_test();
    template_catalog_service_init();
    AsyncWebServerRequest reloaded;
    handleGetTemplateCatalog(&reloaded);
    ASSERT_EQ(reloaded.response_code, 200);
    EXPECT_EQ(response_text(reloaded), maximum);
    reloaded.disconnect();
}

TEST_F(TemplateCatalogService, TemplateCatalogTransportRejectsInvalidAndIncompleteChunksOnce) {
    template_catalog_service_init();
    AsyncWebServerRequest disordered;
    post_chunk(disordered, first, 3, 1, strlen(first));
    EXPECT_EQ(disordered.response_code, 400);
    EXPECT_EQ(disordered.response_body,
        "{\"success\":false,\"message\":\"Invalid template catalog upload\",\"code\":\"invalid_upload\"}");
    post_chunk(disordered, first, strlen(first), 0, strlen(first));
    EXPECT_EQ(disordered.response_code, 400);
    EXPECT_EQ(active_text(), "{\"schema\":2,\"templates\":[]}");

    AsyncWebServerRequest incomplete;
    post_chunk(incomplete, first, 4, 0, strlen(first));
    handlePostTemplateCatalogComplete(&incomplete);
    EXPECT_EQ(incomplete.response_code, 400);
    EXPECT_NE(incomplete.response_body.find("\"code\":\"invalid_upload\""), std::string::npos);
    incomplete.disconnect();

    AsyncWebServerRequest empty;
    handlePostTemplateCatalogComplete(&empty);
    EXPECT_EQ(empty.response_code, 400);

    AsyncWebServerRequest oversized;
    post_chunk(oversized, nullptr, 0, 0, TEMPLATE_CATALOG_MAX_BYTES + 1);
    EXPECT_EQ(oversized.response_code, 413);
    EXPECT_NE(oversized.response_body.find("\"code\":\"input_limit\""), std::string::npos);
}

TEST_F(TemplateCatalogService, TemplateCatalogTransportPreservesQueuedErrorsUntilCompletion) {
    template_catalog_service_init();
    const char* invalid = "{\"schema\":3,\"templates\":[]}";
    AsyncWebServerRequest validation;
    validation.defer_response_send = true;
    post_chunk(validation, invalid, strlen(invalid), 0, strlen(invalid));
    ASSERT_EQ(validation.response_code, 400);
    ASSERT_FALSE(validation.isSent());
    const std::string validation_error = validation.response_body;
    EXPECT_EQ(validation_error.find("Template catalog must not be empty"), std::string::npos);
    handlePostTemplateCatalogComplete(&validation);
    EXPECT_EQ(validation.response_code, 400);
    EXPECT_EQ(validation.response_body, validation_error);
    EXPECT_EQ(active_text(), first);

    AsyncWebServerRequest oversized;
    oversized.defer_response_send = true;
    post_chunk(oversized, nullptr, 0, 0, TEMPLATE_CATALOG_MAX_BYTES + 1);
    ASSERT_EQ(oversized.response_code, 413);
    const std::string size_error = oversized.response_body;
    EXPECT_NE(size_error.find("\"code\":\"input_limit\""), std::string::npos);
    post_chunk(oversized, first, strlen(first), 0, strlen(first));
    handlePostTemplateCatalogComplete(&oversized);
    EXPECT_EQ(oversized.response_code, 413);
    EXPECT_EQ(oversized.response_body, size_error);
    EXPECT_EQ(active_text(), first);

    AsyncWebServerRequest success;
    success.defer_response_send = true;
    post_chunk(success, second, strlen(second), 0, strlen(second));
    ASSERT_EQ(success.response_code, 200);
    ASSERT_FALSE(success.isSent());
    handlePostTemplateCatalogComplete(&success);
    EXPECT_EQ(response_text(success), "{\"success\":true,\"generation\":2}");
    EXPECT_EQ(active_text(), second);
    success.disconnect();
}

TEST_F(TemplateCatalogService, TemplateCatalogTransportAdmissionFailuresAndDisconnectCleanup) {
    template_catalog_service_init();
    uint32_t admission = 0;
    ASSERT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Ok);
    AsyncWebServerRequest concurrent;
    post_chunk(concurrent, first, strlen(first), 0, strlen(first));
    EXPECT_EQ(concurrent.response_code, 409);
    EXPECT_NE(concurrent.response_body.find("\"code\":\"catalog_busy\""), std::string::npos);
    EXPECT_TRUE(template_catalog_service_end_save(admission));

    AsyncWebServerRequest disconnected;
    post_chunk(disconnected, first, 4, 0, strlen(first));
    ASSERT_NE(disconnected._tempObject, nullptr);
    disconnected.disconnect();
    EXPECT_EQ(disconnected._tempObject, nullptr);
    EXPECT_EQ(save(second).result, TemplateCatalogServiceResult::Ok);
}

TEST_F(TemplateCatalogService, TemplateCatalogTransportMapsStorageAndAllocationFailures) {
    put(primary, first);
    template_catalog_service_init();
    LittleFS.short_write = true;
    AsyncWebServerRequest failed_save;
    post_chunk(failed_save, second, strlen(second), 0, strlen(second));
    EXPECT_EQ(failed_save.response_code, 500);
    EXPECT_EQ(failed_save.response_body,
        "{\"success\":false,\"message\":\"Failed to save template catalog\",\"code\":\"storage_failed\"}");
    EXPECT_EQ(active_text(), first);
    failed_save.disconnect();
    LittleFS.short_write = false;

    AsyncWebServerRequest response_oom;
    response_oom.fail_response_allocation = true;
    post_chunk(response_oom, second, strlen(second), 0, strlen(second));
    EXPECT_EQ(response_oom.response_code, 503);
    EXPECT_NE(response_oom.response_body.find("\"code\":\"out_of_memory\""), std::string::npos);
    EXPECT_EQ(active_text(), first);

    AsyncWebServerRequest invalid_catalog;
    invalid_catalog.authorized = true;
    put(primary, "broken");
    template_catalog_service_reset_for_test();
    template_catalog_service_init();
    AsyncWebServerRequest unavailable;
    handleGetTemplateCatalog(&unavailable);
    EXPECT_EQ(unavailable.response_code, 500);
    EXPECT_NE(unavailable.response_body.find("\"code\":\"catalog_unavailable\""), std::string::npos);
    (void)invalid_catalog;
}
