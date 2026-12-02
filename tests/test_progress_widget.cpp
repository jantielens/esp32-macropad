#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <vector>
#include "widgets/progress_widget.cpp"

void widget_register(const WidgetType*) {}
static bool fail_icon_allocation;
static unsigned icon_allocations, icon_frees, icon_lookups;
static lv_image_dsc_t test_icons[MAX_WIDGET_BINDINGS]{};
bool psramFound() { return false; }
void* heap_caps_malloc(size_t size, uint32_t caps) {
    EXPECT_EQ(caps, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (fail_icon_allocation) return nullptr;
    ++icon_allocations;
    return malloc(size);
}
void heap_caps_free(void* memory) {
    if (memory) ++icon_frees;
    free(memory);
}
uint32_t pad_widget_icon_render_key(JsonObjectConst, JsonObjectConst, uint8_t, unsigned, unsigned) {
    return 1;
}
void icon_store_build_option_key(uint8_t page, const char* layer, uint8_t col, uint8_t row,
                                 uint8_t slot, char* output, size_t size) {
    snprintf(output, size, "pad_%u_%s_%u_%u_opt_%u", page, layer, col, row, slot);
}
bool icon_store_lookup(const char* key, IconRef* ref) {
    ++icon_lookups;
    const unsigned slot = key[strlen(key) - 1] - '1';
    if (slot >= MAX_WIDGET_BINDINGS || !test_icons[slot].data) return false;
    ref->dsc = &test_icons[slot];
    ref->kind = ICON_KIND_MONO;
    return true;
}
extern "C" void* __real_lv_malloc_core(size_t size);
static size_t fail_allocation_size;
static size_t allocation_calls;
extern "C" void* __wrap_lv_malloc_core(size_t size) {
    ++allocation_calls;
    if (fail_allocation_size && size == fail_allocation_size) return nullptr;
    return __real_lv_malloc_core(size);
}
#if HAS_LVGL_EPAPER
int display_manager_get_presentation_mode() { return 0; }
#endif

using namespace progress_widget;
static const char* bound_value;

class ProgressWidget : public testing::Test {
protected:
    static constexpr int width = 192, height = 160;
    std::array<uint8_t, width * height * 3> buffer{}, pixels{};
    lv_display_t* display = nullptr;
    lv_obj_t* button = nullptr;
    WidgetConfig config{};
    WidgetState runtime{};
    ScreenButtonConfig source{};
    JsonDocument json;
    bool created = false;

    void SetUp() override {
        fail_icon_allocation = false;
        icon_allocations = icon_frees = icon_lookups = 0;
        for (auto& icon : test_icons) icon = {};
        static bool initialized = false;
        if (!initialized) { lv_init(); initialized = true; }
        display = lv_display_create(width, height);
        lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
        lv_display_set_buffers(display, buffer.data(), nullptr, buffer.size(), LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_user_data(display, this);
        lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t* area, uint8_t* data) {
            auto* self = static_cast<ProgressWidget*>(lv_display_get_user_data(d));
            const int stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB888);
            for (int y = area->y1; y <= area->y2; ++y)
                memcpy(self->pixels.data() + (y * width + area->x1) * 3,
                       data + (y - area->y1) * stride, lv_area_get_width(area) * 3);
            lv_display_flush_ready(d);
        });
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x102030), 0);
        button = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, width, height);
        lv_obj_set_style_text_color(button, lv_color_hex(0xffffff), 0);
        lv_obj_update_layout(button);
    }

    void TearDown() override {
        fail_allocation_size = 0;
        if (created) progress_widget_type.destroyUI(&runtime);
        progress_widget_type.releaseConfig(config.data);
        EXPECT_EQ(icon_allocations, icon_frees);
        lv_display_delete(display);
    }

    void create() {
        ASSERT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
        progress_widget_type.releaseConfig(config.data);
        ASSERT_TRUE(progress_widget_type.parseOwnedConfig(json.as<JsonObject>(), config.data));
        for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
            strlcpy(config.data_binding[i], json[value_fields[i]] | "", sizeof(config.data_binding[i]));
        progress_widget_type.createUI(button, &config, &source, nullptr, nullptr, &runtime);
        created = true;
        progress_widget_type.attachIcons(&runtime, 0, false, 0, 0);
        tick(0);
    }

    void tick(uint32_t elapsed) {
        lv_tick_inc(elapsed);
        progress_widget_type.tick(button, &config, &runtime);
    }

    State& state() { return *reinterpret_cast<State*>(runtime.data); }
    Config& settings() { return *reinterpret_cast<Config*>(config.data); }
    auto render() { lv_refr_now(display); return pixels; }
    uint32_t rgb(int x, int y) const {
        const size_t pixel = (y * width + x) * 3;
        return (uint32_t(pixels[pixel + 2]) << 16) | (uint32_t(pixels[pixel + 1]) << 8) | pixels[pixel];
    }
    void save_preview(const char* name, const std::array<uint8_t, width * height * 3>& image) {
        const char* directory = getenv("PROGRESS_WIDGET_PREVIEW_DIR");
        if (!directory) return;
        const std::string path = std::string(directory) + "/" + name +
            (HAS_LVGL_EPAPER ? "-mono.ppm" : "-color.ppm");
        std::ofstream file(path, std::ios::binary);
        ASSERT_TRUE(file.is_open()) << path;
        file << "P6\n" << width << " " << height << "\n255\n";
        for (size_t i = 0; i < image.size(); i += 3) {
            const unsigned intensity = 299u * image[i + 2] + 587u * image[i + 1] + 114u * image[i];
            const char mono = intensity >= 128000 ? static_cast<char>(255) : 0;
            const char rgb[] = {
                HAS_LVGL_EPAPER ? mono : static_cast<char>(image[i + 2]),
                HAS_LVGL_EPAPER ? mono : static_cast<char>(image[i + 1]),
                HAS_LVGL_EPAPER ? mono : static_cast<char>(image[i])
            };
            file.write(rgb, sizeof(rgb));
        }
        ASSERT_TRUE(file.good()) << path;
    }
};

TEST_F(ProgressWidget, MaterialIconsUseSeriesColorsAndClipFractionalBoundaries) {
    std::array<uint8_t, 16 * 16 * 4> artwork[2]{};
    for (unsigned series = 0; series < 2; ++series) {
        for (unsigned y = 0; y < 16; ++y) {
            for (unsigned x = 0; x < 16; ++x) {
                const unsigned pixel = (y * 16 + x) * 4;
                artwork[series][pixel] = artwork[series][pixel + 1] = artwork[series][pixel + 2] = 255;
                artwork[series][pixel + 3] = (series ? y >= 8 : y < 8) ? 255 : 0;
            }
        }
        auto& icon = test_icons[series];
        icon.header.magic = LV_IMAGE_HEADER_MAGIC;
        icon.header.cf = LV_COLOR_FORMAT_ARGB8888;
        icon.header.w = icon.header.h = 16;
        icon.header.stride = 16 * 4;
        icon.data = artwork[series].data();
        icon.data_size = artwork[series].size();
        json[icon_fields[series]]["source_id"] = "s_0123456789abcdef01234567";
        json[icon_fields[series]]["catalog_id"] = "material-symbols:favorite";
        json[icon_fields[series]]["kind"] = "mono";
    }
    json["widget_progress_units"] = 1;
    json["widget_progress_max"] = 1;
    json["widget_data_binding"] = "0.5";
    json["widget_data_binding_2"] = "0.5";
    json["widget_progress_active_color"] = "#ff0000";
    json["widget_progress_active_color_2"] = "#00ff00";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_anim_ms"] = 0;
    create();
    ASSERT_TRUE(state().valid) << state().error;
    render();
    const int left = state().left + state().cell_w / 4;
    const int right = state().left + state().cell_w * 3 / 4;
    const int top = state().top + state().cell_h / 4;
    const int bottom = state().top + state().cell_h * 3 / 4;
    EXPECT_GE(rgb(left, top) >> 16, 250u);
    EXPECT_EQ(rgb(left, top) & 0xffff, 0u);
    EXPECT_GE((rgb(right, bottom) >> 8) & 0xff, 250u);
    EXPECT_EQ(rgb(right, bottom) & 0xff00ff, 0u);
    EXPECT_EQ(rgb(right, top), 0x102030u);
    EXPECT_EQ(rgb(left, bottom), 0x102030u);
    const unsigned lookups = icon_lookups;
    tick(500);
    render();
    EXPECT_EQ(icon_lookups, lookups) << "Binding updates must not reload icon assets";

    settings().partial = Partial::Whole;
    lv_obj_invalidate(state().object);
    render();
    EXPECT_GE(rgb(right, top) >> 16, 250u) << "Whole ties use the earlier series' entire icon";
    EXPECT_EQ(rgb(right, bottom), 0x102030u);
    strlcpy(config.data_binding[0], "0.25", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "0.75", sizeof(config.data_binding[1]));
    tick(0);
    render();
    EXPECT_GE((rgb(left, bottom) >> 8) & 0xff, 250u);
    EXPECT_EQ(rgb(left, top), 0x102030u);

    strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "0", sizeof(config.data_binding[1]));
    settings().inactive = Inactive::Filled;
    settings().inactive_size = 100;
    strlcpy(settings().inactive_color, "#ffffff", sizeof(settings().inactive_color));
    tick(0);
    render();
    EXPECT_EQ(rgb(left, bottom), 0xffffffu) << "Inactive positions keep the shared circle";

    settings().effect = Effect::Flip;
    settings().duration = 400;
    settings().partial = Partial::Fill;
    strlcpy(config.data_binding[0], "1", sizeof(config.data_binding[0]));
    tick(0);
    tick(300);
    if (state().motion) {
        render();
        EXPECT_GE(rgb(state().left + state().cell_w / 2,
                      state().top + state().cell_h / 8) >> 16, 250u)
            << "Flip compresses icon width without shrinking its height";
    }
    test_icons[0].data = nullptr;
    progress_widget_type.attachIcons(&runtime, 0, true, 0, 0);
    tick(0);
    EXPECT_FALSE(state().valid);
    EXPECT_STREQ(state().error, "Progress icon unavailable");
    test_icons[0].data = artwork[0].data();
    progress_widget_type.attachIcons(&runtime, 0, true, 0, 0);
    tick(0);
    EXPECT_TRUE(state().valid);
}

TEST_F(ProgressWidget, IconResourcesRetainOwnershipAndPreserveSparseSeriesSlots) {
    json["widget_progress_icon_4"]["source_id"] = "s_0123456789abcdef01234567";
    json["widget_progress_icon_4"]["catalog_id"] = "material-symbols:favorite";
    json["widget_progress_icon_4"]["kind"] = "mono";
    ASSERT_TRUE(progress_widget_type.parseOwnedConfig(json.as<JsonObject>(), config.data));
    Config copy = settings();
    progress_widget_type.retainConfig(reinterpret_cast<uint8_t*>(&copy));
    progress_widget_type.releaseConfig(config.data);
    EXPECT_EQ(icon_frees, 0u);
    unsigned visited = 0;
    progress_widget_type.visitResources(reinterpret_cast<uint8_t*>(&copy),
        [](WidgetResourceKind kind, const char* field, uint8_t slot, const char* value, void* context) {
            if (kind != WidgetResourceKind::MonoIcon) return;
            EXPECT_STREQ(field, "widget_progress_icon_4");
            EXPECT_EQ(slot, 4);
            EXPECT_STREQ(value, "s_0123456789abcdef01234567");
            ++*static_cast<unsigned*>(context);
        }, &visited);
    EXPECT_EQ(visited, 1u);
    visited = 0;
    progress_widget_type.visitIconMetadata(json.as<JsonObject>(),
        [](uint8_t slot, JsonObjectConst icon, void* context) {
            EXPECT_EQ(slot, 4);
            EXPECT_STREQ(icon["catalog_id"], "material-symbols:favorite");
            ++*static_cast<unsigned*>(context);
        }, &visited);
    EXPECT_EQ(visited, 1u);
    progress_widget_type.releaseConfig(reinterpret_cast<uint8_t*>(&copy));
    EXPECT_EQ(icon_frees, 1u);
}

TEST_F(ProgressWidget, IconValidationAndPsramFailuresAreExplicit) {
    json["widget_progress_icon"]["source_id"] = "s_0123456789abcdef01234567";
    json["widget_progress_icon"]["catalog_id"] = "noto:red-heart";
    json["widget_progress_icon"]["kind"] = "color";
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_icon"]["catalog_id"] = "material-symbols:favorite";
    json["widget_progress_icon"]["kind"] = "mono";
    ASSERT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    fail_icon_allocation = true;
    EXPECT_FALSE(progress_widget_type.parseOwnedConfig(json.as<JsonObject>(), config.data));
    EXPECT_EQ(settings().icons, nullptr);
    fail_icon_allocation = false;
    ASSERT_TRUE(progress_widget_type.parseOwnedConfig(json.as<JsonObject>(), config.data));
    fail_icon_allocation = true;
    progress_widget_type.createUI(button, &config, &source, nullptr, nullptr, &runtime);
    created = true;
    EXPECT_EQ(state().object, nullptr);
    EXPECT_EQ(state().icons, nullptr);
}

TEST_F(ProgressWidget, ScaleAutomaticallyChoosesOrdinaryOrDivergingProgress) {
    struct Example { int minimum, maximum, value; bool diverging; double target, negative; };
    const Example examples[] = {
        {0, 100, 25, false, 5, 0},
        {20, 100, 40, false, 5, 0},
        {-60, 60, 12, true, 12, 10},
        {-60, 60, -12, true, 10, 8},
        {-60, -10, -35, false, 10, 0},
        {-60, 0, -30, false, 10, 0}
    };
    json["widget_progress_units"] = 20;
    for (const auto& example : examples) {
        SCOPED_TRACE(std::to_string(example.minimum) + ".." + std::to_string(example.maximum));
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json["widget_progress_min"] = example.minimum;
        json["widget_progress_max"] = example.maximum;
        json["widget_data_binding"] = std::to_string(example.value);
        create();
        ASSERT_TRUE(state().valid);
        EXPECT_EQ(state().diverging, example.diverging);
        EXPECT_NEAR(state().target, example.target, 1e-6);
        EXPECT_NEAR(state().negative_target, example.negative, 1e-6);
    }
}

TEST_F(ProgressWidget, BoundMaximumSwitchesInterpretationAndRecoversWithoutStaleAnimation) {
    ASSERT_TRUE(binding_template_register("progress_range", [](const char*, char* out, size_t size) {
        if (!bound_value) return BINDING_RESOLVER_UNAVAILABLE;
        strlcpy(out, bound_value, size);
        return BINDING_RESOLVER_RESOLVED;
    }, nullptr, {1, 1, 1, 1, BINDING_VALIDATION_STANDARD, true}));
    json["widget_progress_min"] = -60;
    json["widget_progress_max"] = "[progress_range:value]";
    json["widget_progress_units"] = 20;
    json["widget_data_binding"] = "-35";
    bound_value = "-10";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_FALSE(state().diverging);
    EXPECT_EQ(state().target, 10);
    bound_value = "0";
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_FALSE(state().diverging);
    EXPECT_NEAR(state().target, 25.0 / 3, 1e-6);
    bound_value = "60";
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_TRUE(state().diverging);
    EXPECT_EQ(state().target, 10);
    EXPECT_NEAR(state().negative_target, 25.0 / 6, 1e-6);
    EXPECT_EQ(state().motion, nullptr);
    bound_value = nullptr;
    tick(0);
    EXPECT_FALSE(state().valid);
    bound_value = "-10";
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_FALSE(state().diverging);
    EXPECT_EQ(state().target, 10);
    EXPECT_EQ(state().negative_target, 0);
    EXPECT_EQ(state().motion, nullptr);
    EXPECT_FALSE(state().negative_colors.running);
}

TEST_F(ProgressWidget, BoundMinimumEnforcesSignedStackOrderAndInversionRulesAtRuntime) {
    ASSERT_TRUE(binding_template_register("progress_min", [](const char*, char* out, size_t size) {
        if (!bound_value) return BINDING_RESOLVER_UNAVAILABLE;
        strlcpy(out, bound_value, size);
        return BINDING_RESOLVER_RESOLVED;
    }, nullptr, {1, 1, 1, 1, BINDING_VALIDATION_STANDARD, true}));
    json["widget_progress_min"] = "[progress_min:value]";
    json["widget_progress_max"] = 60;
    json["widget_data_binding"] = "12";
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        SCOPED_TRACE(scenario);
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json["widget_data_binding_2"] = scenario == 0 ? "-6" : "";
        json["widget_progress_order"] = scenario == 1 ? "random" : "rows";
        json["widget_progress_invert"] = scenario == 2;
        bound_value = scenario == 0 ? "-60" : "0";
        create();
        ASSERT_TRUE(state().valid);
        const auto initial = render();
        bound_value = scenario == 0 ? "0" : "-60";
        tick(0);
        EXPECT_FALSE(state().valid);
        bound_value = scenario == 0 ? "-60" : "0";
        tick(0);
        ASSERT_TRUE(state().valid);
        EXPECT_EQ(state().diverging, scenario == 0);
        EXPECT_EQ(render(), initial);
        EXPECT_EQ(state().motion, nullptr);
    }
}

TEST_F(ProgressWidget, DivergingValidationKeepsOrdinaryStackRulesAndRejectsAmbiguousOrders) {
    json["widget_data_binding_2"] = "-0.6";
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_min"] = -3;
    json["widget_progress_max"] = 3;
    json["widget_data_binding"] = "0.4";
    json["widget_data_binding_2"] = "-0.6";
    EXPECT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_invert"] = true;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_invert"] = false;
    json["widget_progress_order"] = "random";
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_order"] = "columns";
    EXPECT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_min"] = 0;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json.clear();
    json["widget_progress_ref_1_value"] = "bad";
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_ref_1_value"] = "";
    json["widget_progress_order"] = "random";
    EXPECT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_ref_1_value"] = 0;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_order"] = "rows";
    json["widget_progress_ref_1_pattern"] = 3;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
}

TEST_F(ProgressWidget, DivergingGridUsesTheSameStartingEdgeForBothSignsAndTheirReferences) {
    json["widget_progress_min"] = -60;
    json["widget_progress_max"] = 60;
    json["widget_progress_units"] = 120;
    json["widget_progress_columns"] = 10;
    json["widget_progress_shape"] = "circle";
    json["widget_progress_match_spacing"] = false;
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#2196F3";
    json["widget_progress_active_color_3"] = "#9C27B0";
    json["widget_data_binding"] = "2";
    json["widget_data_binding_2"] = "4";
    json["widget_progress_ref_1_value"] = "0";
    json["widget_progress_ref_1_color"] = "#FFFFFF";
    json["widget_progress_ref_2_color"] = "#00FFFF";
    json["widget_anim_ms"] = 0;
    for (const char* order : {"rows", "columns"}) {
        const bool rows_order = !strcmp(order, "rows");
        const char* negative = rows_order ? "-12" : "-14";
        json["widget_progress_order"] = order;
        json["widget_data_binding_3"] = negative;
        json["widget_progress_ref_2_value"] = negative;
        for (const char* origin : origins) {
            SCOPED_TRACE(std::string(order) + " " + origin);
            if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
            json["widget_progress_origin"] = origin;
            create();
            ASSERT_TRUE(state().valid);
            const auto image = render();
            const int dx = state().cell_w + state().gap_x, dy = state().cell_h + state().gap_y;
            const bool right = settings().origin == Origin::TopRight || settings().origin == Origin::BottomRight;
            const bool bottom = settings().origin == Origin::BottomLeft || settings().origin == Origin::BottomRight;
            auto color = [&](int col, int row) {
                return rgb(state().left + col * dx + state().cell_w / 2,
                           state().top + row * dy + state().cell_h / 2);
            };
            const int first = rows_order ? (right ? 9 : 0) : (bottom ? 11 : 0);
            const int step = rows_order ? (right ? -1 : 1) : (bottom ? -1 : 1);
            const int positive_lane = rows_order ? (bottom ? 5 : 6) : (right ? 4 : 5);
            const int negative_lane = rows_order ? (bottom ? 7 : 4) : (right ? 6 : 3);
            auto lane_color = [&](int offset, int lane) {
                return rows_order ? color(first + offset * step, lane) : color(lane, first + offset * step);
            };
            EXPECT_EQ(lane_color(0, positive_lane), 0xFF9800u);
            EXPECT_EQ(lane_color(2, positive_lane), 0x2196F3u);
            EXPECT_EQ(lane_color(0, negative_lane), 0x9C27B0u);
            EXPECT_EQ(lane_color(1, negative_lane), 0x9C27B0u);
            EXPECT_NE(lane_color(rows_order ? 9 : 11, negative_lane), 0x9C27B0u);
            if (rows_order) {
                const int x = state().left + (right ? 8 : 2) * dx - state().gap_x / 2;
                const int y = state().top + negative_lane * dy + state().cell_h / 2;
                EXPECT_EQ(rgb(x, y), 0x00FFFFu);
            } else {
                const int x = state().left + negative_lane * dx + state().cell_w / 2;
                const int y = state().top + (bottom ? 10 : 2) * dy - state().gap_y / 2;
                EXPECT_EQ(rgb(x, y), 0x00FFFFu);
            }
            const std::string name = std::string("same-edge-") + order + "-" + origin;
            save_preview(name.c_str(), image);
        }
    }
}

TEST_F(ProgressWidget, NegativeGridStaggerFollowsTheStartingEdgeAndReversesOnDecrease) {
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) return;
    json["widget_progress_min"] = -60;
    json["widget_progress_max"] = 60;
    json["widget_progress_units"] = 120;
    json["widget_progress_columns"] = 10;
    json["widget_progress_origin"] = "bottom_left";
    json["widget_progress_stagger_ms"] = 400;
    create();
    ASSERT_TRUE(state().valid);
    strlcpy(config.data_binding[0], "-12", sizeof(config.data_binding[0]));
    tick(0);
    ASSERT_NE(state().motion, nullptr);
    EXPECT_EQ(state().motion[50].delay, 0);
    EXPECT_EQ(state().motion[41].delay, 400);
    tick(1000);
    strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(state().motion[41].delay, 0);
    EXPECT_EQ(state().motion[50].delay, 400);
}

TEST_F(ProgressWidget, DivergingStacksEachSignWithoutNettingAndClipsEachSideInSeriesOrder) {
    json["widget_progress_min"] = -3;
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 60;
    json["widget_progress_columns"] = 5;
    json["widget_progress_origin"] = "bottom_left";
    json["widget_progress_shape"] = "block";
    json["widget_data_binding"] = "0.14";
    json["widget_data_binding_2"] = "0.26";
    json["widget_data_binding_3"] = "-0.75";
    json["widget_data_binding_4"] = "-0.25";
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#F44336";
    json["widget_progress_active_color_3"] = "#4CAF50";
    json["widget_progress_active_color_4"] = "#2196F3";
    json["widget_anim_ms"] = 0;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_DOUBLE_EQ(state().zero, 30);
    EXPECT_NEAR(state().target, 34, 1e-5);
    EXPECT_NEAR(state().negative_target, 20, 1e-5);
    render();
    auto unit_color = [&](unsigned rank) {
        const unsigned slot = state().slots[rank];
        return rgb(state().left + slot % state().columns * (state().cell_w + state().gap_x) + state().cell_w / 2,
                   state().top + slot / state().columns * (state().cell_h + state().gap_y) + state().cell_h / 2);
    };
    EXPECT_EQ(unit_color(30), 0xFF9800u);
    EXPECT_EQ(unit_color(33), 0xF44336u);
    EXPECT_EQ(unit_color(29), 0x4CAF50u);
    EXPECT_EQ(unit_color(20), 0x4CAF50u);
    EXPECT_EQ(unit_color(24), 0x2196F3u);
    strlcpy(config.data_binding[0], "1e308", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[2], "-1e308", sizeof(config.data_binding[2]));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().target, 60);
    EXPECT_EQ(state().negative_target, 0);
    render();
    EXPECT_EQ(unit_color(59), 0xFF9800u);
    EXPECT_EQ(unit_color(0), 0x4CAF50u);
    strlcpy(config.data_binding[2], "unavailable", sizeof(config.data_binding[2]));
    tick(0);
    EXPECT_FALSE(state().valid);
    strlcpy(config.data_binding[2], "-1", sizeof(config.data_binding[2]));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().motion, nullptr);
}

TEST_F(ProgressWidget, AsymmetricZeroSharesAUnitWithoutRoundingOrOverlappingSigns) {
    json["widget_progress_min"] = -1;
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 6;
    json["widget_progress_columns"] = 3;
    json["widget_progress_shape"] = "block";
    json["widget_progress_partial"] = "fill";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#4CAF50";
    json["widget_data_binding"] = "0.2";
    json["widget_data_binding_2"] = "-0.8";
    json["widget_anim_ms"] = 0;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_DOUBLE_EQ(state().zero, 1.5);
    EXPECT_NEAR(state().target, 1.8, 1e-6);
    EXPECT_NEAR(state().negative_target, 0.3, 1e-6);
    render();
    const int x = state().left + state().cell_w + state().gap_x;
    const int y = state().top + state().cell_h / 2;
    EXPECT_EQ(rgb(x + state().cell_w / 10, y), 0x4CAF50u);
    EXPECT_EQ(rgb(x + state().cell_w / 3, y), 0x102030u);
    EXPECT_EQ(rgb(x + state().cell_w * 2 / 3, y), 0xFF9800u);
    strlcpy(settings().minimum, "-3", sizeof(settings().minimum));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().zero, 3);
    EXPECT_EQ(state().motion, nullptr);
}

TEST_F(ProgressWidget, DivergingRaggedGridPreservesFractionalZeroWithoutOverlappingSigns) {
    json["widget_progress_min"] = -2;
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 17;
    json["widget_progress_columns"] = 5;
    json["widget_progress_shape"] = "block";
    json["widget_progress_partial"] = "fill";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#4CAF50";
    json["widget_data_binding"] = "0.2";
    json["widget_data_binding_2"] = "-0.4";
    json["widget_anim_ms"] = 0;
    const unsigned first_slots[2][4] = {{5, 9, 10, 14}, {1, 2, 16, 12}};
    const unsigned second_slots[2][4] = {{6, 8, 11, 13}, {6, 3, 11, 13}};
    for (unsigned order = 0; order < 2; ++order) {
        json["widget_progress_order"] = order ? "columns" : "rows";
        for (unsigned origin = 0; origin < 4; ++origin) {
            SCOPED_TRACE(std::to_string(order) + " " + origins[origin]);
            if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
            json["widget_progress_origin"] = origins[origin];
            create();
            ASSERT_TRUE(state().valid);
            EXPECT_NEAR(state().zero, 6.8, 1e-6);
            render();
            auto color = [&](unsigned slot, float fraction) {
                int x = state().left + slot % state().columns * (state().cell_w + state().gap_x);
                int y = state().top + slot / state().columns * (state().cell_h + state().gap_y);
                if (order) {
                    x += state().cell_w / 2;
                    y += state().cell_h * (origin >= 2 ? 1 - fraction : fraction);
                } else {
                    x += state().cell_w * (origin % 2 ? 1 - fraction : fraction);
                    y += state().cell_h / 2;
                }
                return rgb(x, y);
            };
            EXPECT_EQ(color(first_slots[order][origin], 0.5f), 0x4CAF50u);
            EXPECT_EQ(color(second_slots[order][origin], 0.2f), 0x4CAF50u);
            EXPECT_NE(color(second_slots[order][origin], 0.65f), 0x4CAF50u);
            EXPECT_EQ(color(state().slots[6], 0.9f), 0xFF9800u);
        }
    }
}

TEST_F(ProgressWidget, DivergingSignChangesAnimateContinuouslyAndReferencesStayFixed) {
    json["widget_progress_min"] = -3;
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 30;
    json["widget_progress_columns"] = 5;
    json["widget_progress_origin"] = "bottom_left";
    json["widget_progress_shape"] = "block";
    json["widget_progress_effect"] = "grow";
    json["widget_data_binding"] = "1.8";
    json["widget_progress_ref_1_value"] = "0";
    json["widget_progress_ref_1_color"] = "#FFFFFF";
    json["widget_progress_ref_2_value"] = "2.3";
    json["widget_progress_ref_2_color"] = "#FF00FF";
    create();
    ASSERT_TRUE(state().valid);
    const auto initial = render();
    strlcpy(config.data_binding[0], "-1.2", sizeof(config.data_binding[0]));
    tick(0);
    if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER) { EXPECT_EQ(render(), initial); }
    tick(100);
    const auto before = render();
    strlcpy(config.data_binding[0], "0.6", sizeof(config.data_binding[0]));
    tick(0);
    if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER) { EXPECT_EQ(render(), before); }
    tick(400);
    EXPECT_NEAR(state().target, 18, 1e-6);
    EXPECT_EQ(state().negative_target, 15);
    const size_t allocations = allocation_calls;
    for (int i = 0; i < 10; ++i) tick(33);
    EXPECT_EQ(allocation_calls, allocations);
}

TEST_F(ProgressWidget, ReferenceBoundaryStepsAndFractionalCutsStayVisibleWithoutActiveUnits) {
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 30;
    json["widget_progress_columns"] = 5;
    json["widget_progress_origin"] = "bottom_left";
    json["widget_progress_shape"] = "block";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_ref_1_value"] = "2.3";
    json["widget_progress_ref_1_color"] = "#FFFFFF";
    create();
    ASSERT_TRUE(state().valid);
    const auto stepped = render();
    const int pitch_x = state().cell_w + state().gap_x;
    const int pitch_y = state().cell_h + state().gap_y;
    const int upper = state().top + pitch_y - state().gap_y / 2;
    const int lower = upper + pitch_y;
    EXPECT_EQ(rgb(state().left + state().cell_w / 2, upper), 0xFFFFFFu);
    EXPECT_EQ(rgb(state().left + 4 * pitch_x + state().cell_w / 2, lower), 0xFFFFFFu);
    const int step_x = state().left + 3 * pitch_x - state().gap_x / 2;
    EXPECT_EQ(rgb(step_x, (upper + lower) / 2), 0xFFFFFFu);
    strlcpy(settings().references[0].value, "2.5", sizeof(settings().references[0].value));
    tick(0);
    const auto straight = render();
    EXPECT_NE(straight, stepped);
    EXPECT_EQ(rgb(state().left + 4 * pitch_x + state().cell_w / 2, upper), 0xFFFFFFu);
    strlcpy(settings().references[0].value, "2.35", sizeof(settings().references[0].value));
    tick(0);
    render();
    const int fractional_x = state().left + 3 * pitch_x + state().cell_w / 2;
    EXPECT_EQ(rgb(fractional_x, state().top + pitch_y + state().cell_h / 2), 0xFFFFFFu);
    settings().invert = true;
    tick(0);
    EXPECT_NEAR(state().reference_position[0], 6.5, 1e-6);
    strlcpy(settings().references[0].value, "4", sizeof(settings().references[0].value));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_TRUE(isnan(state().reference_position[0]));
}

TEST_F(ProgressWidget, ReferenceBindingsAreVisitedAndFailuresRecoverRatherThanBecomingZero) {
    json["widget_progress_units"] = 25;
    ASSERT_TRUE(binding_template_register("progress_ref", [](const char* param, char* out, size_t size) {
        if (!strcmp(param, "color")) strlcpy(out, "#abcdef", size);
        else if (bound_value) strlcpy(out, bound_value, size);
        else return BINDING_RESOLVER_UNAVAILABLE;
        return BINDING_RESOLVER_RESOLVED;
    }, nullptr, {1, 1, 1, 1, BINDING_VALIDATION_STANDARD, true}));
    bound_value = "40";
    json["widget_progress_ref_1_value"] = "[progress_ref:value]";
    json["widget_progress_ref_1_color"] = "[progress_ref:color]";
    json["widget_progress_ref_2_color"] = "[missing:unused]";
    create();
    ASSERT_TRUE(state().valid) << state().error;
    EXPECT_EQ(state().reference_position[0], 10);
    EXPECT_EQ(state().reference_color[0], 0xabcdefu);
    unsigned visited = 0;
    progress_widget_type.visitResources(config.data,
        [](WidgetResourceKind kind, const char*, uint8_t, const char* text, void* context) {
            if (kind == WidgetResourceKind::Binding && strstr(text, "[progress_ref:"))
                ++*static_cast<unsigned*>(context);
        }, &visited);
    EXPECT_EQ(visited, 2u);
    bound_value = nullptr;
    tick(0);
    EXPECT_FALSE(state().valid);
    bound_value = "60";
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().reference_position[0], 15);
    strlcpy(settings().references[0].color, "[missing:color]", sizeof(settings().references[0].color));
    tick(0);
    EXPECT_FALSE(state().valid);
}

TEST_F(ProgressWidget, CoincidentReferencesUseOnlyTheLastStyle) {
    json["widget_progress_units"] = 30;
    json["widget_progress_columns"] = 5;
    json["widget_progress_ref_1_value"] = "75";
    json["widget_progress_ref_1_color"] = "#FFFFFF";
    json["widget_progress_ref_2_value"] = "75";
    json["widget_progress_ref_2_color"] = "#FF00FF";
    json["widget_progress_ref_2_pattern"] = 2;
    create();
    ASSERT_TRUE(state().valid);
    const auto duplicate = render();
    settings().references[0].value[0] = '\0';
    tick(0);
    EXPECT_EQ(render(), duplicate);
}

TEST_F(ProgressWidget, HiddenReferencesDoNotChangeOrdinaryColumnFill) {
    json["widget_progress_units"] = 4;
    json["widget_progress_columns"] = 2;
    json["widget_progress_order"] = "columns";
    json["widget_progress_shape"] = "block";
    json["widget_progress_partial"] = "fill";
    json["widget_data_binding"] = "10";
    create();
    const auto ordinary = render();
    progress_widget_type.destroyUI(&runtime);
    created = false;
    json["widget_progress_ref_1_value"] = "-1";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(render(), ordinary);
}

TEST_F(ProgressWidget, SignedReferencePreviewsCoverOriginsOrdersPartialsAndPatterns) {
    if (HAS_LVGL_EPAPER) {
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0xffffff), 0);
        lv_obj_set_style_text_color(button, lv_color_hex(0), 0);
    }
    json["widget_progress_min"] = -3;
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 60;
    json["widget_progress_columns"] = 5;
    json["widget_progress_shape"] = "block";
    json["widget_progress_rounding"] = 25;
    json["widget_progress_match_spacing"] = false;
    json["widget_progress_active_color"] = HAS_LVGL_EPAPER ? "#000000" : "#FF9800";
    json["widget_progress_active_color_2"] = HAS_LVGL_EPAPER ? "#000000" : "#F44336";
    json["widget_progress_active_color_3"] = HAS_LVGL_EPAPER ? "#000000" : "#4CAF50";
    json["widget_data_binding"] = "0.8";
    json["widget_data_binding_2"] = "0.3";
    json["widget_data_binding_3"] = "-1.4";
    json["widget_progress_ref_1_value"] = "0";
    json["widget_progress_ref_1_color"] = HAS_LVGL_EPAPER ? "#000000" : "#FFFFFF";
    json["widget_progress_ref_2_value"] = "2.3";
    json["widget_progress_ref_2_color"] = "#FF00FF";
    json["widget_progress_ref_3_value"] = "-2.15";
    json["widget_progress_ref_3_color"] = HAS_LVGL_EPAPER ? "#000000" : "#00FFFF";
    json["widget_anim_ms"] = 0;
    for (const char* origin : {"bottom_left", "top_right"}) {
        for (const char* order : {"rows", "columns"}) {
            for (const char* partial : {"size", "fill"}) {
                if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
                json["widget_progress_origin"] = origin;
                json["widget_progress_order"] = order;
                json["widget_progress_partial"] = partial;
                create();
                ASSERT_TRUE(state().valid);
                for (uint8_t pattern = 0; pattern < 3; ++pattern) {
                    settings().references[1].pattern = pattern;
                    lv_obj_invalidate(state().object);
                    const auto image = render();
                    unsigned marker_pixels = 0;
                    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x)
                        marker_pixels += rgb(x, y) == 0xFF00FFu;
                    EXPECT_GT(marker_pixels, 0u);
                    char name[128];
                    snprintf(name, sizeof(name), "signed-%s-%s-%s-%u", origin, order, partial, pattern);
                    save_preview(name, image);
                }
            }
        }
    }
}

TEST_F(ProgressWidget, InvalidNumbersAndRecoveryDoNotShowZero) {
    json["widget_progress_units"] = 25;
    json["widget_data_binding"] = "23";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_FLOAT_EQ(state().target, 5.75f);
    strlcpy(config.data_binding[0], "23junk", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_FALSE(state().valid);
    EXPECT_STREQ(state().error, "Progress unavailable");
    strlcpy(config.data_binding[0], "nan", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_FALSE(state().valid);
    strlcpy(config.data_binding[0], " 23 ", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_FLOAT_EQ(state().target, 5.75f);
    EXPECT_EQ(state().motion, nullptr);
}

TEST_F(ProgressWidget, RepeatedHideShowSnapsAndDestroyRemovesCallbacks) {
    json["widget_progress_units"] = 25;
    json["widget_data_binding"] = "0";
    json["widget_progress_effect"] = "pop";
    create();
    const uint32_t callbacks = lv_obj_get_event_count(button);
    for (int i = 0; i < 3; ++i) {
        strlcpy(config.data_binding[0], "60", sizeof(config.data_binding[0]));
        tick(0);
        progress_widget_type.onHide(&runtime);
        EXPECT_EQ(state().motion, nullptr);
        strlcpy(config.data_binding[0], "20", sizeof(config.data_binding[0]));
        progress_widget_type.onShow(&runtime);
        tick(0);
        EXPECT_TRUE(state().valid);
        EXPECT_EQ(state().motion, nullptr);
        EXPECT_EQ(state().target, 5);
    }
    progress_widget_type.destroyUI(&runtime);
    created = false;
    EXPECT_EQ(lv_obj_get_event_count(button) + 2, callbacks);
    EXPECT_EQ(state().slots, nullptr);
    EXPECT_EQ(state().motion, nullptr);
}

TEST_F(ProgressWidget, RejectsInvalidLiteralRangesAndCountsAtSave) {
    json["widget_progress_min"] = 2.5;
    json["widget_progress_max"] = 2.5;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_max"] = 5.25;
    json["widget_progress_units"] = "2.5";
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_units"] = 5;
    EXPECT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    create();
    EXPECT_STREQ(settings().minimum, "2.5");
    EXPECT_STREQ(settings().maximum, "5.25");
    EXPECT_EQ(state().count, 5);
}

TEST_F(ProgressWidget, StackedInputsRejectNegativeValuesRangesAndInversionAndRecover) {
    json["widget_data_binding"] = "0.14";
    json["widget_data_binding_2"] = "-0.26";
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_data_binding_2"] = "0.26";
    json["widget_progress_min"] = 1;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_min"] = 0;
    json["widget_progress_invert"] = true;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    json["widget_progress_invert"] = false;
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 60;
    create();
    EXPECT_NEAR(state().target, 8, 1e-6);
    for (const char* invalid : {"-0.26", "---", "nan"}) {
        strlcpy(config.data_binding[1], invalid, sizeof(config.data_binding[1]));
        tick(0);
        EXPECT_FALSE(state().valid);
        strlcpy(config.data_binding[1], "0.26", sizeof(config.data_binding[1]));
        tick(0);
        EXPECT_TRUE(state().valid);
        EXPECT_EQ(state().motion, nullptr);
        EXPECT_FALSE(state().colors.running);
    }
    strlcpy(settings().minimum, "1", sizeof(settings().minimum));
    tick(0);
    EXPECT_FALSE(state().valid);
    strlcpy(settings().minimum, "0", sizeof(settings().minimum));
    tick(0);
    EXPECT_TRUE(state().valid);
}

TEST_F(ProgressWidget, FractionalSeriesShareOneBlockAndClipOverflowInOrder) {
    json["widget_data_binding"] = "0.14";
    json["widget_data_binding_2"] = "0.26";
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#F44336";
    json["widget_progress_max"] = 3;
    json["widget_progress_units"] = 60;
    json["widget_progress_columns"] = 5;
    json["widget_progress_shape"] = "block";
    json["widget_progress_origin"] = "bottom_left";
    json["widget_progress_fill_direction"] = "right";
    json["widget_anim_ms"] = 0;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_NEAR(state().target, 8, 1e-6);
    const auto image = render();
    const int slot = state().slots[2];
    const int x = state().left + (slot % state().columns) * (state().cell_w + state().gap_x);
    const int y = state().top + (slot / state().columns) * (state().cell_h + state().gap_y) + state().cell_h / 2;
    auto rgb = [&](int column) {
        const size_t pixel = (y * width + column) * 3;
        return (uint32_t(image[pixel + 2]) << 16) | (uint32_t(image[pixel + 1]) << 8) | image[pixel];
    };
    EXPECT_EQ(rgb(x + state().cell_w / 4), 0xFF9800u);
    EXPECT_EQ(rgb(x + state().cell_w - 2), 0xF44336u);
    strlcpy(config.data_binding[0], "2", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "1e308", sizeof(config.data_binding[1]));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().target, 60);
    EXPECT_FLOAT_EQ(color_boundary(state(), 0, lv_tick_get()), 40);
    strlcpy(config.data_binding[0], "1e308", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(state().target, 60);
    EXPECT_FLOAT_EQ(color_boundary(state(), 0, lv_tick_get()), 60);
}

TEST_F(ProgressWidget, StackedPartialShapesMatchSingleSeriesCoverageInEveryDirection) {
    json["widget_data_binding"] = "0.2";
    json["widget_data_binding_2"] = "0.5";
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#F44336";
    json["widget_progress_max"] = 1;
    json["widget_progress_units"] = 1;
    json["widget_progress_shape"] = "block";
    json["widget_progress_rounding"] = 25;
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_anim_ms"] = 0;
    create();
    auto coverage = [&](const auto& image) {
        std::vector<bool> result;
        for (size_t i = 0; i < image.size(); i += 3)
            result.push_back(image[i] != 0x30 || image[i + 1] != 0x20 || image[i + 2] != 0x10);
        return result;
    };
    for (Partial partial : {Partial::Whole, Partial::Size, Partial::Fill}) {
        settings().partial = partial;
        for (Direction direction : {Direction::Left, Direction::Right, Direction::Up, Direction::Down}) {
            settings().direction = direction;
            strlcpy(config.data_binding[0], "0.2", sizeof(config.data_binding[0]));
            strlcpy(config.data_binding[1], "0.5", sizeof(config.data_binding[1]));
            tick(0);
            lv_obj_invalidate(state().object);
            const auto stacked = coverage(render());
            strlcpy(config.data_binding[0], "0.7", sizeof(config.data_binding[0]));
            config.data_binding[1][0] = '\0';
            tick(0);
            lv_obj_invalidate(state().object);
            EXPECT_EQ(coverage(render()), stacked) << int(partial) << " " << int(direction);
        }
    }
}

TEST_F(ProgressWidget, SmallBlocksKeepProportionalCornersForPartialInactiveAndGrowingUnits) {
    json["widget_data_binding"] = "0.25";
    json["widget_progress_max"] = 1;
    json["widget_progress_units"] = 1;
    json["widget_progress_shape"] = "block";
    json["widget_progress_rounding"] = 25;
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_inactive_color"] = "#ffffff";
    json["widget_progress_effect"] = "grow";
    create();
    auto cornerIsWhite = [&](float scale) {
        const int w = static_cast<int>(lroundf(state().cell_w * scale));
        const int h = static_cast<int>(lroundf(state().cell_h * scale));
        const int x = state().left + (state().cell_w - w) / 2 + w / 10;
        const int y = state().top + (state().cell_h - h) / 2 + h / 10;
        const auto image = render();
        const size_t pixel = (y * width + x) * 3;
        return image[pixel] == 255 && image[pixel + 1] == 255 && image[pixel + 2] == 255;
    };
    EXPECT_TRUE(cornerIsWhite(0.25f));
    settings().shape = Shape::Circle;
    lv_obj_invalidate(state().object);
    EXPECT_FALSE(cornerIsWhite(0.25f));
    settings().shape = Shape::Block;
    settings().inactive = Inactive::Filled;
    strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
    tick(0);
    tick(400);
    EXPECT_TRUE(cornerIsWhite(0.25f));
    settings().inactive = Inactive::Hidden;
    settings().partial = Partial::Whole;
    strlcpy(config.data_binding[0], "1", sizeof(config.data_binding[0]));
    tick(0);
    tick(100);
    if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER) {
        ASSERT_NE(state().motion, nullptr);
        const Sample current = sample(state().motion[0], lv_tick_get(), settings().duration);
        EXPECT_TRUE(cornerIsWhite(current.phase));
    }
}

TEST_F(ProgressWidget, InactiveOutlineUsesConfiguredPixelWidthAndCapsTinyShapes) {
    json["widget_progress_units"] = 1;
    json["widget_progress_shape"] = "block";
    json["widget_progress_inactive_style"] = "outline";
    json["widget_progress_inactive_color"] = "#ffffff";
    create();
    auto drawnWidth = [&]() {
        const int w = static_cast<int>(lroundf(state().cell_w * settings().inactive_size / 100.0f));
        const int x = state().left + (state().cell_w - w) / 2;
        const int y = state().top + state().cell_h / 2;
        const auto image = render();
        int thickness = 0;
        while (thickness < w) {
            const size_t pixel = (y * width + x + thickness) * 3;
            if (image[pixel] != 255 || image[pixel + 1] != 255 || image[pixel + 2] != 255) break;
            ++thickness;
        }
        return thickness;
    };
    EXPECT_EQ(drawnWidth(), 2);
    for (int thickness : {1, 5, 10}) {
        json["widget_progress_inactive_outline_width"] = thickness;
        ASSERT_EQ(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
        ASSERT_TRUE(progress_widget_type.parseOwnedConfig(json.as<JsonObject>(), config.data));
        lv_obj_invalidate(state().object);
        EXPECT_EQ(drawnWidth(), thickness);
    }
    settings().inactive_size = 1;
    lv_obj_invalidate(state().object);
    EXPECT_EQ(drawnWidth(), 2);
    for (int invalid : {0, 11}) {
        json["widget_progress_inactive_outline_width"] = invalid;
        EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
    }
    json["widget_progress_inactive_outline_width"] = 1.5;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
}

TEST_F(ProgressWidget, RepartitionAnimatesWithoutRestartingOccupancyAndRetargetsContinuously) {
    json["widget_data_binding"] = "20";
    json["widget_data_binding_2"] = "20";
    json["widget_progress_active_color"] = "#FF9800";
    json["widget_progress_active_color_2"] = "#F44336";
    json["widget_progress_units"] = 10;
    json["widget_progress_shape"] = "block";
    json["widget_progress_partial"] = "fill";
    json["widget_progress_effect"] = "pop";
    create();
    const auto initial = render();
    strlcpy(config.data_binding[0], "30", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "10", sizeof(config.data_binding[1]));
    tick(0);
    EXPECT_EQ(state().motion, nullptr);
    EXPECT_EQ(state().target, 4);
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) {
        EXPECT_FALSE(state().colors.running);
        EXPECT_FLOAT_EQ(color_boundary(state(), 0, lv_tick_get()), 3);
        return;
    }
    EXPECT_TRUE(state().colors.running);
    EXPECT_EQ(render(), initial);
    tick(100);
    const auto before = render();
    EXPECT_NE(before, initial);
    strlcpy(config.data_binding[0], "10", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "30", sizeof(config.data_binding[1]));
    tick(0);
    EXPECT_EQ(render(), before);
    tick(400);
    EXPECT_FALSE(state().colors.running);
    EXPECT_FLOAT_EQ(color_boundary(state(), 0, lv_tick_get()), 1);
    EXPECT_NE(render(), before);
}

TEST_F(ProgressWidget, FourSeriesAndUnusedSlotsKeepColorsAndBindingsIndependent) {
    json["widget_progress_units"] = 25;
    json["widget_data_binding"] = "10";
    json["widget_data_binding_3"] = "20";
    json["widget_data_binding_4"] = "30";
    json["widget_progress_active_color_2"] = "[missing:unused]";
    json["widget_progress_active_color_3"] = "[missing:active]";
    create();
    // An unavailable configured color is not allowed even when values are valid.
    EXPECT_FALSE(state().valid);
    strlcpy(settings().active_color[2], "#abcdef", sizeof(settings().active_color[2]));
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().series_count, 4);
    EXPECT_EQ(state().target, 15);
    EXPECT_EQ(state().active_color[2], 0xabcdefu);
    strlcpy(config.data_binding[1], "10", sizeof(config.data_binding[1]));
    tick(0);
    EXPECT_FALSE(state().valid);
    strlcpy(settings().active_color[1], DEFAULT_WIDGET_SERIES_COLOR_2, sizeof(settings().active_color[1]));
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().target, 17.5);
    const auto image = render();
    for (uint32_t color : state().active_color) {
        bool found = false;
        for (size_t i = 0; i < image.size(); i += 3) {
            const uint32_t rgb = (uint32_t(image[i + 2]) << 16) | (uint32_t(image[i + 1]) << 8) | image[i];
            found |= rgb == color;
        }
        EXPECT_TRUE(found) << std::hex << color;
    }
    unsigned visited = 0;
    progress_widget_type.visitResources(config.data,
        [](WidgetResourceKind kind, const char* key, uint8_t index, const char*, void* context) {
            if (kind == WidgetResourceKind::Binding && !strcmp(key, "widget_progress_active_color_3") && index == 2)
                ++*static_cast<unsigned*>(context);
        }, &visited);
    EXPECT_EQ(visited, 1u);
}

TEST_F(ProgressWidget, CatalogDescribesBindableInputsAndGeometryLimits) {
    JsonDocument schema;
    JsonObject object = schema.to<JsonObject>();
    progress_widget_type.describeSchema(object);
    JsonArray fields = object["config_fields"];
    bool source = false, units = false, gap = false, spacing = false, diverging = false, auto_fit = false;
    unsigned references = 0;
    for (JsonObject field : fields) {
        const char* name = field["name"] | "";
        if (!strcmp(name, "widget_data_binding")) source = field["bindable"] | false;
        if (!strcmp(name, "widget_progress_units"))
            units = (field["bindable"] | false) && field["minimum"] == 1 &&
                field["maximum"] == candidate_limit && field["default"] == "auto";
        if (!strcmp(name, "widget_progress_auto_fit"))
            auto_fit = !strcmp(field["type"] | "", "boolean") && field["default"] == false;
        if (!strcmp(name, "widget_progress_gap_x"))
            gap = field["minimum"] == 0 && field["maximum"] == 256;
        if (!strcmp(name, "widget_progress_match_spacing"))
            spacing = !strcmp(field["type"] | "", "boolean") && field["default"] == false;
        if (!strcmp(name, "widget_progress_diverging")) diverging = true;
        for (const char* reference : reference_values)
            if (!strcmp(name, reference) && field["bindable"] == true && field["max_length"] == 63)
                ++references;
    }
    EXPECT_TRUE(source);
    EXPECT_TRUE(units);
    EXPECT_TRUE(gap);
    EXPECT_TRUE(spacing);
    EXPECT_TRUE(auto_fit);
    EXPECT_FALSE(diverging);
    EXPECT_EQ(references, 3u);
}

TEST_F(ProgressWidget, RangeAndCountChangeWithoutCurrentChange) {
    json["widget_data_binding"] = "50";
    json["widget_progress_units"] = "365";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 365);
    strlcpy(settings().units, "366", sizeof(settings().units));
    strlcpy(settings().maximum, "200", sizeof(settings().maximum));
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 366);
    EXPECT_FLOAT_EQ(state().target, 91.5f);
}

TEST_F(ProgressWidget, AutomaticDensityFitsCompleteGridsAndOnlyRebuildsForGeometryChanges) {
    json["widget_data_binding"] = "50";
    json["widget_progress_effect"] = "none";
    json["widget_progress_inactive_size"] = 100;
    json["widget_progress_partial"] = "fill";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_FALSE(settings().match_spacing);
    EXPECT_EQ(state().count, state().columns * state().rows);
    const uint16_t* slots = state().slots;
    const size_t allocations = allocation_calls;
    strlcpy(config.data_binding[0], "60", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(state().slots, slots);
    EXPECT_EQ(allocation_calls, allocations);
    EXPECT_NEAR(state().target, state().count * 0.6, 1e-6);

    struct Size { int w, h; };
    const Size sizes[] = {{64, 64}, {192, 64}, {64, 160}, {192, 160}, {320, 240}, {800, 480}};
    unsigned square_count = 0, medium_count = 0;
    for (const auto& size : sizes) {
        SCOPED_TRACE(std::to_string(size.w) + "x" + std::to_string(size.h));
        lv_obj_set_size(button, size.w, size.h);
        lv_obj_update_layout(button);
        tick(0);
        ASSERT_TRUE(state().valid);
        EXPECT_EQ(state().count, state().columns * state().rows);
        EXPECT_LE(state().count, candidate_limit);
        EXPECT_EQ(state().cell_w, state().cell_h);
        EXPECT_LE(state().left * 2, size.w / 4);
        EXPECT_LE(state().top * 2, size.h / 4);
        EXPECT_NEAR(state().target, state().count * 0.6, 1e-6);
        if (size.w > size.h * 2) { EXPECT_GT(state().columns, state().rows); }
        if (size.h > size.w * 2) { EXPECT_GT(state().rows, state().columns); }
        if (size.w == 64 && size.h == 64) square_count = state().count;
        if (size.w == 320) medium_count = state().count;
        if (size.w == 800) { EXPECT_GT(state().count, medium_count); }
        printf("Progress Auto %dx%d: %u units, %ux%u, %dx%d shapes, margins %d,%d\n",
            size.w, size.h, state().count, state().columns, state().rows,
            int(state().cell_w), int(state().cell_h), int(state().left), int(state().top));
        if (size.w <= width && size.h <= height)
            save_preview(("auto-" + std::to_string(size.w) + "x" + std::to_string(size.h)).c_str(), render());
    }
    EXPECT_GT(medium_count, square_count);
}

TEST_F(ProgressWidget, NumericAutoFitIsOptInAndUsesTheEffectiveCountForScaleAndReferences) {
    json["widget_progress_units"] = 25;
    json["widget_progress_columns"] = 6;
    json["widget_data_binding"] = "50";
    json["widget_progress_ref_1_value"] = 50;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 25);
    EXPECT_EQ(state().rows, 5);
    settings().auto_fit = true;
    state().layout_dirty = true;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().columns, 6);
    EXPECT_EQ(state().count, 24);
    EXPECT_EQ(state().rows, 4);
    EXPECT_DOUBLE_EQ(state().target, 12);
    EXPECT_FLOAT_EQ(state().reference_position[0], 12);
    EXPECT_EQ(state().motion, nullptr);
    save_preview("auto-fit-25-columns-6", render());
}

TEST_F(ProgressWidget, AutoFitAlignsSignedGridsAndStripsWithoutChangingTheScale) {
    json["widget_progress_units"] = 25;
    json["widget_progress_auto_fit"] = true;
    json["widget_progress_min"] = -60;
    json["widget_progress_max"] = 60;
    json["widget_data_binding"] = "30";
    json["widget_progress_ref_1_value"] = 0;
    create();
    for (Layout arrangement : {Layout::Grid, Layout::Horizontal, Layout::Vertical}) {
        for (Order order : {Order::Rows, Order::Columns}) {
            settings().layout = arrangement;
            settings().order = order;
            state().layout_dirty = true;
            tick(0);
            ASSERT_TRUE(state().valid);
            const int axis = arrangement == Layout::Horizontal ? state().columns :
                arrangement == Layout::Vertical || order == Order::Rows ? state().rows : state().columns;
            EXPECT_EQ(axis % 2, 0);
            EXPECT_EQ(state().count, state().rows * state().columns);
            EXPECT_DOUBLE_EQ(state().zero, state().count / 2.0);
            EXPECT_DOUBLE_EQ(state().target, state().count * 0.75);
            EXPECT_FLOAT_EQ(state().reference_position[0], state().zero);
            EXPECT_LE(abs(int(state().count) - 25), 6);
            save_preview(("auto-fit-signed-" + std::to_string(int(arrangement)) +
                "-" + std::to_string(int(order))).c_str(), render());
        }
    }
    settings().layout = Layout::Grid;
    settings().order = Order::Rows;
    settings().columns = 5;
    strlcpy(settings().units, "25", sizeof(settings().units));
    strlcpy(settings().minimum, "-20", sizeof(settings().minimum));
    strlcpy(settings().maximum, "40", sizeof(settings().maximum));
    state().layout_dirty = true;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 30);
    EXPECT_EQ(state().rows, 6);
    EXPECT_DOUBLE_EQ(state().zero, 10);
    EXPECT_DOUBLE_EQ(state().target, 25);
    // An unalignable range keeps its fractional zero, not a rounded boundary.
    strlcpy(settings().minimum, "-17", sizeof(settings().minimum));
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_NEAR(state().zero, state().count * 17.0 / 57, 1e-6);
    EXPECT_NEAR(state().reference_position[0], state().zero, 1e-5);
}

TEST_F(ProgressWidget, BoundCountsAndRangesRefitAndRejectConflictingExplicitColumns) {
    ASSERT_TRUE(binding_template_register("progress_fit", [](const char*, char* out, size_t size) {
        if (!bound_value) return BINDING_RESOLVER_UNAVAILABLE;
        strlcpy(out, bound_value, size);
        return BINDING_RESOLVER_RESOLVED;
    }, nullptr, {1, 1, 1, 1, BINDING_VALIDATION_STANDARD, true}));
    json["widget_progress_units"] = "[progress_fit:value]";
    json["widget_progress_auto_fit"] = true;
    json["widget_progress_columns"] = 6;
    bound_value = "25";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 24);
    bound_value = "36";
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 36);
    bound_value = nullptr;
    tick(0);
    EXPECT_FALSE(state().valid);
    bound_value = "25";
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 24);
    settings().columns = 5;
    settings().order = Order::Columns;
    strlcpy(settings().minimum, "-60", sizeof(settings().minimum));
    state().layout_dirty = true;
    tick(0);
    EXPECT_FALSE(state().valid);
    settings().columns = 6;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().columns % 2, 0);
    json["widget_progress_columns"] = 5;
    json["widget_progress_order"] = "columns";
    json["widget_progress_min"] = -60;
    EXPECT_NE(progress_widget_type.validateConfig(json.as<JsonObject>()), nullptr);
}

TEST_F(ProgressWidget, AutoFitRespectsExplicitGeometryAndRecoversFromInsufficientSpace) {
    json["widget_progress_units"] = "auto";
    json["widget_progress_shape"] = "block";
    json["widget_progress_aspect"] = 2;
    json["widget_progress_gap_x"] = 3;
    json["widget_progress_gap_y"] = 5;
    json["widget_progress_columns"] = 6;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().columns, 6);
    EXPECT_EQ(state().count, state().columns * state().rows);
    EXPECT_EQ(state().cell_w / 2, state().cell_h);
    EXPECT_EQ(state().gap_x, 3);
    EXPECT_EQ(state().gap_y, 5);
    lv_obj_set_size(button, 1, 1);
    lv_obj_update_layout(button);
    tick(0);
    EXPECT_FALSE(state().valid);
    lv_obj_set_size(button, width, height);
    lv_obj_update_layout(button);
    tick(0);
    ASSERT_TRUE(state().valid);
    strlcpy(settings().units, "1024", sizeof(settings().units));
    settings().auto_fit = true;
    tick(0);
    EXPECT_FALSE(state().valid);
    settings().gap_x = 0;
    settings().gap_y = 0;
    state().layout_dirty = true;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_LE(state().count, candidate_limit);
    EXPECT_GE(state().count, candidate_limit * 3 / 4);
    EXPECT_EQ(state().count % 6, 0);
}

TEST_F(ProgressWidget, UnmatchedAutomaticSpacingSpreadsWithoutChangingUnitSize) {
    json["widget_data_binding"] = "100";
    json["widget_progress_units"] = "100";
    json["widget_progress_columns"] = 5;
    json["widget_progress_match_spacing"] = true;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_TRUE(settings().match_spacing);
    const int cell_width = state().cell_w;
    const int cell_height = state().cell_h;
    const int old_gap_x = state().gap_x;
    const int old_gap_y = state().gap_y;
    const auto matched = render();
    settings().match_spacing = false;
    state().layout_dirty = true;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().cell_w, cell_width);
    EXPECT_EQ(state().cell_h, cell_height);
    EXPECT_GT(state().gap_x, old_gap_x);
    EXPECT_GE(state().gap_y, old_gap_y);
    lv_obj_invalidate(state().object);
    EXPECT_NE(render(), matched);
    EXPECT_LE(state().left, 2);

    settings().columns = 20;
    settings().match_spacing = true;
    state().layout_dirty = true;
    tick(0);
    const int matched_y = state().gap_y;
    settings().match_spacing = false;
    state().layout_dirty = true;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_GT(state().gap_y, matched_y);
    EXPECT_LE(state().top, 2);
}

TEST_F(ProgressWidget, NumericAndSingleUnitSpacingRemainValid) {
    json["widget_progress_units"] = "10";
    json["widget_progress_columns"] = 2;
    json["widget_progress_gap_x"] = 3;
    json["widget_progress_match_spacing"] = false;
    create();
    EXPECT_FALSE(settings().match_spacing);
    const int auto_y = state().gap_y;
    const int width_before = state().cell_w;
    settings().match_spacing = false;
    state().layout_dirty = true;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().gap_x, 3);
    EXPECT_EQ(state().gap_y, auto_y);
    EXPECT_EQ(state().cell_w, width_before);

    strlcpy(settings().units, "1", sizeof(settings().units));
    settings().columns = 1;
    settings().gap_x = -1;
    state().layout_dirty = true;
    tick(0);
    EXPECT_TRUE(state().valid);
    EXPECT_EQ(state().count, 1);
}

TEST_F(ProgressWidget, PartialRowsHaveOneUniqueSlotForEveryOriginAndOrder) {
    json["widget_progress_units"] = "17";
    json["widget_progress_columns"] = 6;
    create();
    for (unsigned o = 0; o < 4; ++o) {
        settings().origin = static_cast<Origin>(o);
        for (unsigned order = 0; order < 10; ++order) {
            settings().order = static_cast<Order>(order);
            ASSERT_TRUE(make_order(&state()));
            std::set<uint16_t> slots(state().slots, state().slots + state().count);
            EXPECT_EQ(slots.size(), state().count) << o << " " << order;
            EXPECT_EQ(*slots.begin(), 0);
            EXPECT_EQ(*slots.rbegin(), state().count - 1);
            if (order == static_cast<unsigned>(Order::Random)) {
                settings().seed = 0;
                ASSERT_TRUE(make_order(&state()));
                const std::vector<uint16_t> before(state().slots, state().slots + state().count);
                ASSERT_TRUE(make_order(&state()));
                EXPECT_EQ(before, std::vector<uint16_t>(state().slots, state().slots + state().count));
            }
        }
    }
}

TEST_F(ProgressWidget, ReversalAndUnchangedTargetsKeepMotionContinuous) {
    json["widget_data_binding"] = "0";
    json["widget_progress_units"] = "10";
    json["widget_progress_effect"] = "pop";
    create();
    strlcpy(config.data_binding[0], "10", sizeof(config.data_binding[0]));
    tick(0);
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) {
        EXPECT_EQ(state().motion, nullptr);
        EXPECT_FLOAT_EQ(state().target, 1);
        return;
    }
    ASSERT_NE(state().motion, nullptr);
    tick(100);
    const Sample before = sample(state().motion[0], lv_tick_get(), settings().duration);
    const uint32_t started = state().motion[0].started;
    tick(0);
    EXPECT_EQ(state().motion[0].started, started);
    strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
    tick(0);
    const Sample after = sample(state().motion[0], lv_tick_get(), settings().duration);
    EXPECT_FLOAT_EQ(before.value, after.value);
    EXPECT_FLOAT_EQ(before.phase, after.phase);
}

TEST_F(ProgressWidget, HiddenUnitsDoNotMoveAndInstantDoesNotAllocateMotion) {
    json["widget_data_binding"] = "0";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_anim_ms"] = 0;
    json["widget_progress_stagger_ms"] = 900;
    create();
    const auto empty = render();
    const std::vector<uint16_t> slots(state().slots, state().slots + state().count);
    strlcpy(config.data_binding[0], "100", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_NE(render(), empty);
    EXPECT_EQ(slots, std::vector<uint16_t>(state().slots, state().slots + state().count));
    EXPECT_EQ(state().motion, nullptr);
}

TEST_F(ProgressWidget, FadeRestoresNonuniformBackgroundWithoutErasingIt) {
    for (int x : {0, width / 2}) {
        lv_obj_t* background = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(background);
        lv_obj_set_pos(background, x, 0);
        lv_obj_set_size(background, width / 2, height);
        lv_obj_set_style_bg_color(background, lv_color_hex(x ? 0x1122dd : 0xcc3311), 0);
        lv_obj_set_style_bg_opa(background, LV_OPA_COVER, 0);
    }
    lv_obj_move_foreground(button);
    json["widget_progress_effect"] = "fade";
    json["widget_progress_inactive_style"] = "hidden";
    create();
    const auto background = render();
    strlcpy(config.data_binding[0], "100", sizeof(config.data_binding[0]));
    tick(0);
    tick(400);
    EXPECT_NE(render(), background);
    strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
    tick(0);
    tick(400);
    EXPECT_EQ(render(), background);
}

TEST_F(ProgressWidget, DensityFailureIsVisibleAndRecovers) {
    json["widget_progress_units"] = "366";
    json["widget_progress_columns"] = 30;
    json["widget_progress_gap_x"] = 10;
    create();
    EXPECT_FALSE(state().valid);
    EXPECT_STREQ(state().error, "Insufficient widget space");
    settings().gap_x = 0;
    state().layout_dirty = true;
    tick(0);
    EXPECT_TRUE(state().valid);
}

TEST_F(ProgressWidget, CheckedBindingsColorsAndResourceVisits) {
    json["widget_progress_units"] = 25;
    ASSERT_TRUE(binding_template_register("progress_test", [](const char*, char* out, size_t size) {
        if (!bound_value) return BINDING_RESOLVER_UNAVAILABLE;
        strlcpy(out, bound_value, size);
        return BINDING_RESOLVER_RESOLVED;
    }, nullptr, {1, 1, 1, 1, BINDING_VALIDATION_STANDARD, true}));
    bound_value = "40";
    json["widget_data_binding"] = "[progress_test:value]";
    json["widget_progress_max"] = "[progress_test:value]";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_inactive_color"] = "[progress_test:color]";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().target, 25);
    unsigned visited = 0;
    progress_widget_type.visitResources(config.data,
        [](WidgetResourceKind kind, const char*, uint8_t, const char* text, void* context) {
            if (kind == WidgetResourceKind::Binding && strstr(text, "[progress_test:"))
                ++*static_cast<unsigned*>(context);
        }, &visited);
    EXPECT_EQ(visited, 2u);
    bound_value = nullptr;
    tick(0);
    EXPECT_FALSE(state().valid);
    bound_value = "40";
    tick(0);
    EXPECT_TRUE(state().valid);
    settings().inactive = Inactive::Filled;
    tick(0);
    EXPECT_FALSE(state().valid);
    bound_value = "#abcdef";
    strlcpy(config.data_binding[0], "20", sizeof(config.data_binding[0]));
    strlcpy(settings().maximum, "100", sizeof(settings().maximum));
    tick(0);
    EXPECT_TRUE(state().valid);
}

TEST_F(ProgressWidget, WholeUnitsRoundAtHalfCoverage) {
    json["widget_progress_partial"] = "whole";
    json["widget_data_binding"] = "12.499999999999";
    json["widget_progress_units"] = "100";
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(target_for(state(), 12, state().target), 0);
    strlcpy(config.data_binding[0], "12.5", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(target_for(state(), 12, state().target), 1);
    strlcpy(config.data_binding[0], "12.999999999999", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(target_for(state(), 12, state().target), 1);
    EXPECT_EQ(target_for(state(), 13, state().target), 0);
}

TEST_F(ProgressWidget, WholeStackedRoundingShowsThePartialSeriesAtHalfCoverage) {
    json["widget_progress_partial"] = "whole";
    json["widget_progress_units"] = 30;
    json["widget_progress_auto_fit"] = false;
    json["widget_progress_columns"] = 5;
    json["widget_progress_max"] = 3;
    json["widget_data_binding"] = ".9";
    json["widget_data_binding_2"] = ".04";
    json["widget_progress_active_color"] = "#2196f3";
    json["widget_progress_active_color_2"] = "#ff9800";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_anim_ms"] = 0;
    create();
    ASSERT_TRUE(state().valid);
    ASSERT_EQ(state().count, 30);
    for (const char* value : {".04", ".05", ".09", ".1"}) {
        strlcpy(config.data_binding[1], value, sizeof(config.data_binding[1]));
        tick(0);
        render();
        const bool sun = strcmp(value, ".04") != 0;
        for (unsigned rank = 0; rank < state().count; ++rank) {
            const unsigned slot = state().slots[rank];
            const int x = state().left + slot % state().columns * (state().cell_w + state().gap_x) + state().cell_w / 2;
            const int y = state().top + slot / state().columns * (state().cell_h + state().gap_y) + state().cell_h / 2;
            const uint32_t expected = rank < 9 ? 0x2196f3u : rank == 9 && sun ? 0xff9800u : 0x102030u;
            EXPECT_EQ(rgb(x, y), expected) << value << " at rank " << rank;
        }
    }
}

TEST_F(ProgressWidget, WholeUnitAnimationRetargetsAtHalfCoverage) {
    json["widget_progress_partial"] = "whole";
    json["widget_progress_units"] = 1;
    json["widget_progress_max"] = 1;
    json["widget_data_binding"] = ".49";
    json["widget_progress_effect"] = "grow";
    json["widget_anim_ms"] = 400;
    create();
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(target_for(state(), 0, state().target), 0);
    strlcpy(config.data_binding[0], ".5", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(target_for(state(), 0, state().target), 1);
    if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER) {
        ASSERT_NE(state().motion, nullptr);
        EXPECT_EQ(state().motion[0].to, 1);
        EXPECT_TRUE(state().motion[0].running);
    }
    tick(100);
    const Sample before = state().motion ? sample(state().motion[0], lv_tick_get(), settings().duration) : Sample{1, 1};
    strlcpy(config.data_binding[0], ".9", sizeof(config.data_binding[0]));
    tick(0);
    if (state().motion) {
        const Sample after = sample(state().motion[0], lv_tick_get(), settings().duration);
        EXPECT_EQ(after.value, before.value);
        EXPECT_EQ(after.phase, before.phase);
    }
    tick(300);
    if (state().motion) {
        EXPECT_EQ(sample(state().motion[0], lv_tick_get(), settings().duration).phase, 1);
    }
    strlcpy(config.data_binding[0], ".49", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(target_for(state(), 0, state().target), 0);
    if (state().motion) {
        EXPECT_EQ(state().motion[0].to, 0);
        EXPECT_TRUE(state().motion[0].running);
    }
    tick(400);
    if (state().motion) {
        EXPECT_EQ(sample(state().motion[0], lv_tick_get(), settings().duration).value, 0);
    }
}

TEST_F(ProgressWidget, WholeSignedRoundingCombinesCoverageAcrossZero) {
    json["widget_progress_partial"] = "whole";
    json["widget_progress_units"] = 1;
    json["widget_progress_min"] = -1;
    json["widget_progress_max"] = 1;
    json["widget_data_binding"] = ".4";
    json["widget_data_binding_2"] = "-.4";
    json["widget_progress_active_color"] = "#ff0000";
    json["widget_progress_active_color_2"] = "#00ff00";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_anim_ms"] = 0;
    create();
    ASSERT_TRUE(state().valid);
    for (const char* value : {".4", ".5", ".6"}) {
        strlcpy(config.data_binding[0], value, sizeof(config.data_binding[0]));
        snprintf(config.data_binding[1], sizeof(config.data_binding[1]), "-%s", value);
        tick(0);
        render();
        const uint32_t expected = !strcmp(value, ".4") ? 0x102030u : 0xff0000u;
        EXPECT_EQ(rgb(state().left + state().cell_w / 2, state().top + state().cell_h / 2), expected);
    }
}

TEST_F(ProgressWidget, WholeUnitsPreserveCombinedCountsAndUseTheLargestContributor) {
    struct Example {
        const char* values[4];
        unsigned count;
        uint32_t colors[3];
    };
    const Example examples[] = {
        {{"1.6", "1.4", "", ""}, 3, {0xff0000, 0xff0000, 0x00ff00}},
        {{"1.4", "1.6", "", ""}, 3, {0xff0000, 0x00ff00, 0x00ff00}},
        {{"1.5", "1.5", "", ""}, 3, {0xff0000, 0xff0000, 0x00ff00}},
        {{"0.14", "0.43", "0.43", ""}, 1, {0x00ff00}},
        {{"0.14", "0.42999", "0.43001", ""}, 1, {0x0000ff}},
        {{"0.4", "0.3", "0.3", ""}, 1, {0xff0000}},
        {{"0.2", "0.3", "0.1", "0.4"}, 1, {0xffff00}}
    };
    for (const auto& example : examples) {
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json["widget_progress_partial"] = "whole";
        json["widget_progress_units"] = example.count;
        json["widget_progress_max"] = example.count;
        json["widget_progress_layout"] = "horizontal";
        json["widget_progress_shape"] = "block";
        json["widget_anim_ms"] = 0;
        for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
            json[value_fields[i]] = example.values[i];
            json[color_fields[i]] = i == 0 ? "#ff0000" : i == 1 ? "#00ff00" : i == 2 ? "#0000ff" : "#ffff00";
        }
        create();
        ASSERT_TRUE(state().valid);
        render();
        for (unsigned rank = 0; rank < example.count; ++rank) {
            const int slot = state().slots[rank];
            const int x = state().left + slot * (state().cell_w + state().gap_x);
            const int y = state().top + state().cell_h / 2;
            EXPECT_EQ(rgb(x + state().cell_w / 4, y), example.colors[rank]);
            EXPECT_EQ(rgb(x + state().cell_w * 3 / 4, y), example.colors[rank]);
        }
    }
}

TEST_F(ProgressWidget, WholeSignedUnitsChooseOneSeriesAcrossBothSidesOfZero) {
    json["widget_progress_partial"] = "whole";
    json["widget_progress_units"] = 2;
    json["widget_progress_min"] = -1;
    json["widget_progress_max"] = 1;
    json["widget_progress_layout"] = "horizontal";
    json["widget_progress_shape"] = "block";
    json["widget_anim_ms"] = 0;
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i) {
        json[value_fields[i]] = i == 0 ? "0.6" : i == 1 ? "0.4" : i == 2 ? "-0.4" : "-0.6";
        json[color_fields[i]] = i == 0 ? "#ff0000" : i == 1 ? "#00ff00" : i == 2 ? "#0000ff" : "#ffff00";
    }
    create();
    ASSERT_TRUE(state().valid);
    render();
    const int y = state().top + state().cell_h / 2;
    for (unsigned rank = 0; rank < state().count; ++rank) {
        const int x = state().left + state().slots[rank] * (state().cell_w + state().gap_x);
        const uint32_t expected = rank == 0 ? 0xffff00 : 0xff0000;
        EXPECT_EQ(rgb(x + state().cell_w / 4, y), expected);
        EXPECT_EQ(rgb(x + state().cell_w * 3 / 4, y), expected);
    }

    progress_widget_type.destroyUI(&runtime);
    created = false;
    json["widget_progress_units"] = 1;
    for (unsigned i = 0; i < MAX_WIDGET_BINDINGS; ++i)
        json[value_fields[i]] = i < 2 ? "0.5" : "-0.5";
    create();
    ASSERT_TRUE(state().valid);
    render();
    EXPECT_EQ(rgb(state().left + state().cell_w / 4, state().top + state().cell_h / 2), 0xff0000u);
    EXPECT_EQ(rgb(state().left + state().cell_w * 3 / 4, state().top + state().cell_h / 2), 0xff0000u);
}

TEST_F(ProgressWidget, WholeSeriesOwnershipSwitchesWithoutSplittingDuringBoundaryAnimation) {
    json["widget_progress_partial"] = "whole";
    json["widget_progress_units"] = 1;
    json["widget_progress_max"] = 1;
    json["widget_data_binding"] = "0.75";
    json["widget_data_binding_2"] = "0.25";
    json["widget_progress_active_color"] = "#ff0000";
    json["widget_progress_active_color_2"] = "#00ff00";
    json["widget_progress_effect"] = "grow";
    json["widget_anim_ms"] = 400;
    create();
    const auto first = render();
    strlcpy(config.data_binding[0], "0.25", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "0.75", sizeof(config.data_binding[1]));
    tick(0);
    tick(400);
    const auto second = render();
    ASSERT_NE(first, second);
    strlcpy(config.data_binding[0], "0.75", sizeof(config.data_binding[0]));
    strlcpy(config.data_binding[1], "0.25", sizeof(config.data_binding[1]));
    tick(0);
    for (unsigned step = 0; step < 5; ++step) {
        const auto frame = render();
        EXPECT_TRUE(frame == first || frame == second) << "Boundary animation split a Whole unit";
        tick(100);
    }
    EXPECT_EQ(render(), first);
}

TEST_F(ProgressWidget, WholeFadeOutKeepsTheContributingSeries) {
    const char* sources[][2] = {{"1", ""}, {"1", "0"}, {"0", "1"}};
    for (const auto& values : sources) {
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        const unsigned active = !strcmp(values[0], "0") ? 1 : 0;
        json["widget_progress_partial"] = "whole";
        json["widget_progress_units"] = 1;
        json["widget_progress_max"] = 1;
        json["widget_data_binding"] = values[0];
        json["widget_data_binding_2"] = values[1];
        json["widget_progress_active_color"] = active == 0 ? "#ff0000" : "#00ff00";
        json["widget_progress_active_color_2"] = active == 1 ? "#ff0000" : "#00ff00";
        json["widget_progress_effect"] = "fade";
        json["widget_progress_inactive_style"] = "hidden";
        json["widget_anim_ms"] = 400;
        create();
        ASSERT_TRUE(state().valid);
        render();
        const int x = state().left + state().cell_w / 2;
        const int y = state().top + state().cell_h / 2;
        ASSERT_EQ(rgb(x, y), 0xff0000u);
        strlcpy(config.data_binding[active], "0", sizeof(config.data_binding[active]));
        tick(0);
        tick(300);
        render();
        if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) {
            EXPECT_EQ(rgb(x, y), 0x102030u);
        } else {
            EXPECT_GT(rgb(x, y) >> 16, 0x10u);
            EXPECT_LE((rgb(x, y) >> 8) & 0xff, 0x20u);
        }
    }
}

TEST_F(ProgressWidget, AllocationFailureReportsUnavailableAndRecovers) {
    json["widget_progress_units"] = "60";
    fail_allocation_size = 60 * sizeof(uint16_t);
    create();
    EXPECT_FALSE(state().valid);
    EXPECT_STREQ(state().error, "Progress allocation failed");
    EXPECT_EQ(state().slots, nullptr);
    fail_allocation_size = 0;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_NE(state().slots, nullptr);
    if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER) {
        fail_allocation_size = 60 * sizeof(Motion);
        strlcpy(config.data_binding[0], "10", sizeof(config.data_binding[0]));
        tick(0);
        EXPECT_FALSE(state().valid);
        EXPECT_STREQ(state().error, "Progress animation allocation failed");
        fail_allocation_size = 0;
        tick(0);
        EXPECT_TRUE(state().valid);
        EXPECT_EQ(state().motion, nullptr);
    }
}

TEST_F(ProgressWidget, ResizeFailureReleasesOldOrderAndRetriesWithoutStaleSlots) {
    json["widget_progress_units"] = "60";
    create();
    ASSERT_TRUE(state().valid);
    strlcpy(settings().units, "61", sizeof(settings().units));
    fail_allocation_size = 61 * sizeof(SortSlot);
    tick(0);
    EXPECT_FALSE(state().valid);
    EXPECT_EQ(state().slots, nullptr);
    EXPECT_EQ(state().motion, nullptr);
    fail_allocation_size = 0;
    tick(0);
    ASSERT_TRUE(state().valid);
    EXPECT_EQ(state().count, 61);
    EXPECT_EQ(std::set<uint16_t>(state().slots, state().slots + state().count).size(), 61u);
    const size_t allocations = allocation_calls;
    for (int i = 0; i < 10; ++i) tick(33);
    EXPECT_EQ(allocation_calls, allocations);
}

TEST_F(ProgressWidget, FractionalRetargetsAndClockWrapPreserveVisibleState) {
    json["widget_data_binding"] = "12.4";
    json["widget_progress_units"] = "100";
    json["widget_progress_effect"] = "flip";
    create();
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) return;
    lv_tick_inc(UINT32_MAX - lv_tick_get() - 50);
    strlcpy(config.data_binding[0], "12.6", sizeof(config.data_binding[0]));
    tick(0);
    ASSERT_NE(state().motion, nullptr);
    EXPECT_FLOAT_EQ(state().motion[12].phase_from, 1);
    EXPECT_FLOAT_EQ(state().motion[12].phase_to, 1);
    tick(100);
    const Sample before = sample(state().motion[12], lv_tick_get(), settings().duration);
    strlcpy(config.data_binding[0], "12.2", sizeof(config.data_binding[0]));
    tick(0);
    const Sample after = sample(state().motion[12], lv_tick_get(), settings().duration);
    EXPECT_FLOAT_EQ(before.value, after.value);
    EXPECT_FLOAT_EQ(before.phase, after.phase);
    tick(400);
    EXPECT_FLOAT_EQ(sample(state().motion[12], lv_tick_get(), settings().duration).value, 0.2f);
}

TEST_F(ProgressWidget, EffectsSettleIdenticallyAndReverseWithoutPixelJump) {
    std::array<uint8_t, width * height * 3> baseline{};
    bool first = true;
    for (const char* effect : effects) {
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json.clear();
        json["widget_data_binding"] = "0";
        json["widget_progress_effect"] = effect;
        json["widget_progress_inactive_style"] = "hidden";
        json["widget_progress_partial"] = "fill";
        create();
        strlcpy(config.data_binding[0], "37.5", sizeof(config.data_binding[0]));
        tick(0);
        tick(400);
        const auto settled = render();
        if (first) { baseline = settled; first = false; }
        else EXPECT_EQ(settled, baseline) << effect;
        strlcpy(config.data_binding[0], "75", sizeof(config.data_binding[0]));
        tick(0);
        tick(100);
        const auto before = render();
        strlcpy(config.data_binding[0], "30", sizeof(config.data_binding[0]));
        tick(0);
        if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER && strcmp(effect, "none")) {
            EXPECT_EQ(render(), before) << effect;
        }
    }
}

TEST_F(ProgressWidget, StackedEffectsStartWithSourceColorsAndReverseWithoutPixelJump) {
    std::array<uint8_t, width * height * 3> baseline{};
    bool first = true;
    for (const char* effect : effects) {
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json.clear();
        json["widget_data_binding_2"] = "0";
        json["widget_progress_active_color"] = "#FF9800";
        json["widget_progress_active_color_2"] = "#F44336";
        json["widget_progress_effect"] = effect;
        json["widget_progress_partial"] = "size";
        json["widget_progress_inactive_style"] = "hidden";
        json["widget_progress_shape"] = "block";
        json["widget_progress_stagger_ms"] = 300;
        create();
        strlcpy(config.data_binding[0], "37.5", sizeof(config.data_binding[0]));
        tick(0);
        tick(100);
        const auto entering = render();
        for (size_t i = 0; i < entering.size(); i += 3)
            EXPECT_FALSE(entering[i] == 0x36 && entering[i + 1] == 0x43 && entering[i + 2] == 0xf4) << effect;
        tick(700);
        strlcpy(config.data_binding[0], "20", sizeof(config.data_binding[0]));
        strlcpy(config.data_binding[1], "17.5", sizeof(config.data_binding[1]));
        tick(0);
        tick(700);
        const auto settled = render();
        if (first) { baseline = settled; first = false; }
        else EXPECT_EQ(settled, baseline) << effect;
        strlcpy(config.data_binding[0], "30", sizeof(config.data_binding[0]));
        strlcpy(config.data_binding[1], "45", sizeof(config.data_binding[1]));
        tick(0);
        tick(100);
        const auto before = render();
        strlcpy(config.data_binding[0], "10", sizeof(config.data_binding[0]));
        strlcpy(config.data_binding[1], "20", sizeof(config.data_binding[1]));
        tick(0);
        if (!DISPLAY_DISABLE_ANIMATIONS && !HAS_LVGL_EPAPER && strcmp(effect, "none")) {
            EXPECT_EQ(render(), before) << effect;
        }
        tick(800);
        strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
        strlcpy(config.data_binding[1], "0", sizeof(config.data_binding[1]));
        tick(0);
        tick(800);
        EXPECT_EQ(state().target, 0);
    }
}

TEST_F(ProgressWidget, PopOvershootsSettledSizeWithinAvailableSpacing) {
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) return;
    json["widget_data_binding"] = "4";
    json["widget_progress_max"] = 9;
    json["widget_progress_units"] = 9;
    json["widget_progress_columns"] = 3;
    json["widget_progress_gap_x"] = 16;
    json["widget_progress_gap_y"] = 16;
    json["widget_progress_shape"] = "block";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_effect"] = "pop";
    create();
    const int x = state().left + state().cell_w + state().gap_x;
    const int y = state().top + state().cell_h + state().gap_y + state().cell_h / 2;
    auto activeWidth = [&]() {
        const auto image = render();
        int first = width, last = -1;
        for (int column = x - 7; column < x + state().cell_w + 7; ++column) {
            const size_t pixel = (y * width + column) * 3;
            if (image[pixel] == 255 && image[pixel + 1] == 255 && image[pixel + 2] == 255) {
                first = std::min(first, column);
                last = column;
            }
        }
        return last - first + 1;
    };
    strlcpy(config.data_binding[0], "5", sizeof(config.data_binding[0]));
    tick(0);
    tick(190);
    const int onPeak = activeWidth();
    tick(200);
    const int settled = activeWidth();
    EXPECT_EQ(settled, state().cell_w);
    EXPECT_GE(onPeak, settled * 1.10f);
    EXPECT_LE(onPeak, settled * 1.17f);
    strlcpy(config.data_binding[0], "4", sizeof(config.data_binding[0]));
    tick(0);
    tick(110);
    EXPECT_EQ(activeWidth(), onPeak);
}

TEST_F(ProgressWidget, PopDoesNotPaintIntoTouchingInactiveUnits) {
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) return;
    json["widget_data_binding"] = "4";
    json["widget_progress_max"] = 9;
    json["widget_progress_units"] = 9;
    json["widget_progress_columns"] = 3;
    json["widget_progress_gap_x"] = 0;
    json["widget_progress_gap_y"] = 0;
    json["widget_progress_shape"] = "block";
    json["widget_progress_inactive_style"] = "hidden";
    json["widget_progress_effect"] = "pop";
    create();
    strlcpy(config.data_binding[0], "5", sizeof(config.data_binding[0]));
    tick(0);
    tick(190);
    const auto image = render();
    const int x = state().left + 2 * state().cell_w;
    const int y = state().top + state().cell_h + state().cell_h / 2;
    const size_t pixel = (y * width + x) * 3;
    EXPECT_NE(image[pixel], 255);
}

TEST_F(ProgressWidget, StaggerUsesTotalSpanAndDecreasesReverseOrder) {
    json["widget_progress_units"] = "10";
    json["widget_progress_stagger_ms"] = 500;
    json["widget_data_binding"] = "0";
    create();
    if (DISPLAY_DISABLE_ANIMATIONS || HAS_LVGL_EPAPER) return;
    strlcpy(config.data_binding[0], "100", sizeof(config.data_binding[0]));
    tick(0);
    ASSERT_NE(state().motion, nullptr);
    EXPECT_EQ(state().motion[0].delay, 0);
    EXPECT_EQ(state().motion[9].delay, 500);
    tick(900);
    strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
    tick(0);
    EXPECT_EQ(state().motion[9].delay, 0);
    EXPECT_EQ(state().motion[0].delay, 500);
    tick(900);
    EXPECT_FALSE(state().motion[0].running);
}

TEST_F(ProgressWidget, NineReferenceFamiliesRenderAtRepresentativeValues) {
    struct Recipe {
        const char* name;
        const char* layout;
        const char* shape;
        const char* origin;
        int units, columns, gap_x, gap_y, rounding, inactive_size;
        float aspect;
    };
    const Recipe recipes[] = {
        {"growing_dots", "grid", "circle", "top_left", 25, 5, 6, 6, 0, 25, 1},
        {"uniform_dots", "grid", "circle", "top_left", 30, 6, 8, 8, 0, 100, 1},
        {"dense_dots", "grid", "circle", "bottom_left", 96, 12, 5, 5, 0, 100, 1},
        {"soft_waffle", "grid", "block", "bottom_left", 100, 10, 2, 2, 20, 100, 1},
        {"pixel_blocks", "grid", "block", "top_left", 96, 12, 2, 2, 0, 100, 1},
        {"capsule_matrix", "grid", "block", "bottom_left", 36, 6, 5, 7, 50, 100, 1.83f},
        {"rounded_strip", "horizontal", "block", "top_left", 10, 10, 4, 4, 50, 100, 1},
        {"fine_strip", "horizontal", "block", "top_left", 16, 16, 3, 3, 0, 100, 1},
        {"vertical_stack", "vertical", "block", "bottom_left", 10, 1, 6, 4, 50, 100, 1}
    };
    if (HAS_LVGL_EPAPER) {
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0xffffff), 0);
        lv_obj_set_style_text_color(button, lv_color_hex(0), 0);
    }
    for (const Recipe& recipe : recipes) {
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json.clear();
        json["widget_progress_layout"] = recipe.layout;
        json["widget_progress_shape"] = recipe.shape;
        json["widget_progress_origin"] = recipe.origin;
        json["widget_progress_units"] = recipe.units;
        json["widget_progress_columns"] = recipe.columns;
        json["widget_progress_gap_x"] = recipe.gap_x;
        json["widget_progress_gap_y"] = recipe.gap_y;
        json["widget_progress_rounding"] = recipe.rounding;
        json["widget_progress_inactive_size"] = recipe.inactive_size;
        json["widget_progress_aspect"] = recipe.aspect;
        json["widget_progress_partial"] = recipe.inactive_size == 25 ? "size" : "fill";
        json["widget_anim_ms"] = 0;
        create();
        ASSERT_TRUE(state().valid) << recipe.name;
        auto empty = render();
        for (const char* value : {"0", "12.5", "37.5", "75", "100"}) {
            strlcpy(config.data_binding[0], value, sizeof(config.data_binding[0]));
            tick(0);
            const auto image = render();
            if (!strcmp(value, "100")) {
                EXPECT_NE(image, empty) << recipe.name;
            }
            const std::string name = std::string(recipe.name) + "-" + value;
            save_preview(name.c_str(), image);
        }
    }
}

TEST_F(ProgressWidget, MinuteScenarioAddsRemovesAndResetsAllSixtyUnits) {
    for (const char* effect : effects) {
        if (created) { progress_widget_type.destroyUI(&runtime); created = false; }
        json.clear();
        json["widget_progress_units"] = 60;
        json["widget_progress_max"] = 60;
        json["widget_progress_columns"] = 10;
        json["widget_progress_effect"] = effect;
        json["widget_progress_stagger_ms"] = 300;
        json["widget_anim_ms"] = 450;
        json["widget_progress_inactive_style"] = "hidden";
        create();
        for (int value = 1; value <= 60; ++value) {
            snprintf(config.data_binding[0], sizeof(config.data_binding[0]), "%d", value);
            tick(0);
            if (state().motion) { EXPECT_EQ(state().motion[value - 1].delay, 0); }
            tick(1000);
            EXPECT_DOUBLE_EQ(state().target, value);
            render();
        }
        const auto full = render();
        tick(1000);
        EXPECT_EQ(render(), full);
        for (int value = 59; value >= 0; --value) {
            snprintf(config.data_binding[0], sizeof(config.data_binding[0]), "%d", value);
            tick(0);
            if (state().motion) { EXPECT_EQ(state().motion[value].delay, 0); }
            tick(1000);
            EXPECT_DOUBLE_EQ(state().target, value);
            render();
        }
        strlcpy(config.data_binding[0], "60", sizeof(config.data_binding[0]));
        tick(0);
        tick(1000);
        strlcpy(config.data_binding[0], "0", sizeof(config.data_binding[0]));
        tick(0);
        if (state().motion) {
            EXPECT_EQ(state().motion[59].delay, 0);
            EXPECT_EQ(state().motion[0].delay, 300);
        }
        tick(750);
        if (state().motion) { EXPECT_FALSE(state().motion[0].running); }
    }
}

TEST_F(ProgressWidget, PrintRepresentativeHostTimingAndMemory) {
    json["widget_data_binding"] = "50";
    json["widget_progress_units"] = "60";
    create();
    printf("Progress host sizes: config=%zu state=%zu motion=%zu order=%zu bytes/unit\n",
           sizeof(Config), sizeof(State), sizeof(Motion), sizeof(uint16_t));
    for (unsigned count : {60u, 366u, 1024u}) {
        snprintf(settings().units, sizeof(settings().units), "%u", count);
        settings().gap_x = settings().gap_y = 0;
        state().layout_dirty = true;
        for (Shape shape : {Shape::Circle, Shape::Block}) {
            settings().shape = shape;
            settings().effect = Effect::Pop;
            state().layout_dirty = true;
            tick(0);
            ASSERT_TRUE(state().valid);
            long long max_draw = 0, max_update = 0;
            for (int i = 0; i < 10; ++i) {
                strlcpy(config.data_binding[0], i % 2 ? "20" : "80", sizeof(config.data_binding[0]));
                auto start = std::chrono::steady_clock::now();
                tick(33);
                max_update = std::max(max_update, static_cast<long long>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - start).count()));
                lv_obj_invalidate(state().object);
                start = std::chrono::steady_clock::now();
                render();
                max_draw = std::max(max_draw, static_cast<long long>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - start).count()));
            }
            printf("Progress host %u %s: max update %lld us, max draw %lld us\n", count,
                   shape == Shape::Circle ? "circles" : "blocks", max_update, max_draw);
        }
    }
}
