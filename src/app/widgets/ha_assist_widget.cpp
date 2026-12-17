#include "../ha_assist.h"

#if HAS_HA_ASSIST

#include "widget.h"
#include "../pad_layout.h"
#include "../utf8_fit.h"
#include <new>

// Visual behavior informed by Tessera Voice Assist 0.6.0 (Max Gramser, MIT),
// revision 83952baaee92dc5d828d866fb8577b7f3e93c653. No upstream code or assets.
namespace ha_assist_view {

using Phase = HaAssistPhase;
constexpr bool animated = !DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER;
constexpr unsigned phase_count = 7;
constexpr size_t label_max = 64;
constexpr uint16_t font_size_max = 512;
constexpr uint8_t icon_pct_min = 10, icon_pct_max = 100;
enum class IconPosition : uint8_t { Auto, Top, Left };
constexpr const char* icon_positions[] = {"auto", "top", "left"};

static int icon_position_index(const char* value) {
    if (!value) return -1;
    for (unsigned i = 0; i < sizeof(icon_positions) / sizeof(icon_positions[0]); ++i)
        if (!strcmp(value, icon_positions[i])) return static_cast<int>(i);
    return -1;
}

struct Appearance {
    const char* title;
    const char* symbol;
    uint32_t fill;
    uint32_t ink;
};

constexpr Appearance appearances[] = {
    {"Ask Home Assistant", nullptr, 0xcee6ff, 0x183758},
    {"Connecting...", LV_SYMBOL_REFRESH, 0xcee6ff, 0x183758},
    {"Listening...", nullptr, 0x176ddd, 0xffffff},
    {"Thinking...", "...", 0xffc861, 0x382300},
    {"Answering...", LV_SYMBOL_VOLUME_MAX, 0x176ddd, 0xffffff},
    {"Reply", LV_SYMBOL_OK, 0xcee6ff, 0x183758},
    {"Couldn't help", LV_SYMBOL_WARNING, 0xb92c3d, 0xffffff},
};

struct Disc {
    lv_obj_t* fill;
    lv_obj_t* icon;
    lv_obj_t* ripples[2];
    lv_obj_t* arc;
    lv_obj_t* dots[3];
    Phase phase = Phase::Idle;
    uint32_t since = 0;
    uint32_t frame = 0;
    int x = 0, y = 0, size = 0;
    bool initialized = false;
};

struct Config {
    HaAssistOptions options;
    uint16_t font_size = 0;
    uint8_t icon_pct = 0;
    IconPosition icon_position = IconPosition::Auto;
    char labels[phase_count][label_max + 1]{};
};
static_assert(sizeof(Config) <= WIDGET_CONFIG_MAX_BYTES);

constexpr const char* label_keys[phase_count] = {
    "widget_ha_assist_label_idle", "widget_ha_assist_label_connecting", "widget_ha_assist_label_listening",
    "widget_ha_assist_label_thinking", "widget_ha_assist_label_answering", "widget_ha_assist_label_reply",
    "widget_ha_assist_label_error",
};

struct View {
    lv_obj_t* root;
    lv_obj_t* title;
    lv_obj_t* heard;
    lv_obj_t* reply;
    lv_obj_t* warning;
    const Config* config;
    const lv_font_t* icon_font;
    Disc disc;
    int width = 0;
    int height = 0;
    uint32_t session = 0, revision = 0;
    size_t prefix = 0;
    Phase phase = Phase::Idle;
};
static_assert(sizeof(View) <= WIDGET_STATE_MAX_BYTES);

static lv_obj_t* block(lv_obj_t* parent) {
    auto* obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static lv_obj_t* label(lv_obj_t* parent) {
    auto* obj = lv_label_create(parent);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    return obj;
}

static void hide(lv_obj_t* obj, bool hidden) {
    if (hidden == lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void box(lv_obj_t* obj, int x, int y, int w, int h) {
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, LV_MAX(1, w), LV_MAX(1, h));
}

static void draw_microphone(lv_event_t* event) {
    const auto& disc = *static_cast<const Disc*>(lv_event_get_user_data(event));
    if (disc.phase != Phase::Idle && disc.phase != Phase::Listening) return;
    auto* layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(disc.fill, &bounds);
    const int x = (bounds.x1 + bounds.x2) / 2;
    const int y = (bounds.y1 + bounds.y2) / 2;
    const int unit = LV_MAX(1, disc.size / 20);
    const auto ink = lv_obj_get_style_text_color(disc.icon, LV_PART_MAIN);
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = ink;
    rect.radius = LV_RADIUS_CIRCLE;
    const lv_area_t capsule{x - 2 * unit, y - 6 * unit, x + 2 * unit, y + unit};
    const lv_area_t stem{x - unit / 2, y + 4 * unit, x + unit / 2, y + 7 * unit};
    lv_draw_rect(layer, &rect, &capsule);
    lv_draw_rect(layer, &rect, &stem);
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = {x, y - unit};
    arc.radius = 5 * unit;
    arc.width = unit;
    arc.color = ink;
    arc.start_angle = 0;
    arc.end_angle = 180;
    lv_draw_arc(layer, &arc);
}

static void create_disc(Disc& disc, lv_obj_t* parent) {
    disc.fill = block(parent);
    lv_obj_set_style_radius(disc.fill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(disc.fill, LV_OPA_COVER, 0);
    disc.icon = lv_label_create(disc.fill);
    lv_obj_center(disc.icon);
    lv_obj_add_event_cb(disc.fill, draw_microphone, LV_EVENT_DRAW_MAIN, &disc);
    if (!animated) return;
    for (auto*& ripple : disc.ripples) {
        ripple = block(parent);
        lv_obj_set_style_radius(ripple, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ripple, 2, 0);
        hide(ripple, true);
    }
    disc.arc = lv_arc_create(parent);
    lv_obj_remove_style_all(disc.arc);
    lv_obj_remove_flag(disc.arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_opa(disc.arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_arc_set_angles(disc.arc, 0, 100);
    hide(disc.arc, true);
    for (int i = 0; i < 3; ++i) {
        auto* dot = disc.dots[i] = block(disc.fill);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        hide(dot, true);
    }
}

static int spinner_offset(int size) { return LV_MAX(4, size / 12); }
static int listening_growth(int size) { return size / 3; }

static int animation_inset(int size) {
    return animated ? LV_MAX(spinner_offset(size), (listening_growth(size) + 1) / 2) : 0;
}

static void place_disc(Disc& disc, int x, int y, int size) {
    disc.x = x;
    disc.y = y;
    disc.size = size;
    box(disc.fill, x, y, size, size);
    if (!animated) return;
    const int offset = spinner_offset(size);
    box(disc.arc, x - offset, y - offset, size + 2 * offset, size + 2 * offset);
    lv_obj_set_style_arc_width(disc.arc, LV_MAX(2, size / 24), LV_PART_INDICATOR);
    for (auto* ripple : disc.ripples) lv_obj_set_style_border_width(ripple, LV_MAX(2, size / 24), 0);
    const int dot = LV_MAX(4, size / 12);
    for (int i = 0; i < 3; ++i) {
        lv_obj_set_size(disc.dots[i], dot, dot);
        lv_obj_align(disc.dots[i], LV_ALIGN_CENTER, LV_MAX(8, size / 6) * (i - 1), 0);
    }
}

static void animate(Disc& disc, uint32_t now) {
    if (!animated || now - disc.frame < 33) return;
    disc.frame = now;
    const uint32_t elapsed = now - disc.since;
    if (disc.phase == Phase::Thinking) {
        lv_arc_set_rotation(disc.arc, (elapsed % 900) * 360 / 900);
        for (unsigned i = 0; i < 3; ++i) {
            const unsigned pulse = (elapsed + 1200 - i * 200) % 1200;
            const unsigned wave = pulse < 600 ? pulse : 1200 - pulse;
            lv_obj_set_style_bg_opa(disc.dots[i], 50 + wave * 205 / 600, 0);
        }
    } else if (disc.phase == Phase::Listening || disc.phase == Phase::Answering) {
        const bool listening = disc.phase == Phase::Listening;
        for (unsigned i = 0; i < (listening ? 2u : 1u); ++i) {
            const unsigned step = listening ? (elapsed + i * 800) % 1600 : elapsed % 2400;
            const unsigned grow = listening ? step * listening_growth(disc.size) / 1600 :
                listening_growth(disc.size) / 2;
            const unsigned opacity = listening ? 210 - step * 210 / 1600 :
                55 + (step < 1200 ? step : 2400 - step) * 155 / 1200;
            box(disc.ripples[i], disc.x - static_cast<int>(grow / 2),
                disc.y - static_cast<int>(grow / 2), disc.size + grow, disc.size + grow);
            lv_obj_set_style_border_opa(disc.ripples[i], opacity, 0);
        }
    }
}

static void paint_disc(Disc& disc, Phase phase, uint32_t now) {
    if (!disc.initialized || disc.phase != phase) {
        disc.initialized = true;
        disc.phase = phase;
        disc.since = now;
        disc.frame = now - 33;
        const auto& style = appearances[static_cast<unsigned>(phase)];
        const auto color = HAS_LVGL_EPAPER ? lv_color_black() : lv_color_hex(style.fill);
        const auto ink = HAS_LVGL_EPAPER ? lv_color_white() : lv_color_hex(style.ink);
        lv_obj_set_style_bg_color(disc.fill, color, 0);
        lv_obj_set_style_text_color(disc.icon, ink, 0);
        lv_label_set_text_static(disc.icon, style.symbol ? style.symbol : "");
        if (animated) {
            const bool thinking = phase == Phase::Thinking;
            hide(disc.icon, thinking);
            hide(disc.arc, !thinking);
            lv_obj_set_style_arc_color(disc.arc, color, LV_PART_INDICATOR);
            for (auto* dot : disc.dots) {
                hide(dot, !thinking);
                lv_obj_set_style_bg_color(dot, ink, 0);
            }
            for (unsigned i = 0; i < 2; ++i) {
                hide(disc.ripples[i], phase != Phase::Listening && (i || phase != Phase::Answering));
                lv_obj_set_style_border_color(disc.ripples[i], color, 0);
            }
        }
    }
    animate(disc, now);
}

static const char* title_for(const View& view, Phase phase) {
    const unsigned index = static_cast<unsigned>(phase);
    if (view.config && view.config->labels[index][0]) return view.config->labels[index];
    return appearances[index].title;
}

static void create(View& view, lv_obj_t* parent, const Config* config = nullptr,
                   const lv_font_t* font = nullptr) {
    view.config = config;
    view.root = block(parent);
    lv_obj_set_size(view.root, lv_pct(100), lv_pct(100));
    if (font) lv_obj_set_style_text_font(view.root, font, 0);
    create_disc(view.disc, view.root);
    view.title = label(view.root);
    view.heard = label(view.root);
    view.reply = label(view.root);
    view.warning = label(view.root);
}

static size_t spoken_prefix(const HaAssistSnapshot& snapshot, uint32_t now) {
    const char* text = snapshot.response;
    if (!animated) return strlen(text);
    if (snapshot.awaiting_speech) return 0;
    if (!snapshot.playing) return strlen(text);
    uint32_t chars = (now - snapshot.playback_started_at) * 15 / 1000;
    size_t offset = 0, word_end = 0;
    while (text[offset] && chars) {
        if (text[offset] == ' ' || text[offset] == '\n') word_end = offset;
        ++offset;
        while (utf8_continuation(text[offset])) ++offset;
        --chars;
    }
    return !text[offset] || text[offset] == ' ' || text[offset] == '\n' ? offset : word_end;
}

static void text(lv_obj_t* label, const char* value, size_t length, bool truncated = false) {
    const char* old = lv_label_get_text(label);
    const char* suffix = truncated ? "..." : "";
    if (strlen(old) == length + strlen(suffix) && !memcmp(old, value, length) &&
        !strcmp(old + length, suffix)) return;
    lv_label_set_text_fmt(label, "%.*s%s", static_cast<int>(length), value, suffix);
}

static void text(lv_obj_t* label, const char* value) { text(label, value, strlen(value)); }

static int line_count(const char* value, const lv_font_t* font, int width) {
    lv_point_t size;
    lv_text_get_size(&size, value, font, 0, 0, LV_MAX(1, width), LV_TEXT_FLAG_NONE);
    return LV_MAX(1, (size.y + font->line_height - 1) / font->line_height);
}

static int disc_size(const View& view, int width, int height, int available) {
    const uint8_t pct = view.config ? view.config->icon_pct : 0;
    const int requested = pct ? LV_MIN(width, height) * pct / 100 : 48;
    const int size = LV_MAX(1, LV_MIN(requested, available));
    if (size + 2 * animation_inset(size) <= available) return size;
    if (!animated) return size;
    // The ripple grows by up to a third of the disc diameter, rounded up per side.
    return LV_MAX(1, LV_MIN(available - 2 * spinner_offset(size), (available - 1) * 3 / 4));
}

static void render(View& view, const HaAssistSnapshot& snapshot, uint32_t now) {
    const int width = lv_obj_get_width(view.root);
    const int height = lv_obj_get_height(view.root);
    if (width < 1 || height < 1) return;
    const Phase phase = snapshot.phase;
    const bool present = phase != Phase::Idle;
    const size_t prefix = present ? spoken_prefix(snapshot, now) : 0;
    const bool resized = view.width != width || view.height != height;
    if (!resized && view.session == snapshot.session && view.revision == snapshot.revision &&
        view.phase == phase && view.prefix == prefix) {
        animate(view.disc, now);
        return;
    }
    view.session = snapshot.session;
    view.revision = snapshot.revision;
    view.phase = phase;
    view.prefix = prefix;
    const IconPosition position = view.config ? view.config->icon_position : IconPosition::Auto;
    const bool stacked = position == IconPosition::Top || (position == IconPosition::Auto && width < 190);
    constexpr int pad = 8, gap = 8, stacked_gap = 3;
    const auto* font = lv_obj_get_style_text_font(view.root, LV_PART_MAIN);
    const int line = LV_MAX(1, font->line_height);
    const int available = LV_MIN(width - 2 * pad - (!stacked && (animated || position == IconPosition::Left) ? gap + line : 0),
                                 height - 2 * pad - (stacked ? stacked_gap + line : 0));
    const int disc = disc_size(view, width, height, available);
    const int inset = animation_inset(disc);
    const int x = stacked ? (width - disc) / 2 : pad + inset;
    const int y = stacked ? pad + inset : (height - disc) / 2;
    const int label_x = stacked ? pad : x + disc + inset + gap;
    const int label_w = width - label_x - pad;
    const int top = stacked ? y + disc + inset + stacked_gap : pad;
    if (resized) {
        view.width = width;
        view.height = height;
        place_disc(view.disc, x, y, disc);
        view.disc.frame = now - 33;
        const lv_font_t* icon = view.icon_font ? view.icon_font : font;
        if (view.config && view.config->icon_pct) icon = pad_nearest_bitmap_font(disc / 2);
        lv_obj_set_style_text_font(view.disc.icon, icon, 0);
        for (auto* label : {view.title, view.heard, view.reply, view.warning})
            lv_obj_set_style_text_align(label, stacked ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
    }

    // Display order is title, heard, reply, warning. Every visible label gets one
    // line by priority, then the remaining budget expands labels to their natural height.
    text(view.title, title_for(view, phase));
    if (present && snapshot.transcript[0])
        text(view.heard, snapshot.transcript, strlen(snapshot.transcript), snapshot.transcript_truncated);
    if (prefix) text(view.reply, snapshot.response, prefix, snapshot.response_truncated && !snapshot.response[prefix]);
    if (present && snapshot.message[0]) text(view.warning, snapshot.message);
    lv_obj_t* labels[] = {view.title, view.heard, view.reply, view.warning};
    const bool shown[] = {true, present && snapshot.transcript[0], prefix > 0, present && snapshot.message[0]};
    // Measure the full reply so the layout does not grow while speech reveals it.
    const char* measured[] = {lv_label_get_text(view.title), lv_label_get_text(view.heard),
                              snapshot.response, lv_label_get_text(view.warning)};
    int want[4]{}, lines[4]{};
    for (int i = 0; i < 4; ++i) if (shown[i]) want[i] = line_count(measured[i], font, label_w);
    int budget = LV_MAX(0, (height - top - pad) / line);
    for (int i : {0, 2, 1, 3}) if (shown[i] && budget) { lines[i] = 1; --budget; }
    for (int i : {2, 0, 1, 3}) {
        const int extra = LV_MIN(budget, want[i] - lines[i]);
        if (lines[i] && extra > 0) { lines[i] += extra; budget -= extra; }
    }
    const int total = (lines[0] + lines[1] + lines[2] + lines[3]) * line;
    int next_y = stacked ? top : LV_MAX(pad, (height - total) / 2);
    for (int i = 0; i < 4; ++i) {
        hide(labels[i], !lines[i]);
        if (!lines[i]) continue;
        box(labels[i], label_x, next_y, label_w, lines[i] * line);
        next_y += lines[i] * line;
    }
    paint_disc(view.disc, phase, now);
}

} // namespace ha_assist_view

static void ha_assist_tap(const WidgetConfig* config) {
    ha_assist_toggle(reinterpret_cast<const ha_assist_view::Config*>(config->data)->options);
}

static void ha_assist_parse(const JsonObject& btn, uint8_t* data) {
    using namespace ha_assist_view;
    auto* config = new (data) Config{};
    config->options.listen_volume = btn["widget_ha_assist_listen_volume"] | HA_ASSIST_DEFAULT_VOLUME;
    config->options.thinking_volume = btn["widget_ha_assist_thinking_volume"] | HA_ASSIST_DEFAULT_VOLUME;
    config->options.reply_volume = btn["widget_ha_assist_reply_volume"] | HA_ASSIST_DEFAULT_VOLUME;
    config->font_size = LV_MIN(btn["widget_ha_assist_font_size"] | 0u, font_size_max);
    const unsigned pct = btn["widget_ha_assist_icon_size_pct"] | 0u;
    config->icon_pct = pct ? LV_MAX(icon_pct_min, LV_MIN(pct, icon_pct_max)) : 0;
    const int position = icon_position_index(btn["widget_ha_assist_icon_position"] | "auto");
    config->icon_position = position < 0 ? IconPosition::Auto : static_cast<IconPosition>(position);
    for (unsigned i = 0; i < phase_count; ++i)
        strlcpy(config->labels[i], btn[label_keys[i]] | "", sizeof(config->labels[i]));
}

static void ha_assist_create(lv_obj_t* button, const WidgetConfig* widget, const ScreenButtonConfig* source,
                             const PadRect*, const UIScaleInfo*, WidgetState* runtime) {
    using namespace ha_assist_view;
    auto* view = new (runtime->data) View{};
    const auto* config = widget ? reinterpret_cast<const Config*>(widget->data) : nullptr;
    const lv_font_t* inherited = lv_obj_get_style_text_font(button, LV_PART_MAIN);
    const lv_font_t* font = nullptr;
    if (config && config->font_size && source) {
        LabelStyle style = source->style_center;
        style.font_size = config->font_size;
        font = pad_resolve_font(style, inherited, runtime->font_owner);
    }
    view->icon_font = inherited;
    create(*view, button, config, font);
}

static void ha_assist_destroy(WidgetState* runtime) {
    auto* view = reinterpret_cast<ha_assist_view::View*>(runtime->data);
    lv_obj_delete(view->root);
    view->root = nullptr;
}

static void ha_assist_update(lv_obj_t*, const WidgetConfig*, WidgetState*, const char*) {}

static void ha_assist_tick(lv_obj_t*, const WidgetConfig*, WidgetState* runtime) {
    auto* view = reinterpret_cast<ha_assist_view::View*>(runtime->data);
    ha_assist_view::render(*view, ha_assist_display_state(), lv_tick_get());
}

static const char* ha_assist_validate(JsonObjectConst btn) {
    using namespace ha_assist_view;
    for (const auto* key : {"widget_ha_assist_listen_volume", "widget_ha_assist_thinking_volume", "widget_ha_assist_reply_volume"})
        if (btn.containsKey(key) && (!btn[key].is<unsigned>() || btn[key].as<unsigned>() > HA_ASSIST_MAX_VOLUME))
            return "HA Assist volumes must be whole numbers from 0 to 500";
    for (const auto* key : label_keys)
        if (btn.containsKey(key) && (!btn[key].is<const char*>() || strlen(btn[key].as<const char*>()) > label_max))
            return "HA Assist labels must be text of at most 64 bytes";
    const auto font = btn["widget_ha_assist_font_size"];
    if (!font.isNull() && (!font.is<unsigned>() || font.as<unsigned>() > font_size_max))
        return "HA Assist font size must be 0 to 512";
    const auto icon = btn["widget_ha_assist_icon_size_pct"];
    if (!icon.isNull() && (!icon.is<unsigned>() ||
        (icon.as<unsigned>() && (icon.as<unsigned>() < icon_pct_min || icon.as<unsigned>() > icon_pct_max))))
        return "HA Assist icon size must be 0 or 10 to 100";
    if (btn.containsKey("widget_ha_assist_icon_position") &&
        (!btn["widget_ha_assist_icon_position"].is<const char*>() ||
         icon_position_index(btn["widget_ha_assist_icon_position"].as<const char*>()) < 0))
        return "HA Assist icon position must be auto, top, or left";
    for (const auto* key : {"actions", "lp_actions"})
        if (btn[key].size()) return "HA Assist does not support button actions";
    return nullptr;
}

#if HAS_MCP
static void ha_assist_describe(JsonObject& out) {
    JsonArray fields = out.createNestedArray("config_fields");
    const auto add_integer = [&](const char* name, unsigned minimum, unsigned maximum,
                                  unsigned default_value, const char* description) {
        JsonObject field = fields.createNestedObject();
        field["name"] = name;
        field["type"] = "integer";
        field["minimum"] = minimum;
        field["maximum"] = maximum;
        field["default"] = default_value;
        field["description"] = description;
    };
    for (const auto* key : {"widget_ha_assist_listen_volume", "widget_ha_assist_thinking_volume", "widget_ha_assist_reply_volume"})
        add_integer(key, 0, HA_ASSIST_MAX_VOLUME, HA_ASSIST_DEFAULT_VOLUME,
            "Percentage of master volume; output capped at 100%. 0 disables playback. Spoken replies require MP3 playback support.");
    add_integer("widget_ha_assist_font_size", 0, ha_assist_view::font_size_max, 0,
        "Text size in px; 0 inherits the button font. Bitmap fonts snap to the nearest size.");
    add_integer("widget_ha_assist_icon_size_pct", 0, ha_assist_view::icon_pct_max, 0,
        "Icon diameter as a percentage of the shorter button side, 10-100; 0 is automatic.");
    JsonObject position = fields.createNestedObject();
    position["name"] = "widget_ha_assist_icon_position";
    position["type"] = "string";
    position["default"] = "auto";
    JsonArray positions = position.createNestedArray("enum");
    for (const char* value : ha_assist_view::icon_positions) positions.add(value);
    position["description"] = "Icon above or left of the text; auto selects by button width.";
    for (unsigned i = 0; i < ha_assist_view::phase_count; ++i) {
        JsonObject field = fields.createNestedObject();
        field["name"] = ha_assist_view::label_keys[i];
        field["type"] = "string";
        field["max_length"] = ha_assist_view::label_max;
        field["default"] = ha_assist_view::appearances[i].title;
    }
    out["note"] = "Tap to talk to your Home Assistant Assist pipeline. Button actions are not supported. "
        "Use [assist:...] bindings and Home Assistant Voice Assistant actions to build a custom UI.";
}
#endif

static const WidgetPreview ha_assist_preview = {"Home Assistant Voice Assistant", "mic"};
static const WidgetType ha_assist_widget_type = [] {
    WidgetType value{};
    value.name = "ha_assist";
    value.parseConfig = ha_assist_parse;
    value.createUI = ha_assist_create;
    value.update = ha_assist_update;
    value.destroyUI = ha_assist_destroy;
    value.tick = ha_assist_tick;
#if HAS_MCP
    value.describeSchema = ha_assist_describe;
#endif
    value.validateConfig = ha_assist_validate;
    value.preview = &ha_assist_preview;
    value.tap = ha_assist_tap;
    return value;
}();
static struct ha_assistAutoReg {
    ha_assistAutoReg() { widget_register(&ha_assist_widget_type); }
} _ha_assist_auto_reg;

#endif
