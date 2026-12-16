#include "web_portal_templates.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "log_manager.h"
#include "template_catalog_service.h"
#include "web_portal_auth.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

namespace {
constexpr const char* kContentType = "application/json";

struct CatalogResponseCopy {
    char* data = nullptr;
    size_t length = 0;
};

struct CatalogUpload {
    uint8_t* data = nullptr;
    size_t total = 0;
    size_t received = 0;
    uint32_t admission = 0;
    char success_body[64] = {};
    char warning_body[192] = {};
    AsyncWebServerResponse* success_response = nullptr;
    AsyncWebServerResponse* warning_response = nullptr;
};

void response_copy_cleanup(AsyncWebServerRequest* request) {
    auto* copy = static_cast<CatalogResponseCopy*>(request->_tempObject);
    if (!copy) return;
    request->_tempObject = nullptr;
    if (copy->data) heap_caps_free(copy->data);
    delete copy;
}

void release_admission(uint32_t admission) {
    if (admission && !template_catalog_service_end_save(admission)) {
        LOGE("Templates", "Could not release catalog upload admission");
    }
}

void upload_cleanup(AsyncWebServerRequest* request) {
    auto* upload = static_cast<CatalogUpload*>(request->_tempObject);
    if (!upload) return;
    request->_tempObject = nullptr;
    if (upload->data) heap_caps_free(upload->data);
    release_admission(upload->admission);
    delete upload->success_response;
    delete upload->warning_response;
    delete upload;
}

bool append_json_string(char*& output, const char* end, const char* value) {
    if (!value || output == end) return false;
    *output++ = '"';
    for (const unsigned char* cursor = reinterpret_cast<const unsigned char*>(value); *cursor; ++cursor) {
        const char* escape = nullptr;
        char escaped[7];
        switch (*cursor) {
            case '"': escape = "\\\""; break;
            case '\\': escape = "\\\\"; break;
            case '\b': escape = "\\b"; break;
            case '\f': escape = "\\f"; break;
            case '\n': escape = "\\n"; break;
            case '\r': escape = "\\r"; break;
            case '\t': escape = "\\t"; break;
            default:
                if (*cursor < 0x20) {
                    snprintf(escaped, sizeof(escaped), "\\u%04x", *cursor);
                    escape = escaped;
                }
                break;
        }
        const size_t count = escape ? strlen(escape) : 1;
        if (static_cast<size_t>(end - output) < count + 1) return false;
        if (escape) {
            memcpy(output, escape, count);
            output += count;
        } else {
            *output++ = static_cast<char>(*cursor);
        }
    }
    if (output == end) return false;
    *output++ = '"';
    return true;
}

void send_error(AsyncWebServerRequest* request, int status, const char* message,
                const char* code = nullptr, const char* template_id = nullptr,
                const char* path = nullptr) {
    char body[1024];
    char* output = body;
    const char* end = body + sizeof(body) - 1;
    const char prefix[] = "{\"success\":false,\"message\":";
    memcpy(output, prefix, sizeof(prefix) - 1);
    output += sizeof(prefix) - 1;
    bool valid = append_json_string(output, end, message ? message : "Template catalog error");
    if (valid && code && code[0]) {
        const char key[] = ",\"code\":";
        memcpy(output, key, sizeof(key) - 1);
        output += sizeof(key) - 1;
        valid = append_json_string(output, end, code);
    }
    if (valid && template_id && template_id[0]) {
        const char key[] = ",\"template_id\":";
        memcpy(output, key, sizeof(key) - 1);
        output += sizeof(key) - 1;
        valid = append_json_string(output, end, template_id);
    }
    if (valid && path && path[0]) {
        const char key[] = ",\"path\":";
        memcpy(output, key, sizeof(key) - 1);
        output += sizeof(key) - 1;
        valid = append_json_string(output, end, path);
    }
    if (!valid || end - output < 2) {
        request->send(500, kContentType, "{\"success\":false,\"message\":\"Template catalog error\",\"code\":\"catalog_unavailable\"}");
        return;
    }
    *output++ = '}';
    *output = '\0';
    request->send(status, kContentType, body);
}

void send_service_error(AsyncWebServerRequest* request, TemplateCatalogServiceResult result,
                        const TemplateCatalogError* detail = nullptr) {
    int status = 500;
    const char* code = "storage_failed";
    const char* message = "Failed to save template catalog";
    switch (result) {
        case TemplateCatalogServiceResult::Ok:
            return;
        case TemplateCatalogServiceResult::Busy:
            status = 409; code = "catalog_busy"; message = "A template catalog save is already in progress"; break;
        case TemplateCatalogServiceResult::ActivityBusy:
            status = 409; code = "activity_busy"; message = "Storage is busy with another operation"; break;
        case TemplateCatalogServiceResult::Invalid:
            status = 400; code = detail && detail->code[0] ? detail->code : "invalid_upload";
            message = detail && detail->message[0] ? detail->message : "Invalid template catalog"; break;
        case TemplateCatalogServiceResult::OutOfMemory:
            status = 503; code = "out_of_memory"; message = "Template catalog memory is unavailable"; break;
        case TemplateCatalogServiceResult::Unavailable:
            status = 503; code = "catalog_unavailable"; message = "Template catalog is unavailable"; break;
        case TemplateCatalogServiceResult::StorageFailed:
            status = 500; code = "storage_failed"; message = "Failed to save template catalog"; break;
        case TemplateCatalogServiceResult::RecoveryFailed:
            status = 500; code = "recovery_failed"; message = "Template catalog recovery failed"; break;
    }
    send_error(request, status, message, code,
               detail && detail->template_id[0] ? detail->template_id : nullptr,
               detail && detail->path[0] ? detail->path : nullptr);
}

void send_upload_error(AsyncWebServerRequest* request, int status, const char* code, const char* message) {
    upload_cleanup(request);
    send_error(request, status, message, code);
}

size_t response_fill(const char* body, size_t length, uint8_t* buffer, size_t max_length, size_t index) {
    if (index >= length) return 0;
    const size_t count = (length - index) < max_length ? (length - index) : max_length;
    memcpy(buffer, body + index, count);
    return count;
}

TemplateCatalogServiceResult begin_upload(CatalogUpload** result) {
    auto* upload = new (std::nothrow) CatalogUpload;
    if (!upload) return TemplateCatalogServiceResult::OutOfMemory;
    const auto admission = template_catalog_service_begin_save(&upload->admission);
    if (admission != TemplateCatalogServiceResult::Ok) {
        upload->admission = 0;
        delete upload;
        return admission;
    }
    *result = upload;
    return TemplateCatalogServiceResult::Ok;
}
}

void handleGetTemplateCatalog(AsyncWebServerRequest* request) {
    if (!portal_auth_gate(request)) return;
    char* document = nullptr;
    size_t length = 0;
    const auto result = template_catalog_service_copy_document(&document, &length);
    if (result != TemplateCatalogServiceResult::Ok) {
        const bool initializing = template_catalog_service_state() == TemplateCatalogState::Initializing;
        const int status = initializing || result == TemplateCatalogServiceResult::OutOfMemory ? 503 : 500;
        const char* code = result == TemplateCatalogServiceResult::OutOfMemory
            ? "out_of_memory" : result == TemplateCatalogServiceResult::StorageFailed
                ? "storage_failed" : "catalog_unavailable";
        send_error(request, status, status == 503 ? "Template catalog is temporarily unavailable"
                                                  : "Template catalog is unreadable", code);
        return;
    }

    auto* copy = new (std::nothrow) CatalogResponseCopy{document, length};
    if (!copy) {
        heap_caps_free(document);
        send_error(request, 503, "Template catalog response is out of memory", "out_of_memory");
        return;
    }
    request->_tempObject = copy;
    request->onDisconnect([request]() { response_copy_cleanup(request); });
    AsyncWebServerResponse* response = request->beginResponse(kContentType, length,
        [copy](uint8_t* buffer, size_t max_length, size_t index) -> size_t {
            if (index >= copy->length) {
                if (copy->data) {
                    heap_caps_free(copy->data);
                    copy->data = nullptr;
                }
                return 0;
            }
            const size_t count = (copy->length - index) < max_length ? (copy->length - index) : max_length;
            memcpy(buffer, copy->data + index, count);
            return count;
        });
    if (!response) {
        response_copy_cleanup(request);
        send_error(request, 503, "Template catalog response is unavailable", "out_of_memory");
        return;
    }
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void handlePostTemplateCatalogBody(AsyncWebServerRequest* request, uint8_t* data,
                                   size_t length, size_t index, size_t total) {
    if (request->isSent() || request->getResponse()) return;
    if (!portal_auth_gate(request)) return;

    auto* upload = static_cast<CatalogUpload*>(request->_tempObject);
    if (!upload) {
        if (index != 0) {
            send_error(request, 400, "Invalid template catalog upload", "invalid_upload");
            return;
        }
        if (total == 0) {
            send_error(request, 400, "Template catalog must not be empty", "invalid_upload");
            return;
        }
        if (total > TEMPLATE_CATALOG_MAX_BYTES) {
            send_error(request, 413, "Template catalog exceeds 128 KiB", "input_limit");
            return;
        }
        const auto begin = begin_upload(&upload);
        if (begin != TemplateCatalogServiceResult::Ok) {
            send_service_error(request, begin);
            return;
        }
        upload->total = total;
        upload->data = static_cast<uint8_t*>(heap_caps_malloc(total + 1,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!upload->data) {
            release_admission(upload->admission);
            upload->admission = 0;
            delete upload;
            send_error(request, 503, "Template catalog upload is out of memory", "out_of_memory");
            return;
        }
        request->_tempObject = upload;
        request->onDisconnect([request]() { upload_cleanup(request); });
    }

    if (upload->total != total || index != upload->received || index > upload->total ||
        length > upload->total - index || (length && !data)) {
        send_upload_error(request, 400, "invalid_upload", "Invalid template catalog upload");
        return;
    }
    if (length) memcpy(upload->data + index, data, length);
    upload->received += length;
    if (upload->received < upload->total) return;

    upload->data[upload->total] = '\0';
    uint32_t next_generation = template_catalog_service_generation() + 1;
    if (!next_generation) next_generation = 1;
    const int success_length = snprintf(upload->success_body, sizeof(upload->success_body),
        "{\"success\":true,\"generation\":%lu}", static_cast<unsigned long>(next_generation));
    const int warning_length = snprintf(upload->warning_body, sizeof(upload->warning_body),
        "{\"success\":true,\"generation\":%lu,\"warning\":{\"code\":\"backup_cleanup_pending\","
        "\"message\":\"Catalog saved; backup cleanup is pending\"}}",
        static_cast<unsigned long>(next_generation));
    if (success_length <= 0 || static_cast<size_t>(success_length) >= sizeof(upload->success_body) ||
        warning_length <= 0 || static_cast<size_t>(warning_length) >= sizeof(upload->warning_body)) {
        send_upload_error(request, 503, "out_of_memory", "Template catalog response is unavailable");
        return;
    }
    upload->success_response = request->beginResponse(kContentType, static_cast<size_t>(success_length),
        [upload, success_length](uint8_t* buffer, size_t max_length, size_t offset) {
            return response_fill(upload->success_body, static_cast<size_t>(success_length), buffer, max_length, offset);
        });
    upload->warning_response = request->beginResponse(kContentType, static_cast<size_t>(warning_length),
        [upload, warning_length](uint8_t* buffer, size_t max_length, size_t offset) {
            return response_fill(upload->warning_body, static_cast<size_t>(warning_length), buffer, max_length, offset);
        });
    if (!upload->success_response || !upload->warning_response) {
        send_upload_error(request, 503, "out_of_memory", "Template catalog response is unavailable");
        return;
    }

    TemplateCatalogError error;
    const auto saved = template_catalog_service_save(upload->admission,
        reinterpret_cast<const char*>(upload->data), upload->total, &error);
    if (upload->data) {
        heap_caps_free(upload->data);
        upload->data = nullptr;
    }
    if (saved.result != TemplateCatalogServiceResult::Ok) {
        release_admission(upload->admission);
        upload->admission = 0;
        delete upload->success_response;
        delete upload->warning_response;
        upload->success_response = nullptr;
        upload->warning_response = nullptr;
        request->_tempObject = nullptr;
        delete upload;
        send_service_error(request, saved.result, &error);
        return;
    }

    if (!template_catalog_service_end_save(upload->admission)) {
        LOGE("Templates", "Committed catalog save could not release request admission");
    }
    upload->admission = 0;
    AsyncWebServerResponse* response = saved.backup_cleanup_pending
        ? upload->warning_response : upload->success_response;
    AsyncWebServerResponse* unused = saved.backup_cleanup_pending
        ? upload->success_response : upload->warning_response;
    delete unused;
    upload->success_response = nullptr;
    upload->warning_response = nullptr;
    response->addHeader("Cache-Control", "no-store");
    request->send(response);
}

void handlePostTemplateCatalogComplete(AsyncWebServerRequest* request) {
    if (request->isSent() || request->getResponse()) return;
    if (!portal_auth_gate(request)) return;
    auto* upload = static_cast<CatalogUpload*>(request->_tempObject);
    if (!upload) {
        send_error(request, 400, "Template catalog must not be empty", "invalid_upload");
        return;
    }
    if (upload->received != upload->total) {
        send_upload_error(request, 400, "invalid_upload", "Incomplete template catalog upload");
    }
}

#endif
