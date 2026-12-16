#include "mqtt_binding.h"

#if HAS_MQTT && HAS_DISPLAY

#include "binding_template.h"
#include "binding_value.h"
#include "mqtt_sub_store.h"
#include "pad_config.h"
#include "config_psram.h"

#include <string.h>

static char* s_payload = nullptr;

static BindingResolverStatus mqtt_binding_resolve(const char* params, char* out, size_t out_len) {
    char topic[CONFIG_MQTT_TOPIC_MAX_LEN];
    char path[CONFIG_JSON_PATH_MAX_LEN];
    char fmt[CONFIG_FORMAT_MAX_LEN];

    if (!binding_value_parse_params(params, topic, sizeof(topic), path, sizeof(path), fmt, sizeof(fmt))) {
        return BINDING_RESOLVER_UNAVAILABLE;
    }

    if (!topic[0]) {
        strlcpy(out, "ERR:no topic", out_len);
        return BINDING_RESOLVER_UNAVAILABLE;
    }

    if (!s_payload) return BINDING_RESOLVER_UNAVAILABLE;
    bool truncated = false;
    if (!mqtt_sub_store_get(topic, s_payload, MQTT_SUB_STORE_MAX_VALUE_LEN, nullptr, &truncated)) {
        return BINDING_RESOLVER_UNAVAILABLE;
    }

    const char* jp = (path[0]) ? path : ".";
    char extracted[BINDING_TEMPLATE_MAX_LEN + 1];
    if (!binding_value_extract_json(s_payload, jp, extracted, sizeof(extracted))) {
        strlcpy(extracted, truncated ? "ERR:too big" : s_payload, sizeof(extracted));
    }
    if (truncated || strlen(extracted) == sizeof(extracted) - 1)
        return binding_template_display_resolution_active()
            ? BINDING_RESOLVER_OVERFLOW : BINDING_RESOLVER_UNAVAILABLE;

    if (fmt[0]) {
        binding_value_format(extracted, fmt, out, out_len);
    } else {
        strlcpy(out, extracted, out_len);
    }
    return BINDING_RESOLVER_RESOLVED;
}

static void mqtt_binding_collect(const char* params, void* user_data) {
    char topic[CONFIG_MQTT_TOPIC_MAX_LEN];
    char path[CONFIG_JSON_PATH_MAX_LEN];
    char fmt[CONFIG_FORMAT_MAX_LEN];

    (void)binding_value_parse_params(params, topic, sizeof(topic), path, sizeof(path), fmt, sizeof(fmt));
    if (topic[0] && user_data) mqtt_sub_store_collect_topic(user_data, topic);
}

static const char* mqtt_binding_status() {
    return mqtt_sub_store_active() ? nullptr : "No MQTT broker configured";
}

static const BindingParamDoc kMqttParams[] = {
    {"topic", "MQTT topic to subscribe to."},
    {"path", "JSON field such as temperature or a.b; empty or . for the raw payload."},
    {"format", "printf format: %d, %.1f, %s, with units inside, e.g. %.1f °C."},
};

static const BindingExampleDoc kMqttExamples[] = {
    {"[mqtt:sensors/temp]", "Raw payload of a topic."},
    {"[mqtt:sensors/state;temperature;%.1f °C]", "JSON field formatted with a unit."},
    {"[mqtt:solar/power;watts|0]", "Show 0 until the first message arrives."},
    {"Power: [mqtt:grid;power;%d] W", "Text around a token is kept."},
};

static const BindingSchemeDoc kMqttDoc = {
    "Data", "Live values from MQTT topics, optionally from a JSON field.",
    BINDING_DOC_LIST(kMqttParams), BINDING_DOC_NONE, BINDING_DOC_LIST(kMqttExamples),
    nullptr, false, BINDING_DOC_NONE,
    "Topics are subscribed when the pad is saved. Values show --- until the first message.",
    mqtt_binding_status,
};

void mqtt_binding_init() {
    if (!s_payload) {
        s_payload = static_cast<char*>(config_psram_alloc(MQTT_SUB_STORE_MAX_VALUE_LEN, "mqtt_binding"));
    }
    binding_template_register("mqtt", mqtt_binding_resolve, mqtt_binding_collect,
                              {1, 3, 2, 2, BINDING_VALIDATION_STANDARD, true, nullptr, nullptr,
                               &kMqttDoc});
}

#else

void mqtt_binding_init() {}

#endif
