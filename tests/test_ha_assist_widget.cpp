#include <gtest/gtest.h>
#include <cstdlib>
#include <fstream>
#include <vector>

#include "widgets/ha_assist_widget.cpp"

static const WidgetType* registered_widget;
static HaAssistSnapshot service_state;
static unsigned toggles;
void widget_register(const WidgetType* type) { registered_widget = type; }
const HaAssistSnapshot& ha_assist_display_state() { return service_state; }
bool ha_assist_toggle(HaAssistOptions options) {
    ++toggles;
    service_state.options = options;
    return true;
}

namespace {
using namespace ha_assist_view;

class HaAssistView : public testing::Test {
protected:
    static constexpr int width = 480, height = 320;
    std::vector<uint8_t> buffer = std::vector<uint8_t>(width * height * 3);
    std::vector<uint8_t> pixels = std::vector<uint8_t>(width * height * 3);
    lv_display_t* display = nullptr;
    size_t flushed = 0;

    void SetUp() override {
        static bool initialized = false;
        if (!initialized) { lv_init(); initialized = true; }
        display = lv_display_create(width, height);
        lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
        lv_display_set_buffers(display, buffer.data(), nullptr, buffer.size(), LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_user_data(display, this);
        lv_display_set_flush_cb(display, [](lv_display_t* output, const lv_area_t* area, uint8_t* data) {
            auto* fixture = static_cast<HaAssistView*>(lv_display_get_user_data(output));
            const int stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB888);
            fixture->flushed += lv_area_get_size(area);
            for (int y = area->y1; y <= area->y2; ++y)
                memcpy(fixture->pixels.data() + (y * width + area->x1) * 3,
                    data + (y - area->y1) * stride, lv_area_get_width(area) * 3);
            lv_display_flush_ready(output);
        });
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(HAS_LVGL_EPAPER ? 0xf4f4f4 : 0x102034), 0);
    }

    void TearDown() override {
        service_state = {};
        toggles = 0;
        lv_display_delete(display);
    }

    lv_obj_t* panel(int x, int y, int w, int h) {
        auto* panel = block(lv_screen_active());
        box(panel, x, y, w, h);
        lv_obj_set_style_radius(panel, 12, 0);
        lv_obj_set_style_bg_color(panel, lv_color_hex(HAS_LVGL_EPAPER ? 0xffffff : 0x213952), 0);
        lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(panel, lv_color_hex(HAS_LVGL_EPAPER ? 0 : 0xffffff), 0);
        return panel;
    }

    void capture(const std::string& name) {
        lv_refr_now(display);
        const char* directory = std::getenv("HA_ASSIST_PREVIEW_DIR");
        if (!directory) return;
        std::ofstream file(std::string(directory) + "/" + (HAS_LVGL_EPAPER ? "epaper-" : "lcd-") + name + ".ppm",
            std::ios::binary);
        ASSERT_TRUE(file.is_open());
        file << "P6\n" << width << " " << height << "\n255\n";
        for (size_t offset = 0; offset < pixels.size(); offset += 3) {
            const char rgb[] = {static_cast<char>(pixels[offset + 2]), static_cast<char>(pixels[offset + 1]),
                                static_cast<char>(pixels[offset])};
            file.write(rgb, sizeof(rgb));
        }
        ASSERT_TRUE(file.good());
    }

    static Config parse(const JsonObject& btn) {
        Config config;
        WidgetConfig storage{};
        registered_widget->parseConfig(btn, storage.data);
        memcpy(&config, storage.data, sizeof(config));
        return config;
    }
};

TEST_F(HaAssistView, ParsesValidatesAndTogglesOptions) {
    JsonDocument doc;
    auto btn = doc.to<JsonObject>();
    EXPECT_FALSE(widget_owns_input(registered_widget));
    ASSERT_NE(registered_widget->tap, nullptr);
    EXPECT_EQ(registered_widget->validateConfig(btn), nullptr);
    WidgetConfig storage{};
    registered_widget->parseConfig(btn, storage.data);
    registered_widget->tap(&storage);
    EXPECT_EQ(toggles, 1u);
    EXPECT_EQ(service_state.options.reply_volume, 100);
    EXPECT_EQ(service_state.options.listen_volume, 100);
    EXPECT_EQ(service_state.options.thinking_volume, 100);
    btn["widget_ha_assist_listen_volume"] = 0;
    btn["widget_ha_assist_thinking_volume"] = 140;
    btn["widget_ha_assist_reply_volume"] = 500;
    ASSERT_EQ(registered_widget->validateConfig(btn), nullptr);
    registered_widget->parseConfig(btn, storage.data);
    registered_widget->tap(&storage);
    EXPECT_EQ(service_state.options.listen_volume, 0);
    EXPECT_EQ(service_state.options.thinking_volume, 140);
    EXPECT_EQ(service_state.options.reply_volume, 500);
    for (const char* key : {"widget_ha_assist_listen_volume", "widget_ha_assist_thinking_volume", "widget_ha_assist_reply_volume"}) {
        for (const char* invalid : {"-1", "501", "65536", "true", "0.5", "\"500\"", "null"}) {
            JsonDocument value;
            ASSERT_FALSE(deserializeJson(value, invalid));
            btn[key] = value.as<JsonVariantConst>();
            EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
        }
        btn[key] = 100;
    }
    btn["widget_ha_assist_font_size"] = 513;
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_font_size"] = 28;
    btn["widget_ha_assist_icon_size_pct"] = 5;
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_icon_size_pct"] = 60;
    btn["widget_ha_assist_icon_position"] = "right";
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_icon_position"] = true;
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_icon_position"] = "top";
    btn["widget_ha_assist_label_idle"] = std::string(65, 'x');
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_label_idle"] = "Ask the house";
    EXPECT_EQ(registered_widget->validateConfig(btn), nullptr);
    const Config config = parse(btn);
    EXPECT_EQ(config.font_size, 28);
    EXPECT_EQ(config.icon_pct, 60);
    EXPECT_EQ(config.icon_position, IconPosition::Top);
    EXPECT_STREQ(config.labels[0], "Ask the house");
    EXPECT_STREQ(config.labels[1], "");
    btn["lp_actions"].to<JsonArray>().add("not supported");
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
}

TEST_F(HaAssistView, IconPositionOverridesAutomaticLayout) {
    JsonDocument doc;
    auto btn = doc.to<JsonObject>();
    btn["widget_ha_assist_icon_size_pct"] = 100;
    HaAssistSnapshot state;
    state.phase = Phase::Listening;

    auto check = [&](const char* position, int width, bool stacked) {
        if (position) btn["widget_ha_assist_icon_position"] = position;
        else btn.remove("widget_ha_assist_icon_position");
        ASSERT_EQ(registered_widget->validateConfig(btn), nullptr);
        const Config config = parse(btn);
        View view{};
        create(view, panel(0, 0, width, 115), &config);
        lv_obj_update_layout(lv_screen_active());
        render(view, state, 1000);
        render(view, state, 2570);
        lv_obj_update_layout(lv_screen_active());
        lv_area_t root, icon, title;
        lv_obj_get_coords(view.root, &root);
        lv_obj_get_coords(animated ? view.disc.ripples[0] : view.disc.fill, &icon);
        lv_obj_get_coords(view.title, &title);
        EXPECT_FALSE(lv_obj_has_flag(view.title, LV_OBJ_FLAG_HIDDEN));
        EXPECT_GE(icon.x1, root.x1);
        EXPECT_GE(icon.y1, root.y1);
        EXPECT_LE(icon.x2, root.x2);
        EXPECT_LE(icon.y2, root.y2);
        EXPECT_LE(title.x2, root.x2);
        EXPECT_LE(title.y2, root.y2);
        if (stacked) EXPECT_LT(icon.y2, title.y1);
        else EXPECT_LT(icon.x2, title.x1);
        lv_obj_delete(view.root);
    };

    check(nullptr, 189, true);
    check(nullptr, 190, false);
    check("top", 300, true);
    check("left", 132, false);
}

TEST_F(HaAssistView, CustomLabelsIconSizeAndWrapping) {
    JsonDocument doc;
    auto btn = doc.to<JsonObject>();
    btn["widget_ha_assist_label_idle"] = "Ask the house";
    btn["widget_ha_assist_label_error"] = "Sorry, that did not work";
    btn["widget_ha_assist_icon_size_pct"] = 60;
    const Config config = parse(btn);
    View view{};
    create(view, panel(20, 20, 300, 120), &config);
    lv_obj_update_layout(lv_screen_active());
    HaAssistSnapshot state;
    render(view, state, 1);
    EXPECT_STREQ(lv_label_get_text(view.title), "Ask the house");
    EXPECT_EQ(view.disc.size, 72);
    state.phase = Phase::Listening;
    ++state.revision;
    render(view, state, 2);
    EXPECT_STREQ(lv_label_get_text(view.title), "Listening...");
    state.phase = Phase::Complete;
    strcpy(state.response, "Yes. The kitchen window and the upstairs bedroom window are open.");
    ++state.revision;
    render(view, state, 3);
    lv_obj_update_layout(lv_screen_active());
    const int line = lv_obj_get_style_text_font(view.root, LV_PART_MAIN)->line_height;
    EXPECT_GT(lv_obj_get_height(view.reply), line);
    EXPECT_STREQ(lv_label_get_text(view.reply), state.response);
    state.phase = Phase::Error;
    state.response[0] = '\0';
    ++state.revision;
    render(view, state, 4);
    EXPECT_STREQ(lv_label_get_text(view.title), "Sorry, that did not work");
    capture("styled");
}

TEST_F(HaAssistView, FontSizeAndMaximumIconKeepStatusVisible) {
    JsonDocument doc;
    auto btn = doc.to<JsonObject>();
    btn["widget_ha_assist_font_size"] = 30;
    btn["widget_ha_assist_icon_size_pct"] = 100;
    btn["widget_ha_assist_label_idle"] = "Ready";
    WidgetConfig config{};
    registered_widget->parseConfig(btn, config.data);
    ScreenButtonConfig source{};
    source.style_center.font_size = 24;
    WidgetState runtime{};
    auto* button = panel(14, 14, 132, 115);
    const auto* inherited = lv_obj_get_style_text_font(button, LV_PART_MAIN);
    registered_widget->createUI(button, &config, &source, nullptr, nullptr, &runtime);
    auto& view = *reinterpret_cast<View*>(runtime.data);
    const auto* resolved = lv_obj_get_style_text_font(view.root, LV_PART_MAIN);
    EXPECT_NE(resolved, inherited);
    EXPECT_EQ(resolved, pad_nearest_bitmap_font(30));

    lv_obj_update_layout(lv_screen_active());
    HaAssistSnapshot state;
    render(view, state, 1);
    EXPECT_STREQ(lv_label_get_text(view.title), "Ready");
    EXPECT_FALSE(lv_obj_has_flag(view.title, LV_OBJ_FLAG_HIDDEN));
    EXPECT_LE(view.disc.size, 115 - 16 - 3 - resolved->line_height);
    capture("large-icon-compact");
    registered_widget->destroyUI(&runtime);
}

TEST_F(HaAssistView, ShowsPreparingConversationAndFailure) {
    ASSERT_NE(registered_widget, nullptr);
    WidgetState compact{}, wide{}, tall{};
    auto* compact_panel = panel(14, 14, 132, 115);
    auto* wide_panel = panel(158, 14, 308, 115);
    auto* tall_panel = panel(58, 146, 364, 156);
    registered_widget->createUI(compact_panel, nullptr, nullptr, nullptr, nullptr, &compact);
    registered_widget->createUI(wide_panel, nullptr, nullptr, nullptr, nullptr, &wide);
    registered_widget->createUI(tall_panel, nullptr, nullptr, nullptr, nullptr, &tall);
    auto& small = *reinterpret_cast<View*>(compact.data);
    auto& large = *reinterpret_cast<View*>(wide.data);
    auto& big = *reinterpret_cast<View*>(tall.data);
    lv_obj_update_layout(lv_screen_active());

    HaAssistSnapshot state;
    auto show = [&](Phase phase, uint32_t now, const char* name) {
        state.phase = phase;
        ++state.revision;
        for (auto* view : {&small, &large, &big}) render(*view, state, now);
        capture(name);
    };
    const auto frames = [&](uint32_t start, const char* name, int count) {
        if (!animated || !std::getenv("HA_ASSIST_PREVIEW_DIR")) return;
        for (int frame = 0; frame < count; ++frame) {
            for (auto* view : {&small, &large, &big}) render(*view, state, start + frame * 100);
            capture(std::string(name) + "-frame-" + std::to_string(frame));
        }
    };
    show(Phase::Idle, 1, "idle");
    EXPECT_STREQ(lv_label_get_text(small.title), "Ask Home Assistant");
    show(Phase::Preparing, 2, "preparing");
    EXPECT_STREQ(lv_label_get_text(large.title), "Connecting...");
    show(Phase::Listening, 1000, "listening-0");
    for (auto* view : {&small, &large, &big}) render(*view, state, 1450);
    capture("listening-1");
    frames(1000, "listening", 16);
    strcpy(state.transcript, "Are any windows open?");
    show(Phase::Thinking, 1600, "thinking-0");
    for (auto* view : {&small, &large, &big}) render(*view, state, 1950);
    capture("thinking-1");
    frames(1600, "thinking", 18);
    EXPECT_STREQ(lv_label_get_text(big.heard), state.transcript);
    strcpy(state.response, "Yes. The kitchen window and the upstairs bedroom window are open.");
    state.playing = true;
    state.playback_started_at = 2100;
    show(Phase::Answering, 3500, "answering-0");
    EXPECT_STREQ(lv_label_get_text(big.reply), animated ? "Yes. The kitchen" : state.response);
    for (auto* view : {&small, &large, &big}) render(*view, state, 5300);
    capture("answering-1");
    frames(3500, "answering", 20);
    state.playing = false;
    show(Phase::Complete, 5500, "complete");
    EXPECT_STREQ(lv_label_get_text(big.reply), state.response);
    state.response[0] = '\0';
    strcpy(state.message, "Microphone busy. Stop the other capture and try again.");
    show(Phase::Error, 5501, "error");
    EXPECT_STREQ(lv_label_get_text(big.warning), state.message);
    EXPECT_STREQ(lv_label_get_text(large.title), "Couldn't help");
    for (auto* runtime : {&compact, &wide, &tall}) registered_widget->destroyUI(runtime);
}

TEST_F(HaAssistView, AnimatesOnlyOnSupportedDisplays) {
    View view{};
    create(view, panel(40, 28, 400, 180));
    lv_obj_update_layout(lv_screen_active());
    HaAssistSnapshot state;
    state.phase = Phase::Listening;
    render(view, state, 1000);
    lv_refr_now(display);
    const auto initial = pixels;
    flushed = 0;
    render(view, state, 1350);
    lv_refr_now(display);
    if (animated) {
        EXPECT_NE(pixels, initial);
    } else {
        EXPECT_EQ(flushed, 0u);
        EXPECT_EQ(pixels, initial);
    }
}

TEST_F(HaAssistView, LargeIconAnimationsStayInsideButtonAndClearOfStatus) {
    if (!animated) GTEST_SKIP();
    Config config{};
    config.icon_pct = 100;
    View wide{}, stacked{};
    create(wide, panel(14, 14, 440, 180), &config);
    create(stacked, panel(14, 205, 132, 108), &config);
    lv_obj_update_layout(lv_screen_active());

    HaAssistSnapshot state;
    for (auto* view : {&wide, &stacked}) {
        state.phase = Phase::Idle;
        render(*view, state, 1);
        lv_obj_update_layout(lv_screen_active());
        lv_area_t idle_title;
        lv_obj_get_coords(view->title, &idle_title);
        auto check = [&](lv_obj_t* effect) {
            lv_area_t root, bounds, title;
            lv_obj_get_coords(view->root, &root);
            lv_obj_get_coords(effect, &bounds);
            lv_obj_get_coords(view->title, &title);
            EXPECT_FALSE(lv_obj_has_flag(effect, LV_OBJ_FLAG_HIDDEN));
            EXPECT_FALSE(lv_obj_has_flag(view->title, LV_OBJ_FLAG_HIDDEN));
            EXPECT_GE(bounds.x1, root.x1);
            EXPECT_GE(bounds.y1, root.y1);
            EXPECT_LE(bounds.x2, root.x2);
            EXPECT_LE(bounds.y2, root.y2);
            if (view == &wide) EXPECT_LT(bounds.x2, title.x1);
            else EXPECT_LT(bounds.y2, title.y1);
            EXPECT_EQ(title.x1, idle_title.x1);
            EXPECT_EQ(title.y1, idle_title.y1);
        };
        state.phase = Phase::Listening;
        render(*view, state, 1000);
        render(*view, state, 2570);
        lv_obj_update_layout(lv_screen_active());
        check(view->disc.ripples[0]);
        check(view->disc.ripples[1]);
        if (view == &stacked) capture("animation-clearance");

        state.phase = Phase::Thinking;
        render(*view, state, 2600);
        lv_obj_update_layout(lv_screen_active());
        check(view->disc.arc);

        state.phase = Phase::Answering;
        render(*view, state, 2700);
        lv_obj_update_layout(lv_screen_active());
        check(view->disc.ripples[0]);
    }
}
} // namespace
