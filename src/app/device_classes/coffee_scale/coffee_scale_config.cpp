#include "coffee_scale_config.h"
#include "config_nvs_write.h"

#if IS_COFFEE_SCALE

#include "scale_hal.h"
#include "coffee_scale_config_validation.h"
#include "sensors/scale_smoothing.h"  // SCALE_PRESET_COUNT
#include "log_manager.h"
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <string.h>
#include <stdlib.h>

namespace {
// NVS keys:
//   - all <= 14 chars (ESP-IDF NVS limit is 15 bytes incl. null = 14 chars).
//   - sensor-agnostic `scale_` prefix (works for both HX711 and NAU7802).
//   - no backward-compat with any legacy key scheme.
constexpr const char* KEY_SCALE_CAL    = "scale_cal";
constexpr const char* KEY_SCALE_OFS    = "scale_ofs";
constexpr const char* KEY_SCALE_SMOOTH = "scale_smooth";
portMUX_TYPE s_config_mux = portMUX_INITIALIZER_UNLOCKED;
CoffeeScaleConfig s_config = {};
CoffeeScalePendingConfig s_pending = {};
uint32_t s_factor_revision = 0;
uint32_t s_offset_revision = 0;
} // namespace

#undef TAG
#define TAG "CoffeeScale"

void coffee_scale_config_snapshot(CoffeeScaleConfig& snapshot) {
    portENTER_CRITICAL(&s_config_mux);
    snapshot = s_config;
    portEXIT_CRITICAL(&s_config_mux);
}

CoffeeScalePendingConfig coffee_scale_config_take_pending() {
    portENTER_CRITICAL(&s_config_mux);
    const CoffeeScalePendingConfig pending = s_pending;
    s_pending = {};
    portEXIT_CRITICAL(&s_config_mux);
    return pending;
}

uint32_t coffee_scale_config_commit_sensor(const float* factor, const int32_t* offset) {
    char factor_text[COFFEE_SCALE_CAL_MAX_LEN] = {};
    char offset_text[COFFEE_SCALE_CAL_MAX_LEN] = {};
    if (factor) snprintf(factor_text, sizeof(factor_text), "%.9g", *factor);
    if (offset) snprintf(offset_text, sizeof(offset_text), "%ld", static_cast<long>(*offset));
    portENTER_CRITICAL(&s_config_mux);
    if (factor) {
        memcpy(s_config.scale_cal_factor, factor_text, sizeof(factor_text));
        s_pending.has_factor = false;
        ++s_factor_revision;
    }
    if (offset) {
        memcpy(s_config.scale_offset, offset_text, sizeof(offset_text));
        s_pending.has_offset = false;
        ++s_offset_revision;
    }
    const uint32_t revision = factor ? s_factor_revision : s_offset_revision;
    portEXIT_CRITICAL(&s_config_mux);
    return revision;
}

uint32_t coffee_scale_config_field_revision(bool factor) {
    portENTER_CRITICAL(&s_config_mux);
    const uint32_t revision = factor ? s_factor_revision : s_offset_revision;
    portEXIT_CRITICAL(&s_config_mux);
    return revision;
}

void coffee_scale_config_defaults() {
    CoffeeScaleConfig defaults = {};
    strlcpy(defaults.scale_cal_factor, "1.0", COFFEE_SCALE_CAL_MAX_LEN);
    strlcpy(defaults.scale_offset, "0", COFFEE_SCALE_CAL_MAX_LEN);
    defaults.scale_smoothing = 1; // Balanced
    portENTER_CRITICAL(&s_config_mux);
    s_config = defaults;
    s_pending = {};
    ++s_factor_revision;
    ++s_offset_revision;
    portEXIT_CRITICAL(&s_config_mux);
}

void coffee_scale_config_load(Preferences& prefs) {
    CoffeeScaleConfig config = {};
    bool have_cal = prefs.isKey(KEY_SCALE_CAL);

    const size_t cal_length = prefs.getString(KEY_SCALE_CAL, config.scale_cal_factor,
                                              COFFEE_SCALE_CAL_MAX_LEN);
    float factor;
    if (!cal_length || !coffee_scale_parse_factor(config.scale_cal_factor, factor)) {
        if (have_cal) LOGE(TAG, "Invalid persisted scale calibration; calibration is required");
        have_cal = false;
        strlcpy(config.scale_cal_factor, "1.0", COFFEE_SCALE_CAL_MAX_LEN);
        factor = 1.0f;
    }

    const size_t offset_length = prefs.getString(KEY_SCALE_OFS, config.scale_offset,
                                                 COFFEE_SCALE_CAL_MAX_LEN);
    int32_t offset;
    if (!offset_length || !coffee_scale_parse_offset(config.scale_offset, offset)) {
        if (prefs.isKey(KEY_SCALE_OFS)) LOGE(TAG, "Invalid persisted scale offset; using zero");
        strlcpy(config.scale_offset, "0", COFFEE_SCALE_CAL_MAX_LEN);
        offset = 0;
    }

    config.scale_smoothing = prefs.getUChar(KEY_SCALE_SMOOTH, 1);
    if (config.scale_smoothing >= SCALE_PRESET_COUNT) {
        LOGE(TAG, "Invalid persisted scale smoothing; using Balanced");
        config.scale_smoothing = 1;
    }
    portENTER_CRITICAL(&s_config_mux);
    s_config = config;
    ++s_factor_revision;
    ++s_offset_revision;
    portEXIT_CRITICAL(&s_config_mux);

    // Apply calibration + offset + smoothing live so subsequent sensor reads
    // use them. scale_set_offset is a no-op for HX711 before sensor init
    // (guarded on s_available); the sensor's own init_cb re-reads the strings.
    scale_set_calibration(factor);
    scale_set_offset(offset);
    scale_apply_preset(config.scale_smoothing);

    LOGI(TAG, "Config loaded: cal=%s ofs=%s smoothing=%s (%u)",
         config.scale_cal_factor,
         config.scale_offset,
         scale_smoothing_preset_name(config.scale_smoothing),
         config.scale_smoothing);

    // Auto-tare-on-first-boot rule: if no calibration data was persisted, the
    // scale has never been zeroed against its physical platform. Request a
    // tare so the next weight reading isn't garbage. User still needs to
    // calibrate via portal for accurate readings.
    if (!have_cal) {
        LOGW(TAG, "No calibration in NVS — scale needs calibration via portal");
        scale_request_initial_tare();
    }
}

bool coffee_scale_config_save(Preferences& prefs) {
    CoffeeScaleConfig config;
    coffee_scale_config_snapshot(config);
    bool saved_ok = true;
    saved_ok = (config_nvs_put_string(prefs, KEY_SCALE_CAL, config.scale_cal_factor)) && saved_ok;
    saved_ok = (config_nvs_put_string(prefs, KEY_SCALE_OFS, config.scale_offset)) && saved_ok;
    saved_ok = (prefs.putUChar(KEY_SCALE_SMOOTH, config.scale_smoothing) == sizeof(config.scale_smoothing)) && saved_ok;
    return saved_ok;
}

const char* coffee_scale_config_apply(JsonObject& body) {
    const char* error = coffee_scale_config_validate(body);
    if (error) return error;

    float factor = 0.0f;
    int32_t offset = 0;
    uint8_t preset = 0;
    const bool has_factor = body.containsKey("scale_cal_factor");
    const bool has_offset = body.containsKey("scale_offset");
    const bool has_preset = body.containsKey("scale_smoothing");
    if (has_factor) {
        const char* value = body["scale_cal_factor"];
        coffee_scale_parse_factor(value, factor);
    }
    if (has_offset) {
        const char* value = body["scale_offset"];
        coffee_scale_parse_offset(value, offset);
    }
    if (has_preset) {
        preset = body["scale_smoothing"].as<uint8_t>();
    }
    const char* factor_text = has_factor ? body["scale_cal_factor"].as<const char*>() : nullptr;
    const char* offset_text = has_offset ? body["scale_offset"].as<const char*>() : nullptr;
    portENTER_CRITICAL(&s_config_mux);
    if (has_factor) {
        strlcpy(s_config.scale_cal_factor, factor_text, sizeof(s_config.scale_cal_factor));
        s_pending.factor = factor;
        s_pending.has_factor = true;
        ++s_factor_revision;
    }
    if (has_offset) {
        strlcpy(s_config.scale_offset, offset_text, sizeof(s_config.scale_offset));
        s_pending.offset = offset;
        s_pending.has_offset = true;
        ++s_offset_revision;
    }
    if (has_preset) {
        s_config.scale_smoothing = preset;
        s_pending.preset = preset;
        s_pending.has_preset = true;
    }
    portEXIT_CRITICAL(&s_config_mux);
    return nullptr;
}

#endif // IS_COFFEE_SCALE
