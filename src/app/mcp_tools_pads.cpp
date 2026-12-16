// ============================================================================
// mcp_tools_pads.cpp — MCP pad capability manifest + authoring (write) tools.
//
// Aggregated into the build via mcp_components.cpp (arduino-cli only compiles
// .cpp in the sketch root). Gated HAS_MCP && HAS_DISPLAY.
//
//   get_capabilities  — read tool (bearer token only). Manifest is generated:
//                       widget list + per-widget fields come from the registry
//                       (widget_at + describeSchema); no hand-maintained table.
//   validate_pad      — read tool: dry-run validate a pad JSON, no save.
//   set_pad / replace_pad / set_button / set_buttons / remove_button /
//   clear_pad — authoring tools.
//
// Authoring tools require mcp_authoring_enabled (gated by web_mcp via the
// requires_authoring flag). On the web task, partial edits load and modify raw
// JSON; replacement starts fresh. Both VALIDATE, then hand a PSRAM buffer (pointer+len)
// to the main loop via mcp_control_dispatch (D6) which calls pad_config_save_raw
// and frees it. save_raw refreshes the affected caches. The 256-byte ctx is
// never widened and the pad JSON is never inlined into it. Validation runs
// before every write. Concurrent portal/LLM edits are
// last-write-wins per pad.
// ============================================================================

#include "board_config.h"

#if HAS_MCP && HAS_DISPLAY
#if HAS_TTF_FONTS
#include "font_store.h"
#endif

#include "mcp_tool_registry.h"
#include "mcp_tool_util.h"
#include "web_mcp.h"
#include "pad_config.h"
#include "button_defaults.h"
#include "display_manager.h"
#include "pad_validate.h"
#include "pad_resolve_request.h"
#include "json_key_validation.h"
#include "log_manager.h"
#include "psram_json_allocator.h"
#include "widgets/widget_registry.h"
#include "binding_template.h"
#include "binding_schema.h"
#include "action_catalog.h"
#include "mcp_pad_image_metadata.h"
#if HAS_PSRAM
#include "list_source.h"
#endif
#include "pad_block.h"
#if HAS_MQTT
#include "mqtt_sub_store.h"
#endif

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <stdio.h>
#include <string.h>

// JSON-RPC error codes used by the pad tools (canonical values in
// mcp_tool_registry.h).
static constexpr int PAD_ERR_PARAMS   = MCP_RPC_ERR_PARAMS;
static constexpr int PAD_ERR_INTERNAL = MCP_RPC_ERR_INTERNAL;
static constexpr int PAD_ERR_BUSY     = MCP_RPC_ERR_CONTROL_BUSY;
static constexpr uint32_t PAD_WRITE_TIMEOUT_MS = 4000;

static PadValidationGeometry current_pad_validation_geometry() {
    const PadLayoutSettings& layout = button_defaults_get()->layout;
    return {
        (uint16_t)(displayManager ? displayManager->getActiveWidth() : DISPLAY_WIDTH),
        (uint16_t)(displayManager ? displayManager->getActiveHeight() : DISPLAY_HEIGHT),
        layout.spacing_px,
        layout.inset_left_px, layout.inset_right_px,
        layout.inset_top_px, layout.inset_bottom_px,
        layout.pixel_shift_distance_px,
    };
}

// Thin adapter over the shared mcp_tool_fail (mcp_tool_util.h).
static bool pad_fail(JsonObject& result, String& err, int code, const char* msg) {
    return mcp_tool_fail(result, err, code, msg);
}

// ============================================================================
// get_capabilities — registry-generated manifest
// ============================================================================
static const char* const WIDGET_COMMON = "all widgets: widget_type + widget_data_binding (and _2.._4 for extra binding templates); widget config fields are flat on the button. A config field whose \"type\" is \"action\" is a NESTED operation object (same {op, args} shape as a pad button action), NOT a string — e.g. numericrocker's widget_numericrocker_action supports [event:step].";

static bool tool_get_capabilities(const JsonObject& args, JsonObject& result, String& err) {
    if (args.containsKey("widget") && args.containsKey("binding_scheme"))
        return pad_fail(result, err, PAD_ERR_PARAMS, "choose either widget or binding_scheme");
    if (args.containsKey("widget")) {
        if (!args["widget"].is<const char*>())
            return pad_fail(result, err, PAD_ERR_PARAMS, "widget must be a non-empty string");
        const JsonString selected = args["widget"].as<JsonString>();
        const char* name = selected.c_str();
        if (!name || !name[0] || selected.size() != strlen(name))
            return pad_fail(result, err, PAD_ERR_PARAMS, "widget must be a non-empty string");
        JsonArray widgets = result["widgets"].to<JsonArray>();
        if (!widget_schema_emit(widgets, name))
            return pad_fail(result, err, PAD_ERR_PARAMS, "unknown widget");
        result["widget_common"] = WIDGET_COMMON;
        return true;
    }
    if (args.containsKey("binding_scheme")) {
        if (!args["binding_scheme"].is<const char*>())
            return pad_fail(result, err, PAD_ERR_PARAMS, "binding_scheme must be a non-empty string");
        const JsonString selected = args["binding_scheme"].as<JsonString>();
        const char* name = selected.c_str();
        if (!name || !name[0] || selected.size() != strlen(name))
            return pad_fail(result, err, PAD_ERR_PARAMS, "binding_scheme must be a non-empty string");
        JsonObject bindings = result["bindings"].to<JsonObject>();
        JsonArray schemes = bindings["schemes"].to<JsonArray>();
        if (!binding_schema_emit(&schemes, true, name))
            return pad_fail(result, err, PAD_ERR_PARAMS, "unknown binding scheme");
        return true;
    }

    JsonArray widgets = result.createNestedArray("widgets");
    widget_schema_emit(widgets);
    result["widget_common"] = WIDGET_COMMON;

    JsonObject grid = result.createNestedObject("grid");
    grid["max_buttons"] = MAX_PAD_BUTTONS;
    grid["max_cols"] = MAX_GRID_COLS;
    grid["max_rows"] = MAX_GRID_ROWS;
    grid["max_pads"] = MAX_PADS;
    grid["max_actions"] = MAX_BUTTON_ACTIONS;
    grid["max_bindings"] = PAD_MAX_BINDINGS;
    JsonArray layers = grid.createNestedArray("layers");
    layers.add("main");
    layers.add("overlay");

    // Pad-level schema (set via set_pad; read via get_pad). Distinct from the
    // per-button schema below.
    JsonObject pad = result.createNestedObject("pad");
    JsonObject pf = pad.createNestedObject("fields");
    pf["name"] = "optional friendly label for the pad (shown in the UI; returned by get_pad/list_pads). The canonical id is still 'pad_N'. To SET it, call set_pad with the 'pad_name' argument (the key 'name' is avoided because some MCP clients reserve it).";
    pf["layout"] = "'grid' (default) or a curated layout name";
    pf["cols"] = "grid columns from 1 to grid.max_cols";
    pf["rows"] = "grid rows from 1 to grid.max_rows";
    pf["wake_screen"] = "screen id to navigate to on screensaver wake ('' = stay)";
    pf["bg_color"] = "pad background color #RRGGBB (default #000000)";
#if HAS_IMAGE_LIBRARY
    pf["bg_image_path"] = "optional static canonical /images path; centered fill-and-crop behind all buttons; empty clears";
#endif
    pf["button_shadow"] = "'enabled' or 'disabled' to override the device button-shadow setting; omit to inherit";
    pf["buttons"] = "Main button array. Positions are layer-local; col/row are grid coordinates.";
    pf["overlay_buttons"] = "Optional Overlay button array sharing the pad grid and combined button capacity.";
    pf["template_pad"] = "int pad index 0..MAX_PADS-1 to inherit source Main buttons into empty destination Main positions (-1 = none). Overlay buttons do not suppress inheritance.";
    pf["bindings"] = "object of name->binding-template, referenced as [pad:name]. Values may reference other names in the same effective pad, in any definition order; local definitions override template names. See the pad scheme's authoring.definitions for input limits and runtime depth/work bounds. Dependencies are not checked on save: missing names, cycles and excessive depth/work become unavailable at runtime (--- or an explicit fallback).";
    pf["pad_actions"] = "ordered array of up to grid.max_actions full-screen tap actions. These capture taps before Main and Overlay buttons and widgets. [] clears the list. Template pads never contribute pad_actions.";
    pad["bindings_example"] = "{\"power\":\"[mqtt:home/solar/power;watts]\",\"hot\":\"[expr:[pad:power]>3000?1:0]\"}";

    JsonObject btn = result.createNestedObject("button");
    JsonArray bf = btn.createNestedArray("fields");
    const char* fields[] = {
        "col", "row", "col_span", "row_span",
        "label_top", "label_center", "label_bottom",
        "label_top_style", "label_center_style", "label_bottom_style", "reserve_label_slots",
        "bg_color", "bg_opacity", "fg_color", "border_color", "border_width", "corner_radius", "content_pad", "button_shadow",
        "bg_pattern", "bg_pattern_color", "pattern_spacing", "pattern_stroke_width",
        "icon", "icon_scale_pct", "icon_position", "icon_color", "icon_badge_padding", "icon_badge_color",
        "widget_position", "group_size_pct", "rocker_group_layout", "overlay_backdrop",
        "btn_state", "widget_type", "widget_template_id", "widget_data_binding", "actions", "lp_actions"
    };
    for (const char* f : fields) bf.add(f);
    mcp_pad_image_metadata_emit(btn, HAS_IMAGE_FETCH, HAS_IMAGE_LIBRARY, HAS_NATIVE_EXTENSIONS);
    btn["layer_note"] = "Buttons are stored in buttons (Main) or overlay_buttons (Overlay). Authoring tools accept layer='main' or layer='overlay'; omitted layer means Main. Positions are local array indices, while col/row are grid coordinates.";
    btn["widget_note"] = "widget keys are flat: widget_type + widget_data_binding[_2.._4]; widget config fields (e.g. min/max/color) are flat on the button too";
    btn["content_layout_note"] = "icon_position places the icon above, below, left or right of the labels; omit to inherit device defaults (firmware default left). widget_position defaults to right; overlay-top-left, overlay-top-center, overlay-top-right, overlay-center-left, overlay-center, overlay-center-right, overlay-bottom-left, overlay-bottom-center and overlay-bottom-right place labels and icon over the full widget. overlay_backdrop=true adds a translucent button-background-colored backdrop to overlaid labels and icon; default false. Rocker and Numeric Rocker default to rocker_group_layout center; beside uses widget_position. group_size_pct is 0 for auto or 10-90 percent of the layout axis, and is ignored for overlay; centered groups are capped to the center lane without changing input zones.";
    btn["icon_badge_note"] = "icon_color is auto (follow button text), hex or a color binding, and applies to Material icons only. icon_badge_padding is 0-64 pixels per side (default 0, disables badge); omit to inherit device defaults. icon_badge_color is auto, hex or a color binding (max 191 chars, default auto). Auto blends 15% of the resolved Material icon color into the button background, or uses text color for color icons. The circle follows icon placement, visibility and clipping; the icon shrinks if space is limited.";
    btn["labels_note"] = "reserve_label_slots=true reserves a single line for each label, even when empty; longer text may be clipped. Label style y offsets still apply. Default bitmap fonts cover Latin text, digits, and basic punctuation. Uploaded static TrueType font coverage depends on the font; missing glyphs fall back to the bitmap default. Use icon for retained catalog artwork.";
    btn["button_shadow_note"] = "accepts 'enabled' or 'disabled' to override the pad setting; omit to inherit. Shadow type, color mode, offsets, and blur are device-wide Pad and Button Defaults.";
    btn["bg_opacity_note"] = "Background color and opacity inherit together: omit both bg_color and bg_opacity to inherit device Pad and Button Defaults. To override, provide bg_color and static integer bg_opacity (0-100 percent; a color without opacity is opaque). Only the background color fill changes: 0 is transparent, 100 opaque. bg_color requires a normal color or binding, not transparent. Labels, icons, borders, patterns, images and widget fills retain their own appearance.";
    btn["fill_note"] = "Keep existing base colors. bg_pattern and supported bar patterns: none (default), diagonal, reverse_diagonal, crosshatch, dots, checkerboard; unknown names -> none. Pattern color defaults to #000000 and accepts the owning surface's color bindings. pattern_spacing: static logical px 2-64 (default 8), shared across this button. pattern_stroke_width: 1-8 (default 1), capped by spacing; dot diameter, ignored for checkerboard (spacing is square size). Numeric values clamp; malformed values use defaults. Gauge fills remain unpatterned. Track outline fields apply only to bar_chart/gauge; width 0 disables. widget_bar_track_radius: bar_chart only, static logical px 0-64 (default 4), capped at half the smaller track dimension; applies with outline off, dual baseline joins stay square. Portal badges preview fills with representative bound colors, not live widget rendering.";
    btn["limits_note"] = "max saved input lengths in UTF-8 bytes (excluding NUL): button labels/colors/btn_state/widget_data_binding = 191, border_width/corner_radius = 63. Widget caption/text fields are shorter (see each field's \"max\" in widgets[].config_fields, typically 63). A named pad binding can shorten references in smaller fields, but each definition is still limited to 191 bytes (see the pad scheme's authoring.definitions for composition limits). These input limits do not describe resolved-output capacity; resolver and destination buffers can impose smaller limits.";
    JsonArray states = btn.createNestedArray("btn_state");
    states.add("enabled"); states.add("disabled"); states.add("hidden");
    btn["btn_state_note"] = "accepts a binding for conditional visibility. enabled and disabled buttons both block underlying input; disabled buttons do not run actions. hidden buttons do not block. Empty means enabled; unresolved/invalid state bindings default to enabled on Main and hidden on Overlay.";
    btn["conditional_icon_note"] = "For conditional icons, place one button on Main and another at the same col/row and span on Overlay. Use complementary btn_state bindings, e.g. Main [expr:[pad:change]>0?\"enabled\":\"hidden\"|hidden] and Overlay [expr:[pad:change]<0?\"enabled\":\"hidden\"|hidden], where change is a numeric pad binding. Both are hidden at zero or when unavailable. The visible Overlay covers Main content and blocks its input, so configure labels and actions accordingly. Prepare artwork for both buttons through the portal before writing.";
    btn["dialog_note"] = "Use a confirm action to pause a sequence for on-device approval, including programmatic presses. Cancel, timeout, replacement, or display/binding failure stops its remaining actions. Dialog messages resolve bindings once; later actions resolve their own values.";

    JsonObject style = result.createNestedObject("label_style");
#if HAS_TTF_FONTS
    style["uploaded_fonts_available"] = font_store_available();
#else
    style["uploaded_fonts_available"] = false;
#endif
    style["format"] = "font:my-font;font_size:96;font_metrics:bounds;align:right;y:-3;mode:scroll;color:#FF0000";
    style["color_note"] = "color: accepts either a #RRGGBB hex value or a binding token (e.g. [expr:...] or [net:...]) that resolves live, like fg_color and the other color fields; a per-label color overrides fg_color. Style DSL max length 127 chars.";
    style["font"] = "Uploaded font ID without .ttf; lowercase ASCII letters/digits/underscore/hyphen, 1-31 bytes. Missing or unloadable fonts use the automatic bitmap default, ignoring requested size.";
    style["font"] = "Omitted: inherit device default font. Uploaded font ID selects TTF. @builtin explicitly selects Montserrat. Family and size inherit independently.";
    style["font_size"] = "Absolute pixels 1-65535, unaffected by device base scaling. Omitted: original role size multiplied by configured base / board medium. Bitmap chooses nearest 12,14,18,24,32,36 (ties upward, endpoints clamp); TTF rounds to integer pixels without a bitmap ceiling. Load, allocation, numeric, or cache-limit failure uses bitmap fallback.";
    style["font_upscale"] = "1.0-2.0 bitmap transform only, including bitmap fallback; ignored for successfully loaded TTF. Use font_size for TTF enlargement.";
    style["font_metrics"] = "TTF only: bounds expands vertical metrics from whole-font bounds; numeric factor 1-65535 (e.g. 1.5 or 2) scales ascent/descent. Omitted or 1: original metrics. Glyph size and horizontal spacing unchanged. Different settings use separate cache instances; corrections beyond 32767px line height fall back to bitmap.";
    JsonArray al = style.createNestedArray("align");
    al.add("left"); al.add("right"); al.add("center");
    JsonArray md = style.createNestedArray("mode");
    md.add("clip"); md.add("scroll"); md.add("dot"); md.add("wrap");

    // Action types: the same catalog that drives the portal's action-type
    // picker (see action_catalog.cpp / GET /api/info?catalog=1), with field
    // docs included. One source for both surfaces — no separate hand-written
    // list to keep in sync when an action type is added or changed.
    JsonArray acts = result.createNestedArray("action_types");
    action_catalog_emit(acts);
    result["actions_note"] = "Pad actions require action_format_version: 1. button.actions (tap) / button.lp_actions (long-press) are arrays of {op, args}; dynamic arguments use {\"$template\":\"...\"}. Only the listed operations are supported in pads.";
    result["position_note"] = "set_button/set_buttons/remove_button positions are 0-based indices in the selected layer's array, NOT grid cells (placement is col/row). Omitted layer means Main; positions at or past the end append. The combined Main and Overlay count cannot exceed grid.max_buttons.";
    result["screen_ref_note"] = "pad tools accept the 'screen' arg as either the canonical id 'pad_N' or a pad's friendly name (case-insensitive). Names may be unset or non-unique; an ambiguous name is refused with the matching ids so you can pick one. Creating a new pad requires the 'pad_N' id. list_pads shows each pad's name.";

    JsonObject bindings = result.createNestedObject("bindings");
    bindings["_about"] = "A [scheme:params] token resolves to live data at runtime; usable in labels, colors, state, and widget fields. Optional '|fallback' is supported at the outer bracket level. Tokens nest inside [expr:..]. Each scheme lists params, key_docs (key patterns: # = digits, * = an id), examples, and an optional status when it cannot resolve yet.";
    JsonArray binding_schemes = bindings.createNestedArray("schemes");
    binding_schema_emit(&binding_schemes, true);

#if HAS_PSRAM
    JsonArray sources = result.createNestedArray("list_sources");
    list_source_emit_metadata(sources);
#endif

    JsonObject fmt = result.createNestedObject("formats");
    fmt["color"] = "#RRGGBB";
    fmt["size"] = "integer pixels or binding template";
    result["icon_note"] = "Catalog icons use {source_id, catalog_id, kind}; local PNG icons use {source_id, kind: color}. source_id must refer to artwork retained by the device. MCP cannot resolve or upload artwork; use the portal to prepare new icons before writing a pad.";

    // Visual inspection: the device cannot hand the model an image directly, but
    // a Playwright-driven browser can. /api/screenshot is the live framebuffer as
    // JPEG on ESP32-P4 or BMP elsewhere. It must be rendered in a browser and
    // captured as an <img>, never fetched inline. This is the one reliable way to
    // verify on-panel rendering.
    JsonObject vis = result.createNestedObject("visual_inspection");
    vis["endpoint"] = "GET /api/screenshot";
    vis["format"] = "JPEG by default on ESP32-P4, 24-bit BMP elsewhere; image-only — do NOT fetch it as text/data, render it in a browser instead";
    vis["format_options"] = "use ?format=bmp|jpg on ESP32-P4; optional JPEG quality is ?quality=1..100 (default 85)";
    vis["why"] = "the only reliable way to verify how a pad/button/widget actually renders on the panel (colors, resolved bindings, overflow, layout) without the physical device";
    JsonArray steps = vis.createNestedArray("playwright_steps");
    steps.add("To verify a specific pad, first set_screen('pad_N') so it is on-screen (requires control tools enabled).");
    steps.add("page.goto('http://<device-ip>/api/screenshot')");
    steps.add("page.waitForTimeout(1000)  // let the image load");
    steps.add("screenshot_page with selector 'img'  // captures just the framebuffer, no browser chrome");
    vis["device_ip"] = "use get_device_status.wifi.ip for <device-ip>";
    vis["auth_note"] = "if portal Basic Auth is enabled, embed credentials in the URL (http://user:pass@host/api/screenshot); the MCP bearer token does not apply to /api/screenshot";
#if HAS_TOUCH
    vis["remote_tap"] = "This is a touch display. Inspect a fresh screenshot in a browser, then call tap_screen with native pixel x/y coordinates. A successful tap_screen result means queued, not delivered; the active UI can change before LVGL consumes it.";
#else
    vis["remote_tap"] = "This display has no touch input. Screenshot inspection is available, but remote screen taps are unavailable.";
#endif

    // Device-settings surface (get_config/set_config + get/set_component_config),
    // defined in mcp_tools_config.cpp so the component list stays a single source
    // of truth. Lets an assistant discover the non-pad config it can read/write.
    extern void mcp_config_capabilities(JsonObject& out);
    JsonObject device_config = result.createNestedObject("device_config");
    mcp_config_capabilities(device_config);
#if HAS_CAMERA
    extern void mcp_camera_capabilities(JsonObject& out);
    mcp_camera_capabilities(result);
#endif
    return true;
}

// ============================================================================
// Validation — the full pad validator now lives in pad_validate.{h,cpp} so the
// web portal save path and these MCP tools validate through identical logic
// (single source of truth). Call pad_validate(JsonObjectConst) — it runs before
// every write, before handing it to pad_config_save_raw.
// ============================================================================

// ============================================================================
// Deferred save (ptr+len in ctx; main loop saves+refreshes+frees) — D6
// ============================================================================
struct PadWriteCtx { uint8_t page; uint8_t* buf; size_t len; uint32_t queued_ms; };

static void exec_pad_save(const void* ctx, bool* ok, char* msg, size_t msg_len) {
    const PadWriteCtx* c = (const PadWriteCtx*)ctx;
    *ok = false;
    if (!c->buf) { strlcpy(msg, "no buffer", msg_len); return; }
    const uint32_t started_ms = millis();
    LOGI("MCPPad", "Pad %u write started (queue=%lu ms)", c->page,
         (unsigned long)(started_ms - c->queued_ms));
    const char* save_error = nullptr;
    bool saved = pad_config_save_raw(c->page, c->buf, c->len, &save_error);
    heap_caps_free(c->buf);
    if (!saved) {
        LOGW("MCPPad", "Pad %u write failed after %lu ms", c->page,
             (unsigned long)(millis() - started_ms));
        strlcpy(msg, save_error ? save_error : "save failed", msg_len);
        return;
    }
    const uint32_t saved_ms = millis();
#if HAS_MQTT
    // Subscribe to any MQTT topics newly referenced by this pad's bindings so
    // they start resolving immediately — matching the portal save path. Without
    // this, an [mqtt:...] binding added via MCP showed '---' until the pad was
    // re-saved in the portal (issue #37).
    mqtt_sub_store_subscribe_all();
#endif
    const uint32_t completed_ms = millis();
    LOGI("MCPPad", "Pad %u write complete (save=%lu ms, subscriptions=%lu ms, total=%lu ms)",
         c->page, (unsigned long)(saved_ms - started_ms),
         (unsigned long)(completed_ms - saved_ms),
         (unsigned long)(completed_ms - c->queued_ms));
    *ok = true;
    strlcpy(msg, "saved", msg_len);
}

// Serialize `doc` into a PSRAM buffer and defer the save. Validates first.
static bool commit_pad(uint8_t page, JsonDocument& doc, JsonObject& result, String& err) {
    const PadValidationGeometry geometry = current_pad_validation_geometry();
    const char* verr = pad_validate_with_template(doc.as<JsonObjectConst>(), page, false, &geometry);
    if (verr) return pad_fail(result, err, PAD_ERR_PARAMS, verr);

    size_t need = measureJson(doc) + 1;
    uint8_t* buf = (uint8_t*)mcp_psram_alloc(need);
    if (!buf) return pad_fail(result, err, PAD_ERR_INTERNAL, "out of memory");
    size_t len = serializeJson(doc, buf, need);

    PadWriteCtx ctx; ctx.page = page; ctx.buf = buf; ctx.len = len; ctx.queued_ms = millis();
    bool ok = false; char msg[MCP_TOOL_MSG_LEN] = {0};
    McpControlResult r = mcp_control_dispatch(exec_pad_save, &ctx, sizeof(ctx),
                                              PAD_WRITE_TIMEOUT_MS, &ok, msg, sizeof(msg));
    if (r != MCP_CONTROL_OK && r != MCP_CONTROL_TIMEOUT) heap_caps_free(buf);
    if (r == MCP_CONTROL_BUSY) return pad_fail(result, err, PAD_ERR_BUSY, "busy, retry");
    // On TIMEOUT the deferred job may still run and free buf, so do not free here.
    if (r == MCP_CONTROL_TIMEOUT)
        LOGW("MCPPad", "Pad %u write timed out after %lu ms; queued write may still finish",
             page, (unsigned long)(millis() - ctx.queued_ms));
    return mcp_finish_control(r, ok, msg, result, err);
}

// Resolve a pad reference (id 'pad_N' or friendly name) to a page index. On
// failure, s_pad_err holds a clarifying reason (unknown name, or ambiguous name
// listing the candidate ids).
static char s_pad_err[160];
static int pad_index(const char* screen) {
    return pad_config_resolve_ref(screen, s_pad_err, sizeof(s_pad_err));
}

// An existing pad must be readable and compatible before any partial edit.
static bool load_or_seed(uint8_t page, BasicJsonDocument<PsramJsonAllocator>& doc, JsonObject& result, String& err) {
    if (!doc.capacity()) return pad_fail(result, err, PAD_ERR_INTERNAL, "out of memory");
    size_t len = 0;
    char* raw = pad_config_read_raw(page, &len);
    if (raw) {
        if (!json_keys_valid(reinterpret_cast<const uint8_t*>(raw), len)) {
            free(raw);
            return pad_fail(result, err, PAD_ERR_PARAMS, "saved pad contains an invalid JSON NUL; recreate it");
        }
        DeserializationError e = deserializeJson(doc, raw, len);
        free(raw);
        if (e == DeserializationError::NoMemory || doc.overflowed())
            return pad_fail(result, err, PAD_ERR_INTERNAL, "not enough memory to read saved pad");
        if (e || !doc.is<JsonObject>())
            return pad_fail(result, err, PAD_ERR_PARAMS, "saved pad cannot be parsed; recreate it");
        const char* error = pad_validate_action_version(doc.as<JsonObjectConst>(), false);
        if (error) return pad_fail(result, err, PAD_ERR_PARAMS, error);
        return true;
    }
    if (pad_config_exists(page))
        return pad_fail(result, err, PAD_ERR_INTERNAL, "saved pad could not be read");
    doc.clear();
    doc["action_format_version"] = 1;
    doc["layout"] = "grid";
    doc["cols"] = 4;
    doc["rows"] = 4;
    doc.createNestedArray("buttons");
    if (doc.overflowed()) return pad_fail(result, err, PAD_ERR_INTERNAL, "out of memory");
    return true;
}

static bool get_layer_field(const JsonObject& args, const char** field) {
    if (args.containsKey("layer") && !args["layer"].is<const char*>()) return false;
    const char* layer = args["layer"] | "main";
    if (strcmp(layer, "main") == 0) *field = "buttons";
    else if (strcmp(layer, "overlay") == 0) *field = "overlay_buttons";
    else return false;
    return true;
}

static uint16_t combined_button_count(JsonDocument& doc) {
    return (uint16_t)doc["buttons"].as<JsonArrayConst>().size() +
           (uint16_t)doc["overlay_buttons"].as<JsonArrayConst>().size();
}

static bool splice_button(JsonArray btns, int pos, JsonVariantConst button,
                          uint16_t* combined_count) {
    if (pos < 0 || !combined_count) return false;
    if (pos < (int)btns.size()) btns[pos] = button;
    else {
        if (*combined_count >= MAX_PAD_BUTTONS) return false;
        btns.add(button);
        ++*combined_count;
    }
    return true;
}

// ============================================================================
// validate_pad (read tool) — dry-run, no save
// ============================================================================
static bool tool_validate_pad(const JsonObject& args, JsonObject& result, String& err) {
    JsonObjectConst pad = args["pad"];
    if (pad.isNull()) return pad_fail(result, err, PAD_ERR_PARAMS, "missing pad object");
    const PadValidationGeometry geometry = current_pad_validation_geometry();
    const char* verr = pad_validate_with_template(pad, -1, false, &geometry);
    if (verr) { result["valid"] = false; result["error"] = verr; return true; }
    result["valid"] = true;
    result["binding_validation"] = "Syntax and supported key checks passed; live resolution, source availability, and external JSON paths were not verified.";
    return true;
}

#if HAS_MQTT || HAS_HA_LIVE || HAS_EXTERNAL_DATA
// ============================================================================
// resolve_bindings (read tool, authoring-gated) — resolve binding tokens
// against LIVE data on the LVGL task; no save. Powers debugging/preview of what
// a binding or a proposed button's fields resolve to right now. Values only
// (not a pixel render). Thin wrapper over the shared pad_resolve_request()
// (also used by the portal POST /api/pad/resolve endpoint); the actual
// resolution runs on the LVGL task via the display dispatcher.
// ============================================================================
static bool tool_resolve_bindings(const JsonObject& args, JsonObject& result, String& err) {
    const char* em = nullptr;
    switch (pad_resolve_request(args, result, &em)) {
        case PAD_RESOLVE_OK:         return true;
        case PAD_RESOLVE_BAD_PARAMS: return pad_fail(result, err, PAD_ERR_PARAMS, em ? em : "bad params");
        case PAD_RESOLVE_BUSY:       return pad_fail(result, err, PAD_ERR_BUSY, em ? em : "busy, retry");
        case PAD_RESOLVE_OOM:        return pad_fail(result, err, PAD_ERR_INTERNAL, em ? em : "out of memory");
        default:                     return pad_fail(result, err, PAD_ERR_INTERNAL, em ? em : "resolve failed");
    }
}
#endif

// get_pad_blocks — list pre-built button groups (building blocks) the client can
// drop onto a pad instead of hand-building. Generated from the live catalog.
static bool tool_get_pad_blocks(const JsonObject& args, JsonObject& result, String& err) {
    (void)args; (void)err;
    JsonArray arr = result.createNestedArray("blocks");
    const PadBlock* const* cat = pad_block_catalog();
    uint8_t n = pad_block_catalog_count();
    for (uint8_t i = 0; i < n; ++i) {
        const PadBlock* blk = cat ? cat[i] : nullptr;
        if (!blk || !blk->id) continue;
        JsonObject o = arr.createNestedObject();
        o["id"] = blk->id;
        if (blk->name) o["name"] = blk->name;
        if (blk->desc) o["desc"] = blk->desc;
        o["min_cols"] = blk->min_cols;
        o["min_rows"] = blk->min_rows;
        o["min_free_cells"] = blk->min_free_cells;
        o["button_count"] = blk->button_count;
    }
    return true;
}

// ============================================================================
// set_button — replace/insert one button by position
// ============================================================================
static bool tool_set_button(const JsonObject& args, JsonObject& result, String& err) {
    int pg = pad_index(args["screen"] | "");
    if (pg < 0) return pad_fail(result, err, PAD_ERR_PARAMS, s_pad_err);
    if (!args.containsKey("position")) return pad_fail(result, err, PAD_ERR_PARAMS, "missing position");
    int pos = args["position"] | -1;
    const char* field = nullptr;
    if (!get_layer_field(args, &field)) return pad_fail(result, err, PAD_ERR_PARAMS, "layer must be 'main' or 'overlay'");
    JsonObjectConst button = args["button"];
    if (button.isNull()) return pad_fail(result, err, PAD_ERR_PARAMS, "missing button object");

    BasicJsonDocument<PsramJsonAllocator> doc(48 * 1024);
    if (!load_or_seed((uint8_t)pg, doc, result, err)) return false;
    JsonArray btns = doc[field].as<JsonArray>();
    if (btns.isNull()) btns = doc.createNestedArray(field);
    uint16_t count = combined_button_count(doc);
    if (!splice_button(btns, pos, button, &count)) return pad_fail(result, err, PAD_ERR_PARAMS, "position out of range or combined button capacity reached");
    return commit_pad((uint8_t)pg, doc, result, err);
}

static bool tool_set_buttons(const JsonObject& args, JsonObject& result, String& err) {
    int pg = pad_index(args["screen"] | "");
    if (pg < 0) return pad_fail(result, err, PAD_ERR_PARAMS, s_pad_err);
    JsonArrayConst items = args["buttons"];
    if (items.isNull()) return pad_fail(result, err, PAD_ERR_PARAMS, "missing buttons array");
    const char* field = nullptr;
    if (!get_layer_field(args, &field)) return pad_fail(result, err, PAD_ERR_PARAMS, "layer must be 'main' or 'overlay'");

    BasicJsonDocument<PsramJsonAllocator> doc(48 * 1024);
    if (!load_or_seed((uint8_t)pg, doc, result, err)) return false;
    JsonArray btns = doc[field].as<JsonArray>();
    if (btns.isNull()) btns = doc.createNestedArray(field);
    uint16_t count = combined_button_count(doc);
    for (JsonObjectConst it : items) {
        int pos = it["position"] | -1;
        JsonObjectConst button = it["button"];
        if (button.isNull()) return pad_fail(result, err, PAD_ERR_PARAMS, "item missing button");
        if (!splice_button(btns, pos, button, &count)) return pad_fail(result, err, PAD_ERR_PARAMS, "position out of range or combined button capacity reached");
    }
    return commit_pad((uint8_t)pg, doc, result, err);
}

static bool tool_remove_button(const JsonObject& args, JsonObject& result, String& err) {
    int pg = pad_index(args["screen"] | "");
    if (pg < 0) return pad_fail(result, err, PAD_ERR_PARAMS, s_pad_err);
    int pos = args["position"] | -1;
    const char* field = nullptr;
    if (!get_layer_field(args, &field)) return pad_fail(result, err, PAD_ERR_PARAMS, "layer must be 'main' or 'overlay'");

    BasicJsonDocument<PsramJsonAllocator> doc(48 * 1024);
    if (!load_or_seed((uint8_t)pg, doc, result, err)) return false;
    JsonArray btns = doc[field].as<JsonArray>();
    if (btns.isNull() || pos < 0 || pos >= (int)btns.size())
        return pad_fail(result, err, PAD_ERR_PARAMS, "position out of range");
    btns.remove(pos);
    return commit_pad((uint8_t)pg, doc, result, err);
}

static bool tool_clear_pad(const JsonObject& args, JsonObject& result, String& err) {
    int pg = pad_index(args["screen"] | "");
    if (pg < 0) return pad_fail(result, err, PAD_ERR_PARAMS, s_pad_err);
    const char* field = nullptr;
    if (!get_layer_field(args, &field)) return pad_fail(result, err, PAD_ERR_PARAMS, "layer must be 'main' or 'overlay'");
    BasicJsonDocument<PsramJsonAllocator> doc(48 * 1024);
    if (!load_or_seed((uint8_t)pg, doc, result, err)) return false;
    JsonArray btns = doc[field].as<JsonArray>();
    if (btns.isNull()) doc.createNestedArray(field);
    else btns.clear();
    return commit_pad((uint8_t)pg, doc, result, err);
}

// set_pad — merge pad-level fields (layout/cols/rows/wake_screen/bg_color/
// template_pad/bindings/pad_actions) into the pad, preserving existing buttons. Only keys
// present in args are changed.
static bool tool_set_pad(const JsonObject& args, JsonObject& result, String& err) {
    int pg = pad_index(args["screen"] | "");
    if (pg < 0) return pad_fail(result, err, PAD_ERR_PARAMS, s_pad_err);

    BasicJsonDocument<PsramJsonAllocator> doc(48 * 1024);
    if (!load_or_seed((uint8_t)pg, doc, result, err)) return false;

    if (args.containsKey("layout"))       doc["layout"] = args["layout"];
    // Friendly label. The argument is 'pad_name' (not 'name') because some MCP
    // clients reserve/strip an argument literally called 'name' — it collides
    // with the tools/call 'name' field. Stored as the pad's 'name' key.
    if (args.containsKey("pad_name"))     doc["name"] = args["pad_name"];
    if (args.containsKey("cols"))         doc["cols"] = (int)(args["cols"] | 0);
    if (args.containsKey("rows"))         doc["rows"] = (int)(args["rows"] | 0);
    if (args.containsKey("wake_screen"))  doc["wake_screen"] = args["wake_screen"];
    if (args.containsKey("bg_color"))     doc["bg_color"] = args["bg_color"];
    if (args.containsKey("bg_image_path")) doc["bg_image_path"] = args["bg_image_path"];
    if (args.containsKey("template_pad")) doc["template_pad"] = (int)(args["template_pad"] | -1);
    if (args.containsKey("bindings"))     doc["bindings"] = args["bindings"];  // object copy
    if (args.containsKey("pad_actions"))  doc["pad_actions"] = args["pad_actions"];

    return commit_pad((uint8_t)pg, doc, result, err);
}

static bool tool_replace_pad(const JsonObject& args, JsonObject& result, String& err) {
    int pg = pad_index(args["screen"] | "");
    if (pg < 0) return pad_fail(result, err, PAD_ERR_PARAMS, s_pad_err);
    JsonObjectConst pad = args["pad"];
    if (pad.isNull()) return pad_fail(result, err, PAD_ERR_PARAMS, "missing pad object");

    BasicJsonDocument<PsramJsonAllocator> doc(48 * 1024);
    if (!doc.set(pad) || doc.overflowed())
        return pad_fail(result, err, PAD_ERR_INTERNAL, "out of memory");
    for (const char* layer : {"buttons", "overlay_buttons"}) {
        for (JsonObject button : doc[layer].as<JsonArray>()) {
            if (!button.containsKey("bg_image_password_set")) continue;
            if (!button["bg_image_password_set"].is<bool>() ||
                button["bg_image_password_set"].as<bool>())
                return pad_fail(result, err, PAD_ERR_PARAMS,
                    "replace_pad cannot retain image passwords; supply bg_image_password explicitly or remove bg_image_password_set to clear");
            button.remove("bg_image_password_set");
        }
    }
    return commit_pad((uint8_t)pg, doc, result, err);
}

// ============================================================================
// Registration
// ============================================================================
static const McpTool s_tool_get_capabilities = {
    "get_capabilities",
    "Get the pad authoring manifest: widget types + config fields, button schema, label-style DSL, binding schemes (incl. [pad:name] + template_pad), grid limits, action targets, color/size formats. Pass widget (e.g. 'sparkline') for that widget in widgets, or binding_scheme (e.g. 'ext') for that scheme in bindings.schemes; omit both for the full manifest. Read-only.",
    "{\"type\":\"object\",\"properties\":{\"widget\":{\"type\":\"string\",\"minLength\":1},\"binding_scheme\":{\"type\":\"string\",\"minLength\":1}}}",
    tool_get_capabilities, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_capabilities);

static const McpTool s_tool_validate_pad = {
    "validate_pad",
    "Dry-run validate a pad JSON (grid bounds, span overflow, widget types, colors, binding syntax and known keys where supported) without saving. Does not verify live resolution, source availability or external JSON paths; use resolve_bindings when available. Args: pad (object). Read-only.",
    "{\"type\":\"object\",\"properties\":{\"pad\":{\"type\":\"object\"}},\"required\":[\"pad\"]}",
    tool_validate_pad, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_validate_pad);

#if HAS_MQTT || HAS_HA_LIVE || HAS_EXTERNAL_DATA
static const McpTool s_tool_resolve_bindings = {
    "resolve_bindings",
    "Resolve [scheme:params] binding tokens against the device's LIVE data and return the resolved text — to debug/preview what a binding or a proposed button renders to, WITHOUT saving. Args: bindings (array of template strings) and/or button (a proposed button object; its bindable fields label_*/*_color/btn_state/widget_data_binding[_2..4] are resolved), plus optional screen (pad_N or friendly name) to supply that pad's [pad:name] context. Best practice: after adding or editing any binding, call this to confirm it resolves to the intended value — writes only check binding SYNTAX, so a valid binding can still resolve to '---' or the wrong value. Returns resolved VALUES only — it does not render pixels (use GET /api/screenshot for a visual). Read-only; nothing is persisted. Requires pad authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"bindings\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}},\"button\":{\"type\":\"object\"}}}",
    tool_resolve_bindings, true, false, false, true
};
REGISTER_MCP_TOOL(s_tool_resolve_bindings);
#endif

static const McpTool s_tool_get_pad_blocks = {
    "get_pad_blocks",
    "List pre-built button groups (building blocks) that can be dropped onto a pad: id, name, description, size requirements, button count. Read-only.",
    "{\"type\":\"object\",\"properties\":{}}",
    tool_get_pad_blocks, true, false, false, false
};
REGISTER_MCP_TOOL(s_tool_get_pad_blocks);

static const McpTool s_tool_set_button = {
    "set_button",
    "Create/replace one button in the selected layer. position is a 0-based layer-local array index (not a grid cell; placement is col/row). A position at/past the end appends. Args: screen, optional layer ('main' or 'overlay', default 'main'), position, button. The combined button capacity applies. For conditional icons, use same-position Main and Overlay buttons with complementary btn_state bindings; see get_capabilities button.conditional_icon_note. Icon artwork must first be prepared in the portal. Requires authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"layer\":{\"type\":\"string\",\"enum\":[\"main\",\"overlay\"]},\"position\":{\"type\":\"integer\"},\"button\":{\"type\":\"object\"}},\"required\":[\"screen\",\"position\",\"button\"]}",
    tool_set_button, false, true, false, true
};
REGISTER_MCP_TOOL(s_tool_set_button);

static const McpTool s_tool_set_buttons = {
    "set_buttons",
    "Create/replace many buttons in one save. Each item.position is a 0-based index in the selected layer; positions past the end append. Args: screen, optional layer ('main' or 'overlay', default 'main'), buttons (array of {position, button}). The combined button capacity applies. Requires authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"layer\":{\"type\":\"string\",\"enum\":[\"main\",\"overlay\"]},\"buttons\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":{\"position\":{\"type\":\"integer\"},\"button\":{\"type\":\"object\"}},\"required\":[\"position\",\"button\"]}}},\"required\":[\"screen\",\"buttons\"]}",
    tool_set_buttons, false, true, false, true
};
REGISTER_MCP_TOOL(s_tool_set_buttons);

static const McpTool s_tool_remove_button = {
    "remove_button",
    "Remove a button at a layer-local position. Args: screen, optional layer ('main' or 'overlay', default 'main'), position. Requires authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"layer\":{\"type\":\"string\",\"enum\":[\"main\",\"overlay\"]},\"position\":{\"type\":\"integer\"}},\"required\":[\"screen\",\"position\"]}",
    tool_remove_button, false, true, false, true
};
REGISTER_MCP_TOOL(s_tool_remove_button);

static const McpTool s_tool_clear_pad = {
    "clear_pad",
    "Remove all buttons from one layer. Args: screen, optional layer ('main' or 'overlay', default 'main'). Other-layer buttons and shared pad settings remain unchanged. Requires authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"layer\":{\"type\":\"string\",\"enum\":[\"main\",\"overlay\"]}},\"required\":[\"screen\"]}",
    tool_clear_pad, false, true, false, true
};
REGISTER_MCP_TOOL(s_tool_clear_pad);

static const McpTool s_tool_set_pad = {
    "set_pad",
    "Set pad-level fields (preserves buttons): pad_name (friendly label; arg is 'pad_name' not 'name'), layout, cols, rows, wake_screen, bg_color, bg_image_path (static local image background; requires image library; '' clears), template_pad (inherit buttons into empty cells), bindings (object of [pad:name] templates), and pad_actions (ordered full-screen tap actions; [] clears). Only provided keys change. 'screen' may be a 'pad_N' id or friendly name. After setting 'bindings', verify each resolves with resolve_bindings (a valid-syntax binding can still resolve to '---' or the wrong value). Requires authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"pad_name\":{\"type\":\"string\"},\"layout\":{\"type\":\"string\"},\"cols\":{\"type\":\"integer\"},\"rows\":{\"type\":\"integer\"},\"wake_screen\":{\"type\":\"string\"},\"bg_color\":{\"type\":\"string\"},\"bg_image_path\":{\"type\":\"string\"},\"template_pad\":{\"type\":\"integer\"},\"bindings\":{\"type\":\"object\"},\"pad_actions\":{\"type\":\"array\",\"maxItems\":3,\"items\":{\"type\":\"object\"}}},\"required\":[\"screen\"]}",
    tool_set_pad, false, true, false, true
};
REGISTER_MCP_TOOL(s_tool_set_pad);

static const McpTool s_tool_replace_pad = {
    "replace_pad",
    "Replace the entire pad in one validated save: geometry, Main buttons, Overlay buttons, bindings and pad_actions together. Use instead of set_pad/set_buttons when regenerating or shrinking a populated pad. Args: screen (pad_N or friendly name), pad (complete pad JSON; use name inside pad). Grid layouts require cols and rows. No fields merge from the old pad: omitted optional fields use normal defaults/inheritance; omitted layers, bindings and actions are locally empty. Actions require action_format_version: 1. get_pad redacts image passwords; bg_image_password_set=true is rejected, false is discarded. Supply bg_image_password explicitly to set it; omission clears it. Validation failure leaves the pad unchanged. Uses the existing storage path without a new power-loss or rollback guarantee; a timeout may still save later. Concurrent edits are last-write-wins. Prepare icon artwork in the portal first. Requires authoring.",
    "{\"type\":\"object\",\"properties\":{\"screen\":{\"type\":\"string\"},\"pad\":{\"type\":\"object\"}},\"required\":[\"screen\",\"pad\"]}",
    tool_replace_pad, false, true, false, true
};
REGISTER_MCP_TOOL(s_tool_replace_pad);

#endif // HAS_MCP && HAS_DISPLAY
