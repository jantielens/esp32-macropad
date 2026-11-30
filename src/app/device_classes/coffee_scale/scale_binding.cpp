#include "scale_binding.h"
#include "board_config.h"

#if HAS_DISPLAY && HAS_SCALE

#include "binding_template.h"
#include "binding_value.h"
#include "coffee_binding_format.h"
#include "scale_hal.h"
#include "log_manager.h"

#include <string.h>
#include <stdio.h>
#include <math.h>

#define TAG "ScaleBind"

// ============================================================================
// Parse params: "key" or "key;format"
// ============================================================================

static void parse_scale_params(const char* params,
                               char* key, size_t key_len,
                               char* fmt, size_t fmt_len) {
    key[0] = '\0';
    fmt[0] = '\0';
    if (!params || !params[0]) return;

    const char* sep = strchr(params, ';');
    if (!sep) {
        strlcpy(key, params, key_len);
        return;
    }
    size_t klen = (size_t)(sep - params);
    if (klen >= key_len) klen = key_len - 1;
    memcpy(key, params, klen);
    key[klen] = '\0';
    strlcpy(fmt, sep + 1, fmt_len);
}

// ============================================================================
// Key→value lookup
// ============================================================================

static bool scale_lookup_value(const char* key, const char* fmt, char* out, size_t out_len) {
    if (strcmp(key, "positive_flow_rate") == 0) {
        const float flow = scale_get_flow_rate();
        if (!scale_is_available() || !isfinite(flow)) return false;
        const float positive_flow = fmaxf(0.0f, flow);
        if (fmt[0]) coffee_binding_format_float(positive_flow, fmt, out, out_len);
        else snprintf(out, out_len, "%.1f", positive_flow);
        return true;
    }
    if (strcmp(key, "weight") == 0) {
        if (fmt[0]) coffee_binding_format_float(scale_get_weight(), fmt, out, out_len);
        else snprintf(out, out_len, "%.1f", scale_get_weight());
        return true;
    }
    if (strcmp(key, "flow_rate") == 0) {
        if (fmt[0]) coffee_binding_format_float(scale_get_flow_rate(), fmt, out, out_len);
        else snprintf(out, out_len, "%.1f", scale_get_flow_rate());
        return true;
    }
    if (strcmp(key, "calibration_factor") == 0) {
        if (fmt[0]) coffee_binding_format_float(scale_get_calibration_factor(), fmt, out, out_len);
        else snprintf(out, out_len, "%.4f", scale_get_calibration_factor());
        return true;
    }
    if (strcmp(key, "offset") == 0) {
        char raw[32];
        snprintf(raw, sizeof(raw), "%ld", scale_get_offset());
        binding_value_format(raw, fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "available") == 0) {
        binding_value_format(scale_is_available() ? "ON" : "OFF", fmt, out, out_len);
        return true;
    }
    if (strcmp(key, "cal_weight") == 0) {
        if (fmt[0]) coffee_binding_format_float(scale_get_cal_weight(), fmt, out, out_len);
        else snprintf(out, out_len, "%.1f", scale_get_cal_weight());
        return true;
    }
    if (strcmp(key, "status") == 0) {
        binding_value_format(scale_get_status(), fmt, out, out_len);
        return true;
    }
    return false;
}

// ============================================================================
// Scheme resolver — called by binding_template_resolve()
// ============================================================================

static BindingResolverStatus scale_binding_resolve(const char* params, char* out, size_t out_len) {
    char key[32];
    char fmt[32];
    parse_scale_params(params, key, sizeof(key), fmt, sizeof(fmt));

    if (!key[0]) {
        strlcpy(out, "ERR:no key", out_len);
        return BINDING_RESOLVER_UNAVAILABLE;
    }

    if (!scale_lookup_value(key, fmt, out, out_len)) {
        strlcpy(out, "ERR:bad key", out_len);
        return BINDING_RESOLVER_UNAVAILABLE;
    }
    return BINDING_RESOLVER_RESOLVED;
}

static const char* const kScaleBindingKeys[] = {
    "weight", "flow_rate", "positive_flow_rate", "calibration_factor", "offset", "available", "cal_weight", "status",
};

static uint8_t scale_binding_key_count() {
    return sizeof(kScaleBindingKeys) / sizeof(kScaleBindingKeys[0]);
}

static const char* scale_binding_key_at(uint8_t index) {
    return index < scale_binding_key_count() ? kScaleBindingKeys[index] : nullptr;
}

static const BindingParamDoc kScaleParams[] = {
    {"key", "Scale key, see below."},
    {"format", "printf float format such as %.1f, or %s for text."},
};

static const BindingKeyDoc kScaleKeyDocs[] = {
    {"weight", "Current weight, grams", nullptr},
    {"flow_rate", "Flow rate, g/s", nullptr},
    {"positive_flow_rate", "Nonnegative flow, g/s; unavailable when the scale or reading is unavailable", nullptr},
    {"available", "ON when the load cell responds", nullptr},
    {"status", "Scale status text", nullptr},
    {"calibration_factor", "Load cell calibration factor", nullptr},
    {"offset", "Tare offset, raw units", nullptr},
    {"cal_weight", "Calibration reference weight, grams", nullptr},
};

static const BindingExampleDoc kScaleExamples[] = {
    {"[scale:weight;%.1f g]", "Current weight with a unit."},
    {"[scale:flow_rate;%.1f g/s]", "Flow rate with a unit."},
    {"[scale:positive_flow_rate]", "Numeric nonnegative source for a pouring-flow chart."},
};

static const BindingSchemeDoc kScaleDoc = {
    "Coffee scale", "Raw scale readings and calibration.",
    BINDING_DOC_LIST(kScaleParams), BINDING_DOC_LIST(kScaleKeyDocs), BINDING_DOC_LIST(kScaleExamples),
    nullptr, false, BINDING_DOC_NONE, nullptr, nullptr,
};
static const BindingAuthoringKey kScaleAuthoringKeys[] = {
    binding_authoring_number("weight", "g", "250.5"),
    binding_authoring_number("flow_rate", "g/s", "4.2"),
    binding_authoring_number("positive_flow_rate", "g/s", "4.2"),
    binding_authoring_number("calibration_factor", "counts/g", "420.1250"),
    binding_authoring_number("offset", "counts", "123456"),
    binding_authoring_text("available", "ON"),
    binding_authoring_number("cal_weight", "g", "100.0"),
    binding_authoring_text("status", "idle"),
};
static const BindingAuthoringSpec kScaleAuthoring = {BINDING_DOC_LIST(kScaleAuthoringKeys)};

// ============================================================================
// Init — register the "scale" scheme
// ============================================================================

void scale_binding_init() {
    if (!binding_template_register("scale", scale_binding_resolve, nullptr,
                                   {1, 2, 1, 1, BINDING_VALIDATION_STANDARD, false,
                                    scale_binding_key_count, scale_binding_key_at, &kScaleDoc,
                                    &kScaleAuthoring})) {
        LOGE(TAG, "Failed to register scale binding scheme");
    }
}

#else // !HAS_DISPLAY || !HAS_SCALE

void scale_binding_init() {}

#endif
