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

struct Appearance {
    const char* title;
    const char* symbol;
};

enum class HeaderLayout : uint8_t { Left, Top };

constexpr Appearance appearances[] = {
    {"Ask Home Assistant", nullptr},
    {"Connecting...", LV_SYMBOL_REFRESH},
    {"Listening...", nullptr},
    {"Thinking...", "..."},
    {"Answering...", LV_SYMBOL_VOLUME_MAX},
    {"Reply", LV_SYMBOL_OK},
    {"Couldn't help", LV_SYMBOL_WARNING},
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
    HeaderLayout header_layout = HeaderLayout::Top;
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
    Disc disc;
    int width = 0;
    int height = 0;
    uint32_t session = 0, revision = 0;
    size_t prefix = 0;
    uint8_t bubble_padding_y = 0;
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
    if (disc.size < 18) return;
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
    const int dot = LV_MAX(2, size / 10);
    for (int i = 0; i < 3; ++i) {
        lv_obj_set_size(disc.dots[i], dot, dot);
        lv_obj_align(disc.dots[i], LV_ALIGN_CENTER, LV_MAX(1, size / 5) * (i - 1), 0);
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
        lv_label_set_text_static(disc.icon, style.symbol ? style.symbol : "");
        hide(disc.icon, disc.size < 18 || (animated && phase == Phase::Thinking));
        if (animated) {
            const bool thinking = phase == Phase::Thinking;
            hide(disc.arc, !thinking || disc.size < 18);
            for (auto* dot : disc.dots) hide(dot, !thinking || disc.size < 18);
            for (unsigned i = 0; i < 2; ++i) {
                hide(disc.ripples[i], disc.size < 18 ||
                    (phase != Phase::Listening && (i || phase != Phase::Answering)));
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
    lv_obj_set_style_text_letter_space(view.root, 0, 0);
    lv_obj_set_style_text_line_space(view.root, 0, 0);
    lv_obj_set_style_text_align(view.root, LV_TEXT_ALIGN_LEFT, 0);
    const auto ink = HAS_LVGL_EPAPER ? lv_color_black() : lv_obj_get_style_text_color(parent, LV_PART_MAIN);
    const auto surface = HAS_LVGL_EPAPER ? lv_color_white() : lv_obj_get_style_bg_color(parent, LV_PART_MAIN);
    lv_obj_set_style_text_color(view.root, ink, 0);
    create_disc(view.disc, view.root);
    lv_obj_set_style_bg_color(view.disc.fill, ink, 0);
    lv_obj_set_style_text_color(view.disc.icon, surface, 0);
    if (animated) {
        lv_obj_set_style_arc_color(view.disc.arc, ink, LV_PART_INDICATOR);
        for (auto* ripple : view.disc.ripples) lv_obj_set_style_border_color(ripple, ink, 0);
        for (auto* dot : view.disc.dots) lv_obj_set_style_bg_color(dot, surface, 0);
    }
    view.title = label(view.root);
    for (auto** content : {&view.heard, &view.reply}) {
        auto* bubble = block(view.root);
        const bool answer = content == &view.reply;
        lv_obj_set_style_radius(bubble, 12, 0);
        lv_obj_set_style_border_width(bubble, answer ? 0 : 1, 0);
        lv_obj_set_style_border_color(bubble, ink, 0);
        lv_obj_set_style_bg_color(bubble, ink, 0);
        lv_obj_set_style_bg_opa(bubble, answer ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        *content = label(bubble);
        lv_obj_set_style_text_color(*content, answer ? surface : ink, 0);
        hide(bubble, true);
    }
    view.warning = label(view.root);
    hide(view.warning, true);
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
    const int requested = pct ? LV_MAX(18, LV_MIN(width, height) * pct / 100) :
        width < 190 || height < 140 ? 18 : 20;
    const int size = LV_MAX(1, LV_MIN(requested, available));
    if (size + 2 * animation_inset(size) <= available) return size;
    if (!animated) return size;
    // The ripple grows by up to a third of the disc diameter, rounded up per side.
    return LV_MAX(1, LV_MIN(available - 2 * spinner_offset(size), (available - 1) * 3 / 4));
}

static void place_bubble_text(lv_obj_t* label, int padding_y, int line, bool placeholder) {
    // The bubble's coordinates may still reflect the previous layout.
    const int available = LV_MAX(1, lv_obj_get_style_height(lv_obj_get_parent(label), LV_PART_MAIN) - 2 * padding_y);
    const int height = placeholder ? LV_MIN(line, available) : available;
    lv_obj_set_y(label, padding_y + (placeholder ? (available - height) / 2 : 0));
    lv_obj_set_height(label, height);
    lv_obj_set_style_text_align(label, placeholder ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
}

static int place_bubble(lv_obj_t* label, const char* measured, const lv_font_t* font,
                        int left, int right, int width, int lines, int padding_x, int padding_y,
                        bool answer, bool placeholder) {
    auto* bubble = lv_obj_get_parent(label);
    hide(bubble, !lines);
    if (!lines) return 0;
    lv_point_t natural;
    lv_text_get_size(&natural, measured, font, 0, 0, LV_MAX(1, width - 2 * padding_x), LV_TEXT_FLAG_NONE);
    const int minimum_width = (right - left) * (answer ? 65 : 50) / 100;
    const int used_width = LV_MIN(width, LV_MAX(minimum_width, natural.x + 2 * padding_x));
    const int text_height = lines * font->line_height;
    const int height = text_height + 2 * padding_y;
    box(bubble, answer ? right - used_width : left, 0, used_width, height);
    box(label, padding_x, padding_y, used_width - 2 * padding_x, text_height);
    place_bubble_text(label, padding_y, font->line_height, placeholder);
    return height;
}

static void render(View& view, const HaAssistSnapshot& snapshot, uint32_t now) {
    const int width = lv_obj_get_width(view.root);
    const int height = lv_obj_get_height(view.root);
    if (width < 1 || height < 1) return;
    const Phase phase = snapshot.phase;
    const bool present = phase != Phase::Idle;
    const size_t prefix = present ? spoken_prefix(snapshot, now) : 0;
    const bool resized = view.width != width || view.height != height;
    if (!resized && view.session == snapshot.session && view.revision == snapshot.revision && view.phase == phase) {
        if (view.prefix != prefix) {
            if (!view.prefix || !prefix)
                place_bubble_text(view.reply, view.bubble_padding_y,
                                 lv_obj_get_style_text_font(view.reply, LV_PART_MAIN)->line_height, !prefix);
            view.prefix = prefix;
            text(view.reply, prefix ? snapshot.response : "...", prefix ? prefix : 3,
                 prefix && snapshot.response_truncated && !snapshot.response[prefix]);
        }
        animate(view.disc, now);
        return;
    }
    view.session = snapshot.session;
    view.revision = snapshot.revision;
    view.phase = phase;
    view.prefix = prefix;
    const bool dense = width < 190 || height < 140;
    const int pad = dense ? 6 : 8, gap = dense ? 4 : 6;
    int padding_y = dense ? 6 : 8;
    const auto* font = lv_obj_get_style_text_font(view.root, LV_PART_MAIN);
    const int line = LV_MAX(1, font->line_height);
    const bool stacked = !view.config || view.config->header_layout == HeaderLayout::Top;
    const int header_gap = gap / 2;
    const int available = LV_MIN(stacked ? width - 2 * pad : (width - 2 * pad - gap) * 2 / 5,
        LV_MAX(18 + 2 * animation_inset(18),
               height - 2 * pad - 2 * gap - 2 * (line + 2 * padding_y) - (stacked ? line + header_gap : 0)));
    const int disc = disc_size(view, width, height, available);
    const int inset = animation_inset(disc);
    const int header_height = LV_MIN(LV_MAX(1, height - 2 * pad),
        stacked ? disc + 2 * inset + header_gap + line : LV_MAX(line, disc + 2 * inset));
    const int title_height = LV_MIN(line, header_height);
    const int title_x = stacked ? pad : pad + disc + 2 * inset + gap;
    const int top = pad + header_height + gap;
    box(view.title, title_x, pad + (stacked ? header_height - title_height : (header_height - title_height) / 2),
        width - pad - title_x, title_height);
    if (resized) {
        view.width = width;
        view.height = height;
        lv_obj_set_style_text_align(view.title, stacked ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
        auto* icon = pad_nearest_bitmap_font(disc / 2);
        if (icon->line_height > disc - 2) icon = pad_nearest_bitmap_font(12);
        lv_obj_set_style_text_font(view.disc.icon, icon, 0);
        view.disc.initialized = false;
        view.disc.frame = now - 33;
    }
    place_disc(view.disc, stacked ? (width - disc) / 2 : pad + inset,
               stacked ? pad + inset : pad + (header_height - disc) / 2, disc);
    text(view.title, title_for(view, phase));
    const bool request_pending = !snapshot.transcript[0] && phase == Phase::Thinking;
    const bool pending = present && !request_pending && !prefix &&
        (phase == Phase::Thinking || phase == Phase::Answering);
    const bool shown[] = {present && (snapshot.transcript[0] || request_pending),
                         prefix > 0 || pending, present && snapshot.message[0]};
    const char* measured[] = {request_pending ? "..." : snapshot.transcript,
                             snapshot.response[0] ? snapshot.response : "...", snapshot.message};
    if (shown[0])
        text(view.heard, measured[0], strlen(measured[0]), !request_pending && snapshot.transcript_truncated);
    if (shown[1]) text(view.reply, prefix ? snapshot.response : "...", prefix ? prefix : 3,
                       prefix && snapshot.response_truncated && !snapshot.response[prefix]);
    if (shown[2]) text(view.warning, snapshot.message);
    const int area_width = LV_MAX(1, width - 2 * pad);
    const int bubble_width = LV_MAX(1, area_width * 9 / 10);
    const int padding_x = LV_MIN(dense ? 8 : 12, LV_MAX(0, (bubble_width - 1) / 2));
    const int text_width = LV_MAX(1, bubble_width - 2 * padding_x);
    const int body_height = LV_MAX(0, height - top - pad);
    padding_y = LV_MAX(5, LV_MIN(padding_y, (body_height - gap - 2 * line) / 4));
    view.bubble_padding_y = padding_y;
    int want[3]{}, lines[3]{};
    for (int i = 0; i < 3; ++i)
        if (shown[i]) want[i] = line_count(measured[i], font, i == 2 ? area_width : text_width);
    want[0] = LV_MIN(2, want[0]);
    if (shown[1]) want[1] = LV_MAX(2, want[1]);
    int remaining = body_height, visible = 0;
    for (int i : {1, 0, 2}) {
        const int overhead = (i < 2 ? 2 * padding_y : 0) + (visible ? gap : 0);
        if (shown[i] && remaining >= line + overhead) {
            lines[i] = 1;
            remaining -= line + overhead;
            ++visible;
        }
    }
    for (int i : {1, 0, 2}) if (lines[i]) {
        const int extra = LV_MIN(remaining / line, want[i] - lines[i]);
        lines[i] += extra;
        remaining -= extra * line;
    }
    // Measure the complete answer so word-by-word speech never moves the bubbles.
    const int request_height = place_bubble(view.heard, measured[0], font, pad, width - pad,
                                           bubble_width, lines[0], padding_x, padding_y, false, request_pending);
    const int answer_height = place_bubble(view.reply, measured[1], font, pad, width - pad,
                                          bubble_width, lines[1], padding_x, padding_y, true, !prefix);
    const int warning_height = lines[2] * line;
    int y = top;
    if (lines[0]) { lv_obj_set_y(lv_obj_get_parent(view.heard), y); y += request_height + gap; }
    if (lines[1]) { lv_obj_set_y(lv_obj_get_parent(view.reply), y); y += answer_height + gap; }
    hide(view.warning, !lines[2]);
    if (lines[2]) box(view.warning, pad, y, area_width, warning_height);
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
    strlcpy(config->options.pipeline_id, btn["widget_ha_assist_pipeline_id"] | "", sizeof(config->options.pipeline_id));
    config->font_size = LV_MIN(btn["widget_ha_assist_font_size"] | 0u, font_size_max);
    const unsigned pct = btn["widget_ha_assist_icon_size_pct"] | 0u;
    config->icon_pct = pct ? LV_MAX(icon_pct_min, LV_MIN(pct, icon_pct_max)) : 0;
    config->header_layout = !strcmp(btn["widget_ha_assist_header_layout"] | "top", "left") ?
        HeaderLayout::Left : HeaderLayout::Top;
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
    const auto& snapshot = ha_assist_display_state();
    static const HaAssistSnapshot idle{};
    const char* pipeline = view->config ? view->config->options.pipeline_id : "";
    const bool match = ha_assist_uses_ha_pipeline() || !strcmp(pipeline, snapshot.options.pipeline_id);
    ha_assist_view::render(*view, match ? snapshot : idle, lv_tick_get());
}

static const char* ha_assist_validate(JsonObjectConst btn) {
    using namespace ha_assist_view;
    if (btn.containsKey("widget_ha_assist_pipeline_id")) {
        const auto value = btn["widget_ha_assist_pipeline_id"];
        if (!value.is<const char*>()) return "HA Assist pipeline ID must be text";
        const JsonString id = value.as<JsonString>();
        if (id.size() > HA_ASSIST_PIPELINE_ID_MAX || strlen(id.c_str()) != id.size())
            return "HA Assist pipeline ID must be at most 255 bytes";
    }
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
    if (btn.containsKey("widget_ha_assist_header_layout")) {
        const auto layout = btn["widget_ha_assist_header_layout"];
        if (!layout.is<const char*>() || (strcmp(layout.as<const char*>(), "left") && strcmp(layout.as<const char*>(), "top")))
            return "HA Assist header layout must be left or top";
    }
    for (const auto* key : {"actions", "lp_actions"})
        if (btn[key].size()) return "HA Assist does not support button actions";
    return nullptr;
}

#if HAS_MCP
static void ha_assist_describe(JsonObject& out) {
    JsonArray fields = out.createNestedArray("config_fields");
    JsonObject pipeline = fields.createNestedObject();
    pipeline["name"] = "widget_ha_assist_pipeline_id";
    pipeline["type"] = "string";
    pipeline["max_length"] = HA_ASSIST_PIPELINE_ID_MAX;
    pipeline["default"] = "";
    pipeline["description"] = "Home Assistant Assist pipeline ID, not its name. Empty uses the preferred pipeline. Satellite mode ignores it and uses the pipeline selected in Home Assistant.";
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
        "Icon diameter as a percentage of the shorter button side, 10-100; 0 is automatic. "
        "Kept readable and capped to leave room for the status and conversation.");
    JsonObject layout = fields.createNestedObject();
    layout["name"] = "widget_ha_assist_header_layout";
    layout["type"] = "string";
    layout["default"] = "top";
    layout["description"] = "left: left-aligned icon and status row; top: centered icon above centered status.";
    JsonArray layouts = layout.createNestedArray("enum");
    layouts.add("left");
    layouts.add("top");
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
