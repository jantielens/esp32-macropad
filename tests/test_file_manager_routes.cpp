#include "file_manager.h"
#include "file_manager_worker.h"
#include "web_portal_file_manager.h"

#include <ArduinoJson.h>
#include <cassert>
#include <cstring>

namespace {
const FileManagerProvider storage = {
    "storage", "/", {true, true, true, true, true, true, false},
    FileManagerSort::Name, false, FileManagerNameMode::Filename, "", 191,
    nullptr, nullptr, 0, false, 0, 0, nullptr, nullptr
};
const FileManagerProvider fonts = {
    "fonts", "/fonts", {true, true, true, false, false, false, false},
    FileManagerSort::Name, false, FileManagerNameMode::AssetId, "", 31,
    ".ttf", nullptr, 0, false, 0, 0, nullptr, nullptr
};
const FileManagerProvider music = {
    "music", "/media", {true, true, true, true, false, false, false},
    FileManagerSort::Name, false, FileManagerNameMode::Filename, "", 191,
    nullptr, nullptr, 0, false, 0, 32, "tracks", nullptr
};
unsigned reserves = 0, aborts = 0, releases = 0, writes = 0, handoffs = 0;
bool complete = false;
bool fail_handoff = false;
FileManagerResult list_start_result = FileManagerResult::Ok;
FileManagerEntry entry = {};
FileManagerPage page = {};
}

struct FileManagerUpload {};
static FileManagerUpload upload;

const FileManagerProvider* file_manager_provider_find(const char* id) {
    if (strcmp(id, "storage") == 0) return &storage;
    if (strcmp(id, "fonts") == 0) return &fonts;
    if (strcmp(id, "music") == 0) return &music;
    return nullptr;
}
void file_manager_effective_operations(const FileManagerProvider& provider, const char*,
                                       FileManagerOperations* operations) {
    *operations = provider.operations;
}
bool file_manager_file_is_allowed(const FileManagerProvider&, const char*) { return true; }
FileManagerResult file_manager_worker_list_start(const FileManagerProvider&, const char*,
                                                 FileManagerSort, bool, const char*) {
    complete = true;
    return list_start_result;
}
FileManagerResult file_manager_worker_storage_mutation_start(FileManagerStorageMutation, const char*, const char*) {
    return FileManagerResult::Ok;
}
FileManagerResult file_manager_worker_upload_reserve() { ++reserves; return FileManagerResult::Ok; }
FileManagerResult file_manager_worker_upload_finish_start(FileManagerUpload* value) {
    assert(value == &upload);
    ++handoffs;
    return fail_handoff ? FileManagerResult::AllocationFailure : FileManagerResult::Ok;
}
bool file_manager_worker_complete() { return complete; }
FileManagerResult file_manager_worker_result() { return FileManagerResult::Ok; }
const FileManagerPage* file_manager_worker_page() { return &page; }
void file_manager_worker_release() { ++releases; }
FileManagerResult file_manager_upload_begin(const char*, size_t, FileManagerUpload** value, const char*) {
    *value = &upload;
    return FileManagerResult::Ok;
}
FileManagerResult file_manager_upload_write(FileManagerUpload*, const uint8_t*, size_t, size_t, size_t) {
    ++writes;
    return FileManagerResult::Ok;
}
FileManagerResult file_manager_upload_abort(FileManagerUpload* value) {
    if (value) ++aborts;
    return FileManagerResult::Ok;
}
bool portal_auth_gate(AsyncWebServerRequest* request) {
    if (!request->authorized) request->send(401, "application/json", "{}");
    return request->authorized;
}
void web_portal_send_cors_preflight(AsyncWebServerRequest*) {}
void sendFileThrottled(AsyncWebServerRequest*, const char*, const char*, bool, bool) {}

static AsyncWebServerRequest make_upload() {
    AsyncWebServerRequest request;
    request.path = "/api/files/storage/file";
    request.verb = HTTP_POST;
    request.headers["Content-Length"].text = "1";
    request.parameters["path"].text = "/track.bin";
    request.body_length = 1;
    return request;
}

int main() {
    AsyncWebServer server;
    web_portal_file_manager_register_routes(&server);
    uint8_t byte = 42;

    auto unauthorized = make_upload();
    unauthorized.authorized = false;
    auto& denied_route = server.route(unauthorized);
    denied_route.body(&unauthorized, &byte, 1, 0, 1);
    denied_route.handler(&unauthorized);
    assert(unauthorized.response && unauthorized.response->code == 401);
    assert(reserves == 0 && writes == 0 && unauthorized._tempObject == nullptr);

    auto interrupted = make_upload();
    auto& interrupted_route = server.route(interrupted);
    interrupted_route.body(&interrupted, &byte, 1, 0, 1);
    assert(interrupted._tempObject && reserves == 1 && writes == 1);
    interrupted.disconnect();
    assert(interrupted._tempObject == nullptr && aborts == 1 && releases == 1);

    auto finished = make_upload();
    auto& finished_route = server.route(finished);
    finished_route.body(&finished, &byte, 1, 0, 1);
    finished_route.handler(&finished);
    assert(finished.response && finished._tempObject == nullptr);
    assert(handoffs == 1 && aborts == 1 && releases == 1);
    finished.disconnect();
    assert(aborts == 1 && releases == 2);

    auto failed = make_upload();
    auto& failed_route = server.route(failed);
    failed_route.body(&failed, &byte, 1, 0, 1);
    fail_handoff = true;
    failed_route.handler(&failed);
    assert(failed.response && failed.response->code == 503 && failed._tempObject == nullptr);
    assert(aborts == 2 && releases == 3);
    failed.disconnect();
    assert(aborts == 2 && releases == 3);

    AsyncWebServerRequest denied_get;
    denied_get.path = "/api/files/fonts/entries";
    denied_get.authorized = false;
    server.route(denied_get).handler(&denied_get);
    assert(denied_get.response && denied_get.response->code == 401);

    list_start_result = FileManagerResult::Busy;
    AsyncWebServerRequest busy;
    busy.path = "/api/files/fonts/entries";
    server.route(busy).handler(&busy);
    assert(busy.response && busy.response->code == 409);
    JsonDocument busy_document;
    assert(!deserializeJson(busy_document, busy.response->body.c_str()));
    assert(busy_document["code"] == "worker_busy");
    list_start_result = FileManagerResult::Ok;

    strlcpy(entry.path, "/fonts/fixture.ttf", sizeof(entry.path));
    entry.name_offset = strlen("/fonts/");
    page.entries = &entry;
    page.count = 1;
    page.total_entries = 1;
    page.total_files = 1;
    AsyncWebServerRequest listing;
    listing.path = "/api/files/fonts/entries";
    server.route(listing).handler(&listing);
    assert(listing.response);
    listing.response->_ack(&listing, 0, 0);
    assert(listing.generated && listing.generated->filler);
    uint8_t bytes[1024] = {};
    const size_t length = listing.generated->filler(bytes, sizeof(bytes), 0);
    JsonDocument document;
    assert(!deserializeJson(document, bytes, length));
    assert(strcmp(document["entries"][0]["name"], "fixture.ttf") == 0);
    assert(strcmp(document["entries"][0]["path"], "/fonts/fixture.ttf") == 0);
    assert(strcmp(document["entries"][0]["asset_id"], "fixture") == 0);

    strlcpy(entry.path, "/media/track.mp3", sizeof(entry.path));
    entry.name_offset = strlen("/media/");
    page.skipped_entries = 1;
    AsyncWebServerRequest music_listing;
    music_listing.path = "/api/files/music/entries";
    server.route(music_listing).handler(&music_listing);
    music_listing.response->_ack(&music_listing, 0, 0);
    const size_t music_length = music_listing.generated->filler(bytes, sizeof(bytes), 0);
    document.clear();
    assert(!deserializeJson(document, bytes, music_length));
    assert(document["warnings"].size() == 1);
    assert(strstr(document["warnings"][0].as<const char*>(), "Some entries") != nullptr);
}
