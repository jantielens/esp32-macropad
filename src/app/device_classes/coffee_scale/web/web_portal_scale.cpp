#include "web_portal_scale.h"
#include "board_config.h"

#if IS_COFFEE_SCALE

#include "../scale_hal.h"
#include "web_portal_auth.h"
#include "web_portal_cors.h"
#include "web_portal_routes.h"
#include "log_manager.h"

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <math.h>
#include <new>

#define TAG "WebScale"

struct ScaleCalibrationBody {
    size_t total;
    size_t received;
    char data[257];
};

static void scale_calibration_body_cleanup(AsyncWebServerRequest* request) {
    delete static_cast<ScaleCalibrationBody*>(request->_tempObject);
    request->_tempObject = nullptr;
}

// POST /api/scale/tare — zero the scale
void handlePostScaleTare(AsyncWebServerRequest* request) {
    uint32_t id;
    if (!scale_request_tare(&id)) {
        AsyncWebServerResponse* response = request->beginResponse(409, "application/json",
            "{\"ok\":false,\"error\":\"Scale unavailable, busy, or persistence pending\"}");
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }
    char body[80];
    snprintf(body, sizeof(body), "{\"ok\":true,\"accepted\":true,\"operation_id\":%lu}", (unsigned long)id);
    AsyncWebServerResponse* response = request->beginResponse(202, "application/json", body);
    web_portal_add_cors_headers(response);
    request->send(response);
}

// POST /api/scale/calibrate — body: { "known_weight_g": 100.0 }
void handlePostScaleCalibrate(AsyncWebServerRequest* request, uint8_t* data, size_t len, size_t index, size_t total) {
    if (index == 0) {
        if (!portal_auth_gate(request)) return;
        if (total == 0 || total > 256) {
            AsyncWebServerResponse* response = request->beginResponse(413, "application/json",
                "{\"ok\":false,\"error\":\"Calibration body must be at most 256 bytes\"}");
            web_portal_add_cors_headers(response);
            request->send(response);
            return;
        }
        auto* body = new (std::nothrow) ScaleCalibrationBody{};
        if (!body) {
            AsyncWebServerResponse* response = request->beginResponse(503, "application/json",
                "{\"ok\":false,\"error\":\"Out of memory\"}");
            web_portal_add_cors_headers(response);
            request->send(response);
            return;
        }
        body->total = total;
        request->_tempObject = body;
        request->onDisconnect([request]() { scale_calibration_body_cleanup(request); });
    }

    auto* body = static_cast<ScaleCalibrationBody*>(request->_tempObject);
    if (!body) return;
    if (total != body->total || index != body->received || index > total ||
        len > total - index || (len && !data)) {
        scale_calibration_body_cleanup(request);
        AsyncWebServerResponse* response = request->beginResponse(400, "application/json",
            "{\"ok\":false,\"error\":\"Invalid calibration body\"}");
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }
    if (len) memcpy(body->data + index, data, len);
    body->received += len;
    if (body->received != total) return;
    body->data[total] = '\0';

    StaticJsonDocument<256> doc;
    DeserializationError err = deserializeJson(doc, static_cast<const char*>(body->data), total);
    scale_calibration_body_cleanup(request);
    if (err || !doc["known_weight_g"].is<float>()) {
        AsyncWebServerResponse* response = request->beginResponse(400, "application/json",
            "{\"ok\":false,\"error\":\"Expected JSON with known_weight_g\"}");
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }

    float known_weight = doc["known_weight_g"].as<float>();
    if (!isfinite(known_weight) || known_weight <= 0.0f) {
        AsyncWebServerResponse* response = request->beginResponse(400, "application/json",
            "{\"ok\":false,\"error\":\"known_weight_g must be positive\"}");
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }

    LOGI(TAG, "Calibrate requested: known_weight=%.1f g", known_weight);

    uint32_t id;
    if (!scale_request_calibration(known_weight, &id)) {
        AsyncWebServerResponse* response = request->beginResponse(409, "application/json",
            "{\"ok\":false,\"error\":\"Scale unavailable, busy, or persistence pending\"}");
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }

    char resp[80];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"accepted\":true,\"operation_id\":%lu}", (unsigned long)id);
    AsyncWebServerResponse* response = request->beginResponse(202, "application/json", resp);
    web_portal_add_cors_headers(response);
    request->send(response);
}

// GET /api/scale — current scale state
void handleGetScaleStatus(AsyncWebServerRequest* request) {
    if (request->hasParam("operation_id")) {
        const String value = request->getParam("operation_id")->value();
        char* end = nullptr;
        const unsigned long parsed = strtoul(value.c_str(), &end, 10);
        ScaleOperationStatus operation;
        if (!value.length() || !end || *end || parsed == 0 || parsed > UINT32_MAX ||
            !scale_operation_status(static_cast<uint32_t>(parsed), operation)) {
            AsyncWebServerResponse* response = request->beginResponse(404, "application/json",
                "{\"ok\":false,\"error\":\"Operation not found\"}");
            web_portal_add_cors_headers(response);
            request->send(response);
            return;
        }
        const char* state = "pending";
        switch (operation.state) {
            case ScaleOperationState::Sampling: state = "sampling"; break;
            case ScaleOperationState::Persisting: state = "persisting"; break;
            case ScaleOperationState::Succeeded: state = "succeeded"; break;
            case ScaleOperationState::Failed: state = "failed"; break;
            default: break;
        }
        char body[192];
        snprintf(body, sizeof(body), "{\"ok\":true,\"operation_id\":%lu,\"state\":\"%s\",\"error\":\"%s\"}",
                 parsed, state, operation.error ? operation.error : "");
        AsyncWebServerResponse* response = request->beginResponse(200, "application/json", body);
        web_portal_add_cors_headers(response);
        request->send(response);
        return;
    }
    char resp[256];
    snprintf(resp, sizeof(resp),
        "{\"available\":%s,\"weight_g\":%.1f,\"flow_rate\":%.1f,\"calibration_factor\":%.9g,\"offset\":%ld,\"status\":\"%s\"}",
        scale_is_available() ? "true" : "false",
        scale_get_weight(),
        scale_get_flow_rate(),
        scale_get_calibration_factor(),
        scale_get_offset(),
        scale_get_status());
    AsyncWebServerResponse* response = request->beginResponse(200, "application/json", resp);
    web_portal_add_cors_headers(response);
    request->send(response);
}

void web_portal_scale_register_routes(AsyncWebServer* server) {
    server->on("/api/scale/tare", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on("/api/scale/tare", HTTP_POST, [](AsyncWebServerRequest *request) {
        if (!portal_auth_gate(request)) return;
        handlePostScaleTare(request);
    });

    server->on("/api/scale/calibrate", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on(
        "/api/scale/calibrate",
        HTTP_POST,
        [](AsyncWebServerRequest *request) {
            if (!portal_auth_gate(request)) return;
        },
        NULL,
        handlePostScaleCalibrate
    );

    server->on("/api/scale", HTTP_OPTIONS, [](AsyncWebServerRequest *r){ web_portal_send_cors_preflight(r); });
    server->on("/api/scale", HTTP_GET, handleGetScaleStatus);
}

REGISTER_ROUTES(web_portal_scale_register_routes);

#endif // IS_COFFEE_SCALE

#undef TAG
