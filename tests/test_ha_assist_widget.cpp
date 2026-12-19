#include <gtest/gtest.h>
#include <cstdlib>
#include <fstream>
#include <vector>

#include "widgets/ha_assist_widget.cpp"

static const WidgetType* registered_widget;
static HaAssistSnapshot service_state;
static unsigned toggles;
static bool satellite_mode;
bool ha_assist_uses_ha_pipeline() { return satellite_mode; }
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
    EXPECT_EQ(parse(btn).header_layout, HeaderLayout::Top);
    JsonDocument schema;
    auto description = schema.to<JsonObject>();
    registered_widget->describeSchema(description);
    bool found_layout = false;
    for (JsonObjectConst field : description["config_fields"].as<JsonArrayConst>()) {
        if (strcmp(field["name"], "widget_ha_assist_header_layout")) continue;
        found_layout = true;
        EXPECT_STREQ(field["default"], "top");
        ASSERT_EQ(field["enum"].size(), 2u);
        EXPECT_STREQ(field["enum"][0], "left");
        EXPECT_STREQ(field["enum"][1], "top");
    }
    EXPECT_TRUE(found_layout);
    WidgetConfig storage{};
    registered_widget->parseConfig(btn, storage.data);
    registered_widget->tap(&storage);
    EXPECT_EQ(toggles, 1u);
    EXPECT_EQ(service_state.options.reply_volume, 100);
    EXPECT_EQ(service_state.options.listen_volume, 100);
    EXPECT_EQ(service_state.options.thinking_volume, 100);
    EXPECT_STREQ(service_state.options.pipeline_id, "");
    btn["widget_ha_assist_listen_volume"] = 0;
    btn["widget_ha_assist_thinking_volume"] = 140;
    btn["widget_ha_assist_reply_volume"] = 500;
    btn["widget_ha_assist_pipeline_id"] = "pipeline-1";
    ASSERT_EQ(registered_widget->validateConfig(btn), nullptr);
    registered_widget->parseConfig(btn, storage.data);
    registered_widget->tap(&storage);
    EXPECT_EQ(service_state.options.listen_volume, 0);
    EXPECT_EQ(service_state.options.thinking_volume, 140);
    EXPECT_EQ(service_state.options.reply_volume, 500);
    EXPECT_STREQ(service_state.options.pipeline_id, "pipeline-1");
    btn["widget_ha_assist_pipeline_id"] = std::string(256, 'x');
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_pipeline_id"] = "pipeline-1";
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
    for (const char* invalid : {"\"auto\"", "true", "null"}) {
        JsonDocument value;
        ASSERT_FALSE(deserializeJson(value, invalid));
        btn["widget_ha_assist_header_layout"] = value.as<JsonVariantConst>();
        EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    }
    btn["widget_ha_assist_header_layout"] = "left";
    btn["widget_ha_assist_label_idle"] = std::string(65, 'x');
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
    btn["widget_ha_assist_label_idle"] = "Ask the house";
    EXPECT_EQ(registered_widget->validateConfig(btn), nullptr);
    const Config config = parse(btn);
    EXPECT_EQ(config.font_size, 28);
    EXPECT_EQ(config.icon_pct, 60);
    EXPECT_EQ(config.header_layout, HeaderLayout::Left);
    EXPECT_STREQ(config.labels[0], "Ask the house");
    EXPECT_STREQ(config.labels[1], "");
    btn["lp_actions"].to<JsonArray>().add("not supported");
    EXPECT_NE(registered_widget->validateConfig(btn), nullptr);
}

TEST_F(HaAssistView, ShowsOnlyMatchingPipelineConversation) {
    JsonDocument doc;
    auto btn = doc.to<JsonObject>();
    WidgetConfig default_config{}, other_config{};
    registered_widget->parseConfig(btn, default_config.data);
    btn["widget_ha_assist_pipeline_id"] = "pipeline-1";
    registered_widget->parseConfig(btn, other_config.data);
    WidgetState default_runtime{}, other_runtime{};
    registered_widget->createUI(panel(0, 0, 230, 160), &default_config, nullptr, nullptr, nullptr, &default_runtime);
    registered_widget->createUI(panel(240, 0, 230, 160), &other_config, nullptr, nullptr, nullptr, &other_runtime);
    auto& default_view = *reinterpret_cast<View*>(default_runtime.data);
    auto& other_view = *reinterpret_cast<View*>(other_runtime.data);
    lv_obj_update_layout(lv_screen_active());

    service_state.session = 1;
    service_state.revision = 1;
    service_state.phase = Phase::Complete;
    strcpy(service_state.response, "Default reply");
    registered_widget->tick(nullptr, &default_config, &default_runtime);
    registered_widget->tick(nullptr, &other_config, &other_runtime);
    EXPECT_STREQ(lv_label_get_text(default_view.reply), "Default reply");
    EXPECT_FALSE(lv_obj_has_flag(lv_obj_get_parent(default_view.reply), LV_OBJ_FLAG_HIDDEN));
    EXPECT_TRUE(lv_obj_has_flag(lv_obj_get_parent(other_view.reply), LV_OBJ_FLAG_HIDDEN));

    ++service_state.session;
    ++service_state.revision;
    strcpy(service_state.options.pipeline_id, "pipeline-1");
    strcpy(service_state.response, "Other reply");
    registered_widget->tick(nullptr, &default_config, &default_runtime);
    registered_widget->tick(nullptr, &other_config, &other_runtime);
    EXPECT_TRUE(lv_obj_has_flag(lv_obj_get_parent(default_view.reply), LV_OBJ_FLAG_HIDDEN));
    EXPECT_FALSE(lv_obj_has_flag(lv_obj_get_parent(other_view.reply), LV_OBJ_FLAG_HIDDEN));
    EXPECT_STREQ(lv_label_get_text(other_view.reply), "Other reply");

    // Satellite runs use HA's pipeline, so every Assist widget shows them.
    satellite_mode = true;
    ++service_state.session;
    ++service_state.revision;
    registered_widget->tick(nullptr, &default_config, &default_runtime);
    registered_widget->tick(nullptr, &other_config, &other_runtime);
    satellite_mode = false;
    EXPECT_FALSE(lv_obj_has_flag(lv_obj_get_parent(default_view.reply), LV_OBJ_FLAG_HIDDEN));
    EXPECT_FALSE(lv_obj_has_flag(lv_obj_get_parent(other_view.reply), LV_OBJ_FLAG_HIDDEN));
    registered_widget->destroyUI(&default_runtime);
    registered_widget->destroyUI(&other_runtime);
}

TEST_F(HaAssistView, PositionsBothHeadersAboveOutlinedRequestAndFilledAnswer) {
    JsonDocument doc;
    auto btn = doc.to<JsonObject>();
    btn["widget_ha_assist_icon_size_pct"] = 100;
    HaAssistSnapshot state;
    state.phase = Phase::Complete;
    strcpy(state.transcript, "Kitchen light?");
    strcpy(state.response, "It's on.");

    auto check = [&](const char* layout, int width) {
        btn["widget_ha_assist_header_layout"] = layout;
        ASSERT_EQ(registered_widget->validateConfig(btn), nullptr);
        const Config config = parse(btn);
        View view{};
        create(view, panel(0, 0, width, 115), &config, &lv_font_montserrat_12);
        lv_obj_update_layout(lv_screen_active());
        render(view, state, 1000);
        render(view, state, 2570);
        lv_obj_update_layout(lv_screen_active());
        lv_area_t root, icon, title, request, answer;
        lv_obj_get_coords(view.root, &root);
        lv_obj_get_coords(view.disc.fill, &icon);
        lv_obj_get_coords(view.title, &title);
        auto* request_bubble = lv_obj_get_parent(view.heard);
        auto* answer_bubble = lv_obj_get_parent(view.reply);
        lv_obj_get_coords(request_bubble, &request);
        lv_obj_get_coords(answer_bubble, &answer);
        EXPECT_FALSE(lv_obj_has_flag(view.title, LV_OBJ_FLAG_HIDDEN));
        EXPECT_FALSE(lv_obj_has_flag(request_bubble, LV_OBJ_FLAG_HIDDEN));
        EXPECT_FALSE(lv_obj_has_flag(answer_bubble, LV_OBJ_FLAG_HIDDEN));
        EXPECT_GE(icon.x1, root.x1);
        EXPECT_GE(icon.y1, root.y1);
        EXPECT_LE(icon.x2, root.x2);
        EXPECT_LE(icon.y2, root.y2);
        EXPECT_LE(title.x2, root.x2);
        EXPECT_LE(title.y2, root.y2);
        if (config.header_layout == HeaderLayout::Top) {
            EXPECT_NEAR(icon.x1 + icon.x2, root.x1 + root.x2, 1);
            EXPECT_LT(icon.y2 + animation_inset(view.disc.size), title.y1);
            EXPECT_EQ(lv_obj_get_style_text_align(view.title, LV_PART_MAIN), LV_TEXT_ALIGN_CENTER);
        } else {
            EXPECT_EQ(icon.x1 - animation_inset(view.disc.size), root.x1 + 6);
            EXPECT_LT(icon.x2, title.x1);
            EXPECT_NEAR(icon.y1 + icon.y2, title.y1 + title.y2, 1);
            EXPECT_EQ(lv_obj_get_style_text_align(view.title, LV_PART_MAIN), LV_TEXT_ALIGN_LEFT);
        }
        EXPECT_LT(title.y2, request.y1);
        EXPECT_LT(request.y2, answer.y1);
        EXPECT_LT(request.x1, answer.x1);
        EXPECT_LE(answer.x2, root.x2);
        EXPECT_EQ(lv_obj_get_style_bg_opa(request_bubble, LV_PART_MAIN), LV_OPA_TRANSP);
        EXPECT_EQ(lv_obj_get_style_bg_opa(answer_bubble, LV_PART_MAIN), LV_OPA_COVER);
        EXPECT_GT(lv_obj_get_style_border_width(request_bubble, LV_PART_MAIN), 0);
        EXPECT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(answer_bubble, LV_PART_MAIN),
                                lv_obj_get_style_text_color(view.heard, LV_PART_MAIN)));
        lv_obj_delete(view.root);
    };

    for (const char* layout : {"left", "top"}) {
        check(layout, 132);
        check(layout, 189);
        check(layout, 300);
    }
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
    EXPECT_GE(view.disc.size, 18);
    lv_obj_update_layout(lv_screen_active());
    lv_area_t root, icon;
    lv_obj_get_coords(view.root, &root);
    lv_obj_get_coords(view.disc.fill, &icon);
    EXPECT_LE(icon.y2 + animation_inset(view.disc.size), root.y2);
    state.phase = Phase::Listening;
    ++state.revision;
    render(view, state, 2);
    EXPECT_STREQ(lv_label_get_text(view.title), "Listening...");
    state.phase = Phase::Complete;
    strcpy(state.response, "Yes. The kitchen window and the bedroom window are open.");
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
    lv_obj_update_layout(lv_screen_active());
    lv_area_t root, title;
    lv_obj_get_coords(view.root, &root);
    lv_obj_get_coords(view.title, &title);
    EXPECT_LE(title.x2, root.x2);
    EXPECT_LE(title.y2, root.y2);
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
    EXPECT_FALSE(lv_obj_has_flag(small.title, LV_OBJ_FLAG_HIDDEN));
    EXPECT_STREQ(lv_label_get_text(large.title), "Ask Home Assistant");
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
    for (auto layout : {HeaderLayout::Left, HeaderLayout::Top}) {
        Config config{};
        config.icon_pct = 100;
        config.header_layout = layout;
        View wide{}, compact{};
        create(wide, panel(14, 14, 440, 180), &config);
        create(compact, panel(14, 205, 132, 108), &config);
        lv_obj_update_layout(lv_screen_active());

        HaAssistSnapshot state;
        for (auto* view : {&wide, &compact}) {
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
                if (layout == HeaderLayout::Top) {
                    EXPECT_LT(bounds.y2, title.y1);
                } else {
                    EXPECT_LT(bounds.x2, title.x1);
                }
                EXPECT_EQ(title.y1, idle_title.y1);
            };
            state.phase = Phase::Listening;
            render(*view, state, 1000);
            render(*view, state, 2570);
            lv_obj_update_layout(lv_screen_active());
            check(view->disc.ripples[0]);
            check(view->disc.ripples[1]);
            if (view == &compact) capture(layout == HeaderLayout::Top ? "top-animation-clearance" : "left-animation-clearance");

            state.phase = Phase::Thinking;
            render(*view, state, 2600);
            lv_obj_update_layout(lv_screen_active());
            check(view->disc.arc);

            state.phase = Phase::Answering;
            render(*view, state, 2700);
            lv_obj_update_layout(lv_screen_active());
            check(view->disc.ripples[0]);
        }
        lv_obj_delete(wide.root);
        lv_obj_delete(compact.root);
    }
}

TEST_F(HaAssistView, StatusSymbolsFitSmallDiscsIndependentlyOfTextSize) {
    Config config{};
    config.icon_pct = 10;
    View view{};
    create(view, panel(20, 20, 300, 180), &config, &lv_font_montserrat_36);
    lv_obj_update_layout(lv_screen_active());
    HaAssistSnapshot state;
    for (Phase phase : {Phase::Idle, Phase::Preparing, Phase::Listening, Phase::Thinking,
                        Phase::Answering, Phase::Complete, Phase::Error}) {
        state.phase = phase;
        render(view, state, 1000);
        lv_obj_update_layout(lv_screen_active());
        lv_area_t disc;
        lv_obj_get_coords(view.disc.fill, &disc);
        const auto check = [&](lv_obj_t* icon) {
            if (lv_obj_has_flag(icon, LV_OBJ_FLAG_HIDDEN)) return;
            lv_area_t bounds;
            lv_obj_get_coords(icon, &bounds);
            EXPECT_GE(bounds.x1, disc.x1);
            EXPECT_GE(bounds.y1, disc.y1);
            EXPECT_LE(bounds.x2, disc.x2);
            EXPECT_LE(bounds.y2, disc.y2);
        };
        check(view.disc.icon);
        if (animated) for (auto* dot : view.disc.dots) check(dot);
    }
}

TEST_F(HaAssistView, AnchorsHeaderAndRequestWhilePlaceholdersFollowConversationReadiness) {
    Config config{};
    strcpy(config.labels[static_cast<unsigned>(Phase::Thinking)], "Checking your home");
    for (auto layout : {HeaderLayout::Left, HeaderLayout::Top}) {
        config.header_layout = layout;
        for (int width : {132, 400}) {
            View view{};
            create(view, panel(20, 20, width, 180), &config,
                   width == 132 ? &lv_font_montserrat_12 : &lv_font_montserrat_18);
            lv_obj_update_layout(lv_screen_active());
            HaAssistSnapshot state;
            auto* request = lv_obj_get_parent(view.heard);
            auto* answer = lv_obj_get_parent(view.reply);
            lv_area_t initial_icon{}, initial_title{}, initial_request{}, initial_answer{};
            const auto show = [&](Phase phase) {
                state.phase = phase;
                ++state.revision;
                render(view, state, 1000);
                lv_obj_update_layout(lv_screen_active());
                lv_area_t icon, title;
                lv_obj_get_coords(view.disc.fill, &icon);
                lv_obj_get_coords(view.title, &title);
                if (phase == Phase::Idle) {
                    initial_icon = icon;
                    initial_title = title;
                } else {
                    EXPECT_EQ(icon.x1, initial_icon.x1);
                    EXPECT_EQ(icon.y1, initial_icon.y1);
                    EXPECT_EQ(title.x1, initial_title.x1);
                    EXPECT_EQ(title.y1, initial_title.y1);
                    EXPECT_EQ(title.x2, initial_title.x2);
                }
            };
            show(Phase::Idle);
            EXPECT_TRUE(lv_obj_has_flag(request, LV_OBJ_FLAG_HIDDEN));
            EXPECT_TRUE(lv_obj_has_flag(answer, LV_OBJ_FLAG_HIDDEN));
            show(Phase::Preparing);
            EXPECT_TRUE(lv_obj_has_flag(request, LV_OBJ_FLAG_HIDDEN));
            show(Phase::Listening);
            EXPECT_TRUE(lv_obj_has_flag(request, LV_OBJ_FLAG_HIDDEN));
            EXPECT_TRUE(lv_obj_has_flag(answer, LV_OBJ_FLAG_HIDDEN));
            show(Phase::Thinking);
            EXPECT_FALSE(lv_obj_has_flag(request, LV_OBJ_FLAG_HIDDEN));
            EXPECT_STREQ(lv_label_get_text(view.heard), "...");
            EXPECT_TRUE(lv_obj_has_flag(answer, LV_OBJ_FLAG_HIDDEN));
            lv_obj_get_coords(request, &initial_request);
            const int area_width = width - (width < 190 ? 12 : 16);
            EXPECT_GE(lv_area_get_width(&initial_request), area_width / 2);
            EXPECT_EQ(lv_obj_get_style_text_align(view.heard, LV_PART_MAIN), LV_TEXT_ALIGN_CENTER);
            if (width == 400) capture(layout == HeaderLayout::Top ? "top-request-pending" : "left-request-pending");
            strcpy(state.transcript, "Kitchen light?");
            show(Phase::Thinking);
            EXPECT_STREQ(lv_label_get_text(view.heard), state.transcript);
            EXPECT_FALSE(lv_obj_has_flag(answer, LV_OBJ_FLAG_HIDDEN));
            EXPECT_STREQ(lv_label_get_text(view.reply), "...");
            lv_obj_get_coords(answer, &initial_answer);
            EXPECT_GE(lv_area_get_width(&initial_answer), area_width * 65 / 100);
            const int line = lv_obj_get_style_text_font(view.reply, LV_PART_MAIN)->line_height;
            EXPECT_GE(lv_area_get_height(&initial_answer), 2 * line + 10);
            lv_area_t dots;
            lv_obj_get_coords(view.reply, &dots);
            EXPECT_NEAR(dots.y1 + dots.y2, initial_answer.y1 + initial_answer.y2, 1);
            EXPECT_EQ(lv_obj_get_style_text_align(view.reply, LV_PART_MAIN), LV_TEXT_ALIGN_CENTER);
            if (width == 400) capture(layout == HeaderLayout::Top ? "top-answer-pending" : "left-answer-pending");
            strcpy(state.response, "It's on.");
            show(Phase::Answering);
            EXPECT_STREQ(lv_label_get_text(view.reply), state.response);
            show(Phase::Complete);
            lv_area_t final_request, final_answer;
            lv_obj_get_coords(request, &final_request);
            lv_obj_get_coords(answer, &final_answer);
            EXPECT_EQ(final_request.x1, initial_request.x1);
            EXPECT_EQ(final_request.y1, initial_request.y1);
            if (width == 400) {
                EXPECT_EQ(final_request.x2, initial_request.x2);
            }
            EXPECT_EQ(final_request.y2, initial_request.y2);
            EXPECT_EQ(final_answer.x1, initial_answer.x1);
            EXPECT_EQ(final_answer.y1, initial_answer.y1);
            EXPECT_EQ(final_answer.x2, initial_answer.x2);
            EXPECT_EQ(final_answer.y2, initial_answer.y2);
            EXPECT_EQ(lv_obj_get_style_text_align(view.heard, LV_PART_MAIN), LV_TEXT_ALIGN_LEFT);
            EXPECT_EQ(lv_obj_get_style_text_align(view.reply, LV_PART_MAIN), LV_TEXT_ALIGN_LEFT);
            EXPECT_GE(lv_obj_get_x(view.reply), width < 190 ? 8 : 12);
            EXPECT_GE(lv_obj_get_y(view.reply), width < 190 ? 6 : 8);
            if (width == 400) capture(layout == HeaderLayout::Top ? "top-short-reply" : "left-short-reply");
            show(Phase::Error);
            lv_obj_delete(view.root);
        }
    }
}

TEST_F(HaAssistView, SpeechRevealKeepsFullAnswerBubbleGeometry) {
    View view{};
    create(view, panel(20, 20, 400, 180));
    lv_obj_update_layout(lv_screen_active());
    HaAssistSnapshot state;
    state.phase = Phase::Answering;
    state.awaiting_speech = true;
    strcpy(state.transcript, "Are any windows open?");
    strcpy(state.response, "Yes. The kitchen window and the upstairs bedroom window are open. "
                           "Close both before switching on the heating.");
    render(view, state, 1000);
    lv_obj_update_layout(lv_screen_active());
    lv_area_t initial_request, initial_answer;
    lv_obj_get_coords(lv_obj_get_parent(view.heard), &initial_request);
    lv_obj_get_coords(lv_obj_get_parent(view.reply), &initial_answer);
    EXPECT_FALSE(lv_obj_has_flag(lv_obj_get_parent(view.reply), LV_OBJ_FLAG_HIDDEN));
    EXPECT_STREQ(lv_label_get_text(view.reply), animated ? "..." : state.response);
    state.awaiting_speech = false;
    state.playing = true;
    state.playback_started_at = 1000;
    ++state.revision;
    for (uint32_t now : {1500u, 3500u, 6000u}) {
        render(view, state, now);
        lv_obj_update_layout(lv_screen_active());
        lv_area_t request, answer;
        lv_obj_get_coords(lv_obj_get_parent(view.heard), &request);
        lv_obj_get_coords(lv_obj_get_parent(view.reply), &answer);
        EXPECT_EQ(request.x1, initial_request.x1);
        EXPECT_EQ(request.y1, initial_request.y1);
        EXPECT_EQ(request.x2, initial_request.x2);
        EXPECT_EQ(request.y2, initial_request.y2);
        EXPECT_EQ(answer.x1, initial_answer.x1);
        EXPECT_EQ(answer.y1, initial_answer.y1);
        EXPECT_EQ(answer.x2, initial_answer.x2);
        EXPECT_EQ(answer.y2, initial_answer.y2);
        EXPECT_EQ(lv_obj_get_style_text_align(view.reply, LV_PART_MAIN), LV_TEXT_ALIGN_LEFT);
        EXPECT_GE(lv_obj_get_y(view.reply), 5);
        EXPECT_EQ(lv_obj_get_height(view.reply),
                  lv_obj_get_height(lv_obj_get_parent(view.reply)) - 2 * lv_obj_get_y(view.reply));
    }
    if (animated) {
        EXPECT_STRNE(lv_label_get_text(view.reply), state.response);
    }
}

TEST_F(HaAssistView, NaturalBubbleHeightsPrioritizeAnswersAcrossMessageLengths) {
    struct Conversation {
        const char* name;
        const char* request;
        const char* answer;
    };
    const Conversation conversations[] = {
        {"short", "Kitchen light?", "It's on."},
        {"medium", "Are any windows open?", "Yes. The kitchen window is open."},
        {"long-answer", "What's the house status?",
         "The kitchen and bedroom windows are open. The front door is locked, "
         "the living room is 21 degrees, and the upstairs lights are off. "
         "Close both windows before switching on the heating."},
        {"long-request",
         "Please check all the downstairs windows and the upstairs bedroom window "
         "and tell me whether any of them are still open.", "No. All windows are closed."},
        {"both-long",
         "Before I leave for work, check the windows, doors, lights and heating, "
         "and tell me if there is anything I should take care of.",
         "The front door is locked and the heating is off. The kitchen window is "
         "still open, and the hallway and bedroom lights are on. Close the kitchen "
         "window and switch off those lights before you leave."},
    };
    for (const auto& conversation : conversations) {
        for (bool large : {false, true}) {
            View views[3]{};
            const int positions[3][4] = {{14, 14, 132, 115}, {158, 14, 308, 115}, {58, 146, 364, 156}};
            const int count = large ? 1 : 3;
            lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(HAS_LVGL_EPAPER ? 0xffffff : 0x11161c), 0);
            for (int i = 0; i < count; ++i) {
                const auto* p = positions[i];
                auto* surface = large ? panel(10, 14, 460, 292) : panel(p[0], p[1], p[2], p[3]);
                lv_obj_set_style_bg_color(surface, lv_color_hex(HAS_LVGL_EPAPER ? 0xffffff : 0x20262e), 0);
                lv_obj_set_style_border_width(surface, 1, 0);
                lv_obj_set_style_border_color(surface, lv_color_hex(HAS_LVGL_EPAPER ? 0 : 0x4c5560), 0);
                lv_obj_set_style_text_font(surface, large || i == 2 ? &lv_font_montserrat_18 : &lv_font_montserrat_12, 0);
                create(views[i], surface);
            }
            lv_obj_update_layout(lv_screen_active());
            HaAssistSnapshot state;
            state.phase = Phase::Complete;
            strcpy(state.transcript, conversation.request);
            strcpy(state.response, conversation.answer);
            for (int i = 0; i < count; ++i) render(views[i], state, 3500);
            lv_obj_update_layout(lv_screen_active());
            for (int i = 0; i < count; ++i) {
                const auto& view = views[i];
                lv_area_t root, icon, title, request, answer;
                lv_obj_get_coords(view.root, &root);
                lv_obj_get_coords(view.disc.fill, &icon);
                lv_obj_get_coords(view.title, &title);
                auto* request_bubble = lv_obj_get_parent(view.heard);
                auto* answer_bubble = lv_obj_get_parent(view.reply);
                EXPECT_FALSE(lv_obj_has_flag(request_bubble, LV_OBJ_FLAG_HIDDEN));
                EXPECT_FALSE(lv_obj_has_flag(answer_bubble, LV_OBJ_FLAG_HIDDEN));
                lv_obj_get_coords(request_bubble, &request);
                lv_obj_get_coords(answer_bubble, &answer);
                EXPECT_LT(title.y2, request.y1);
                EXPECT_LT(request.y2, answer.y1);
                EXPECT_LT(request.x1, answer.x1);
                const bool dense = lv_area_get_width(&root) < 190 || lv_area_get_height(&root) < 140;
                const int gap = dense ? 4 : 6;
                const int body_top = LV_MAX(title.y2, icon.y2 + animation_inset(view.disc.size)) + gap + 1;
                EXPECT_NEAR(request.y1, body_top, 1);
                const auto* font = lv_obj_get_style_text_font(view.reply, LV_PART_MAIN);
                const int line = font->line_height;
                EXPECT_LE(lv_obj_get_height(view.heard), 2 * line);
                for (const auto* bounds : {&request, &answer}) {
                    EXPECT_GE(bounds->x1, root.x1);
                    EXPECT_GE(bounds->y1, root.y1);
                    EXPECT_LE(bounds->x2, root.x2);
                    EXPECT_LE(bounds->y2, root.y2);
                    EXPECT_LE(lv_area_get_width(bounds), lv_area_get_width(&root) * 9 / 10);
                }
                if (large) {
                    EXPECT_GE(lv_obj_get_height(view.reply),
                              line_count(state.response, font, lv_obj_get_width(view.reply)) * line);
                }
                if (!strcmp(conversation.name, "short")) {
                    EXPECT_EQ(lv_obj_get_height(view.heard), line);
                    EXPECT_EQ(lv_obj_get_height(view.reply), (large ? 2 : 1) * line);
                }
                if (!strcmp(conversation.name, "both-long")) {
                    EXPECT_EQ(lv_obj_get_height(view.heard), (large ? 2 : 1) * line);
                    if (large) {
                        EXPECT_GT(lv_obj_get_height(view.reply), line);
                    }
                }
            }
            capture(std::string("chat-") + conversation.name + (large ? "-large" : ""));
            lv_obj_clean(lv_screen_active());
        }
    }
}
} // namespace
