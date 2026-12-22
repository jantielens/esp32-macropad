#include "board_config.h"
#include "web_portal_file_manager.h"

#if HAS_FILESYSTEM

#include "file_manager.h"
#include "file_manager_worker.h"
#include "log_manager.h"
#if HAS_STORAGE_BROWSER
#include "storage_browser.h"
#endif
#include "web_portal_auth.h"
#include "web_portal_cors.h"
#include "web_portal_json.h"
#include "web_portal_path.h"
#include "web_portal_utils.h"

#include <ArduinoJson.h>
#include <ChunkPrint.h>
#include <esp_heap_caps.h>
#include <memory>
#include <new>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr const char* kFileRoutePrefix = "/api/files/";

struct FileManagerJsonAllocator : ArduinoJson::Allocator {
    uint32_t capabilities = psramFound()
        ? MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

    void* allocate(size_t size) override { return heap_caps_malloc(size, capabilities); }
    void deallocate(void* pointer) override { if (pointer) heap_caps_free(pointer); }
    void* reallocate(void* pointer, size_t size) override {
        if (!size) {
            deallocate(pointer);
            return nullptr;
        }
        return heap_caps_realloc(pointer, size, capabilities);
    }
};

struct FileManagerJsonPayload {
    FileManagerJsonAllocator allocator;
    JsonDocument document;
    FileManagerJsonPayload() : document(&allocator) {}
};

void send_file_error(AsyncWebServerRequest* request, int status, const char* message);

void add_operations(JsonObject json, const FileManagerOperations& operations) {
    json["upload"] = operations.upload;
    json["download"] = operations.download;
    json["delete_file"] = operations.delete_file;
    json["browse_folders"] = operations.browse_folders;
    json["create_folder"] = operations.create_folder;
    json["delete_folder"] = operations.delete_folder;
    json["play"] = operations.play;
}

FileManagerOperations supported_operations(const FileManagerProvider& provider, const char* path) {
    FileManagerOperations operations{};
    file_manager_effective_operations(provider, path, &operations);
    return operations;
}

bool build_capabilities(const FileManagerProvider& provider, FileManagerJsonPayload& payload) {
    JsonObject json = payload.document.to<JsonObject>();
    json["id"] = provider.id;
    json["root"] = provider.root;
    json["default_sort"] = provider.default_sort == FileManagerSort::Modified ? "modified" : "name";
    json["default_order"] = provider.default_descending ? "desc" : "asc";
    json["page_size"] = FILE_MANAGER_PAGE_SIZE;
    JsonArray sorts = json["sorts"].to<JsonArray>();
    sorts.add("name");
    sorts.add("modified");
    JsonObject naming = json["naming"].to<JsonObject>();
    naming["mode"] = provider.name_mode == FileManagerNameMode::AssetId ? "asset_id" : "filename";
    if (provider.required_extension) naming["required_extension"] = provider.required_extension;
    else naming["required_extension"] = nullptr;
    naming["pattern"] = provider.name_pattern;
    naming["max_name_bytes"] = provider.max_name_bytes;
    json["path_max_bytes"] = FILE_MANAGER_PATH_MAX_BYTES;
    JsonArray extensions = json["accepted_extensions"].to<JsonArray>();
    for (size_t index = 0; index < provider.accepted_extension_count; ++index)
        extensions.add(provider.accepted_extensions[index]);
    if (provider.max_upload_bytes_known) json["max_upload_bytes"] = provider.max_upload_bytes;
    else json["max_upload_bytes"] = nullptr;
    json["available_bytes"] = nullptr;
    add_operations(json["operations"].to<JsonObject>(), supported_operations(provider, provider.root));
    if (provider.runtime_catalog_limit) {
        json["runtime_catalog_limit"] = provider.runtime_catalog_limit;
        json["runtime_catalog_label"] = provider.runtime_catalog_label;
    } else {
        json["runtime_catalog_limit"] = nullptr;
        json["runtime_catalog_label"] = nullptr;
    }
    if (provider.warning) json["warning"] = provider.warning;
    return !payload.document.overflowed();
}

void send_json_payload(AsyncWebServerRequest* request,
                       const std::shared_ptr<FileManagerJsonPayload>& payload) {
    const size_t total = measureJson(payload->document);
    AsyncWebServerResponse* response = request->beginResponse("application/json", total,
        [payload, total](uint8_t* buffer, size_t max_len, size_t index) -> size_t {
            if (index >= total) return 0;
            const size_t count = min(max_len, total - index);
            ChunkPrint output(buffer, index, count);
            (void)serializeJson(payload->document, output);
            return count;
        });
    if (!response) {
        send_file_error(request, 503, "Cannot start file response");
        return;
    }
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void add_entry_json(JsonArray entries, const FileManagerProvider& provider, const FileManagerEntry& entry) {
    JsonObject json = entries.add<JsonObject>();
    json["path"] = entry.path;
    json["name"] = entry.name();
    json["type"] = entry.directory ? "directory" : "file";
    if (entry.has_size) json["size_bytes"] = entry.size_bytes;
    else json["size_bytes"] = nullptr;
    if (entry.has_modified) json["modified_at"] = entry.modified_at;
    else json["modified_at"] = nullptr;
    if (!entry.directory && provider.name_mode == FileManagerNameMode::AssetId) {
        const size_t id_length = strlen(entry.name()) - strlen(provider.required_extension);
        json["asset_id"] = JsonString(entry.name(), id_length, JsonString::Copied);
    }
}

bool build_page(const FileManagerProvider& provider, const char* path, FileManagerSort sort,
                bool descending, const FileManagerPage& page, FileManagerJsonPayload& payload) {
    JsonObject json = payload.document.to<JsonObject>();
    json["path"] = path;
    json["sort"] = sort == FileManagerSort::Modified ? "modified" : "name";
    json["order"] = descending ? "desc" : "asc";
    add_operations(json["operations"].to<JsonObject>(), supported_operations(provider, path));
    JsonArray entries = json["entries"].to<JsonArray>();
    for (size_t index = 0; index < page.count; ++index) add_entry_json(entries, provider, page.entries[index]);
    json["total_entries"] = page.total_entries;
    json["total_files"] = page.total_files;
    if (page.has_more) json["next_cursor"] = page.next_cursor;
    else json["next_cursor"] = nullptr;
    json["skipped_entries"] = page.skipped_entries;
    JsonArray warnings = json["warnings"].to<JsonArray>();
    if (provider.warning) warnings.add(provider.warning);
    if (page.skipped_entries) {
        warnings.add("Some entries could not be addressed because their names or paths exceed the supported limit.");
    }
    return !payload.document.overflowed();
}

const char* result_message(FileManagerResult result) {
    switch (result) {
        case FileManagerResult::InvalidPath: return "Invalid file path";
        case FileManagerResult::InvalidCursor: return "Invalid or mismatched cursor";
        case FileManagerResult::NotFound: return "File or directory not found";
        case FileManagerResult::Unavailable: return "Storage is unavailable";
        case FileManagerResult::Busy: return "File manager is busy";
        case FileManagerResult::Cancelled: return "File operation was cancelled";
        case FileManagerResult::AllocationFailure: return "File manager memory unavailable";
        case FileManagerResult::IoError: return "File operation failed";
        case FileManagerResult::Conflict: return "File or directory already exists";
        case FileManagerResult::TraversalLimit: return "Folder nesting limit exceeded";
        case FileManagerResult::Unsupported: return "Unsupported file operation";
        case FileManagerResult::InvalidContent: return "File content or upload name is invalid";
        case FileManagerResult::TooLarge: return "File exceeds the provider upload limit";
        default: return "File request failed";
    }
}

int result_status(FileManagerResult result) {
    switch (result) {
        case FileManagerResult::InvalidPath:
        case FileManagerResult::InvalidContent:
        case FileManagerResult::InvalidCursor: return 400;
        case FileManagerResult::NotFound: return 404;
        case FileManagerResult::Busy:
        case FileManagerResult::Conflict: return 409;
        case FileManagerResult::TraversalLimit: return 409;
        case FileManagerResult::Unsupported: return 405;
        case FileManagerResult::TooLarge: return 413;
        case FileManagerResult::Unavailable:
        case FileManagerResult::AllocationFailure: return 503;
        case FileManagerResult::IoError: return 507;
        case FileManagerResult::Cancelled: return 409;
        default: return 500;
    }
}

void send_file_error(AsyncWebServerRequest* request, int status, const char* message) {
    web_portal_send_json_error(request, status, message);
}

class FileManagerPageResponse final : public AsyncWebServerResponse {
public:
    FileManagerPageResponse(const FileManagerProvider& provider, const char* path, FileManagerSort sort,
                            bool descending)
        : provider_(&provider), sort_(sort), descending_(descending) {
        strlcpy(path_, path, sizeof(path_));
    }
    explicit FileManagerPageResponse(FileManagerStorageMutation mutation)
        : provider_(nullptr), sort_(FileManagerSort::Name), descending_(false),
          is_mutation_(true), mutation_(mutation) {}
    explicit FileManagerPageResponse(bool created)
        : provider_(nullptr), sort_(FileManagerSort::Name), descending_(false),
          is_mutation_(true), created_(created), owns_worker_(false) {}
    ~FileManagerPageResponse() override {
        if (response_) response_.reset();
        if (owns_worker_) file_manager_worker_release();
    }
    void take_worker() { owns_worker_ = true; }

    bool _sourceValid() const override { return true; }
    bool _finished() const override { return response_ && response_->_finished(); }
    bool _failed() const override { return response_ && response_->_failed(); }
    void _respond(AsyncWebServerRequest* request) override { _ack(request, 0, 0); }

    size_t _ack(AsyncWebServerRequest* request, size_t length, uint32_t time) override {
        if (response_) return response_->_ack(request, length, time);
        if (!file_manager_worker_complete()) return 0;
        const FileManagerResult result = file_manager_worker_result();
        if (result != FileManagerResult::Ok && result != FileManagerResult::CommittedWarning) {
            JsonDocument error;
            error["success"] = false;
            error["message"] = is_mutation_ && mutation_ == FileManagerStorageMutation::DeleteDirectory
                ? "Folder deletion failed or was interrupted; some contents may already have been deleted. Refresh the listing."
                : result_message(result);
            String body;
            serializeJson(error, body);
            response_.reset(request->beginResponse(result_status(result), "application/json", body));
        } else if (is_mutation_) {
            const int status = created_ || mutation_ == FileManagerStorageMutation::CreateDirectory ? 201 : 200;
            response_.reset(request->beginResponse(status, "application/json",
                result == FileManagerResult::CommittedWarning
                    ? "{\"success\":true,\"warning\":\"File changed, but the library could not reload. Reboot may be needed.\"}"
                    : "{\"success\":true}"));
        } else {
            const FileManagerPage* page = file_manager_worker_page();
            payload_ = std::make_shared<FileManagerJsonPayload>();
            if (!page || !payload_ || !build_page(*provider_, path_, sort_, descending_, *page, *payload_)) {
                response_.reset(request->beginResponse(
                    503, "application/json", "{\"success\":false,\"message\":\"File response memory unavailable\"}"));
            } else {
                const size_t total = measureJson(payload_->document);
                const auto payload = payload_;
                response_.reset(request->beginResponse("application/json", total,
                    [payload, total](uint8_t* buffer, size_t max_len, size_t index) -> size_t {
                        if (index >= total) return 0;
                        const size_t count = min(max_len, total - index);
                        ChunkPrint output(buffer, index, count);
                        (void)serializeJson(payload->document, output);
                        return count;
                    }));
            }
        }
        if (!response_) {
            request->client()->close();
            return 0;
        }
        response_->addHeader("Cache-Control", "no-store");
        for (const auto& header : _headers) response_->addHeader(header);
        response_->_respond(request);
        return 0;
    }

private:
    const FileManagerProvider* provider_;
    char path_[FILE_MANAGER_PATH_MAX_BYTES + 1]{};
    FileManagerSort sort_;
    bool descending_;
    bool is_mutation_ = false;
    bool created_ = false;
    bool owns_worker_ = true;
    FileManagerStorageMutation mutation_ = FileManagerStorageMutation::CreateDirectory;
    std::shared_ptr<FileManagerJsonPayload> payload_;
    std::unique_ptr<AsyncWebServerResponse> response_;
};

const char* content_type(const FileManagerProvider& provider, const char* path) {
#if HAS_STORAGE_BROWSER
    if (strcmp(provider.id, "storage") == 0) {
        const String value(path);
        return storage_browser_file_content_type(value);
    }
#else
    (void)provider;
#endif
    const char* extension = strrchr(path, '.');
    if (!extension) return "application/octet-stream";
    if (strcasecmp(extension, ".png") == 0) return "image/png";
    if (strcasecmp(extension, ".jpg") == 0 || strcasecmp(extension, ".jpeg") == 0)
        return "image/jpeg";
    if (strcasecmp(extension, ".mp3") == 0) return "audio/mpeg";
    if (strcasecmp(extension, ".ttf") == 0) return "font/ttf";
    if (strcasecmp(extension, ".gif") == 0) return "image/gif";
    if (strcasecmp(extension, ".webp") == 0) return "image/webp";
    if (strcasecmp(extension, ".wav") == 0) return "audio/wav";
    if (strcasecmp(extension, ".ogg") == 0) return "audio/ogg";
    return "application/octet-stream";
}

bool route_matches(AsyncWebServerRequest* request) {
    if (!request || !portal_path_matches(request->url().c_str(), kFileRoutePrefix, 2)) return false;
    if (request->method() == HTTP_POST &&
        portal_path_arg(request->url(), kFileRoutePrefix, 1) == "file")
        request->client()->setRxTimeout(FILE_MANAGER_UPLOAD_INACTIVITY_MS / 1000);
    return true;
}

void handle_capabilities(AsyncWebServerRequest* request, const FileManagerProvider& provider) {
    auto payload = std::make_shared<FileManagerJsonPayload>();
    if (!build_capabilities(provider, *payload)) {
        send_file_error(request, 503, "File capability response memory unavailable");
        return;
    }
    send_json_payload(request, payload);
}

void handle_entries(AsyncWebServerRequest* request, const FileManagerProvider& provider) {
    const String path = request->hasParam("path")
        ? request->getParam("path")->value() : String(provider.root);
    FileManagerSort sort = provider.default_sort;
    if (request->hasParam("sort")) {
        const String value = request->getParam("sort")->value();
        if (value == "name") sort = FileManagerSort::Name;
        else if (value == "modified") sort = FileManagerSort::Modified;
        else {
            send_file_error(request, 400, "Invalid sort order");
            return;
        }
    }
    bool descending = provider.default_descending;
    if (request->hasParam("order")) {
        const String value = request->getParam("order")->value();
        if (value == "asc") descending = false;
        else if (value == "desc") descending = true;
        else {
            send_file_error(request, 400, "Invalid sort direction");
            return;
        }
    }
    const String cursor = request->hasParam("cursor")
        ? request->getParam("cursor")->value() : String();
    const FileManagerResult started = file_manager_worker_list_start(
        provider, path.c_str(), sort, descending, cursor.length() ? cursor.c_str() : nullptr);
    if (started != FileManagerResult::Ok) {
        if (started == FileManagerResult::Busy) {
            request->send(409, "application/json",
                          "{\"success\":false,\"message\":\"File manager is busy\",\"code\":\"worker_busy\"}");
        } else {
            send_file_error(request, result_status(started), result_message(started));
        }
        return;
    }
    auto* response = new (std::nothrow) FileManagerPageResponse(provider, path.c_str(), sort, descending);
    if (!response) {
        file_manager_worker_release();
        send_file_error(request, 503, "Cannot start file listing response");
        return;
    }
    request->send(response);
}

void handle_file_get(AsyncWebServerRequest* request, const FileManagerProvider& provider) {
    if (!request->hasParam("path")) {
        send_file_error(request, 400, "Missing file path");
        return;
    }
    const String path = request->getParam("path")->value();
    if (!provider.operations.download || !file_manager_file_is_allowed(provider, path.c_str())) {
        send_file_error(request, 400, "Invalid file path");
        return;
    }
    const bool download = request->hasParam("download") &&
        request->getParam("download")->value() == "1";
    sendFileThrottled(request, path.c_str(), content_type(provider, path.c_str()), download, true);
}

void handle_get(AsyncWebServerRequest* request) {
    if (!portal_auth_gate(request)) return;
    const String provider_id = portal_path_arg(request->url(), kFileRoutePrefix, 0);
    const String resource = portal_path_arg(request->url(), kFileRoutePrefix, 1);
    const FileManagerProvider* provider = file_manager_provider_find(provider_id.c_str());
    if (!provider) {
        send_file_error(request, 404, "Unknown file provider");
        return;
    }
    if (resource == "capabilities") {
        handle_capabilities(request, *provider);
    } else if (resource == "entries") {
        handle_entries(request, *provider);
    } else if (resource == "file") {
        handle_file_get(request, *provider);
    } else {
        send_file_error(request, 404, "Unknown file resource");
    }
}

struct UploadRequest {
    FileManagerUpload* upload = nullptr;
    bool reserved = false;
};

FileManagerResult cleanup_upload_request(AsyncWebServerRequest* request) {
    auto* state = static_cast<UploadRequest*>(request->_tempObject);
    if (!state) return FileManagerResult::Ok;
    request->_tempObject = nullptr;
    const FileManagerResult result = file_manager_upload_abort(state->upload);
    if (state->reserved) file_manager_worker_release();
    state->~UploadRequest();
    heap_caps_free(state);
    return result;
}

bool start_upload(AsyncWebServerRequest* request) {
    if (!request->hasHeader("Content-Length") || request->hasHeader("Transfer-Encoding") ||
        request->contentType() != "application/octet-stream") {
        send_file_error(request, 400, "A raw upload with Content-Length is required");
        return false;
    }
    const String length_header = request->getHeader("Content-Length")->value();
    if (!length_header.length()) {
        send_file_error(request, 400, "Invalid upload length");
        return false;
    }
    size_t length = 0;
    for (size_t index = 0; index < length_header.length(); ++index) {
        const char digit = length_header[index];
        if (digit < '0' || digit > '9') {
            send_file_error(request, 400, "Invalid upload length");
            return false;
        }
        if (length > (static_cast<size_t>(INT_MAX) - static_cast<size_t>(digit - '0')) / 10) {
            send_file_error(request, 413, "Upload exceeds the supported request size");
            return false;
        }
        length = length * 10 + static_cast<size_t>(digit - '0');
    }
    if (length != request->contentLength() || !request->hasParam("path")) {
        send_file_error(request, 400, "Invalid upload length or missing file path");
        return false;
    }
    const uint32_t caps = psramFound() ? MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
                                       : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    void* memory = heap_caps_malloc(sizeof(UploadRequest), caps);
    if (!memory) {
        send_file_error(request, 503, "File upload memory unavailable");
        return false;
    }
    auto* state = new (memory) UploadRequest{};
    request->_tempObject = state;
    request->onDisconnect([request]() {
        if (cleanup_upload_request(request) != FileManagerResult::Ok)
            LOGE("FileManager", "Unable to clean up disconnected upload");
    });
    FileManagerResult result = file_manager_worker_upload_reserve();
    if (result == FileManagerResult::Ok) {
        state->reserved = true;
        const String path = request->getParam("path")->value();
        const String provider_id = portal_path_arg(request->url(), kFileRoutePrefix, 0);
        result = file_manager_upload_begin(path.c_str(), length, &state->upload, provider_id.c_str());
    }
    if (result != FileManagerResult::Ok) {
        if (cleanup_upload_request(request) != FileManagerResult::Ok) result = FileManagerResult::IoError;
        send_file_error(request, result_status(result), result_message(result));
        return false;
    }
    return true;
}

void handle_upload_body(AsyncWebServerRequest* request, uint8_t* data, size_t length,
                        size_t index, size_t total) {
    if (request->getResponse()) return;
    const String provider_id = portal_path_arg(request->url(), kFileRoutePrefix, 0);
    const FileManagerProvider* provider = file_manager_provider_find(provider_id.c_str());
    if (!provider ||
        portal_path_arg(request->url(), kFileRoutePrefix, 1) != "file" ||
        !supported_operations(*provider, provider->root).upload) return;
    if (!portal_auth_gate(request)) return;
    if (!request->_tempObject) {
        if (index != 0) {
            send_file_error(request, 400, "Invalid upload offset");
            return;
        }
        if (!start_upload(request)) return;
    }
    auto* state = static_cast<UploadRequest*>(request->_tempObject);
    FileManagerResult result = file_manager_upload_write(state->upload, data, length, index, total);
    if (result != FileManagerResult::Ok) {
        if (cleanup_upload_request(request) != FileManagerResult::Ok) result = FileManagerResult::IoError;
        send_file_error(request, result_status(result), result_message(result));
    }
}

void finish_upload_request(AsyncWebServerRequest* request) {
    if (!request->_tempObject && !start_upload(request)) return;
    auto* state = static_cast<UploadRequest*>(request->_tempObject);
    auto* response = new (std::nothrow) FileManagerPageResponse(true);
    if (!response) {
        if (cleanup_upload_request(request) != FileManagerResult::Ok)
            send_file_error(request, 500, "Unable to clean up file upload");
        else
            send_file_error(request, 503, "Cannot start file upload response");
        return;
    }
    const FileManagerResult started = file_manager_worker_upload_finish_start(state->upload);
    if (started != FileManagerResult::Ok) {
        if (cleanup_upload_request(request) != FileManagerResult::Ok) {
            delete response;
            send_file_error(request, 500, "Unable to clean up file upload");
            return;
        }
        delete response;
        send_file_error(request, result_status(started), result_message(started));
        return;
    }
    state->upload = nullptr;
    state->reserved = false;
    cleanup_upload_request(request);
    response->take_worker();
    request->send(response);
}

void handle_mutation(AsyncWebServerRequest* request) {
    if (request->getResponse()) return;
    if (!portal_auth_gate(request)) return;
    const String provider_id = portal_path_arg(request->url(), kFileRoutePrefix, 0);
    const FileManagerProvider* provider = file_manager_provider_find(provider_id.c_str());
    if (!provider) {
        send_file_error(request, 404, "Unknown file provider");
        return;
    }
    const String resource = portal_path_arg(request->url(), kFileRoutePrefix, 1);
    if (resource == "file" && request->method() == HTTP_POST &&
        supported_operations(*provider, provider->root).upload) {
        finish_upload_request(request);
        return;
    }
    FileManagerStorageMutation mutation;
    if (strcmp(provider->id, "storage") == 0 && resource == "directory" && request->method() == HTTP_POST) {
        mutation = FileManagerStorageMutation::CreateDirectory;
    } else if (provider->operations.delete_folder && resource == "directory" &&
               request->method() == HTTP_DELETE) {
        if (!request->hasParam("recursive") || request->getParam("recursive")->value() != "1") {
            send_file_error(request, 400, "Recursive folder deletion must be explicitly requested");
            return;
        }
        mutation = FileManagerStorageMutation::DeleteDirectory;
    } else if (supported_operations(*provider, provider->root).delete_file &&
               resource == "file" && request->method() == HTTP_DELETE) {
        mutation = FileManagerStorageMutation::DeleteFile;
    } else {
        send_file_error(request, 405, "Unsupported file operation");
        return;
    }
    if (!request->hasParam("path")) {
        send_file_error(request, 400, "Missing file path");
        return;
    }
    const String path = request->getParam("path")->value();
    const FileManagerResult started = file_manager_worker_storage_mutation_start(mutation, path.c_str(), provider->id);
    if (started != FileManagerResult::Ok) {
        send_file_error(request, result_status(started), result_message(started));
        return;
    }
    auto* response = new (std::nothrow) FileManagerPageResponse(mutation);
    if (!response) {
        file_manager_worker_release();
        send_file_error(request, 503, "Cannot start file operation response");
        return;
    }
    request->send(response);
}

void handle_preflight(AsyncWebServerRequest* request) {
    web_portal_send_cors_preflight(request);
}

} // namespace

void web_portal_file_manager_register_routes(AsyncWebServer* server) {
    if (!server) return;
    auto filter = [](AsyncWebServerRequest* request) { return route_matches(request); };
    server->on(AsyncURIMatcher::prefix(kFileRoutePrefix), HTTP_GET, handle_get).setFilter(filter);
    server->on(AsyncURIMatcher::prefix(kFileRoutePrefix), HTTP_POST, handle_mutation, nullptr,
               handle_upload_body).setFilter(filter);
    server->on(AsyncURIMatcher::prefix(kFileRoutePrefix), HTTP_DELETE, handle_mutation).setFilter(filter);
    server->on(AsyncURIMatcher::prefix(kFileRoutePrefix), HTTP_OPTIONS, handle_preflight).setFilter(filter);
}

#else

void web_portal_file_manager_register_routes(AsyncWebServer*) {}

#endif
