#include "widget.h"

#if HAS_DISPLAY

#include "../binding_template.h"
#include "../log_manager.h"
#include "../fill_style_runtime.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define TAG "Gauge"
#define GAUGE_START_LABEL_CONNECTOR_LEN 8
static constexpr size_t GAUGE_MARKER_VISIBILITY_LEN = 40;

// ============================================================================
// Gauge Widget
// ============================================================================
// Renders a semi-circular (or configurable arc) gauge inside the button tile.
// The arc fill angle, color, and needle position are driven by an MQTT/binding
// value (via the existing widget binding system).
//
// The assigned widget region contains arcs, ticks, needle and binding captions.
// Button labels and icons belong to the shared content group outside this region.
//
// LVGL lv_line note: all point coordinates must be non-negative because LVGL
// computes the widget bounding box from max(x), max(y) of the points — negative
// values produce a zero-size bbox and the line becomes invisible.  We compute
// absolute tile-space endpoints, then translate to a non-negative local frame
// and position the lv_obj at the bbox top-left.

// ---- Config struct (packed into WidgetConfig.data[]) ----

struct GaugeConfig {
    char     min_value[CONFIG_BINDABLE_SHORT_LEN];  // Scale minimum (bindable, default "0")
    char     max_value[CONFIG_BINDABLE_SHORT_LEN];  // Scale maximum (bindable, default "100")
    uint16_t arc_degrees;            // Arc span (10–360, default 180)
    uint16_t start_angle;            // Rotation offset in degrees (default 180)
    char     start_label[CONFIG_BINDABLE_SHORT_LEN];       // Outer ring start label (plain text or binding)
    char     start_label_2[CONFIG_BINDABLE_SHORT_LEN];     // Slot 2 start label (plain text or binding)
    char     start_label_3[CONFIG_BINDABLE_SHORT_LEN];     // Slot 3 start label (plain text or binding)
    char     start_label_4[CONFIG_BINDABLE_SHORT_LEN];     // 4th ring start label (plain text or binding)
    char     arc_color[CONFIG_COLOR_MAX_LEN];               // Arc indicator color (bindable, default DEFAULT_WIDGET_SERIES_COLOR)
    char     arc_color_2[CONFIG_COLOR_MAX_LEN];             // Ring 2 indicator color (bindable, default DEFAULT_WIDGET_SERIES_COLOR_2)
    char     arc_color_3[CONFIG_COLOR_MAX_LEN];             // Ring 3 indicator color (bindable, default DEFAULT_WIDGET_SERIES_COLOR_3)
    char     arc_color_4[CONFIG_COLOR_MAX_LEN];             // Ring 4 indicator color (bindable, default DEFAULT_WIDGET_SERIES_COLOR_4)
    char     track_color[CONFIG_BINDABLE_SHORT_LEN];        // Inactive arc background (default DEFAULT_WIDGET_TRACK_COLOR)
    char     needle_color[CONFIG_BINDABLE_SHORT_LEN];       // Needle color (default DEFAULT_WIDGET_INDICATOR_COLOR)
    char     tick_color[CONFIG_BINDABLE_SHORT_LEN];          // Tick mark color (default DEFAULT_WIDGET_TICK_COLOR)
    uint8_t  arc_width_pct;          // Arc thickness as % of radius (5–50, default 15)
    uint8_t  tick_count;             // Major tick count (0 = none, default 5)
    uint8_t  needle_width;           // Needle line width in pixels (1–10, default 2)
    uint8_t  needle_cutoff_pct;      // Inner needle cutoff as % of length (0–99, default 0)
    uint8_t  tick_width;             // Tick line width in pixels (1–5, default 1)
    bool     show_needle;            // Draw a needle line (default true)
    bool     zero_centered;          // Arc fills from zero point instead of min (default false)
    bool     dual_binding_pair_1;    // Slots 1/2 share one ring (pos/neg)
    bool     dual_binding_pair_2;    // Slots 3/4 share one ring (pos/neg)
    // Marker: bindable position tick + zone spanning all rings (disabled when marker_value is empty)
    char     marker_value[CONFIG_BINDABLE_SHORT_LEN];  // Position on scale (bindable, default "" = disabled)
    char     marker_visible[GAUGE_MARKER_VISIBILITY_LEN]; // Longer expressions use a named pad binding
    char     marker_tick_color[CONFIG_BINDABLE_SHORT_LEN]; // Tick color (bindable, default DEFAULT_WIDGET_INDICATOR_COLOR)
    char     marker_zone_color[CONFIG_BINDABLE_SHORT_LEN]; // Zone color (bindable, default DEFAULT_WIDGET_ZONE_COLOR)
    uint8_t  marker_zone_deg;        // Zone total angle in degrees (0 = no zone, max 90; halved for ± rendering)
    uint8_t  marker_tick_width;      // Tick line width px (0 = no tick, default 2)
    uint16_t anim_ms;                // Transition duration in ms (0 = instant, default 300)
};

static_assert(sizeof(GaugeConfig) <= WIDGET_CONFIG_MAX_BYTES,
              "GaugeConfig exceeds WIDGET_CONFIG_MAX_BYTES");

// ---- Runtime state (packed into WidgetState.data[]) ----

struct GaugeState {
    lv_obj_t* arc_bg;              // Outer ring arc (track + indicator)
    lv_obj_t* arc_ring2;           // Second visible ring arc (or nullptr)
    lv_obj_t* arc_ring3;           // Third visible ring arc (or nullptr)
    lv_obj_t* arc_ring4;           // 4th ring arc (or nullptr)
    lv_obj_t* arc_dual_1_neg;      // Outer ring negative indicator arc (dual pair 1)
    lv_obj_t* arc_dual_2_neg;      // Secondary ring negative indicator arc (dual pair 2)
    lv_obj_t* start_label_1;       // Outer ring start label (or nullptr)
    lv_obj_t* start_label_2;       // Second visible ring start label (or nullptr)
    lv_obj_t* start_label_3;       // Third visible ring start label (or nullptr)
    lv_obj_t* start_label_4;       // 4th ring start label (or nullptr)
    lv_obj_t* needle;              // Needle line object (or nullptr)
    lv_point_precise_t* n_pts;     // Heap-allocated needle points (2 elements)
    lv_obj_t** tick_lines;         // Heap-allocated tick line pointers (or nullptr)
    float     last_value;          // Last numeric value for outer ring
    float     last_value_2;        // Last numeric value for second visible ring
    float     last_value_3;        // Last numeric value for third visible ring
    float     last_value_4;        // Last numeric value for 4th ring
    float     last_value_neg_1;    // Last numeric value for outer negative ring (dual pair 1)
    float     last_value_neg_2;    // Last numeric value for secondary negative ring (dual pair 2)
    float     cached_min;           // Last resolved min (for detecting binding changes in tick)
    float     cached_max;           // Last resolved max (for detecting binding changes in tick)
    int16_t   cx, cy;              // Arc geometric center in tile coords
    int16_t   layout_width, layout_height;
    int16_t   outer_radius;        // Outer ring radius in pixels
    int16_t   arc_width_px;        // Arc thickness in pixels
    int16_t   ring_gap_px;         // Gap between ring slots in pixels
    int16_t   needle_len;          // Needle length in pixels
    int16_t   needle_inner;        // Inner cutoff offset in pixels
    uint8_t   tick_line_count;     // Number of cached tick line pointers
    uint8_t   start_label_slot_1;  // Visual ring slot index for start_label_1
    uint8_t   start_label_slot_2;  // Visual ring slot index for start_label_2
    uint8_t   start_label_slot_3;  // Visual ring slot index for start_label_3
    uint8_t   start_label_slot_4;  // Visual ring slot index for start_label_4
    bool      dual_pair_1_active;  // Pair 1 rendered as one ring (slots 1/2)
    bool      dual_pair_2_active;  // Pair 2 rendered as one ring (slots 3/4)
    // Color cache (skip LVGL setters when unchanged)
    uint32_t  cached_track;        // track_color
    uint32_t  cached_needle;       // needle_color
    uint32_t  cached_tick;         // tick_color
    uint32_t  cached_arc1;         // arc_color (indicator)
    uint32_t  cached_arc2;         // arc_color_2 (indicator)
    uint32_t  cached_arc3;         // arc_color_3 (indicator)
    uint32_t  cached_arc4;         // arc_color_4 (indicator)
    uint32_t  cached_arc_neg1;     // arc_color_2 in dual pair 1 (negative)
    uint32_t  cached_arc_neg2;     // arc_color_4 in dual pair 2 (negative)
    // Marker state
    lv_obj_t* marker_ticks[4];     // Marker tick lines per ring (nullptr if unused)
    lv_obj_t* marker_zones[4];     // Marker zone arcs per ring (nullptr if unused)
    float     cached_marker_val;   // Last resolved marker position
    uint32_t  cached_marker_tick_color; // Marker tick color cache
    uint32_t  cached_marker_zone_color; // Marker zone color cache
    uint8_t   marker_ring_count;   // Number of rings with marker objects
    uint32_t  last_update_ms;      // Timestamp of last update (rapid-change detection)
    bool      has_received_data;   // True after first value received (snap on first)
    int32_t   needle_cdeg;         // Current needle angle in centidegrees (for animation from-value)
};

static_assert(sizeof(GaugeState) <= WIDGET_STATE_MAX_BYTES,
              "GaugeState exceeds WIDGET_STATE_MAX_BYTES");

// ---- Helper: compute arc bounding box (unit circle) ----
// Returns the min/max x and y extents of the arc on a unit circle.

static void gauge_arc_bbox(uint16_t start_deg, uint16_t arc_deg,
                           float* out_x_min, float* out_x_max,
                           float* out_y_min, float* out_y_max) {
    float xmn = 0.0f, xmx = 0.0f, ymn = 0.0f, ymx = 0.0f;
    auto include_angle = [&](uint16_t degrees) {
        float a = (float)degrees * (float)M_PI / 180.0f;
        float x = cosf(a), y = sinf(a);
        if (x < xmn) xmn = x;
        if (x > xmx) xmx = x;
        if (y < ymn) ymn = y;
        if (y > ymx) ymx = y;
    };
    include_angle(start_deg);
    include_angle(start_deg + arc_deg);
    // Arc extrema occur at endpoints or crossed quadrant boundaries.
    for (uint16_t degrees = (start_deg / 90 + 1) * 90;
         degrees < start_deg + arc_deg; degrees += 90)
        include_angle(degrees);
    *out_x_min = xmn;  *out_x_max = xmx;
    *out_y_min = ymn;  *out_y_max = ymx;
}

struct GaugeGeometry {
    int16_t cx, cy, radius, arc_width;
};

static GaugeGeometry gauge_geometry(const GaugeConfig* cfg, int16_t width, int16_t height) {
    const int16_t available_width = width > 24 ? width - 4 : 20;
    const int16_t available_height = height > 24 ? height - 4 : 20;
    float x_min, x_max, y_min, y_max;
    gauge_arc_bbox(cfg->start_angle, cfg->arc_degrees, &x_min, &x_max, &y_min, &y_max);
    float x_span = x_max - x_min, y_span = y_max - y_min;
    if (x_span < 0.01f) x_span = 1.0f;
    if (y_span < 0.01f) y_span = 1.0f;
    int16_t radius = (int16_t)(available_width / x_span);
    const int16_t from_height = (int16_t)(available_height / y_span);
    if (from_height < radius) radius = from_height;
    if (radius < 15) radius = 15;
    int16_t arc_width = radius * cfg->arc_width_pct / 100;
    if (arc_width < 3) arc_width = 3;
    return {int16_t(width / 2 - (int16_t)((x_min + x_max) * radius / 2)),
            int16_t((height - (int16_t)(y_span * radius)) / 2 - (int16_t)(y_min * radius)),
            radius, arc_width};
}

// ---- Helper: create an lv_line between two absolute tile-space points ----
// Translates to non-negative local coordinates and positions accordingly.

static void gauge_position_line(lv_obj_t* line, lv_point_precise_t* pts,
                                int16_t x1, int16_t y1, int16_t x2, int16_t y2) {
    int16_t min_x = (x1 < x2) ? x1 : x2;
    int16_t min_y = (y1 < y2) ? y1 : y2;
    pts[0].x = x1 - min_x;  pts[0].y = y1 - min_y;
    pts[1].x = x2 - min_x;  pts[1].y = y2 - min_y;
    lv_line_set_points_mutable(line, pts, 2);
    lv_obj_set_pos(line, min_x, min_y);
}

static lv_obj_t* gauge_create_line(lv_obj_t* parent,
                                   int16_t x1, int16_t y1,
                                   int16_t x2, int16_t y2,
                                   lv_color_t color, int16_t width) {
    lv_point_precise_t* pts =
        (lv_point_precise_t*)lv_malloc(sizeof(lv_point_precise_t) * 2);
    if (!pts) {
        LOGW(TAG, "Failed to allocate line points");
        return nullptr;
    }
    lv_obj_t* line = lv_line_create(parent);
    gauge_position_line(line, pts, x1, y1, x2, y2);
    lv_obj_set_style_line_color(line, color, 0);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_clear_flag(line, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));

    // Free the points array when the line object is deleted
    lv_obj_add_event_cb(line, [](lv_event_t* e) {
        lv_free(lv_event_get_user_data(e));
    }, LV_EVENT_DELETE, pts);

    return line;
}

// ---- Helper: position needle line with non-negative coords ----

static void gauge_set_needle(lv_obj_t* needle, lv_point_precise_t* pts,
                             int16_t cx, int16_t cy,
                             int16_t needle_len, int16_t inner_offset,
                             float angle_rad) {
    float cos_a = cosf(angle_rad);
    float sin_a = sinf(angle_rad);
    int16_t base_x = cx + (int16_t)roundf(cos_a * inner_offset);
    int16_t base_y = cy + (int16_t)roundf(sin_a * inner_offset);
    int16_t tip_x  = cx + (int16_t)roundf(cos_a * needle_len);
    int16_t tip_y  = cy + (int16_t)roundf(sin_a * needle_len);

    int16_t min_x = (base_x < tip_x) ? base_x : tip_x;
    int16_t min_y = (base_y < tip_y) ? base_y : tip_y;

    pts[0].x = base_x - min_x;  pts[0].y = base_y - min_y;
    pts[1].x = tip_x  - min_x;  pts[1].y = tip_y  - min_y;

    lv_line_set_points(needle, pts, 2);
    lv_obj_set_pos(needle, min_x, min_y);
}

// ---- Helper: create a styled arc ring ----
static lv_obj_t* gauge_create_arc(lv_obj_t* tile, const GaugeConfig* cfg,
                                   int16_t cx, int16_t cy, int16_t radius,
                                   int16_t arc_width) {
    lv_obj_t* arc = lv_arc_create(tile);
    lv_obj_set_size(arc, radius * 2, radius * 2);
    lv_obj_set_pos(arc, cx - radius, cy - radius);
    lv_arc_set_rotation(arc, cfg->start_angle);
    lv_arc_set_bg_angles(arc, 0, cfg->arc_degrees);
    lv_arc_set_mode(arc, LV_ARC_MODE_NORMAL);
    // Track
    lv_obj_set_style_arc_color(arc, resolve_lv_color(cfg->track_color, widget_default_rgb(DEFAULT_WIDGET_TRACK_COLOR)), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, arc_width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    // Indicator
    lv_obj_set_style_arc_color(arc, lv_color_make(0x4C, 0xAF, 0x50), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc, arc_width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    // Padding / knob
    lv_obj_set_style_pad_all(arc, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, LV_PART_KNOB);
    // Non-interactive
    lv_obj_clear_flag(arc, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    return arc;
}

static void gauge_place_ticks_for_radius(lv_obj_t* tile, GaugeState* st,
                                          const GaugeConfig* cfg,
                                          int16_t cx, int16_t cy,
                                          int16_t radius, int16_t arc_width,
                                          lv_color_t tick_color, bool create, uint8_t& index) {
    if (!st->tick_lines) return;
    int16_t tick_outer = radius - 1;
    int16_t tick_inner = radius - arc_width + 1;
    if (tick_inner < 1) tick_inner = 1;

    for (uint8_t i = 1; i <= cfg->tick_count; i++) {
        float angle = (float)cfg->start_angle + (float)cfg->arc_degrees * i / (cfg->tick_count + 1);
        float a_rad = angle * (float)M_PI / 180.0f;
        float cos_a = cosf(a_rad);
        float sin_a = sinf(a_rad);

        int16_t x1 = cx + (int16_t)roundf(cos_a * tick_inner);
        int16_t y1 = cy + (int16_t)roundf(sin_a * tick_inner);
        int16_t x2 = cx + (int16_t)roundf(cos_a * tick_outer);
        int16_t y2 = cy + (int16_t)roundf(sin_a * tick_outer);

        if (create) {
            lv_obj_t* line = gauge_create_line(tile, x1, y1, x2, y2, tick_color, cfg->tick_width);
            if (line) st->tick_lines[st->tick_line_count++] = line;
        } else if (index < st->tick_line_count) {
            lv_obj_t* line = st->tick_lines[index++];
            gauge_position_line(line, lv_line_get_points_mutable(line), x1, y1, x2, y2);
        }
    }
}

static int16_t gauge_radius_for_slot(const GaugeState* st, uint8_t slot_index) {
    int16_t radius = st->outer_radius - (int16_t)slot_index * (st->arc_width_px + st->ring_gap_px);
    return slot_index && radius < 8 ? 8 : radius;
}

static float gauge_normalize_angle(float angle_deg) {
    while (angle_deg >= 180.0f) angle_deg -= 360.0f;
    while (angle_deg < -180.0f) angle_deg += 360.0f;
    return angle_deg;
}

static float gauge_tangent_readable_angle(float ux, float uy, bool* flipped_for_readability) {
    // Label baseline follows the tangent direction in screen coordinates.
    // Keep text readable by flipping 180 deg when tangent points left.
    float angle = atan2f(uy, ux) * 180.0f / (float)M_PI;
    bool flipped = false;

    if (ux < 0.0f) {
        angle += 180.0f;
        flipped = true;
    }

    angle = gauge_normalize_angle(angle);
    if (flipped_for_readability) *flipped_for_readability = flipped;
    return angle;
}

static lv_obj_t* gauge_create_start_label(lv_obj_t* tile, const lv_font_t* font, lv_color_t color) {
    lv_obj_t* label = lv_label_create(tile);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_label_set_text(label, "");
    lv_obj_clear_flag(label, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_move_foreground(label);
    return label;
}

static bool gauge_set_start_label_text(lv_obj_t* label, const char* templ) {
    if (!label || !templ) return false;

    char resolved[CONFIG_BINDABLE_SHORT_LEN];
    resolved[0] = '\0';
#if HAS_DISPLAY
    if (binding_template_has_bindings(templ)) {
        binding_template_resolve(templ, resolved, sizeof(resolved));
    } else
#endif
    {
        strlcpy(resolved, templ, sizeof(resolved));
    }

    const bool changed = strcmp(lv_label_get_text(label), resolved) != 0;
    if (changed) {
        lv_label_set_text(label, resolved);
    }

    if (resolved[0]) lv_obj_clear_flag(label, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
    return changed;
}

static void gauge_place_start_label(lv_obj_t* label, const GaugeConfig* cfg,
                                    const GaugeState* st, uint8_t slot_index) {
    if (!label || lv_obj_has_flag(label, LV_OBJ_FLAG_HIDDEN)) return;

    const int16_t radius = gauge_radius_for_slot(st, slot_index);
    const float angle_rad = (float)cfg->start_angle * (float)M_PI / 180.0f;
    float sx = st->cx + cosf(angle_rad) * radius;
    float sy = st->cy + sinf(angle_rad) * radius;

    sx -= cosf(angle_rad) * (st->arc_width_px / 2.0f);
    sy -= sinf(angle_rad) * (st->arc_width_px / 2.0f);

    const float ux = sinf(angle_rad);
    const float uy = -cosf(angle_rad);

    const float bx = sx + ux * GAUGE_START_LABEL_CONNECTOR_LEN;
    const float by = sy + uy * GAUGE_START_LABEL_CONNECTOR_LEN;

    bool flipped = false;
    const float label_angle = gauge_tangent_readable_angle(ux, uy, &flipped);

    lv_obj_update_layout(label);
    const lv_coord_t label_w = lv_obj_get_width(label);
    const lv_coord_t label_h = lv_obj_get_height(label);
    const lv_coord_t pivot_x = flipped ? label_w : 0;
    const lv_coord_t pivot_y = label_h / 2;

    // Ensure the full transformed label footprint is placed outward along the
    // connector tangent direction so glyphs don't overlap the ring.
    const float theta = label_angle * (float)M_PI / 180.0f;
    const float dx = cosf(theta);
    const float dy = sinf(theta);
    const float nx = -sinf(theta);
    const float ny = cosf(theta);

    const float x0 = flipped ? -(float)label_w : 0.0f;
    const float x1 = flipped ? 0.0f : (float)label_w;
    const float y0 = -(float)label_h / 2.0f;
    const float y1 = (float)label_h / 2.0f;

    const float du = dx * ux + dy * uy;
    const float nu = nx * ux + ny * uy;
    const float min_x_proj = (du >= 0.0f) ? (x0 * du) : (x1 * du);
    const float min_y_proj = (nu >= 0.0f) ? (y0 * nu) : (y1 * nu);
    const float min_proj = min_x_proj + min_y_proj;
    const float push_out = (min_proj < 0.0f) ? (-min_proj) : 0.0f;

    const float anchor_x = bx + ux * push_out;
    const float anchor_y = by + uy * push_out;

    lv_obj_set_style_transform_pivot_x(label, pivot_x, 0);
    lv_obj_set_style_transform_pivot_y(label, pivot_y, 0);
    lv_obj_set_style_transform_rotation(label, (int32_t)lroundf(label_angle * 10.0f), 0);
    lv_obj_set_pos(label,
                   (lv_coord_t)lroundf(anchor_x) - pivot_x,
                   (lv_coord_t)lroundf(anchor_y) - pivot_y);
}

static bool gauge_update_start_label(lv_obj_t* label, const char* templ,
                                     const GaugeConfig* cfg, const GaugeState* st,
                                     uint8_t slot_index) {
    if (!label || !templ || !templ[0]) return false;
    if (gauge_set_start_label_text(label, templ)) {
        gauge_place_start_label(label, cfg, st, slot_index);
        return true;
    }
    return false;
}

static GaugeGeometry gauge_fit_labels(lv_obj_t* tile, const GaugeConfig* cfg,
                                      GaugeState* st, int16_t width, int16_t height) {
    const GaugeGeometry original = gauge_geometry(cfg, width, height);
    lv_obj_t* labels[] = {st->start_label_1, st->start_label_2, st->start_label_3, st->start_label_4};
    const uint8_t slots[] = {st->start_label_slot_1, st->start_label_slot_2,
                             st->start_label_slot_3, st->start_label_slot_4};
    bool has_label = false;
    for (lv_obj_t* label : labels)
        if (label && !lv_obj_has_flag(label, LV_OBJ_FLAG_HIDDEN)) has_label = true;
    if (!has_label) return original;

    float x_min, x_max, y_min, y_max;
    gauge_arc_bbox(cfg->start_angle, cfg->arc_degrees, &x_min, &x_max, &y_min, &y_max);
    lv_area_t available;
    lv_obj_get_content_coords(tile, &available);
    if (width > 24) { available.x1 += 2; available.x2 -= 2; }
    if (height > 24) { available.y1 += 2; available.y2 -= 2; }
    lv_area_t content;
    lv_obj_get_content_coords(tile, &content);
    GaugeGeometry best = original;
    int32_t best_left = 0, best_right = 0, best_top = 0, best_bottom = 0;
    bool fits = false;
    int16_t low = 8, high = original.radius;
    while (low <= high) {
        const int16_t radius = low + (high - low) / 2;
        st->cx = original.cx;
        st->cy = original.cy;
        st->outer_radius = radius;
        st->arc_width_px = radius * cfg->arc_width_pct / 100;
        if (st->arc_width_px < 3) st->arc_width_px = 3;
        st->ring_gap_px = st->arc_width_px >= 8 ? st->arc_width_px / 4 : 2;

        const int16_t extent = cfg->show_needle && cfg->needle_width > 0
            ? radius + 4 + (cfg->needle_width + 1) / 2 : radius;
        int32_t left = (int32_t)floorf(st->cx + x_min * extent) + content.x1;
        int32_t right = (int32_t)ceilf(st->cx + x_max * extent) + content.x1;
        int32_t top = (int32_t)floorf(st->cy + y_min * extent) + content.y1;
        int32_t bottom = (int32_t)ceilf(st->cy + y_max * extent) + content.y1;
        for (unsigned i = 0; i < 4; ++i) {
            if (!labels[i] || lv_obj_has_flag(labels[i], LV_OBJ_FLAG_HIDDEN)) continue;
            gauge_place_start_label(labels[i], cfg, st, slots[i]);
            lv_obj_update_layout(labels[i]);
            lv_area_t coords;
            lv_obj_get_coords(labels[i], &coords);
            const lv_area_t bounds = widget_content_bounds(labels[i]);
            if (coords.x1 + bounds.x1 < left) left = coords.x1 + bounds.x1;
            if (coords.x1 + bounds.x2 > right) right = coords.x1 + bounds.x2;
            if (coords.y1 + bounds.y1 < top) top = coords.y1 + bounds.y1;
            if (coords.y1 + bounds.y2 > bottom) bottom = coords.y1 + bounds.y2;
        }
        const bool candidate_fits = right - left <= available.x2 - available.x1 &&
                                    bottom - top <= available.y2 - available.y1;
        if (candidate_fits || !fits) {
            best = {original.cx, original.cy, radius, st->arc_width_px};
            best_left = left; best_right = right; best_top = top; best_bottom = bottom;
        }
        if (candidate_fits) {
            fits = true;
            low = radius + 1;
        } else {
            high = radius - 1;
        }
    }
    if (!fits) LOGW(TAG, "Gauge captions cannot fit in %dx%d region", width, height);
    best.cx += (available.x1 + available.x2 - best_left - best_right) / 2;
    best.cy += (available.y1 + available.y2 - best_top - best_bottom) / 2;
    return best;
}

static void gauge_reflow(lv_obj_t* tile, const GaugeConfig* cfg, GaugeState* st, bool force = false);

static void gauge_sync_start_label_color(lv_obj_t* label, lv_obj_t* arc) {
    const lv_color_t color = lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR);
    if (!lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), color)) {
        lv_obj_set_style_text_color(label, color, 0);
    }
}

// ---- WidgetType callbacks ----

static void gauge_parse(const JsonObject& btn, uint8_t* data) {
    auto* cfg = reinterpret_cast<GaugeConfig*>(data);
    memset(cfg, 0, sizeof(GaugeConfig));

    widget_parse_field(btn["widget_gauge_min"],  cfg->min_value,  sizeof(cfg->min_value),  "0", false);
    widget_parse_field(btn["widget_gauge_max"],  cfg->max_value,  sizeof(cfg->max_value),  "100", false);

    int deg = btn["widget_gauge_degrees"] | 180;
    cfg->arc_degrees = (uint16_t)clamp_val(deg, 10, 360);

    int sa = btn["widget_gauge_start_angle"] | 180;
    cfg->start_angle = (uint16_t)(sa % 360);

    cfg->show_needle     = btn["widget_gauge_show_needle"] | false;
    cfg->zero_centered   = btn["widget_gauge_zero_centered"] | false;
    cfg->dual_binding_pair_1 = btn["widget_gauge_dual_binding_pair_1"] | false;
    cfg->dual_binding_pair_2 = btn["widget_gauge_dual_binding_pair_2"] | false;

    widget_parse_field(btn["widget_gauge_start_label"],   cfg->start_label,   sizeof(cfg->start_label),   "", false);
    widget_parse_field(btn["widget_gauge_start_label_2"], cfg->start_label_2, sizeof(cfg->start_label_2), "", false);
    widget_parse_field(btn["widget_gauge_start_label_3"], cfg->start_label_3, sizeof(cfg->start_label_3), "", false);
    widget_parse_field(btn["widget_gauge_start_label_4"], cfg->start_label_4, sizeof(cfg->start_label_4), "", false);

    // Per-ring arc indicator colors (bindable — may contain threshold() expressions)
    widget_parse_field(btn["widget_arc_color"],   cfg->arc_color,   sizeof(cfg->arc_color),   DEFAULT_WIDGET_SERIES_COLOR);
    widget_parse_field(btn["widget_arc_color_2"], cfg->arc_color_2, sizeof(cfg->arc_color_2), DEFAULT_WIDGET_SERIES_COLOR_2);
    widget_parse_field(btn["widget_arc_color_3"], cfg->arc_color_3, sizeof(cfg->arc_color_3), DEFAULT_WIDGET_SERIES_COLOR_3);
    widget_parse_field(btn["widget_arc_color_4"], cfg->arc_color_4, sizeof(cfg->arc_color_4), DEFAULT_WIDGET_SERIES_COLOR_4);

    widget_parse_field(btn["widget_gauge_track_color"],  cfg->track_color,  sizeof(cfg->track_color),  DEFAULT_WIDGET_TRACK_COLOR);
    widget_parse_field(btn["widget_gauge_needle_color"], cfg->needle_color, sizeof(cfg->needle_color), DEFAULT_WIDGET_INDICATOR_COLOR);
    widget_parse_field(btn["widget_gauge_tick_color"],   cfg->tick_color,   sizeof(cfg->tick_color),   DEFAULT_WIDGET_TICK_COLOR);

    uint8_t awpct = btn["widget_gauge_arc_width_pct"] | (uint8_t)15;
    cfg->arc_width_pct = clamp_val<uint8_t>(awpct, 5, 50);

    uint8_t tc = btn["widget_gauge_ticks"] | (uint8_t)0;
    cfg->tick_count = (tc > 20) ? 20 : tc;

    uint8_t nw = btn["widget_gauge_needle_width"] | (uint8_t)2;
    cfg->needle_width = (nw > 10) ? 10 : nw;  // 0 = no needle

    uint8_t ncut = btn["widget_gauge_needle_cutoff_pct"] | (uint8_t)0;
    cfg->needle_cutoff_pct = (ncut > 99) ? 99 : ncut;

    uint8_t tw = btn["widget_gauge_tick_width"] | (uint8_t)1;
    cfg->tick_width = clamp_val<uint8_t>(tw, 1, 5);

    // Marker (disabled when marker_value is empty)
    widget_parse_field(btn["widget_gauge_marker_value"], cfg->marker_value, sizeof(cfg->marker_value), "", false);
    widget_parse_field(btn["widget_gauge_marker_visible"], cfg->marker_visible, sizeof(cfg->marker_visible), "1", false);
    widget_parse_field(btn["widget_gauge_marker_tick_color"], cfg->marker_tick_color, sizeof(cfg->marker_tick_color), DEFAULT_WIDGET_INDICATOR_COLOR);
    widget_parse_field(btn["widget_gauge_marker_zone_color"], cfg->marker_zone_color, sizeof(cfg->marker_zone_color), DEFAULT_WIDGET_ZONE_COLOR);
    uint8_t mzd = btn["widget_gauge_marker_zone_deg"] | (uint8_t)0;
    cfg->marker_zone_deg = (mzd > 90) ? 90 : mzd;
    uint8_t mtw = btn["widget_gauge_marker_tick_width"] | (uint8_t)2;
    cfg->marker_tick_width = (mtw > 5) ? 5 : mtw;

    int ams = btn["widget_anim_ms"] | 300;
    cfg->anim_ms = (uint16_t)clamp_val(ams, 0, 5000);
}

static void gauge_create(lv_obj_t* tile, const WidgetConfig* wcfg,
                          const ScreenButtonConfig* btn,
                          const PadRect* rect, const UIScaleInfo* scale,
                          WidgetState* state) {
    (void)btn;
    auto* cfg = reinterpret_cast<const GaugeConfig*>(wcfg->data);
    FillStyleRuntime* fill_style = fill_style_find(tile);
    if (!fill_style && lv_obj_get_parent(tile)) fill_style = fill_style_find(lv_obj_get_parent(tile));
    auto* st = reinterpret_cast<GaugeState*>(state->data);
    memset(st, 0, sizeof(GaugeState));
    st->last_value = NAN;
    st->last_value_2 = NAN;
    st->last_value_3 = NAN;
    st->last_value_4 = NAN;
    st->last_value_neg_1 = NAN;
    st->last_value_neg_2 = NAN;
    st->cached_min = NAN;
    st->cached_max = NAN;
    st->tick_line_count = 0;
    st->cached_track  = COLOR_CACHE_INIT;
    st->cached_needle = COLOR_CACHE_INIT;
    st->cached_tick   = COLOR_CACHE_INIT;
    st->cached_arc1   = COLOR_CACHE_INIT;
    st->cached_arc2   = COLOR_CACHE_INIT;
    st->cached_arc3   = COLOR_CACHE_INIT;
    st->cached_arc4   = COLOR_CACHE_INIT;
    st->cached_arc_neg1 = COLOR_CACHE_INIT;
    st->cached_arc_neg2 = COLOR_CACHE_INIT;
    st->cached_marker_val = NAN;
    st->cached_marker_tick_color = COLOR_CACHE_INIT;
    st->cached_marker_zone_color = COLOR_CACHE_INIT;
    st->marker_ring_count = 0;
    st->has_received_data = false;
    st->needle_cdeg = (int32_t)roundf((float)cfg->start_angle * 100.0f);
    memset(st->marker_ticks, 0, sizeof(st->marker_ticks));
    memset(st->marker_zones, 0, sizeof(st->marker_zones));

    // Slot occupancy: slot1..4 map to data_binding[0..3].
    const bool has_slot2 = wcfg->data_binding[1][0];
    const bool has_slot3 = wcfg->data_binding[2][0];
    const bool has_slot4 = wcfg->data_binding[3][0];

    // Pair collapse (dual binding):
    // pair 1 = slot1(+),slot2(-); pair 2 = slot3(+),slot4(-).
    st->dual_pair_1_active = cfg->dual_binding_pair_1 && has_slot2;
    st->dual_pair_2_active = cfg->dual_binding_pair_2 && has_slot4;

    uint8_t active_ring_count = 1;
    if (!st->dual_pair_1_active && has_slot2) active_ring_count++;
    if (has_slot3) active_ring_count++;
    if (has_slot4 && !st->dual_pair_2_active) active_ring_count++;

    const lv_font_t* annotation_font = pad_typography_font(scale->font_small);
    lv_obj_update_layout(tile);
    int16_t content_h = (int16_t)lv_obj_get_content_height(tile);
    int16_t content_w = (int16_t)lv_obj_get_content_width(tile);
    st->layout_width = content_w;
    st->layout_height = content_h;
    const GaugeGeometry geometry = gauge_geometry(cfg, content_w, content_h);
    const int16_t radius = geometry.radius, arc_width = geometry.arc_width;
    const int16_t cx = geometry.cx, cy = geometry.cy;

    st->cx = cx;
    st->cy = cy;
    st->outer_radius = radius;
    st->arc_width_px = arc_width;
    // Needle extends from center outward past the arc outer edge
    st->needle_len = radius + 4;
    if (st->needle_len < 10) st->needle_len = 10;
    st->needle_inner = (int16_t)(st->needle_len * cfg->needle_cutoff_pct / 100);

    LOGT(TAG, "Layout: rect=%dx%d region=%dx%d radius=%d arc_w=%d cx=%d cy=%d rings=%d",
            rect->w, rect->h, content_w, content_h, radius, arc_width, cx, cy, active_ring_count);

    // ---- Gap between concentric rings ----
    int16_t ring_gap = (arc_width >= 8) ? (arc_width / 4) : 2;
    st->ring_gap_px = ring_gap;

    // ---- Create rings from slot model ----
    uint8_t ring_slot = 0;
    int16_t r_cur = radius;

    // Ring 1 (slot 1, outer)
    st->arc_bg = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
    if (st->dual_pair_1_active) {
        st->arc_dual_1_neg = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
        // Dual overlay arc should only draw indicator, never an extra track layer.
        lv_obj_set_style_arc_opa(st->arc_dual_1_neg, LV_OPA_TRANSP, LV_PART_MAIN);
    }
    if (cfg->start_label[0]) {
        st->start_label_1 = gauge_create_start_label(tile, annotation_font,
                                                     resolve_lv_color(cfg->arc_color, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR)));
        st->start_label_slot_1 = ring_slot;
        gauge_update_start_label(st->start_label_1, cfg->start_label, cfg, st, ring_slot);
    }
    ring_slot++;
    r_cur -= (arc_width + ring_gap);
    if (r_cur < 8) r_cur = 8;

    // Ring 2 is either slot 2 (normal) or slot 3 (when pair 1 is dual)
    if (!st->dual_pair_1_active && has_slot2) {
        st->arc_ring2 = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
        if (cfg->start_label_2[0]) {
            st->start_label_2 = gauge_create_start_label(tile, annotation_font,
                                                         resolve_lv_color(cfg->arc_color_2, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_2)));
            st->start_label_slot_2 = ring_slot;
            gauge_update_start_label(st->start_label_2, cfg->start_label_2, cfg, st, ring_slot);
        }
        ring_slot++;
        r_cur -= (arc_width + ring_gap);
        if (r_cur < 8) r_cur = 8;
    }

    if (has_slot3) {
        if (!st->dual_pair_1_active) {
            // slot3 is ring3 when pair1 is not dual
            st->arc_ring3 = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
            if (st->dual_pair_2_active) {
                st->arc_dual_2_neg = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
                // Dual overlay arc should only draw indicator, never an extra track layer.
                lv_obj_set_style_arc_opa(st->arc_dual_2_neg, LV_OPA_TRANSP, LV_PART_MAIN);
            }
            if (cfg->start_label_3[0]) {
                st->start_label_3 = gauge_create_start_label(tile, annotation_font,
                                                             resolve_lv_color(cfg->arc_color_3, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_3)));
                st->start_label_slot_3 = ring_slot;
                gauge_update_start_label(st->start_label_3, cfg->start_label_3, cfg, st, ring_slot);
            }
            ring_slot++;
            r_cur -= (arc_width + ring_gap);
            if (r_cur < 8) r_cur = 8;
        } else {
            // slot3 becomes ring2 when pair1 is dual
            st->arc_ring2 = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
            if (st->dual_pair_2_active) {
                st->arc_dual_2_neg = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
                // Dual overlay arc should only draw indicator, never an extra track layer.
                lv_obj_set_style_arc_opa(st->arc_dual_2_neg, LV_OPA_TRANSP, LV_PART_MAIN);
            }
            if (cfg->start_label_3[0]) {
                st->start_label_2 = gauge_create_start_label(tile, annotation_font,
                                                             resolve_lv_color(cfg->arc_color_3, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_3)));
                st->start_label_slot_2 = ring_slot;
                gauge_update_start_label(st->start_label_2, cfg->start_label_3, cfg, st, ring_slot);
            }
            ring_slot++;
            r_cur -= (arc_width + ring_gap);
            if (r_cur < 8) r_cur = 8;
        }
    }

    // slot4 is only a standalone ring when pair2 is not dual
    if (has_slot4 && !st->dual_pair_2_active) {
        if (st->dual_pair_1_active) {
            st->arc_ring3 = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
            if (cfg->start_label_4[0]) {
                st->start_label_3 = gauge_create_start_label(tile, annotation_font,
                                                             resolve_lv_color(cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4)));
                st->start_label_slot_3 = ring_slot;
                gauge_update_start_label(st->start_label_3, cfg->start_label_4, cfg, st, ring_slot);
            }
        } else {
            st->arc_ring4 = gauge_create_arc(tile, cfg, cx, cy, r_cur, arc_width);
            if (cfg->start_label_4[0]) {
                st->start_label_4 = gauge_create_start_label(tile, annotation_font,
                                                             resolve_lv_color(cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4)));
                st->start_label_slot_4 = ring_slot;
                gauge_update_start_label(st->start_label_4, cfg->start_label_4, cfg, st, ring_slot);
            }
        }
    }

    fill_style_attach_arc_outline(st->arc_dual_1_neg ? st->arc_dual_1_neg : st->arc_bg, fill_style);
    if (!(st->dual_pair_1_active && st->dual_pair_2_active)) fill_style_attach_arc_outline(st->arc_ring2, fill_style);
    if (!(!st->dual_pair_1_active && st->dual_pair_2_active)) fill_style_attach_arc_outline(st->arc_ring3, fill_style);
    fill_style_attach_arc_outline(st->arc_ring4, fill_style);
    fill_style_attach_arc_outline(st->arc_dual_2_neg, fill_style);

    // ---- Tick marks (repeat across all active rings) ----
    if (cfg->tick_count > 0) {
        lv_color_t tick_color = resolve_lv_color(cfg->tick_color, widget_default_rgb(DEFAULT_WIDGET_TICK_COLOR));
        uint16_t total_tick_lines = (uint16_t)cfg->tick_count * active_ring_count;
        st->tick_lines = (lv_obj_t**)lv_malloc(sizeof(lv_obj_t*) * total_tick_lines);
        if (!st->tick_lines) {
            LOGW(TAG, "Failed to alloc tick_lines (%u)", total_tick_lines);
        }

        uint8_t tick_index = 0;
        for (uint8_t i = 0; i < active_ring_count; i++) {
            int16_t rr = radius - (int16_t)i * (arc_width + ring_gap);
            if (rr < 8) rr = 8;
            gauge_place_ticks_for_radius(tile, st, cfg, cx, cy, rr, arc_width, tick_color, true, tick_index);
        }
    }

    // ---- Marker (bindable position tick + zone spanning all rings) ----
    if (cfg->marker_value[0]) {
        st->marker_ring_count = active_ring_count;
        bool want_zone = cfg->marker_zone_deg > 0;
        bool want_tick = cfg->marker_tick_width > 0;

        // Create zone arcs (semi-transparent overlays drawn on top of ring arcs).
        if (want_zone) {
            lv_color_t zone_clr = resolve_lv_color(cfg->marker_zone_color, widget_default_rgb(DEFAULT_WIDGET_ZONE_COLOR));
            for (uint8_t i = 0; i < active_ring_count; i++) {
                int16_t rr = gauge_radius_for_slot(st, i);
                if (rr < 8) rr = 8;
                lv_obj_t* zarc = lv_arc_create(tile);
                lv_obj_set_size(zarc, rr * 2, rr * 2);
                lv_obj_set_pos(zarc, cx - rr, cy - rr);
                lv_arc_set_rotation(zarc, cfg->start_angle);
                lv_arc_set_bg_angles(zarc, 0, cfg->arc_degrees);
                lv_arc_set_mode(zarc, LV_ARC_MODE_NORMAL);
                // Transparent track — only indicator visible
                lv_obj_set_style_arc_opa(zarc, LV_OPA_TRANSP, LV_PART_MAIN);
                lv_obj_set_style_arc_width(zarc, arc_width, LV_PART_MAIN);
                // Zone indicator overlay
                lv_obj_set_style_arc_color(zarc, zone_clr, LV_PART_INDICATOR);
                lv_obj_set_style_arc_opa(zarc, LV_OPA_70, LV_PART_INDICATOR);
                lv_obj_set_style_arc_width(zarc, arc_width, LV_PART_INDICATOR);
                lv_obj_set_style_arc_rounded(zarc, false, LV_PART_INDICATOR);
                lv_obj_set_style_pad_all(zarc, 0, LV_PART_MAIN);
                lv_obj_set_style_pad_all(zarc, 0, LV_PART_KNOB);
                lv_obj_set_style_bg_opa(zarc, LV_OPA_TRANSP, LV_PART_KNOB);
                lv_obj_set_style_bg_opa(zarc, LV_OPA_TRANSP, LV_PART_MAIN);
                lv_obj_clear_flag(zarc, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
                st->marker_zones[i] = zarc;
            }
        }

        // Create marker tick lines (initially at start angle; repositioned in tick)
        if (want_tick) {
            lv_color_t mtick_clr = resolve_lv_color(cfg->marker_tick_color, widget_default_rgb(DEFAULT_WIDGET_INDICATOR_COLOR));
            float init_angle = (float)cfg->start_angle;
            float a_rad = init_angle * (float)M_PI / 180.0f;
            float cos_a = cosf(a_rad);
            float sin_a = sinf(a_rad);
            for (uint8_t i = 0; i < active_ring_count; i++) {
                int16_t rr = gauge_radius_for_slot(st, i);
                if (rr < 8) rr = 8;
                int16_t tick_outer = rr - 1;
                int16_t tick_inner = rr - st->arc_width_px + 1;
                if (tick_inner < 1) tick_inner = 1;
                int16_t x1 = cx + (int16_t)roundf(cos_a * tick_inner);
                int16_t y1 = cy + (int16_t)roundf(sin_a * tick_inner);
                int16_t x2 = cx + (int16_t)roundf(cos_a * tick_outer);
                int16_t y2 = cy + (int16_t)roundf(sin_a * tick_outer);
                lv_obj_t* tl = gauge_create_line(tile, x1, y1, x2, y2,
                                  mtick_clr, cfg->marker_tick_width);
                st->marker_ticks[i] = tl;
            }
        }
    }

    // ---- Needle ----
    if (cfg->show_needle && cfg->needle_width > 0) {
        st->n_pts = (lv_point_precise_t*)lv_malloc(sizeof(lv_point_precise_t) * 2);
        if (st->n_pts) {
            st->needle = lv_line_create(tile);
            lv_obj_set_style_line_color(st->needle, resolve_lv_color(cfg->needle_color, widget_default_rgb(DEFAULT_WIDGET_INDICATOR_COLOR)), 0);
            lv_obj_set_style_line_width(st->needle, cfg->needle_width, 0);
            lv_obj_clear_flag(st->needle, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));

            // Initial position at start angle (min value)
            float init_rad = (float)cfg->start_angle * (float)M_PI / 180.0f;
            gauge_set_needle(st->needle, st->n_pts, cx, cy, st->needle_len, st->needle_inner, init_rad);
        }
    }

    gauge_reflow(tile, cfg, st, true);
}

// ---- Arc animation callback (normal mode: fill from 0) ----
static void gauge_arc_anim_cb(void* var, int32_t value) {
    lv_obj_t* arc = (lv_obj_t*)var;
    lv_arc_set_angles(arc, 0, value);
}

// ---- Arc animation callback (zero-centered mode) ----
// The zero_angle is stored as the arc's user_data (cast to intptr_t).
static void gauge_arc_anim_zc_cb(void* var, int32_t value) {
    lv_obj_t* arc = (lv_obj_t*)var;
    int32_t zero_angle = (int32_t)(intptr_t)lv_obj_get_user_data(arc);
    int32_t a_start = (value < zero_angle) ? value : zero_angle;
    int32_t a_end   = (value > zero_angle) ? value : zero_angle;
    lv_arc_set_angles(arc, a_start, a_end);
}

// ---- Needle animation callback ----
// var = GaugeState*, value = absolute angle in centidegrees
static void gauge_needle_anim_cb(void* var, int32_t value) {
    auto* st = reinterpret_cast<GaugeState*>(var);
    if (!st->needle || !st->n_pts) return;
    st->needle_cdeg = value;
    float a_rad = (float)value / 100.0f * (float)M_PI / 180.0f;
    gauge_set_needle(st->needle, st->n_pts, st->cx, st->cy, st->needle_len, st->needle_inner, a_rad);
}

// ---- Helper: update a single arc ring (with optional animation) ----
static void gauge_update_ring(lv_obj_t* arc, const GaugeConfig* cfg,
                               float min_val, float max_val,
                               float value, float* last_value,
                               const char* color_field, uint32_t color_default,
                               uint32_t* color_cache, lv_obj_t* start_label,
                               bool force_zero_centered, bool animate) {
    if (!arc) return;

    // Skip redundant updates
    if (!isnan(*last_value) && fabsf(value - *last_value) < 0.001f) return;
    *last_value = value;

    // Compute fill ratio
    float range = max_val - min_val;
    if (range <= 0.0f) range = 1.0f;
    float ratio = (value - min_val) / range;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    if (cfg->zero_centered || force_zero_centered) {
        // Arc fills from the zero point; negative values grow left, positive grow right
        float zero_ratio = (0.0f - min_val) / range;
        if (zero_ratio < 0.0f) zero_ratio = 0.0f;
        if (zero_ratio > 1.0f) zero_ratio = 1.0f;
        float zero_angle = zero_ratio * (float)cfg->arc_degrees;
        float val_angle  = ratio * (float)cfg->arc_degrees;
        int32_t zero_angle_int = (int32_t)roundf(zero_angle);
        int32_t val_angle_int  = (int32_t)roundf(val_angle);

        if (animate && !DISPLAY_DISABLE_ANIMATIONS) {
            // Determine current fill angle from arc state.
            // In zc mode one edge is always pinned to zero_angle;
            // the fill point is whichever edge is NOT at zero_angle.
            int32_t arc_start = (int32_t)lv_arc_get_angle_start(arc);
            int32_t arc_end   = (int32_t)lv_arc_get_angle_end(arc);
            int32_t cur_angle = (arc_end == zero_angle_int) ? arc_start : arc_end;
            // Store zero_angle in arc user_data for the callback
            lv_obj_set_user_data(arc, (void*)(intptr_t)zero_angle_int);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, arc);
            lv_anim_set_values(&a, cur_angle, val_angle_int);
            lv_anim_set_duration(&a, cfg->anim_ms);
            lv_anim_set_exec_cb(&a, gauge_arc_anim_zc_cb);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        } else {
            int32_t a_start = (val_angle_int < zero_angle_int) ? val_angle_int : zero_angle_int;
            int32_t a_end   = (val_angle_int > zero_angle_int) ? val_angle_int : zero_angle_int;
            lv_arc_set_angles(arc, a_start, a_end);
        }
    } else {
        // Normal: fill from start edge
        float fill_angle = ratio * (float)cfg->arc_degrees;
        int32_t fill_angle_int = (int32_t)roundf(fill_angle);

        if (animate && !DISPLAY_DISABLE_ANIMATIONS) {
            int32_t cur_angle = (int32_t)lv_arc_get_angle_end(arc);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, arc);
            lv_anim_set_values(&a, cur_angle, fill_angle_int);
            lv_anim_set_duration(&a, cfg->anim_ms);
            lv_anim_set_exec_cb(&a, gauge_arc_anim_cb);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        } else {
            lv_arc_set_angles(arc, 0, fill_angle_int);
        }
    }

    // Apply indicator color (uses shared cache with tick)
    lv_color_t clr;
    if (resolve_color_changed(color_field, color_default, color_cache, &clr)) {
        lv_obj_set_style_arc_color(arc, clr, LV_PART_INDICATOR);
        if (start_label) lv_obj_set_style_text_color(start_label, clr, 0);
    }
}

static void gauge_update(lv_obj_t* tile, const WidgetConfig* wcfg,
                          WidgetState* state, const char* raw_value) {
    auto* cfg = reinterpret_cast<const GaugeConfig*>(wcfg->data);
    auto* st = reinterpret_cast<GaugeState*>(state->data);

    if (!st->arc_bg) return;

    // Determine if we should animate.
    // Skip on first data arrival and when values arrive faster than the
    // animation duration (rapid restarts cause the ease-out curve to reset
    // before visible progress, making arcs/needle appear stuck).
    uint32_t now = lv_tick_get();
    bool rapid_update = st->has_received_data &&
                        (now - st->last_update_ms) < (uint32_t)cfg->anim_ms;
    st->last_update_ms = now;
    bool animate = st->has_received_data && cfg->anim_ms > 0 && !rapid_update;
    st->has_received_data = true;

    // Resolve bindable min/max once per update
    float min_val = resolve_number(cfg->min_value, 0.0f);
    float max_val = resolve_number(cfg->max_value, 100.0f);
    st->cached_min = min_val;
    st->cached_max = max_val;

    // raw_value may be "v1\tv2\tv3\tv4" with empty intermediate slots preserved.
    char raw_copy[BINDING_TEMPLATE_MAX_LEN * MAX_WIDGET_BINDINGS + MAX_WIDGET_BINDINGS + 1];
    strlcpy(raw_copy, raw_value ? raw_value : "", sizeof(raw_copy));
    char* vals[MAX_WIDGET_BINDINGS] = { raw_copy, nullptr, nullptr, nullptr };
    char* cursor = raw_copy;
    for (int i = 1; i < MAX_WIDGET_BINDINGS; i++) {
        char* tab = strchr(cursor, '\t');
        if (!tab) break;
        *tab = '\0';
        vals[i] = tab + 1;
        cursor = vals[i];
    }
    for (int i = 1; i < MAX_WIDGET_BINDINGS; i++) {
        if (!vals[i]) vals[i] = const_cast<char*>("");
    }

    auto parse_slot = [&](int idx, bool* ok) {
        char* end = nullptr;
        float v = strtof(vals[idx], &end);
        bool parsed = (end != vals[idx]);
        if (ok) *ok = parsed;
        return parsed ? v : 0.0f;
    };

    bool ok0 = false, ok1 = false, ok2 = false, ok3 = false;
    float v0 = parse_slot(0, &ok0);
    float v1 = parse_slot(1, &ok1);
    float v2 = parse_slot(2, &ok2);
    float v3 = parse_slot(3, &ok3);

    // Ring 1 always maps to slot 1 (positive direction).
    if (ok0) {
        gauge_update_ring(st->arc_bg, cfg, min_val, max_val, v0, &st->last_value, cfg->arc_color, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR),
                          &st->cached_arc1, st->start_label_1,
                          st->dual_pair_1_active, animate);
    }

    // Dual pair 1: slot 2 is the negative direction on the same ring.
    if (st->dual_pair_1_active && st->arc_dual_1_neg) {
        float neg_mag = ok1 ? v1 : 0.0f;
        if (neg_mag < 0.0f) neg_mag = 0.0f;
        gauge_update_ring(st->arc_dual_1_neg, cfg, min_val, max_val, -neg_mag, &st->last_value_neg_1,
                          cfg->arc_color_2, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_2), &st->cached_arc_neg1, nullptr, true, animate);
    } else if (st->arc_ring2) {
        // Non-dual: slot 2 is its own ring.
        if (ok1) {
            gauge_update_ring(st->arc_ring2, cfg, min_val, max_val, v1, &st->last_value_2, cfg->arc_color_2, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_2),
                              &st->cached_arc2, st->start_label_2, false, animate);
        }
    }

    // Slot 3 can be ring2 or ring3 depending on pair1 mode.
    if (st->dual_pair_1_active) {
        if (st->arc_ring2) {
            if (ok2) {
                gauge_update_ring(st->arc_ring2, cfg, min_val, max_val, v2, &st->last_value_2, cfg->arc_color_3, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_3),
                                  &st->cached_arc3, st->start_label_2,
                                  st->dual_pair_2_active, animate);
            }
        }
    } else {
        if (st->arc_ring3) {
            if (ok2) {
                gauge_update_ring(st->arc_ring3, cfg, min_val, max_val, v2, &st->last_value_3, cfg->arc_color_3, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_3),
                                  &st->cached_arc3, st->start_label_3,
                                  st->dual_pair_2_active, animate);
            }
        }
    }

    // Dual pair 2: slot 4 is negative direction for slot 3 ring.
    if (st->dual_pair_2_active && st->arc_dual_2_neg) {
        float neg_mag = ok3 ? v3 : 0.0f;
        if (neg_mag < 0.0f) neg_mag = 0.0f;
        gauge_update_ring(st->arc_dual_2_neg, cfg, min_val, max_val, -neg_mag, &st->last_value_neg_2,
                          cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4), &st->cached_arc_neg2, nullptr, true, animate);
    } else if (st->dual_pair_1_active) {
        if (st->arc_ring3) {
            if (ok3) {
                gauge_update_ring(st->arc_ring3, cfg, min_val, max_val, v3, &st->last_value_3, cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4),
                                  &st->cached_arc4, st->start_label_3, false, animate);
            }
        }
    } else {
        if (st->arc_ring4) {
            if (ok3) {
                gauge_update_ring(st->arc_ring4, cfg, min_val, max_val, v3, &st->last_value_4, cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4),
                                  &st->cached_arc4, st->start_label_4, false, animate);
            }
        }
    }

    // Needle uses signed difference in dual pair 1 mode, otherwise slot 1 value.
    float needle_value = v0;
    if (st->dual_pair_1_active) {
        float pos = v0;
        float neg = v1;
        if (pos < 0.0f) pos = 0.0f;
        if (neg < 0.0f) neg = 0.0f;
        needle_value = pos - neg;
    }

    if (ok0 && st->needle && st->n_pts && cfg->show_needle && cfg->needle_width > 0) {
        float range = max_val - min_val;
        if (range <= 0.0f) range = 1.0f;
        float ratio = (needle_value - min_val) / range;
        if (ratio < 0.0f) ratio = 0.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        int32_t target_cdeg = (int32_t)roundf(((float)cfg->start_angle + ratio * (float)cfg->arc_degrees) * 100.0f);

        if (animate) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, st);
            lv_anim_set_values(&a, st->needle_cdeg, target_cdeg);
            lv_anim_set_duration(&a, cfg->anim_ms);
            lv_anim_set_exec_cb(&a, gauge_needle_anim_cb);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        } else {
            gauge_needle_anim_cb(st, target_cdeg);
        }
    }

}

// ---- Tick: re-resolve binding-driven colors (skip if unchanged) ----

static void gauge_reflow(lv_obj_t* tile, const GaugeConfig* cfg, GaugeState* st, bool force) {
    lv_obj_update_layout(tile);
    const int16_t width = lv_obj_get_content_width(tile);
    const int16_t height = lv_obj_get_content_height(tile);
    if (!force && width == st->layout_width && height == st->layout_height) return;
    st->layout_width = width;
    st->layout_height = height;
    const GaugeGeometry geometry = gauge_fit_labels(tile, cfg, st, width, height);
    const int16_t radius = geometry.radius, arc_width = geometry.arc_width;
    const int16_t cx = geometry.cx, cy = geometry.cy;
    st->cx = cx;
    st->cy = cy;
    st->outer_radius = radius;
    st->arc_width_px = arc_width;
    st->ring_gap_px = arc_width >= 8 ? arc_width / 4 : 2;
    st->needle_len = radius + 4;
    if (st->needle_len < 10) st->needle_len = 10;
    st->needle_inner = st->needle_len * cfg->needle_cutoff_pct / 100;
    lv_obj_t* rings[] = {st->arc_bg, st->arc_ring2, st->arc_ring3, st->arc_ring4};
    uint8_t count = 0;
    for (lv_obj_t* ring : rings) if (ring) ++count;
    auto place_arc = [&](lv_obj_t* arc, uint8_t slot) {
        if (!arc) return;
        int16_t r = gauge_radius_for_slot(st, slot);
        if (slot && r < 8) r = 8;
        lv_obj_set_size(arc, r * 2, r * 2);
        lv_obj_set_pos(arc, cx - r, cy - r);
        lv_obj_set_style_arc_width(arc, arc_width, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, arc_width, LV_PART_INDICATOR);
    };
    uint8_t slot = 0;
    for (lv_obj_t* ring : rings) {
        if (ring) place_arc(ring, slot++);
    }
    for (uint8_t i = 0; i < count; ++i) {
        place_arc(st->marker_zones[i], i);
    }
    place_arc(st->arc_dual_1_neg, 0);
    place_arc(st->arc_dual_2_neg, st->dual_pair_1_active || !st->arc_ring2 ? 1 : 2);
    if (st->tick_lines) {
        uint8_t tick_index = 0;
        for (uint8_t i = 0; i < count; ++i) {
            int16_t r = gauge_radius_for_slot(st, i);
            if (r < 8) r = 8;
            gauge_place_ticks_for_radius(tile, st, cfg, cx, cy, r, arc_width,
                                         lv_color_black(), false, tick_index);
        }
    }
    if (st->needle && st->n_pts)
        gauge_set_needle(st->needle, st->n_pts, cx, cy, st->needle_len, st->needle_inner,
                         (float)st->needle_cdeg / 100.0f * (float)M_PI / 180.0f);
    gauge_place_start_label(st->start_label_1, cfg, st, st->start_label_slot_1);
    gauge_place_start_label(st->start_label_2, cfg, st, st->start_label_slot_2);
    gauge_place_start_label(st->start_label_3, cfg, st, st->start_label_slot_3);
    gauge_place_start_label(st->start_label_4, cfg, st, st->start_label_slot_4);
    st->cached_marker_val = NAN;
}

static void gauge_tick(lv_obj_t* tile, const WidgetConfig* wcfg,
                       WidgetState* state) {
    auto* cfg = reinterpret_cast<const GaugeConfig*>(wcfg->data);
    auto* st = reinterpret_cast<GaugeState*>(state->data);
    if (!st->arc_bg) return;
    gauge_reflow(tile, cfg, st);

    // Re-resolve bindable min/max; invalidate last_values so next update re-applies
    float mn = resolve_number(cfg->min_value, 0.0f);
    float mx = resolve_number(cfg->max_value, 100.0f);
    if (mn != st->cached_min || mx != st->cached_max) {
        st->cached_min = mn;
        st->cached_max = mx;
        st->last_value = NAN;
        st->last_value_2 = NAN;
        st->last_value_3 = NAN;
        st->last_value_4 = NAN;
        st->last_value_neg_1 = NAN;
        st->last_value_neg_2 = NAN;
    }

    lv_color_t clr;
    bool captions_changed = false;

    // Track color (background arc)
    if (resolve_color_changed(cfg->track_color, widget_default_rgb(DEFAULT_WIDGET_TRACK_COLOR), &st->cached_track, &clr)) {
        lv_obj_set_style_arc_color(st->arc_bg, clr, LV_PART_MAIN);
        if (st->arc_ring2) lv_obj_set_style_arc_color(st->arc_ring2, clr, LV_PART_MAIN);
        if (st->arc_ring3) lv_obj_set_style_arc_color(st->arc_ring3, clr, LV_PART_MAIN);
        if (st->arc_ring4) lv_obj_set_style_arc_color(st->arc_ring4, clr, LV_PART_MAIN);
    }

    // Needle color
    if (st->needle) {
        if (resolve_color_changed(cfg->needle_color, widget_default_rgb(DEFAULT_WIDGET_INDICATOR_COLOR), &st->cached_needle, &clr))
            lv_obj_set_style_line_color(st->needle, clr, 0);
    }

    // Tick mark color (uses cached tick line pointers — no child scan)
    if (st->tick_line_count > 0) {
        if (resolve_color_changed(cfg->tick_color, widget_default_rgb(DEFAULT_WIDGET_TICK_COLOR), &st->cached_tick, &clr)) {
            for (uint8_t i = 0; i < st->tick_line_count; i++)
                lv_obj_set_style_line_color(st->tick_lines[i], clr, 0);
        }
    }

    // Indicator colors
    if (resolve_color_changed(cfg->arc_color, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR), &st->cached_arc1, &clr))
        lv_obj_set_style_arc_color(st->arc_bg, clr, LV_PART_INDICATOR);
    if (st->start_label_1) {
        captions_changed |= gauge_update_start_label(st->start_label_1, cfg->start_label, cfg, st, st->start_label_slot_1);
        gauge_sync_start_label_color(st->start_label_1, st->arc_bg);
    }
    if (st->arc_ring2) {
        const char* arc2_color = st->dual_pair_1_active ? cfg->arc_color_3 : cfg->arc_color_2;
        uint32_t arc2_def = st->dual_pair_1_active ? widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_3) : widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_2);
        uint32_t* arc2_cache = st->dual_pair_1_active ? &st->cached_arc3 : &st->cached_arc2;
        if (resolve_color_changed(arc2_color, arc2_def, arc2_cache, &clr))
            lv_obj_set_style_arc_color(st->arc_ring2, clr, LV_PART_INDICATOR);
        if (st->start_label_2) {
            const char* sl2 = st->dual_pair_1_active ? cfg->start_label_3 : cfg->start_label_2;
            captions_changed |= gauge_update_start_label(st->start_label_2, sl2, cfg, st, st->start_label_slot_2);
            gauge_sync_start_label_color(st->start_label_2, st->arc_ring2);
        }
    }
    if (st->arc_ring3) {
        const char* arc3_color = st->dual_pair_1_active ? cfg->arc_color_4 : cfg->arc_color_3;
        uint32_t arc3_def = st->dual_pair_1_active ? widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4) : widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_3);
        uint32_t* arc3_cache = st->dual_pair_1_active ? &st->cached_arc4 : &st->cached_arc3;
        if (resolve_color_changed(arc3_color, arc3_def, arc3_cache, &clr))
            lv_obj_set_style_arc_color(st->arc_ring3, clr, LV_PART_INDICATOR);
        if (st->start_label_3) {
            const char* sl3 = st->dual_pair_1_active ? cfg->start_label_4 : cfg->start_label_3;
            captions_changed |= gauge_update_start_label(st->start_label_3, sl3, cfg, st, st->start_label_slot_3);
            gauge_sync_start_label_color(st->start_label_3, st->arc_ring3);
        }
    }
    if (st->arc_ring4) {
        if (resolve_color_changed(cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4), &st->cached_arc4, &clr))
            lv_obj_set_style_arc_color(st->arc_ring4, clr, LV_PART_INDICATOR);
        if (st->start_label_4) {
            captions_changed |= gauge_update_start_label(st->start_label_4, cfg->start_label_4, cfg, st, st->start_label_slot_4);
            gauge_sync_start_label_color(st->start_label_4, st->arc_ring4);
        }
    }
    if (st->arc_dual_1_neg) {
        if (resolve_color_changed(cfg->arc_color_2, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_2), &st->cached_arc_neg1, &clr))
            lv_obj_set_style_arc_color(st->arc_dual_1_neg, clr, LV_PART_INDICATOR);
    }
    if (st->arc_dual_2_neg) {
        if (resolve_color_changed(cfg->arc_color_4, widget_default_rgb(DEFAULT_WIDGET_SERIES_COLOR_4), &st->cached_arc_neg2, &clr))
            lv_obj_set_style_arc_color(st->arc_dual_2_neg, clr, LV_PART_INDICATOR);
    }
    if (captions_changed) gauge_reflow(tile, cfg, st, true);

    // ---- Marker position + color update ----
    if (cfg->marker_value[0] && st->marker_ring_count > 0) {
        float marker_val = resolve_number(cfg->marker_value, NAN);
        const float visibility = resolve_number(cfg->marker_visible, NAN);
        const bool marker_visible = isfinite(marker_val) && isfinite(visibility) && visibility != 0.0f;
        float range = mx - mn;
        if (range <= 0.0f) range = 1.0f;

        bool val_changed = isnan(st->cached_marker_val) || fabsf(marker_val - st->cached_marker_val) > 0.001f;

        // Reposition marker tick lines on value change
        if (val_changed && !isnan(marker_val)) {
            st->cached_marker_val = marker_val;
            float ratio = (marker_val - mn) / range;
            if (ratio < 0.0f) ratio = 0.0f;
            if (ratio > 1.0f) ratio = 1.0f;
            float marker_angle = (float)cfg->start_angle + ratio * (float)cfg->arc_degrees;
            float a_rad = marker_angle * (float)M_PI / 180.0f;
            float cos_a = cosf(a_rad);
            float sin_a = sinf(a_rad);

            // Pre-compute zone bounds (shared by zone arcs and boundary ticks)
            float marker_arc_angle = ratio * (float)cfg->arc_degrees;
            int32_t half_zone = cfg->marker_zone_deg / 2;
            int32_t zone_start = (int32_t)roundf(marker_arc_angle) - half_zone;
            int32_t zone_end   = (int32_t)roundf(marker_arc_angle) + half_zone;
            if (zone_start < 0) zone_start = 0;
            if (zone_end > (int32_t)cfg->arc_degrees) zone_end = (int32_t)cfg->arc_degrees;

            for (uint8_t i = 0; i < st->marker_ring_count; i++) {
                // Reposition tick: delete old, create new
                if (st->marker_ticks[i]) {
                    lv_obj_delete(st->marker_ticks[i]);
                    st->marker_ticks[i] = nullptr;
                }
                if (cfg->marker_tick_width > 0) {
                    int16_t rr = gauge_radius_for_slot(st, i);
                    if (rr < 8) rr = 8;
                    int16_t tick_outer = rr - 1;
                    int16_t tick_inner = rr - st->arc_width_px + 1;
                    if (tick_inner < 1) tick_inner = 1;
                    int16_t x1 = st->cx + (int16_t)roundf(cos_a * tick_inner);
                    int16_t y1 = st->cy + (int16_t)roundf(sin_a * tick_inner);
                    int16_t x2 = st->cx + (int16_t)roundf(cos_a * tick_outer);
                    int16_t y2 = st->cy + (int16_t)roundf(sin_a * tick_outer);
                    lv_color_t mtclr = resolve_lv_color(cfg->marker_tick_color, widget_default_rgb(DEFAULT_WIDGET_INDICATOR_COLOR));
                    st->marker_ticks[i] = gauge_create_line(
                        tile, x1, y1, x2, y2,
                        mtclr, cfg->marker_tick_width);
                }

                // Reposition zone arc angles
                if (st->marker_zones[i] && cfg->marker_zone_deg > 0) {
                    if (zone_start >= zone_end) {
                        lv_arc_set_angles(st->marker_zones[i], 0, 0);
                    } else {
                        lv_arc_set_angles(st->marker_zones[i], zone_start, zone_end);
                    }
                }
            }
        }

        // Update marker tick color
        if (resolve_color_changed(cfg->marker_tick_color, widget_default_rgb(DEFAULT_WIDGET_INDICATOR_COLOR), &st->cached_marker_tick_color, &clr)) {
            for (uint8_t i = 0; i < st->marker_ring_count; i++) {
                if (st->marker_ticks[i])
                    lv_obj_set_style_line_color(st->marker_ticks[i], clr, 0);
            }
        }
        // Update marker zone color (arcs)
        if (resolve_color_changed(cfg->marker_zone_color, widget_default_rgb(DEFAULT_WIDGET_ZONE_COLOR), &st->cached_marker_zone_color, &clr)) {
            for (uint8_t i = 0; i < st->marker_ring_count; i++) {
                if (st->marker_zones[i])
                    lv_obj_set_style_arc_color(st->marker_zones[i], clr, LV_PART_INDICATOR);
            }
        }
        for (uint8_t i = 0; i < st->marker_ring_count; ++i) {
            for (lv_obj_t* object : {st->marker_ticks[i], st->marker_zones[i]}) {
                if (object && lv_obj_has_flag(object, LV_OBJ_FLAG_HIDDEN) == marker_visible) {
                    if (marker_visible) lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
                    else lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
                }
            }
        }
    }
}

static void gauge_destroy(WidgetState* state) {
    auto* st = reinterpret_cast<GaugeState*>(state->data);
    lv_anim_delete(st, gauge_needle_anim_cb);
    st->needle = nullptr;
    // Free heap-allocated needle points
    if (st->n_pts) {
        lv_free(st->n_pts);
        st->n_pts = nullptr;
    }
    // Free heap-allocated tick line pointer array
    if (st->tick_lines) {
        lv_free(st->tick_lines);
        st->tick_lines = nullptr;
    }
    // Marker tick/zone LVGL objects are deleted automatically by parent tile.
    // Just clear the pointers.
    memset(st->marker_ticks, 0, sizeof(st->marker_ticks));
    memset(st->marker_zones, 0, sizeof(st->marker_zones));
    // LVGL child objects (arc, ticks, needle line) are deleted automatically
    // when the tile is deleted. Tick points are freed via LV_EVENT_DELETE callbacks.
}

// ---- Registration ----

static const char* gauge_validate(JsonObjectConst btn) {
    JsonVariantConst value = btn["widget_gauge_marker_visible"];
    if (value.isNull()) return nullptr;
    if (value.is<float>() && isfinite(value.as<float>())) return nullptr;
    if (!value.is<const char*>()) return "Gauge target visibility must be a number or binding";
    const char* text = value.as<const char*>();
    if (strlen(text) >= GAUGE_MARKER_VISIBILITY_LEN)
        return "Gauge target visibility is limited to 39 bytes; use a named pad binding";
    if (binding_template_has_bindings(text)) return nullptr;
    char* end = nullptr;
    float numeric = strtof(text, &end);
    if (end == text || !isfinite(numeric)) return "Gauge target visibility must be a finite number or binding";
    while (isspace(static_cast<unsigned char>(*end))) ++end;
    return *end ? "Gauge target visibility must be a number or binding" : nullptr;
}

#if HAS_MCP
static void gauge_describe(JsonObject& out) {
    JsonArray f = out.createNestedArray("config_fields");
    widget_describe_fill_fields(f, false);
    auto add = [&](const char* n, const char* t, const char* d){ JsonObject o=f.createNestedObject(); o["name"]=n; o["type"]=t; o["desc"]=d; };
    auto addmax = [&](const char* n, const char* t, const char* d, int m){ JsonObject o=f.createNestedObject(); o["name"]=n; o["type"]=t; o["desc"]=d; o["max"]=m; };
    add("widget_gauge_min","number","scale min"); add("widget_gauge_max","number","scale max");
    add("widget_gauge_degrees","number","arc sweep degrees"); add("widget_gauge_start_angle","number","start angle (0=top)");
    add("widget_gauge_zero_centered","bool","fill from 0 baseline"); add("widget_gauge_arc_width_pct","number","arc thickness %");
    add("widget_arc_color","color","ring 1"); add("widget_arc_color_2","color","ring 2");
    add("widget_arc_color_3","color","ring 3"); add("widget_arc_color_4","color","ring 4");
    add("widget_gauge_track_color","color","unfilled track");
    addmax("widget_gauge_start_label","string","ring 1 caption",63); addmax("widget_gauge_start_label_2","string","ring 2",63);
    addmax("widget_gauge_start_label_3","string","ring 3",63); addmax("widget_gauge_start_label_4","string","ring 4",63);
    add("widget_gauge_dual_binding_pair_1","bool","rings 1&2 share center"); add("widget_gauge_dual_binding_pair_2","bool","rings 3&4 share center");
    add("widget_gauge_show_needle","bool","draw needle"); add("widget_gauge_needle_color","color","needle color");
    add("widget_gauge_needle_width","number","needle px"); add("widget_gauge_needle_cutoff_pct","number","needle inner cutoff %");
    add("widget_gauge_ticks","number","tick count"); add("widget_gauge_tick_color","color",""); add("widget_gauge_tick_width","number","");
    add("widget_gauge_marker_value","number","target on scale"); add("widget_gauge_marker_tick_color","color",""); add("widget_gauge_marker_tick_width","number","");
    addmax("widget_gauge_marker_visible","string","numeric binding: nonzero shows target, zero or unavailable hides it; default 1",GAUGE_MARKER_VISIBILITY_LEN - 1);
    add("widget_gauge_marker_zone_color","color","zone band"); add("widget_gauge_marker_zone_deg","number","zone width deg");
    add("widget_anim_ms","number","transition ms");
}
#endif
static const WidgetPreview gauge_preview = {"Gauge", "speed"};
static const WidgetType gauge_widget_type = [] {
    WidgetType type{};
    type.name = "gauge";
    type.parseConfig = gauge_parse;
    type.createUI = gauge_create;
    type.update = gauge_update;
    type.destroyUI = gauge_destroy;
    type.tick = gauge_tick;
#if HAS_MCP
    type.describeSchema = gauge_describe;
#endif
    type.validateConfig = gauge_validate;
    type.preview = &gauge_preview;
    return type;
}();
static struct GaugeRegistration {
    GaugeRegistration() { widget_register(&gauge_widget_type); }
} gauge_registration;

#endif // HAS_DISPLAY
