#include "web_portal_brews.h"

#if IS_COFFEE_SCALE

#include "../brew/brew_log.h"
#include "../brew/brew_history.h"
#include "bounded_psram_json_allocator.h"
#include "log_manager.h"
#include "storage.h"
#include "web_portal_auth.h"
#include "web_portal_cors.h"
#include "web_portal_routes.h"
#include "web_portal_json.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>

#define TAG "BrewAPI"

// ============================================================================
// GET /api/brews — list all brews (newest first, fields only)
// Optional query param: id=N for single full brew
// ============================================================================

void handleGetBrews(AsyncWebServerRequest* request) {
    // Check for single brew request: /api/brews?id=N
    if (request->hasParam("id")) {
        handleGetBrew(request);
        return;
    }

    uint16_t ids[BREW_LOG_MAX_BREWS];
    uint16_t count = 0;
    bool truncated = false;
    if (!brew_log_list_ids(ids, BREW_LOG_MAX_BREWS, &count, &truncated)) {
        web_portal_send_json_error(request, 503, "Cannot read brew directory");
        return;
    }

    // Stream response
    AsyncResponseStream* response = request->beginResponseStream("application/json");
    web_portal_add_cors_headers(response);
    response->print("{\"brews\":[");

    uint16_t emitted = 0;
    uint16_t skipped = 0;
    for (uint16_t i = 0; i < count; i++) {
        char path[32];
        snprintf(path, sizeof(path), "%s/%04u.json", BREW_LOG_DIR, (unsigned)ids[i]);

        File bf = Storage.open(path, "r");
        if (!bf) {
            LOGW(TAG, "Cannot read brew %u", (unsigned)ids[i]);
            skipped++;
            continue;
        }
        BoundedPsramJsonAllocator allocator(BREW_HISTORY_SUMMARY_BYTES);
        JsonDocument doc(&allocator);
        BrewHistoryReadResult read = brew_history_read_summary(bf, doc);
        bf.close();
        if (read != BrewHistoryReadResult::Ok) {
            LOGW(TAG, "Cannot parse brew %u (%s)", (unsigned)ids[i],
                 read == BrewHistoryReadResult::NoMemory ? "out of memory" : "invalid JSON");
            skipped++;
            continue;
        }
        if (emitted) response->print(',');
        response->printf("{\"id\":%u,\"v\":%d,\"fields\":",
                         (unsigned)ids[i],
                         doc["v"] | 1);
        // Serialize just the fields array
        serializeJson(doc["fields"], *response);
        // Include template_info if present (for display_name in list view)
        if (doc.containsKey("template_info")) {
            response->print(",\"template_info\":");
            serializeJson(doc["template_info"], *response);
        }
        response->print('}');
        emitted++;
    }

    response->printf("],\"count\":%u,\"max\":%u,\"skipped\":%u,\"truncated\":%s}",
                     (unsigned)emitted, (unsigned)BREW_LOG_MAX_BREWS, (unsigned)skipped,
                     truncated ? "true" : "false");
    request->send(response);
}

// ============================================================================
// GET /api/brews?id=N — full brew report including series
// ============================================================================

void handleGetBrew(AsyncWebServerRequest* request) {
    if (!request->hasParam("id")) {
        web_portal_send_json_error(request, 400, "Missing id parameter");
        return;
    }

    unsigned id = 0;
    const String& id_str = request->getParam("id")->value();
    char extra;
    if (sscanf(id_str.c_str(), "%u%c", &id, &extra) != 1 || id == 0 || id > UINT16_MAX) {
        web_portal_send_json_error(request, 400, "Invalid id");
        return;
    }

    char path[32];
    snprintf(path, sizeof(path), "%s/%04u.json", BREW_LOG_DIR, id);

    if (!Storage.exists(path)) {
        web_portal_send_json_error(request, 404, "Brew not found");
        return;
    }

    File f = Storage.open(path, "r");
    if (!f) {
        web_portal_send_json_error(request, 500, "Failed to open brew file");
        return;
    }

    // Stream the raw JSON file with the id injected
    size_t sz = f.size();
    AsyncResponseStream* response = request->beginResponseStream("application/json");
    web_portal_add_cors_headers(response);

    // Inject id at the top: {"id":N, ...rest of file without leading '{' }
    response->printf("{\"id\":%u,", id);

    // Skip the opening '{' of the file and stream the rest
    f.read();  // consume '{'
    while (f.available()) {
        uint8_t buf[256];
        size_t read = f.readBytes((char*)buf, sizeof(buf));
        response->write(buf, read);
    }
    f.close();

    request->send(response);
}

// ============================================================================
// DELETE /api/brews?id=N — delete a specific brew
// DELETE /api/brews (no id) — clear all
// ============================================================================

void handleDeleteBrew(AsyncWebServerRequest* request) {
    if (!request->hasParam("id")) {
        // No id param — treat as delete all
        handleDeleteAllBrews(request);
        return;
    }

    unsigned id = 0;
    const String& id_str = request->getParam("id")->value();
    char extra;
    if (sscanf(id_str.c_str(), "%u%c", &id, &extra) != 1 || id == 0 || id > UINT16_MAX) {
        web_portal_send_json_error(request, 400, "Invalid id");
        return;
    }

    BrewLogDeleteResult deleted = brew_log_delete(static_cast<uint16_t>(id));
    if (deleted == BrewLogDeleteResult::NotFound) {
        web_portal_send_json_error(request, 404, "Brew not found");
        return;
    }
    if (deleted != BrewLogDeleteResult::Ok) {
        web_portal_send_json_error(request, deleted == BrewLogDeleteResult::Unavailable ? 503 : 500,
                                   "Failed to delete brew");
        return;
    }

    LOGI(TAG, "Deleted brew %u", id);

    AsyncWebServerResponse* resp = request->beginResponse(200, "application/json", "{\"ok\":true}");
    web_portal_add_cors_headers(resp);
    request->send(resp);
}

// ============================================================================
// DELETE /api/brews — clear all brew history
// ============================================================================

void handleDeleteAllBrews(AsyncWebServerRequest* request) {
    uint16_t removed = 0;
    BrewLogDeleteResult result = brew_log_clear(&removed);
    if (result != BrewLogDeleteResult::Ok) {
        LOGE(TAG, "Clear failed after %u brews", (unsigned)removed);
        char body[96];
        snprintf(body, sizeof(body), "{\"ok\":false,\"removed\":%u,\"error\":\"Failed to clear all brews\"}",
                 (unsigned)removed);
        AsyncWebServerResponse* response = request->beginResponse(
            result == BrewLogDeleteResult::Unavailable ? 503 : 500, "application/json", body);
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }

    LOGI(TAG, "Cleared all brews: %u removed", (unsigned)removed);

    AsyncWebServerResponse* resp = request->beginResponse(200, "application/json", "{\"ok\":true}");
    web_portal_add_cors_headers(resp);
    request->send(resp);
}

// ============================================================================
// POST /api/brews/import — import brew(s) from JSON
// ============================================================================

struct BrewImportBuffer {
    size_t total;
    size_t received;
    uint8_t data[];
};

static void brew_import_cleanup(AsyncWebServerRequest* request) {
    auto* buffer = static_cast<BrewImportBuffer*>(request->_tempObject);
    request->_tempObject = nullptr;
    if (buffer) heap_caps_free(buffer);
}

void handlePostBrewImport(AsyncWebServerRequest* request, uint8_t* data,
                          size_t len, size_t index, size_t total) {
    if (index == 0 && !portal_auth_gate(request)) return;
    // Limit import size (200 brews × ~5KB = ~1MB max)
    const size_t MAX_IMPORT_SIZE = 1024 * 1024;

    if (index == 0) {
        if (total > MAX_IMPORT_SIZE) {
            web_portal_send_json_error(request, 413, "Import too large (max 1MB)");
            return;
        }
        // Accumulate the upload (~1 MB max) in PSRAM, not internal RAM, so a
        // large import can't OOM the heap on the P4 boards.
        auto* buffer = static_cast<BrewImportBuffer*>(heap_caps_malloc(
            sizeof(BrewImportBuffer) + total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!buffer) {
            web_portal_send_json_error(request, 503, "Out of memory");
            return;
        }
        buffer->total = total;
        buffer->received = 0;
        request->_tempObject = buffer;
        request->onDisconnect([request]() { brew_import_cleanup(request); });
    }

    auto* buffer = static_cast<BrewImportBuffer*>(request->_tempObject);
    if (!buffer) return;
    if (total != buffer->total || index != buffer->received ||
        index > total || len > total - index || (len && !data)) {
        brew_import_cleanup(request);
        web_portal_send_json_error(request, 400, "Invalid import body");
        return;
    }
    if (len) memcpy(buffer->data + index, data, len);
    buffer->received += len;

    // Last chunk?
    if (buffer->received == total) {
        buffer->data[total] = '\0';

        // Parse — could be single object or array. Build the JsonDocument in
        // PSRAM via the shared helper so a large import doesn't exhaust the
        // internal heap.
        auto doc = make_psram_json_doc(total + 256);
        if (!doc) {
            brew_import_cleanup(request);
            web_portal_send_json_error(request, 503, "Out of memory");
            return;
        }
        DeserializationError err = deserializeJson(*doc, (const char*)buffer->data, total);
        brew_import_cleanup(request);

        if (err) {
            web_portal_send_json_error(request, err == DeserializationError::NoMemory ? 503 : 400,
                                       err == DeserializationError::NoMemory ? "Out of memory" : "Invalid JSON");
            return;
        }

        uint32_t imported = 0;
        uint32_t invalid = 0;
        uint32_t failed = 0;

        auto importBrew = [&](JsonVariant entry) {
            if (!entry.is<JsonObject>()) {
                invalid++;
                return;
            }
            JsonObject brew = entry.as<JsonObject>();
            if (!brew.containsKey("v") || !brew["fields"].is<JsonArray>() ||
                !brew["series"].is<JsonObject>()) {
                invalid++;
                return;
            }

            // Serialize back to string for brew_log_import_raw()
            size_t bytes = measureJson(brew);
            char* serialized = static_cast<char*>(heap_caps_malloc(bytes + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!serialized) {
                failed++;
                return;
            }
            if (serializeJson(brew, serialized, bytes + 1) != bytes ||
                !brew_log_import_raw(serialized, bytes)) failed++;
            else imported++;
            heap_caps_free(serialized);
        };

        if (doc->is<JsonArray>()) {
            for (JsonVariant brew : doc->as<JsonArray>()) {
                importBrew(brew);
            }
        } else if (doc->is<JsonObject>()) {
            importBrew(doc->as<JsonVariant>());
        } else {
            web_portal_send_json_error(request, 400, "Expected a brew object or array");
            return;
        }

        storage_publish_usage();

        LOGI(TAG, "Import: %u imported, %u invalid, %u failed",
             (unsigned)imported, (unsigned)invalid, (unsigned)failed);

        char resp_buf[144];
        snprintf(resp_buf, sizeof(resp_buf), "{\"ok\":%s,\"imported\":%u,\"invalid\":%u,\"failed\":%u}",
                 invalid || failed ? "false" : "true", (unsigned)imported, (unsigned)invalid,
                 (unsigned)failed);
        AsyncWebServerResponse* resp = request->beginResponse(invalid || failed ? 207 : 200, "application/json", resp_buf);
        web_portal_add_cors_headers(resp);
        request->send(resp);
    }
}

void web_portal_brews_register_routes(AsyncWebServer* server) {
    server->on("/api/brews/import", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on(
        "/api/brews/import",
        HTTP_POST,
        [](AsyncWebServerRequest *request) {
            if (!portal_auth_gate(request)) return;
        },
        NULL,
        handlePostBrewImport
    );

    server->on("/api/brews", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on("/api/brews", HTTP_GET, handleGetBrews);
    server->on("/api/brews", HTTP_DELETE, [](AsyncWebServerRequest *request) {
        if (!portal_auth_gate(request)) return;
        handleDeleteBrew(request);
    });
}

REGISTER_ROUTES(web_portal_brews_register_routes);

#endif // IS_COFFEE_SCALE

#undef TAG
