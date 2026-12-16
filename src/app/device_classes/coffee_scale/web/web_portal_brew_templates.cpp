#include "web_portal_brew_templates.h"

#if IS_COFFEE_SCALE

#include "../brew/brew_template_dsl.h"
#include "../brew/brew_template_loader.h"
#include "../brew/brew_templates.h"
#include "log_manager.h"
#include "storage.h"
#include "web_portal_auth.h"
#include "web_portal_cors.h"
#include "web_portal_routes.h"
#include "web_portal_json.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <new>
#define TAG "WebBTpl"

struct BrewTemplateUpload {
    size_t total;
    size_t received;
    char* data;
};

static void template_upload_cleanup(AsyncWebServerRequest* request) {
    auto* body = static_cast<BrewTemplateUpload*>(request->_tempObject);
    if (body) {
        delete[] body->data;
        delete body;
    }
    request->_tempObject = nullptr;
}

static void template_store_send_error(AsyncWebServerRequest* request, BrewTemplateStoreResult result,
                                      const char* detail = nullptr) {
    int status = 500;
    if (result == BrewTemplateStoreResult::Invalid) status = 400;
    else if (result == BrewTemplateStoreResult::NotFound) status = 404;
    else if (result == BrewTemplateStoreResult::BuiltIn || result == BrewTemplateStoreResult::Busy) status = 409;
    web_portal_send_json_error(request, status, detail && detail[0] ? detail : brew_template_store_error(result));
}

// ----------------------------------------------------------------------------
// GET /api/brew-templates — list all templates
// ----------------------------------------------------------------------------

void handleGetBrewTemplates(AsyncWebServerRequest* request) {
    uint8_t count = brew_template_count();

    auto doc = make_psram_json_doc(count * 256 + 128);
    if (!doc) {
        web_portal_send_json_error(request, 503, "Out of memory");
        return;
    }

    JsonArray arr = doc->to<JsonArray>();
    for (uint8_t i = 0; i < count; i++) {
        BrewTemplateSummary t;
        if (!brew_template_summary_copy(i, t)) continue;
        JsonObject obj = arr.createNestedObject();
        obj["name"]         = String(t.name);
        obj["display_name"] = String(t.display_name);
        obj["description"]  = String(t.description);
        obj["is_dynamic"]   = t.is_dynamic;
        obj["stage_count"]  = t.stage_count;
    }

    web_portal_send_json_chunked(request, doc);
}

// ----------------------------------------------------------------------------
// GET /api/brew-templates/get?name=xxx — download single template as JSON
// ----------------------------------------------------------------------------

void handleGetBrewTemplate(AsyncWebServerRequest* request) {
    if (!request->hasParam("name")) {
        web_portal_send_json_error(request, 400, "Missing name parameter");
        return;
    }

    String name = request->getParam("name")->value();
    if (name.length() == 0 || name.indexOf("..") >= 0 || name.indexOf('/') >= 0 || name.indexOf('\\') >= 0) {
        web_portal_send_json_error(request, 400, "Invalid name");
        return;
    }

    BrewStage* stages = static_cast<BrewStage*>(
        heap_caps_malloc(sizeof(BrewStage) * BREW_DSL_MAX_STAGES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!stages) {
        web_portal_send_json_error(request, 503, "Out of memory");
        return;
    }
    BrewTemplate snapshot;
    BrewTemplateCopyResult copied = brew_template_copy(name.c_str(), snapshot, stages, BREW_DSL_MAX_STAGES);
    if (copied != BrewTemplateCopyResult::Ok) {
        heap_caps_free(stages);
        if (copied != BrewTemplateCopyResult::NotFound) {
            web_portal_send_json_error(request, 503, "Template changed or could not be copied");
            return;
        }
        web_portal_send_json_error(request, 404, "Template not found");
        return;
    }

    char* buf = static_cast<char*>(heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) {
        heap_caps_free(stages);
        web_portal_send_json_error(request, 503, "Out of memory");
        return;
    }
    int len = brew_dsl_serialize(&snapshot, buf, 4096);
    heap_caps_free(stages);
    if (len < 0) {
        heap_caps_free(buf);
        web_portal_send_json_error(request, 500, "Serialization failed");
        return;
    }

    request->send(200, "application/json", buf);
    heap_caps_free(buf);
}

// ----------------------------------------------------------------------------
// POST /api/brew-templates — upload template JSON body
// ----------------------------------------------------------------------------

void handlePostBrewTemplate(AsyncWebServerRequest* request, uint8_t* data,
                            size_t len, size_t index, size_t total) {
    if (!portal_auth_gate(request)) return;

    if (!total || total > 8192) {
        web_portal_send_json_error(request, 413, "Template too large (max 8KB)");
        return;
    }

    // Allocate accumulation buffer on first chunk
    if (index == 0) {
        auto* body = new (std::nothrow) BrewTemplateUpload{};
        if (body) body->data = new (std::nothrow) char[total + 1];
        if (!body || !body->data) {
            delete body;
            web_portal_send_json_error(request, 503, "Out of memory");
            return;
        }
        body->total = total;
        request->_tempObject = body;
        request->onDisconnect([request]() { template_upload_cleanup(request); });
    }

    auto* body = static_cast<BrewTemplateUpload*>(request->_tempObject);
    if (!body) return;
    if (total != body->total || index != body->received || index > total ||
        len > total - index || (len && !data)) {
        template_upload_cleanup(request);
        web_portal_send_json_error(request, 400, "Invalid template body");
        return;
    }
    if (len) memcpy(body->data + index, data, len);
    body->received += len;
    if (body->received != total) return;
    body->data[total] = '\0';
    char name[24];
    char err[80] = {};
    const BrewTemplateStoreResult result = brew_template_store_save(body->data, total, name, sizeof(name),
                                                                    err, sizeof(err));
    template_upload_cleanup(request);
    if (result != BrewTemplateStoreResult::Ok) {
        template_store_send_error(request, result, result == BrewTemplateStoreResult::Invalid ? err : nullptr);
        return;
    }
    request->send(200, "application/json", "{\"ok\":true}");
}

// ----------------------------------------------------------------------------
// DELETE /api/brew-templates?name=xxx — delete template from persistent storage
// ----------------------------------------------------------------------------

void handleDeleteBrewTemplate(AsyncWebServerRequest* request) {
    if (!portal_auth_gate(request)) return;

    if (!request->hasParam("name")) {
        web_portal_send_json_error(request, 400, "Missing name parameter");
        return;
    }

    const String name = request->getParam("name")->value();
    bool reset_to_default = false;
    const BrewTemplateStoreResult result = brew_template_store_delete(name.c_str(), reset_to_default);
    if (result != BrewTemplateStoreResult::Ok) {
        template_store_send_error(request, result);
        return;
    }
    if (reset_to_default) {
        request->send(200, "application/json", "{\"ok\":true,\"status\":\"reset_to_default\"}");
    } else {
        request->send(200, "application/json", "{\"ok\":true,\"status\":\"deleted\"}");
    }
}

void web_portal_brew_templates_register_routes(AsyncWebServer* server) {
    server->on("/api/brew-templates/get", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on("/api/brew-templates/get", HTTP_GET, handleGetBrewTemplate);

    server->on("/api/brew-templates", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on("/api/brew-templates", HTTP_GET, handleGetBrewTemplates);
    server->on(
        "/api/brew-templates",
        HTTP_POST,
        [](AsyncWebServerRequest *request) {
            if (!portal_auth_gate(request)) return;
            if (request->_tempObject) {
                template_upload_cleanup(request);
            }
        },
        NULL,
        handlePostBrewTemplate
    );
    server->on("/api/brew-templates", HTTP_DELETE, handleDeleteBrewTemplate);
}

REGISTER_ROUTES(web_portal_brew_templates_register_routes);

#endif // IS_COFFEE_SCALE

#undef TAG
