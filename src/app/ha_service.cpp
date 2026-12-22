#include "ha_service.h"

#if HAS_DISPLAY || HAS_BUTTON

#include "log_manager.h"
#include <Arduino.h>
#include "ota_activity.h"
#if HAS_HOME_ASSISTANT
#include "ha_native.h"
#include "ha_native_proto.h"
#include <ArduinoJson.h>
#endif

#include <string.h>

#define TAG "HASvc"

static HaServiceDelivery g_ha_delivery;
static portMUX_TYPE g_ha_mux = portMUX_INITIALIZER_UNLOCKED;

static_assert(sizeof(g_ha_delivery) + sizeof(g_ha_mux) < 2048,
              "HA queue and result store exceed 2 KiB");

HaServiceEnqueueResult ha_service_enqueue(const HaServicePayload& payload,
                                          uint32_t execution_id,
                                          uint8_t action_index) {
    portENTER_CRITICAL(&g_ha_mux);
    const HaServiceEnqueueResult result =
        g_ha_delivery.enqueue(payload, execution_id, action_index);
    portEXIT_CRITICAL(&g_ha_mux);
    return result;
}

#if HAS_MCP
bool ha_service_execution_reserve(uint8_t action_count, uint32_t* execution_id) {
    if (!execution_id) return false;
    const uint32_t now_ms = millis();
    portENTER_CRITICAL(&g_ha_mux);
    const bool reserved =
        g_ha_delivery.execution_reserve(action_count, now_ms, *execution_id);
    portEXIT_CRITICAL(&g_ha_mux);
    return reserved;
}

bool ha_service_execution_set_action(uint32_t execution_id, uint8_t result_index,
                                     uint8_t action_index,
                                     const HaServicePayload& payload) {
    portENTER_CRITICAL(&g_ha_mux);
    const bool set = g_ha_delivery.execution_set_action(
        execution_id, result_index, action_index, payload);
    portEXIT_CRITICAL(&g_ha_mux);
    return set;
}

bool ha_service_execution_record(const HaServiceResult& result) {
    const uint32_t now_ms = millis();
    portENTER_CRITICAL(&g_ha_mux);
    const bool recorded = g_ha_delivery.execution_complete(result, now_ms);
    portEXIT_CRITICAL(&g_ha_mux);
    return recorded;
}

HaExecutionLookupResult ha_service_execution_snapshot(
    uint32_t execution_id, HaExecutionSnapshot& snapshot) {
    const uint32_t now_ms = millis();
    portENTER_CRITICAL(&g_ha_mux);
    const HaExecutionLookupResult lookup =
        g_ha_delivery.execution_snapshot(execution_id, now_ms, snapshot);
    portEXIT_CRITICAL(&g_ha_mux);
    return lookup;
}
#endif

#if HAS_HOME_ASSISTANT
// Sends the call over the ESPHome connection. Strings stay strings; numbers and
// booleans are rendered by HA as native values. Nested values are rejected.
static HaServiceStatus send_native(const HaServicePayload& req, int domain_len) {
    constexpr size_t max_data_fields = (sizeof(req.data_json) - 2) / 6 + 1; // Smallest pair: "a":1,
    char action[sizeof(req.entity_id) + sizeof(req.service)];
    snprintf(action, sizeof(action), "%.*s.%s", domain_len, req.entity_id, req.service);
    ha_native_proto::ActionField fields[1 + max_data_fields] = {{"entity_id", req.entity_id, false}};
    char literals[max_data_fields][24];
    size_t count = 1;
    JsonDocument doc;
    if (req.data_json[0]) {
        if (deserializeJson(doc, req.data_json) || !doc.is<JsonObjectConst>()) {
            LOGW(TAG, "%s: data_json must be a JSON object", action);
            return HA_STATUS_INVALID_REQUEST;
        }
        for (JsonPairConst pair : doc.as<JsonObjectConst>()) {
            const JsonVariantConst value = pair.value();
            if (count > max_data_fields || value.isNull() || value.is<JsonObjectConst>() || value.is<JsonArrayConst>()) {
                LOGW(TAG, "%s: data_json values must be strings, numbers, or booleans", action);
                return HA_STATUS_INVALID_REQUEST;
            }
            ha_native_proto::ActionField& field = fields[count];
            field.key = pair.key().c_str();
            if (value.is<const char*>()) {
                field.value = value.as<const char*>();
                field.parsed = false;
            } else {
                char* literal = literals[count - 1];
                if (value.is<bool>()) strlcpy(literal, value.as<bool>() ? "True" : "False", sizeof(literals[0]));
                else serializeJson(value, literal, sizeof(literals[0]));
                field.value = literal;
                field.parsed = true;
            }
            ++count;
        }
    }
    if (ha_native_state() != HaNativeState::Connected) {
        LOGW(TAG, "%s: Home Assistant is not connected over ESPHome", action);
        return HA_STATUS_NOT_CONFIGURED;
    }
    if (!ha_native_call_action(action, fields, count)) {
        LOGW(TAG, "%s: could not be sent to Home Assistant", action);
        return HA_STATUS_TRANSPORT_ERROR;
    }
    LOGI(TAG, "%s sent to Home Assistant", action);
    return HA_STATUS_SUCCESS;
}
#endif

static HaServiceResult execute_request(const HaServiceRequest& request) {
    const uint32_t started_ms = millis();
    HaServiceResult result = {};
    result.execution_id = request.execution_id;
    result.action_index = request.action_index;
    result.status = HA_STATUS_INVALID_REQUEST;
    result.http_status = HA_HTTP_STATUS_NONE;
    strlcpy(result.entity_id, request.payload.entity_id, sizeof(result.entity_id));
    strlcpy(result.service, request.payload.service, sizeof(result.service));

    auto finish = [&](HaServiceStatus status) {
        result.status = status;
        result.duration_ms = (uint32_t)(millis() - started_ms);
        return result;
    };

    const HaServicePayload& req = request.payload;
    if (!req.entity_id[0] || !req.service[0]) {
        LOGW(TAG, "empty entity_id/service — skipping");
        return finish(HA_STATUS_INVALID_REQUEST);
    }

    const char* dot = strchr(req.entity_id, '.');
    if (!dot || dot == req.entity_id) {
        LOGW(TAG, "invalid entity_id '%s' (no domain)", req.entity_id);
        return finish(HA_STATUS_INVALID_REQUEST);
    }
    const int domain_len = (int)(dot - req.entity_id);
#if HAS_HOME_ASSISTANT
    return finish(send_native(req, domain_len));
#else
    (void)domain_len;
    return finish(HA_STATUS_NOT_CONFIGURED);
#endif
}

void ha_service_execute() {
    if (ota_activity_is_active()) return;
    HaServiceRequest request = {};
    portENTER_CRITICAL(&g_ha_mux);
    const bool dequeued = g_ha_delivery.dequeue(request);
    portEXIT_CRITICAL(&g_ha_mux);
    if (!dequeued) return;

    const HaServiceResult result = execute_request(request);
#if HAS_MCP
    if (result.execution_id) ha_service_execution_record(result);
#endif
}

bool ha_service_execute_immediate(const HaServicePayload& payload) {
    if (ota_activity_is_active()) return false;
    HaServiceRequest request = {};
    request.payload = payload;
    return execute_request(request).status == HA_STATUS_SUCCESS;
}

#endif // HAS_DISPLAY || HAS_BUTTON
