// ============================================================================
// mcp_tools_coffee_scale.cpp — Coffee Scale device-class MCP tools.
//
// Aggregated into the build via src/app/mcp_components.cpp (arduino-cli only
// compiles .cpp files in the sketch root). Doubly-gated HAS_MCP &&
// IS_COFFEE_SCALE so non-scale firmware never compiles a byte of this.
//
// Ownership: every coffee-scale MCP tool lives here, inside the coffee_scale
// device-class folder. The only hook outside this folder is the one-line
// #include in mcp_components.cpp under the IS_COFFEE_SCALE gate.
//
// Threading contract (see mcp_tool_registry.h):
//   - READ tools run on the AsyncWebServer (web) task. The scale getters return
//     cached EMA values (no blocking ADC read) and are already read cross-task
//     by the existing GET /api/scale handler, so they run inline. Brew status
//     uses a published snapshot. The live brew series is read via
//     brew_series_copy()/brew_markers_copy(), which snapshot under a spinlock so
//     a concurrent deferred free in brew_tick() cannot use-after-free (mirrors
//     the shutter capture-snapshot getters).
//   - CONTROL tools defer typed operation dispatch to the main loop because
//     scale/brew operations may touch LVGL/audio and must not run on the web task.
//   - delete_brew, delete_brew_template and set_brew_template run inline on the
//     web task (no LVGL, no action dispatch), the same way the existing portal
//     handlers do. Template changes publish through a synchronized registry
//     swap; active brews retain their own template snapshots.
//
// Saved-brew series exposure mirrors the shutter saved-session pattern: the full
// per-second weight/flow series is large, so get_brew returns metadata plus a
// detail_url (GET /api/brews?id=N) that streams the raw record, rather than
// inlining it. The in-progress brew's series is exposed live and decimated by
// get_brew_series (the get_shutter_waveform analog).
// ============================================================================

#include "board_config.h"

#if HAS_MCP && IS_COFFEE_SCALE

#include "mcp_tool_registry.h"
#include "mcp_tool_util.h"
#include "web_mcp.h"

#include "../scale_hal.h"
#include "../coffee_scale_config.h"
#include "../coffee_scale_payload.h"
#include "../sensors/scale_smoothing.h"  // scale_smoothing_preset_name
#include "../brew/brew_manager.h"
#include "../brew/brew_templates.h"
#include "../brew/brew_template_dsl.h"
#include "../brew/brew_template_loader.h"
#include "../brew/brew_log.h"
#include "../brew/brew_history.h"
#include "control_mapping.h"

#include "action_dispatch.h"
#include "action_parse.h"
#include "action_storage.h"
#include "log_manager.h"
#include "storage.h"
#include "web_portal_json.h"   // make_psram_json_doc
#include "bounded_psram_json_allocator.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

#define TAG "ScaleMCP"

// JSON-RPC error codes (canonical values in mcp_tool_registry.h).
static constexpr int CS_ERR_PARAMS   = MCP_RPC_ERR_PARAMS;
static constexpr int CS_ERR_INTERNAL = MCP_RPC_ERR_INTERNAL;

static constexpr uint32_t CS_CONTROL_TIMEOUT_MS = 3000;

// ----------------------------------------------------------------------------
// Tunable knobs.
// ----------------------------------------------------------------------------
#ifndef MCP_BREW_SERIES_MAX_POINTS
#define MCP_BREW_SERIES_MAX_POINTS 120   // emitted points after decimation
#endif

// Cap list_brews output so the response stays inside the dispatcher's PSRAM
// result document (newest-first; older brews are reachable individually via
// get_brew). The portal's full list is paged client-side instead.
#ifndef MCP_BREW_LIST_MAX
#define MCP_BREW_LIST_MAX 40
#endif

// Safety limit for the uploaded brew-template JSON (mirrors the 8 KB cap in the
// portal POST /api/brew-templates handler).
#ifndef MCP_BREW_TEMPLATE_MAX_BYTES
#define MCP_BREW_TEMPLATE_MAX_BYTES 8192
#endif

static bool cs_fail(JsonObject& result, String& err, int code, const char* msg) {
    return mcp_tool_fail(result, err, code, msg);
}

static const char* brew_phase_str(BrewPhase p) {
    switch (p) {
        case BREW_ACTIVE: return "active";
        case BREW_DONE:   return "done";
        case BREW_IDLE:   return "idle";
        default:          return "idle";
    }
}

// ============================================================================
// Read tool: get_scale_status — live weight/flow + calibration state
// ============================================================================

static bool tool_get_scale_status(const JsonObject& args, JsonObject& result, String& err) {
    if (args.containsKey("operation_id")) {
        if (!args["operation_id"].is<uint32_t>())
            return cs_fail(result, err, CS_ERR_PARAMS, "invalid operation_id");
        ScaleOperationStatus operation;
        if (!scale_operation_status(args["operation_id"].as<uint32_t>(), operation))
            return cs_fail(result, err, CS_ERR_PARAMS, "operation not found");
        const char* state = "pending";
        switch (operation.state) {
            case ScaleOperationState::Sampling: state = "sampling"; break;
            case ScaleOperationState::Persisting: state = "persisting"; break;
            case ScaleOperationState::Succeeded: state = "succeeded"; break;
            case ScaleOperationState::Failed: state = "failed"; break;
            default: break;
        }
        result["operation_id"] = operation.id;
        result["operation_state"] = state;
        if (operation.error) result["operation_error"] = operation.error;
    }
    result["available"]           = scale_is_available();
    result["weight_g"]            = scale_get_weight();
    result["flow_rate_g_s"]       = scale_get_flow_rate();
    result["calibration_factor"]  = scale_get_calibration_factor();
    result["offset"]              = (double)scale_get_offset();
    result["cal_weight_g"]        = scale_get_cal_weight();
    result["status"]              = scale_get_status();
    CoffeeScaleConfig config;
    coffee_scale_config_snapshot(config);
    result["smoothing"]           = config.scale_smoothing;
    result["smoothing_name"]      = scale_smoothing_preset_name(config.scale_smoothing);
    return true;
}

// ============================================================================
// Read tool: get_brew_status — brew state machine snapshot
// ============================================================================

static bool tool_get_brew_status(const JsonObject& args, JsonObject& result, String& err) {
    (void)args; (void)err;

    BrewStatusSnapshot state;
    brew_status_snapshot(state);
    result["phase"]  = brew_phase_str(state.phase);
    result["active"] = state.phase == BREW_ACTIVE;
    result["save_status"] = brew_save_status();
    if (state.error[0]) result["error"] = state.error;

    JsonObject tpl = result.createNestedObject("template");
    tpl["name"]         = state.template_name;
    tpl["display_name"] = state.display_name;

    JsonObject st = result.createNestedObject("stage");
    st["name"]        = state.stage_name;
    st["index"]       = state.stage_index;
    st["count"]       = state.stage_count;
    st["instruction"] = state.instruction;
    st["next_label"]  = state.next_label;

    result["timer_ms"]        = state.timer_ms;
    result["weight_g"]        = scale_get_weight();
    result["flow_rate_g_s"]   = scale_get_flow_rate();
    result["water_weight_g"]  = state.water_weight;
    result["dose_weight_g"]   = state.dose_weight;

    JsonObject tgt = result.createNestedObject("targets");
    tgt["weight_g"]           = state.stage_weight_target;
    tgt["weight_remaining_g"] = state.stage_weight_remaining;
    tgt["flow_rate_g_s"]      = state.stage_flow_target;
    tgt["time_ms"]            = state.stage_time_target_ms;
    tgt["time_remaining_ms"]  = state.stage_time_remaining_ms;
    tgt["time_current_ms"]    = state.stage_time_current_ms;

    uint8_t cap_count = state.capture_count;
    if (cap_count) {
        JsonArray caps = result.createNestedArray("captures");
        for (uint8_t i = 0; i < cap_count; i++) {
            const BrewCapture* c = &state.captures[i];
            JsonObject co = caps.createNestedObject();
            // Wrap in String() so ArduinoJson copies: c points into the static
            // s_captures array, which a concurrent brew can overwrite before the
            // result is serialized (no UAF, but a torn read) — same reason the
            // template/stage strings above are copied.
            co["key"]   = String(c->key);
            co["label"] = String(c->label);
            co["unit"]  = String(c->unit);
            co["value"] = c->value;
        }
    }
    return true;
}

// ============================================================================
// Read tool: get_brew_series — live in-progress series, decimated
// ============================================================================
// The series buffer only exists while a brew is being recorded (allocated on
// first pour, freed shortly after the brew finishes). Per bucket we emit the
// last weight (cumulative) and the peak flow so the pour shape survives
// downsampling. Markers carry the raw sample index so the caller can place stage
// transitions on the original 1 Hz timeline (raw_count = total seconds).

static bool tool_get_brew_series(const JsonObject& args, JsonObject& result, String& err) {
    (void)args;
    BrewSample* buf = (BrewSample*)heap_caps_malloc(
        BREW_SERIES_MAX_SAMPLES * sizeof(BrewSample), MALLOC_CAP_SPIRAM);
    if (!buf) return cs_fail(result, err, CS_ERR_INTERNAL, "out of memory");

    uint16_t count = brew_series_copy(buf, BREW_SERIES_MAX_SAMPLES);
    if (count == 0) {
        heap_caps_free(buf);
        result["available"] = false;
        return true;
    }

    result["available"]   = true;
    result["raw_count"]   = count;       // total 1 Hz samples == seconds recorded
    result["sample_hz"]   = 1;
    result["max_points"]  = (uint32_t)MCP_BREW_SERIES_MAX_POINTS;

    uint32_t bucket = (count + MCP_BREW_SERIES_MAX_POINTS - 1) / MCP_BREW_SERIES_MAX_POINTS;
    if (bucket < 1) bucket = 1;
    result["decimation"] = bucket;

    JsonArray samples = result.createNestedArray("samples");
    for (uint32_t i = 0; i < count; i += bucket) {
        uint32_t end = i + bucket;
        if (end > count) end = count;
        float peak_flow = 0.0f;
        for (uint32_t j = i; j < end; j++) {
            if (fabsf(buf[j].flow) > fabsf(peak_flow)) peak_flow = buf[j].flow;
        }
        JsonObject s = samples.createNestedObject();
        s["t"]      = end - 1;               // second (raw index of last sample in bucket)
        s["weight"] = buf[end - 1].weight;   // cumulative weight → last in bucket
        s["flow"]   = peak_flow;             // peak flow in bucket
    }
    heap_caps_free(buf);

    BrewMarker markers[BREW_MARKER_MAX];
    uint8_t mcount = brew_markers_copy(markers, BREW_MARKER_MAX);
    if (mcount) {
        JsonArray marr = result.createNestedArray("markers");
        for (uint8_t i = 0; i < mcount; i++) {
            JsonObject mo = marr.createNestedObject();
            mo["t"]     = markers[i].sample_index;
            mo["label"] = markers[i].label;
        }
    }
    return true;
}

// ============================================================================
// Read tool: list_brews — saved brew log manifest (newest first, capped)
// ============================================================================

static bool tool_list_brews(const JsonObject& args, JsonObject& result, String& err) {
    (void)args; (void)err;

    result["max"] = (uint32_t)BREW_LOG_MAX_BREWS;
    JsonArray out = result.createNestedArray("brews");

    uint16_t* ids = (uint16_t*)heap_caps_malloc(BREW_LOG_MAX_BREWS * sizeof(uint16_t),
                                                MALLOC_CAP_SPIRAM);
    if (!ids) return cs_fail(result, err, CS_ERR_INTERNAL, "out of memory");
    uint16_t n = 0;
    bool truncated = false;
    if (!brew_log_list_ids(ids, BREW_LOG_MAX_BREWS, &n, &truncated)) {
        heap_caps_free(ids);
        return cs_fail(result, err, CS_ERR_INTERNAL, "cannot read brew directory");
    }

    uint16_t emitted = 0;
    uint16_t skipped = 0;
    uint16_t i = 0;
    for (; i < n && emitted < MCP_BREW_LIST_MAX; i++) {
        char path[40];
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
        if (read == BrewHistoryReadResult::NoMemory) {
            heap_caps_free(ids);
            return cs_fail(result, err, CS_ERR_INTERNAL, "brew summary allocation failed");
        }
        if (read != BrewHistoryReadResult::Ok) {
            LOGW(TAG, "Invalid brew %u", (unsigned)ids[i]);
            skipped++;
            continue;
        }

        JsonObject bo = out.createNestedObject();
        bo["id"] = ids[i];
        bo["detail_url"] = String("/api/brews?id=") + (unsigned)ids[i];
        bo["fields"] = doc["fields"];
        if (doc.containsKey("template_info")) bo["template_info"] = doc["template_info"];
        emitted++;
    }
    result["count"] = emitted;
    result["skipped"] = skipped;
    if (truncated || i < n) result["truncated"] = true;
    heap_caps_free(ids);
    return true;
}

// ============================================================================
// Read tool: get_brew — one saved brew's metadata + detail_url
// ============================================================================
// Returns the brew's summary fields (and template snapshot) only. The full
// per-second weight/flow series is large; stream it from detail_url
// (GET /api/brews?id=N), the same way the portal brew viewer does.

static bool tool_get_brew(const JsonObject& args, JsonObject& result, String& err) {
    long id = args["id"] | -1L;
    if (id < 0) return cs_fail(result, err, CS_ERR_PARAMS, "missing brew id");

    char path[40];
    snprintf(path, sizeof(path), "%s/%04u.json", BREW_LOG_DIR, (unsigned)id);
    if (!Storage.exists(path)) return cs_fail(result, err, CS_ERR_PARAMS, "brew not found");

    File bf = Storage.open(path, "r");
    if (!bf) return cs_fail(result, err, CS_ERR_INTERNAL, "cannot open brew file");
    BoundedPsramJsonAllocator allocator(BREW_HISTORY_SUMMARY_BYTES);
    JsonDocument doc(&allocator);
    BrewHistoryReadResult read = brew_history_read_summary(bf, doc, true);
    bf.close();
    if (read != BrewHistoryReadResult::Ok)
        return cs_fail(result, err, CS_ERR_INTERNAL,
                       read == BrewHistoryReadResult::NoMemory ? "brew summary allocation failed" : "brew file parse error");

    result["id"] = (uint32_t)id;
    result["detail_url"] = String("/api/brews?id=") + (unsigned)id;
    if (doc.containsKey("v"))             result["v"]             = doc["v"];
    if (doc.containsKey("fields"))        result["fields"]        = doc["fields"];
    if (doc.containsKey("template_info")) result["template_info"] = doc["template_info"];
    if (doc.containsKey("markers"))       result["markers"]       = doc["markers"];
    // The full per-second series is intentionally omitted (filtered above);
    // stream it from detail_url.
    return true;
}

// ============================================================================
// Read tool: list_brew_templates — built-in + dynamic template summaries
// ============================================================================

static bool tool_list_brew_templates(const JsonObject& args, JsonObject& result, String& err) {
    (void)args; (void)err;
    uint8_t count = brew_template_count();
    result["count"] = count;
    JsonArray arr = result.createNestedArray("templates");
    for (uint8_t i = 0; i < count; i++) {
        BrewTemplateSummary t;
        if (!brew_template_summary_copy(i, t)) continue;
        JsonObject o = arr.createNestedObject();
        o["name"]         = String(t.name);
        o["display_name"] = String(t.display_name);
        o["description"]  = String(t.description);
        o["stage_count"]  = t.stage_count;
        o["is_dynamic"]   = t.is_dynamic;
    }
    return true;
}

// ============================================================================
// Read tool: get_brew_template — one template serialized to JSON DSL
// ============================================================================

static bool tool_get_brew_template(const JsonObject& args, JsonObject& result, String& err) {
    const char* name = args["name"] | (const char*)nullptr;
    if (!name || !name[0]) return cs_fail(result, err, CS_ERR_PARAMS, "missing template name");

    BrewStage* stages = static_cast<BrewStage*>(
        heap_caps_malloc(sizeof(BrewStage) * BREW_DSL_MAX_STAGES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!stages) return cs_fail(result, err, CS_ERR_INTERNAL, "out of memory");
    BrewTemplate snapshot;
    BrewTemplateCopyResult copied = brew_template_copy(name, snapshot, stages, BREW_DSL_MAX_STAGES);
    if (copied != BrewTemplateCopyResult::Ok) {
        heap_caps_free(stages);
        if (copied == BrewTemplateCopyResult::NotFound)
            return cs_fail(result, err, CS_ERR_PARAMS, "template not found");
        return cs_fail(result, err, CS_ERR_INTERNAL, "template changed or could not be copied");
    }

    char* buf = (char*)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    if (!buf) {
        heap_caps_free(stages);
        return cs_fail(result, err, CS_ERR_INTERNAL, "out of memory");
    }
    int len = brew_dsl_serialize(&snapshot, buf, 4096);
    heap_caps_free(stages);
    if (len < 0) { heap_caps_free(buf); return cs_fail(result, err, CS_ERR_INTERNAL, "serialize failed"); }

    auto tdoc = make_psram_json_doc(len + 256);
    if (!tdoc || tdoc->capacity() == 0) { heap_caps_free(buf); return cs_fail(result, err, CS_ERR_INTERNAL, "out of memory"); }
    DeserializationError de = deserializeJson(*tdoc, buf, len);
    heap_caps_free(buf);
    if (de) return cs_fail(result, err, CS_ERR_INTERNAL, "serialize parse error");

    result["name"]     = String(snapshot.name);
    result["template"] = tdoc->as<JsonObject>();
    return true;
}

// ============================================================================
// Control tool: scale_control — deferred ButtonAction dispatch
// ============================================================================

struct CsCtrlCtx {
    char type[8];                       // ACTION_TYPE_SCALE or ACTION_TYPE_BREW
    char command[SCALE_CMD_MAX_LEN];
    char value[CONFIG_BINDABLE_SHORT_LEN];
};

static void exec_cs_control(const void* ctx, bool* ok, char* msg, size_t msg_len) {
    const CsCtrlCtx* c = (const CsCtrlCtx*)ctx;
    const CsControlMapping* selected = cs_control_mapping(c->type, c->command);
    if (!selected) {
        *ok = false;
        snprintf(msg, msg_len, "unknown control command");
        return;
    }
    auto doc = make_psram_json_doc(512);
    if (!doc || doc->capacity() == 0) {
        *ok = false;
        snprintf(msg, msg_len, "cannot allocate control request");
        return;
    }
    if (!strcmp(c->type, ACTION_TYPE_SCALE) &&
        (!strcmp(c->command, "tare") || !strcmp(c->command, "calibrate"))) {
        uint32_t id;
        *ok = !strcmp(c->command, "tare") ? scale_request_tare(&id) : scale_request_calibrate(&id);
        if (*ok) snprintf(msg, msg_len, "operation_id=%lu", (unsigned long)id);
        else snprintf(msg, msg_len, "scale unavailable, busy, or persistence pending");
        return;
    }
    cs_control_request(doc->to<JsonObject>(), *selected, c->value);
    ActionStorage storage = {};
    ButtonAction act = {};
    {
        ActionStorageScope scope(&storage);
        action_parse(doc->as<JsonObject>(), act);
    }
    *ok = !doc->overflowed() && !storage.failed && act.type[0] == '@' &&
          action_dispatch(act, "MCP") == ACTION_COMPLETE;
    action_storage_clear(storage);
    snprintf(msg, msg_len, *ok ? "dispatched %s" : "failed to dispatch %s", c->command);
}

static bool dispatch_cs_control(const char* type, const char* cmd, const char* value,
                                JsonObject& result, String& err) {
    CsCtrlCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    if (strlen(type) >= sizeof(ctx.type) || strlen(cmd) >= sizeof(ctx.command) ||
        (value && strlen(value) >= sizeof(ctx.value)))
        return cs_fail(result, err, CS_ERR_PARAMS, "control argument is too long");
    strlcpy(ctx.type, type, sizeof(ctx.type));
    strlcpy(ctx.command, cmd, sizeof(ctx.command));
    strlcpy(ctx.value, value ? value : "", sizeof(ctx.value));

    const bool success = mcp_run_control(exec_cs_control, &ctx, sizeof(ctx),
                                         CS_CONTROL_TIMEOUT_MS, result, err);
    if (success && !strcmp(type, ACTION_TYPE_SCALE) &&
        (!strcmp(cmd, "tare") || !strcmp(cmd, "calibrate"))) {
        const char* message = result["message"] | "";
        unsigned long id;
        if (sscanf(message, "operation_id=%lu", &id) != 1 || !id)
            return cs_fail(result, err, CS_ERR_INTERNAL, "missing scale operation ID");
        result["accepted"] = true;
        result["operation_id"] = id;
    }
    return success;
}

static const char* const kScaleCommands[] = { "tare", "calibrate", "cal_weight", "cal_weight_set" };

static bool tool_scale_control(const JsonObject& args, JsonObject& result, String& err) {
    const char* cmd = args["command"] | (const char*)nullptr;
    if (!cmd || !cmd[0]) return cs_fail(result, err, CS_ERR_PARAMS, "missing command");

    bool known = false;
    for (const char* c : kScaleCommands) if (strcmp(c, cmd) == 0) { known = true; break; }
    if (!known) return cs_fail(result, err, CS_ERR_PARAMS, "unknown scale command");

    const char* value = args["value"] | "";

    if (strcmp(cmd, "cal_weight") == 0) {
        if (!value[0] || strtof(value, nullptr) == 0.0f)
            return cs_fail(result, err, CS_ERR_PARAMS, "cal_weight requires a non-zero gram delta");
    } else if (strcmp(cmd, "cal_weight_set") == 0) {
        if (strtof(value, nullptr) < 1.0f)
            return cs_fail(result, err, CS_ERR_PARAMS, "cal_weight_set requires a value >= 1 (grams)");
    }

    return dispatch_cs_control(ACTION_TYPE_SCALE, cmd, value, result, err);
}

// ============================================================================
// Control tool: brew_control — deferred ButtonAction dispatch
// ============================================================================

static const char* const kBrewCommands[] = {
    "set_template", "advance", "start", "next", "stop", "reset", "tare", "retry_save", "discard_save",
};

static bool tool_brew_control(const JsonObject& args, JsonObject& result, String& err) {
    const char* cmd = args["command"] | (const char*)nullptr;
    if (!cmd || !cmd[0]) return cs_fail(result, err, CS_ERR_PARAMS, "missing command");

    bool known = false;
    for (const char* c : kBrewCommands) if (strcmp(c, cmd) == 0) { known = true; break; }
    if (!known) return cs_fail(result, err, CS_ERR_PARAMS, "unknown brew command");

    const char* value = args["value"] | "";

    if (strcmp(cmd, "set_template") == 0) {
        if (!value[0]) return cs_fail(result, err, CS_ERR_PARAMS, "set_template requires value (a template name from list_brew_templates)");
        BrewTemplateSummary t;
        if (!brew_template_summary_find(value, t))
            return cs_fail(result, err, CS_ERR_PARAMS, "template name not found; see list_brew_templates");
    }

    return dispatch_cs_control(ACTION_TYPE_BREW, cmd, value, result, err);
}

// ============================================================================
// Control tool: delete_brew — remove a saved brew.
// ============================================================================

static bool tool_delete_brew(const JsonObject& args, JsonObject& result, String& err) {
    long id = args["id"] | -1L;
    if (id <= 0 || id > UINT16_MAX) return cs_fail(result, err, CS_ERR_PARAMS, "invalid brew id");
    BrewLogDeleteResult deleted = brew_log_delete(static_cast<uint16_t>(id));
    if (deleted == BrewLogDeleteResult::NotFound)
        return cs_fail(result, err, CS_ERR_PARAMS, "brew not found");
    if (deleted != BrewLogDeleteResult::Ok)
        return cs_fail(result, err, CS_ERR_INTERNAL, "delete failed or storage unavailable");

    LOGI(TAG, "Deleted brew %ld via MCP", id);
    result["status"] = "deleted";
    result["id"]     = (uint32_t)id;
    return true;
}

// ============================================================================
// Control tool: delete_brew_template — remove a dynamic template
// Active brews retain their template snapshot.
// ============================================================================

static bool tool_delete_brew_template(const JsonObject& args, JsonObject& result, String& err) {
    const char* name = args["name"] | (const char*)nullptr;
    if (!name || !name[0]) return cs_fail(result, err, CS_ERR_PARAMS, "missing template name");
    bool reset = false;
    const BrewTemplateStoreResult status = brew_template_store_delete(name, reset);
    if (status != BrewTemplateStoreResult::Ok)
        return cs_fail(result, err, status == BrewTemplateStoreResult::Invalid ||
            status == BrewTemplateStoreResult::NotFound || status == BrewTemplateStoreResult::BuiltIn
            ? CS_ERR_PARAMS : CS_ERR_INTERNAL, brew_template_store_error(status));
    LOGI(TAG, "Deleted template %s%s via MCP", name, reset ? " (reset to built-in)" : "");
    result["status"] = reset ? "reset_to_default" : "deleted";
    result["name"]   = name;
    return true;
}

// ============================================================================
// Authoring tool: set_brew_template — write/replace one brew template
// Runs inline like the portal handler; active brews retain their snapshot.
// ============================================================================

static bool tool_set_brew_template(const JsonObject& args, JsonObject& result, String& err) {
    const char* content = args["content"] | (const char*)nullptr;
    if (!content) return cs_fail(result, err, CS_ERR_PARAMS, "missing content");
    size_t len = strlen(content);
    if (len == 0) return cs_fail(result, err, CS_ERR_PARAMS, "empty content");
    if (len > MCP_BREW_TEMPLATE_MAX_BYTES) return cs_fail(result, err, CS_ERR_PARAMS, "content too large");

    char perr[80] = {};
    char name[24];
    const BrewTemplateStoreResult status = brew_template_store_save(content, len, name, sizeof(name),
                                                                    perr, sizeof(perr));
    if (status != BrewTemplateStoreResult::Ok)
        return cs_fail(result, err, status == BrewTemplateStoreResult::Invalid ? CS_ERR_PARAMS : CS_ERR_INTERNAL,
                       perr[0] && status == BrewTemplateStoreResult::Invalid
                           ? perr : brew_template_store_error(status));
    LOGI(TAG, "Saved brew template '%s' via MCP (%u bytes)", name, (unsigned)len);
    result["status"]        = "saved";
    result["name"]          = name;
    result["bytes_written"] = (uint32_t)len;
    return true;
}

// ============================================================================
// Tool descriptors + registration
// ============================================================================

// Core use case surfaced to the model at MCP initialize (see mcp_tool_registry.h).
REGISTER_MCP_CLASS_SCENARIO(
    "A precision coffee scale for espresso and pour-over: use it to read live weight and flow rate "
    "and run timed brew sessions, with saved brew logs and reusable brew templates.");

static const McpTool s_tool_get_scale_status = {
    "get_scale_status",
    "Get the coffee scale's live state: weight (g), flow rate (g/s), availability, calibration factor + raw offset, calibration reference weight, status string, and the active smoothing preset.",
    "{\"type\":\"object\",\"properties\":{\"operation_id\":{\"type\":\"integer\",\"minimum\":1}}}",
    tool_get_scale_status, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_scale_status);

static const McpTool s_tool_get_brew_status = {
    "get_brew_status",
    "Get the brew state machine snapshot: phase (idle/active/done), active template (name + display), current stage (name, index, count, instruction, advance-button label), brew timer, live weight/flow, water + dose weight, current-stage targets (weight/flow/time with remaining), and any captured data points.",
    "{\"type\":\"object\",\"properties\":{}}",
    tool_get_brew_status, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_brew_status);

static const McpTool s_tool_get_brew_series = {
    "get_brew_series",
    "Get the in-progress brew's recorded weight/flow time-series (1 Hz), decimated (last-weight + peak-flow per bucket) to bound payload size. Includes stage-transition markers with their raw second index. Available only while a brew is recording; for finished/saved brews use get_brew's detail_url instead.",
    "{\"type\":\"object\",\"properties\":{}}",
    tool_get_brew_series, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_brew_series);

static const McpTool s_tool_list_brews = {
    "list_brews",
    "List saved brews (newest first, capped): id, summary fields, template snapshot, and a detail_url. The full per-second series is not inlined — fetch it via detail_url (GET /api/brews?id=N).",
    "{\"type\":\"object\",\"properties\":{}}",
    tool_list_brews, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_list_brews);

static const McpTool s_tool_get_brew = {
    "get_brew",
    "Get one saved brew's summary fields, template snapshot, markers, and a detail_url. The full per-second weight/flow series is large and is fetched by streaming detail_url (GET /api/brews?id=N), not inlined here. Args: id (integer).",
    "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"}},\"required\":[\"id\"]}",
    tool_get_brew, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_brew);

static const McpTool s_tool_list_brew_templates = {
    "list_brew_templates",
    "List brew templates (built-in + user): name, display_name, description, stage_count, is_dynamic.",
    "{\"type\":\"object\",\"properties\":{}}",
    tool_list_brew_templates, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_list_brew_templates);

static const McpTool s_tool_get_brew_template = {
    "get_brew_template",
    "Get one brew template serialized to its JSON DSL (stages, effects, targets). Args: name (machine name from list_brew_templates).",
    "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}",
    tool_get_brew_template, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_brew_template);

static const McpTool s_tool_scale_control = {
    "scale_control",
    "Run a scale control command. command (required): tare | calibrate | cal_weight | cal_weight_set. value rules: REQUIRED for 'cal_weight' (a non-zero gram delta applied to the calibration reference weight) and 'cal_weight_set' (an absolute reference weight in grams, >= 1); ignored for 'tare' and 'calibrate'. 'calibrate' uses the current reference weight. Smoothing preset is a config setting (see get_scale_status), not a control command. "
    "IMPORTANT WORKFLOW: calibration is a hands-on, multi-step procedure using a physical reference mass — do NOT call calibrate on its own. Walk the user through it: (1) ask them to clear the scale platform, then tare it; (2) tell them the known mass they will use and set it with cal_weight_set (e.g. 100 for a 100 g check weight); (3) ask them to place that exact mass on the platform and confirm it has settled; (4) only then call calibrate. tare also assumes the platform holds what the user intends to zero (usually empty, or the empty cup before dosing) — confirm before taring mid-brew. Read back weight from get_scale_status to verify the result.",
    "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\",\"enum\":[\"tare\",\"calibrate\",\"cal_weight\",\"cal_weight_set\"]},\"value\":{\"type\":\"string\"}},\"required\":[\"command\"]}",
    tool_scale_control, false, false, true, false
};
REGISTER_MCP_TOOL(s_tool_scale_control);

static const McpTool s_tool_brew_control = {
    "brew_control",
    "Run a brew control command. command (required): set_template | advance | start | next | stop | reset | tare | retry_save | discard_save. A command is accepted asynchronously; check get_brew_status for save_status. Failed reports are retained until retry_save or discard_save. value rules: REQUIRED for 'set_template' (a template machine name from list_brew_templates — primes the next brew); ignored for all other commands. 'advance' is the smart single-button action (start when idle, advance a manual stage, stop a running timer, restart when done). Unknown template names are rejected. "
    "IMPORTANT WORKFLOW: a brew is an interactive, stage-by-stage procedure the user performs at the machine (add the coffee dose, pour water to a target, wait). Drive it one stage at a time: after start (or set_template + advance), read get_brew_status to get the current stage's instruction and advance-button label, relay that instruction to the user, and WAIT for them to confirm they have done the physical step before calling advance/next. Manual stages wait for advance; auto stages (auto_weight/auto_time) advance on their own — do NOT manually advance those, just report progress from get_brew_status. Do not run a whole brew in one burst of commands.",
    "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\",\"enum\":[\"set_template\",\"advance\",\"start\",\"next\",\"stop\",\"reset\",\"tare\",\"retry_save\",\"discard_save\"]},\"value\":{\"type\":\"string\"}},\"required\":[\"command\"]}",
    tool_brew_control, false, false, true, false
};
REGISTER_MCP_TOOL(s_tool_brew_control);

static const McpTool s_tool_delete_brew = {
    "delete_brew",
    "Delete a saved brew by id (destructive). Args: id (integer).",
    "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"}},\"required\":[\"id\"]}",
    tool_delete_brew, false, true, true, false
};
REGISTER_MCP_TOOL(s_tool_delete_brew);

static const McpTool s_tool_delete_brew_template = {
    "delete_brew_template",
    "Delete a user (dynamic) brew template by name (destructive). Built-in templates cannot be deleted; if a deleted name shadows a built-in, the built-in re-emerges. Args: name.",
    "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}",
    tool_delete_brew_template, false, true, true, false
};
REGISTER_MCP_TOOL(s_tool_delete_brew_template);

static const McpTool s_tool_set_brew_template = {
    "set_brew_template",
    "Create or replace one brew template. Use this tool directly; do not POST to any HTTP endpoint. `content` is the template's JSON DSL (the same format get_brew_template returns and the portal's template editor uses). The template's `name` field is the machine id and the filename. Schema (v1): "
    "{\"v\":1,\"name\":\"my_v60\",\"display_name\":\"My V60\",\"description\":\"...\",\"stages\":[{\"name\":\"Dose\",\"instruction\":\"Add coffee\",\"type\":\"manual|auto_weight|auto_time\",\"on_enter\":[\"tare\"],\"on_exit\":[\"capture_dose\"],\"auto_threshold\":2.0,\"target_weight\":60.0,\"target_flow_rate\":6.0,\"target_time_s\":45}]}. "
    "Stage `type` is manual (user advances), auto_weight (advances at target/auto_threshold g) or auto_time (advances at target_time_s). target_time_s is an advisory progress target for every stage, but only auto_time stages advance automatically. Effects in on_enter/on_exit: tare, beep, capture_dose, marker, capture_weight. Max 16 stages. Validated before saving; call get_brew_template afterward to confirm.",
    "{\"type\":\"object\",\"properties\":{\"content\":{\"type\":\"string\",\"description\":\"Full brew-template JSON in the v1 DSL described in this tool's description.\"}},\"required\":[\"content\"]}",
    tool_set_brew_template, false, false, false, true
};
REGISTER_MCP_TOOL(s_tool_set_brew_template);

#endif // HAS_MCP && IS_COFFEE_SCALE
