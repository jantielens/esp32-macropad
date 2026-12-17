#include "screens/pad_screen.h"
#include "action_parse.h"
#include "action_storage.h"
#include "action_list.h"
#include "event_binding.h"
#include "runtime_variables.h"
#include "var_binding.h"
#include "expr_binding.h"
#include "pad_binding.h"
#include "item_binding.h"
#include "ext_binding.h"
#include "binding_value.h"
#include "external_data.h"
#include "time_service.h"
#include "ota_activity.h"
#include "swipe_config.h"
#include "template_catalog_service.h"
#include "widgets/template_widget_metrics.h"
#include "storage.h"
#include "audio.h"
#include "config_manager.h"
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <fstream>
#include <memory>
#include <new>
#include <unordered_set>
#include <vector>

#if HAS_TTF_FONTS
static const uint8_t template_font_fixture[] = {
#include "fixtures/BebasNeue.inc"
};
#endif

struct ExternalDataSnapshot {
    JsonDocument document;
    uint32_t revision = 0;
};

DisplayManager* displayManager = nullptr;
unsigned refresh_requests = 0;
FakeIndexedStorage LittleFS;
#if HAS_AUDIO
DeviceConfig device_config{};
#endif
size_t heap_caps_get_free_size(uint32_t) { return 1024 * 1024; }
size_t heap_caps_get_largest_free_block(uint32_t) { return 1024 * 1024; }
size_t heap_caps_get_minimum_free_size(uint32_t) { return 512 * 1024; }
void template_discovery_init();
bool template_reconcile_mqtt();
bool template_mqtt_saved(const char*);
std::vector<std::string> template_discover_ha();

namespace {
PadConfig configs[2] = {};
ScreenButtonConfig buttons[2] = {};
uint32_t config_generation = 1;
int pending_pad = -1;
unsigned navigation_requests = 0;
PadScreen* destroy_on_navigation = nullptr;
PadScreen* show_on_navigation = nullptr;
ActionStorage swipe_storage{};
ButtonAction right_swipe{}, vertical_swipe{};
uint32_t source_revision = 1;
unsigned source_count = 20;
bool source_error = false;
bool reverse_items = false;
bool nested_items = false;
int event_x_offset = 0;
bool fail_allocations = false;
size_t fail_after = SIZE_MAX;
std::unordered_set<void*> allocations;
JsonDocument weather_data;
JsonDocument showcase_values;
JsonDocument preview_data;
bool preview_mode = false;
bool preview_expected_source_error = false;
bool preview_unexpected_source_error = false;
unsigned showcase_resolutions = 0;
const char* weather_state = "healthy";
uint32_t weather_revision = 1;
bool weather_configured = true;
bool change_weather_revision_on_root = false;
std::vector<std::string> feedback_patterns;
std::vector<std::string> alert_patterns;
const ListSourceField event_fields[] = {
    {"id", "ID", ListSourceFieldType::String, false},
    {"title", "Title", ListSourceFieldType::String, false},
    {"x", "X", ListSourceFieldType::Number, false},
    {"y", "Y", ListSourceFieldType::Number, false},
    {"width", "Width", ListSourceFieldType::Number, false},
    {"height", "Height", ListSourceFieldType::Number, false}
};
const ListSourceField fields[] = {
    {"id", "ID", ListSourceFieldType::String, false},
    {"title", "Title", ListSourceFieldType::String, false},
    {"value", "Value", ListSourceFieldType::String, true},
    {"unit", "Unit", ListSourceFieldType::String, false},
    {"events", "Events", ListSourceFieldType::Collection, true, event_fields, 6}
};
const ListSourceField preview_health_fields[] = {
    {"id", "ID", ListSourceFieldType::String, false},
    {"title", "Title", ListSourceFieldType::String, false},
    {"value", "Value", ListSourceFieldType::Scalar, true},
    {"unit", "Unit", ListSourceFieldType::String, false},
    {"severity", "Severity", ListSourceFieldType::String, true},
};
ListSourceLoadStep preview_collection(const char* token, ListSourceSnapshot* snapshot, const char** error) {
    JsonVariantConst value = preview_data["collections"][token];
    if (value["error"].is<const char*>()) {
        preview_expected_source_error = true;
        *error = value["error"];
        return ListSourceLoadStep::Failed;
    }
    if (!value.is<JsonArrayConst>()) {
        preview_unexpected_source_error = true;
        *error = "collection is missing from preview fixtures";
        return ListSourceLoadStep::Failed;
    }
    for (JsonObjectConst item : value.as<JsonArrayConst>()) {
        if ((*error = snapshot->append(item))) {
            preview_unexpected_source_error = true;
            return ListSourceLoadStep::Failed;
        }
    }
    return ListSourceLoadStep::Complete;
}
ListSourceDescriptor source{
    "[health:metrics]", "Metrics", fields, 5,
    [] { return source_revision; },
    [](void**, ListSourceSnapshot* snapshot, const char** error) {
        if (preview_mode) {
            return preview_collection("[health:metrics]", snapshot, error);
        }
        if (source_error) { *error = "fixture source failure"; return ListSourceLoadStep::Failed; }
        for (unsigned i = 0; i < source_count; ++i) {
            unsigned index = reverse_items ? source_count - i : i + 1;
            JsonDocument document;
            auto item = document.to<JsonObject>();
            char text[64];
            snprintf(text, sizeof(text), nested_items ? "day_%02u" : "metric_%02u", index);
            item["id"] = text;
            snprintf(text, sizeof(text), nested_items ? "Day %02u" : "Metric %02u", index);
            item["title"] = text;
            item["value"] = "124";
            item["unit"] = "KiB";
            if (nested_items) {
                JsonArray events = item.createNestedArray("events");
                for (unsigned event_index = 0; event_index < 2; ++event_index) {
                    JsonObject event = events.add<JsonObject>();
                    snprintf(text, sizeof(text), "event_%u", event_index);
                    event["id"] = text;
                    snprintf(text, sizeof(text), "Event %u", event_index);
                    event["title"] = text;
                    event["x"] = 4 + event_index * 32 + event_x_offset;
                    event["y"] = event_index * 20;
                    event["width"] = 44 + event_index * 16;
                    event["height"] = 25 + event_index * 5;
                }
            }
            if (const char* failure = snapshot->append(item)) {
                *error = failure;
                return ListSourceLoadStep::Failed;
            }
        }
        return ListSourceLoadStep::Complete;
    }, [](void*) {}
};
const ListSourceField pad_fields[] = {
    {"id", "ID", ListSourceFieldType::String, false},
    {"title", "Title", ListSourceFieldType::String, false},
};
ListSourceLoadStep pads_step(void**, ListSourceSnapshot* snapshot, const char** error) {
    if (preview_mode) {
        return preview_collection("[pad:pads]", snapshot, error);
    }
    for (unsigned i = 0; i < source_count; ++i) {
        JsonDocument document;
        auto item = document.to<JsonObject>();
        char text[32];
        snprintf(text, sizeof(text), "pad_%02u", i);
        item["id"] = text;
        snprintf(text, sizeof(text), "Pad %02u", i);
        item["title"] = text;
        if ((*error = snapshot->append(JsonObjectConst(item))))
            return ListSourceLoadStep::Failed;
    }
    return ListSourceLoadStep::Complete;
}

std::string catalog_text() {
    std::ifstream input(TEMPLATE_EXAMPLES);
    std::string text(std::istreambuf_iterator<char>(input), {});
    JsonDocument document;
    EXPECT_FALSE(deserializeJson(document, text, DeserializationOption::NestingLimit(24)));
    document["templates"][1]["view"]["style"]["font_size"] = 14;
    text.clear();
    serializeJson(document, text);
    return text;
}

void save_catalog(const std::string& text) {
    uint32_t admission;
    ASSERT_EQ(template_catalog_service_begin_save(&admission), TemplateCatalogServiceResult::Ok);
    TemplateCatalogError error;
    const auto saved = template_catalog_service_save(admission, text.c_str(), text.size(), &error);
    EXPECT_EQ(saved.result, TemplateCatalogServiceResult::Ok) << error.path << ": " << error.message;
    ASSERT_TRUE(template_catalog_service_end_save(admission));
}

void save_button_view(const std::string& children) {
    save_catalog(R"({"schema":2,"templates":[{"id":"health_overview","name":"Buttons",
        "view":{"type":"column","children":[)" + children + "]}}]}");
}

void parse_action(ButtonAction& action, ActionStorage& storage, const char* json) {
    JsonDocument document;
    ASSERT_FALSE(deserializeJson(document, json));
    ActionStorageScope scope(&storage);
    action_parse(document.as<JsonObject>(), action);
    ASSERT_EQ(action.type[0], '@');
    ASSERT_FALSE(storage.failed);
}

void setup_config(unsigned span = 1) {
    for (unsigned i = 0; i < 2; ++i) {
        ASSERT_EQ(configs[i].ref_count, 0);
        action_storage_clear(configs[i].action_storage);
        configs[i] = {};
        buttons[i] = {};
        auto& pad = configs[i];
        auto& button = buttons[i];
        strlcpy(pad.layout, "grid", sizeof(pad.layout));
        strlcpy(pad.bg_color, "#000000", sizeof(pad.bg_color));
        pad.cols = span;
        pad.rows = 1;
        pad.template_pad = -1;
        pad.button_count = pad.main_button_count = pad.button_capacity = 1;
        pad.buttons = &button;
        button.col_span = span;
        button.row_span = 1;
        strlcpy(button.bg_color, "#202020", sizeof(button.bg_color));
        strlcpy(button.fg_color, "#FFFFFF", sizeof(button.fg_color));
        strlcpy(button.border_width, "0", sizeof(button.border_width));
        strlcpy(button.corner_radius, "0", sizeof(button.corner_radius));
        strlcpy(button.content_pad, "0", sizeof(button.content_pad));
        button.bg_opacity = 100;
        if (i) {
            strlcpy(button.label_center, "Navigation target", sizeof(button.label_center));
            continue;
        }
        strlcpy(button.widget.type, "template", sizeof(button.widget.type));
        JsonDocument document;
        document["widget_template_id"] = "health_overview";
        ASSERT_TRUE(widget_find("template")->parseOwnedConfig(document.as<JsonObject>(), button.widget.data));
        parse_action(button.actions[0], pad.action_storage,
            R"({"op":"variable.set","args":{"name":"taps","value":{"$template":"[expr:[var:taps|0]+1;%.0f]"}}})");
        button.action_count = 1;
        parse_action(button.lp_actions[0], pad.action_storage,
            R"({"op":"variable.set","args":{"name":"holds","value":{"$template":"[expr:[var:holds|0]+1;%.0f]"}}})");
        button.lp_action_count = 1;
    }
    ++config_generation;
}

int counter(const char* name) {
    char text[32] = {};
    EXPECT_EQ(runtime_variable_get(name, text, sizeof(text)), RUNTIME_VARIABLE_FOUND);
    return atoi(text);
}
void reset_counters() {
    runtime_variable_set("taps", "0");
    runtime_variable_set("holds", "0");
    runtime_variable_set("verticals", "0");
    navigation_requests = 0;
}

lv_obj_t* label(lv_obj_t* root, const char* text) {
    if (text && lv_obj_check_type(root, &lv_label_class) && !strcmp(lv_label_get_text(root), text)) return root;
    for (unsigned i = 0; i < lv_obj_get_child_count(root); ++i)
        if (auto* found = label(lv_obj_get_child(root, i), text)) return found;
    return nullptr;
}
void labels(lv_obj_t* root, const char* text, std::vector<lv_obj_t*>& result) {
    if (lv_obj_check_type(root, &lv_label_class) && !strcmp(lv_label_get_text(root), text))
        result.push_back(root);
    for (unsigned i = 0; i < lv_obj_get_child_count(root); ++i)
        labels(lv_obj_get_child(root, i), text, result);
}
int top(lv_obj_t* object) { lv_area_t bounds; lv_obj_get_coords(object, &bounds); return bounds.y1; }

class TemplateWidget : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        lv_init();
        var_binding_init();
        expr_binding_init();
        pad_binding_init();
        item_binding_init();
        event_binding_init();
        external_binding_init();
        template_discovery_init();
        ASSERT_TRUE(list_source_register(&source));
        static const ListSourceDescriptor pads{"[pad:pads]", "Pads", pad_fields, 2,
            source.revision, pads_step, source.finish};
        ASSERT_TRUE(list_source_register(&pads));
        auto preview_time = [](const char* params, char* output, size_t capacity) {
            const auto value = preview_data["time"][params].as<JsonVariantConst>();
            if (!preview_mode || !value.is<const char*>()) return BINDING_RESOLVER_UNAVAILABLE;
            strlcpy(output, value.as<const char*>(), capacity);
            return BINDING_RESOLVER_RESOLVED;
        };
        ASSERT_TRUE(binding_template_register("time", preview_time, nullptr,
            {1, 2, 0, -1, BINDING_VALIDATION_STANDARD, true}));
        auto showcase_value = [](const char* params, char* output, size_t capacity) {
            ++showcase_resolutions;
            const char* separator = strchr(params, ';');
            const std::string key(params, separator ? size_t(separator - params) : strlen(params));
            const auto value = showcase_values[key].as<JsonVariantConst>();
            if (value.isNull()) return BINDING_RESOLVER_UNAVAILABLE;
            if (separator && key == "wifi_rssi")
                snprintf(output, capacity, "%d dBm", value.as<int>());
            else
                strlcpy(output, value.as<const char*>(), capacity);
            return BINDING_RESOLVER_RESOLVED;
        };
        ASSERT_TRUE(binding_template_register("timer", showcase_value, nullptr,
            {1, 1, 0, -1, BINDING_VALIDATION_STANDARD, true}));
        ASSERT_TRUE(binding_template_register("health", showcase_value, nullptr,
            {1, 2, 0, -1, BINDING_VALIDATION_STANDARD, true}));
        parse_action(right_swipe, swipe_storage, R"({"op":"screen.open","args":{"target":"pad_1"}})");
        parse_action(vertical_swipe, swipe_storage,
            R"({"op":"variable.set","args":{"name":"verticals","value":{"$template":"[expr:[var:verticals|0]+1;%.0f]"}}})");
    }
    static void TearDownTestSuite() {
        action_storage_clear(swipe_storage);
        lv_deinit();
    }
    void SetUp() override {
        feedback_patterns.clear();
        alert_patterns.clear();
#if HAS_AUDIO
        device_config.tap_beep[0] = '\0';
        device_config.lp_beep[0] = '\0';
#endif
        template_catalog_service_reset_for_test();
        LittleFS = {};
#if HAS_TTF_FONTS
        LittleFS.files["/fonts/test-font.ttf"] =
            std::vector<uint8_t>(template_font_fixture, template_font_fixture + sizeof(template_font_fixture));
#endif
        const auto text = catalog_text();
        LittleFS.files["/config/templates.json"] = std::vector<uint8_t>(text.begin(), text.end());
        template_catalog_service_init();
        ASSERT_EQ(template_catalog_service_state(), TemplateCatalogState::Ready);
        ++source_revision;
        source_count = 20;
        source_error = reverse_items = nested_items = fail_allocations = false;
        weather_data.clear();
        showcase_values.clear();
        preview_data.clear();
        preview_mode = preview_expected_source_error = preview_unexpected_source_error = false;
        weather_state = "healthy";
        ++weather_revision;
        weather_configured = true;
        change_weather_revision_on_root = false;
        event_x_offset = 0;
        fail_after = SIZE_MAX;
        device_typography_init("@builtin", 0);
        device_typography_fonts().clear();
        pending_pad = -1;
        destroy_on_navigation = show_on_navigation = nullptr;
        runtime_variable_set("status", "Ready");
    }
    void TearDown() override {
        EXPECT_TRUE(time_service_set_timezone("UTC"));
        fail_allocations = false;
        fail_after = SIZE_MAX;
        template_catalog_service_reset_for_test();
        device_typography_init("@builtin", 0);
        device_typography_fonts().clear();
        for (auto& pad : configs) action_storage_clear(pad.action_storage);
        // The global variable/action stores intentionally outlive individual tests.
    }

    void use_sample_font() {
#if HAS_TTF_FONTS
        if (const char* path = getenv("TEMPLATE_WIDGET_FONT_FILE")) {
            std::ifstream input(path, std::ios::binary);
            ASSERT_TRUE(input.is_open()) << path;
            auto& bytes = LittleFS.files["/fonts/test-font.ttf"];
            bytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
            ASSERT_FALSE(bytes.empty()) << path;
        }
        device_typography_init("test-font", 0);
#endif
    }

    struct Fixture {
        DisplayManager manager;
        lv_display_t* display;
        lv_indev_t* input;
        std::unique_ptr<PadScreen> pad, target;
        lv_point_t point{};
        bool pressed = false;
        uint8_t buffer[320 * 20 * 4]{};
        Fixture(int width, int height, unsigned span = 1) {
            setup_config(span);
            manager.width = width;
            manager.height = height;
            displayManager = &manager;
            display = lv_display_create(width, height);
            lv_display_set_default(display);
            lv_display_set_buffers(display, buffer, nullptr, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
            lv_display_set_flush_cb(display,
                [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
            pad = std::make_unique<PadScreen>(0, &manager);
            target = std::make_unique<PadScreen>(1, &manager);
            pad->create();
            target->create();
            pad->show();
            pad->update();
            settle();
            input = lv_indev_create();
            lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
            lv_indev_set_display(input, display);
            lv_indev_set_user_data(input, this);
            lv_indev_set_long_press_time(input, 500);
            lv_indev_set_read_cb(input, [](lv_indev_t* device, lv_indev_data_t* data) {
                const auto* self = static_cast<Fixture*>(lv_indev_get_user_data(device));
                data->point = self->point;
                data->state = self->pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
            });
            reset_counters();
            lv_tick_inc(400);
        }
        ~Fixture() {
            lv_indev_delete(input);
            pad->hide();
            target->hide();
            lv_screen_load(lv_obj_create(nullptr));
            pad.reset();
            target.reset();
            lv_display_delete(display);
            displayManager = nullptr;
            EXPECT_EQ(configs[0].ref_count, 0);
            EXPECT_EQ(configs[1].ref_count, 0);
        }
        void settle() {
            for (int i = 0; i < 8; ++i) {
                lv_tick_inc(100);
                list_source_loop();
                pad->pollLiveData(true);
            }
            lv_obj_update_layout(lv_screen_active());
        }
        lv_obj_t* find(const char* text) { return label(lv_screen_active(), text); }
        void gesture(const char* text, bool hold = false) {
            lv_obj_t* object = find(text);
            ASSERT_NE(object, nullptr) << text;
            lv_area_t area;
            lv_obj_get_coords(object, &area);
            const int x = (area.x1 + area.x2) / 2, y = (area.y1 + area.y2) / 2;
            lv_tick_inc(400);
            sample(x, y, true);
            if (hold) sample(x, y, true, 600);
            sample(x, y, false);
        }
        void set_actions(const char* tap, const char* hold = "[]") {
            pad->hide();
            pad.reset();
            JsonDocument document;
            ActionStorageScope scope(&configs[0].action_storage);
            ASSERT_FALSE(deserializeJson(document, tap));
            buttons[0].action_count = action_list_parse(document.as<JsonVariant>(),
                buttons[0].actions, MAX_BUTTON_ACTIONS);
            ASSERT_FALSE(deserializeJson(document, hold));
            buttons[0].lp_action_count = action_list_parse(document.as<JsonVariant>(),
                buttons[0].lp_actions, MAX_BUTTON_ACTIONS);
            pad = std::make_unique<PadScreen>(0, &manager);
            pad->create();
            pad->show();
            pad->update();
            settle();
        }
        lv_obj_t* body() {
            auto* title = find("Metric 01");
            return title ? lv_obj_get_parent(lv_obj_get_parent(title)) : nullptr;
        }
        void sample(int x, int y, bool down, unsigned elapsed = 20) {
            point = {x, y};
            pressed = down;
            lv_tick_inc(elapsed);
            lv_indev_read(input);
        }
        void return_from_navigation() {
            ASSERT_EQ(pending_pad, 1);
            pending_pad = -1;
            auto* before = lv_screen_active();
            pad->hide();
            target->show();
            target->update();
            ASSERT_NE(before, lv_screen_active());
            target->hide();
            pad->show();
            pad->update();
            settle();
            ASSERT_EQ(lv_screen_active(), before);
        }
        std::vector<uint8_t> render_pixels() {
            const int display_width = manager.width, display_height = manager.height;
            std::vector<uint8_t> pixels(display_width * display_height * 3);
            std::vector<uint8_t> draw_buffer(pixels.size());
            const auto previous_format = lv_display_get_color_format(display);
            lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
            lv_display_set_buffers(display, draw_buffer.data(), nullptr, draw_buffer.size(),
                                   LV_DISPLAY_RENDER_MODE_PARTIAL);
            lv_display_set_user_data(display, &pixels);
            lv_display_set_flush_cb(display,
                [](lv_display_t* display, const lv_area_t* area, uint8_t* data) {
                    auto& pixels = *static_cast<std::vector<uint8_t>*>(lv_display_get_user_data(display));
                    const int stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB888);
                    const int width = lv_display_get_horizontal_resolution(display);
                    for (int y = area->y1; y <= area->y2; ++y)
                        memcpy(pixels.data() + (y * width + area->x1) * 3,
                               data + (y - area->y1) * stride, lv_area_get_width(area) * 3);
                    lv_display_flush_ready(display);
                });
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(display);
            EXPECT_TRUE(std::any_of(pixels.begin(), pixels.end(), [](uint8_t pixel) { return pixel != 0; }));
            lv_display_set_user_data(display, nullptr);
            lv_display_set_flush_cb(display,
                [](lv_display_t* display, const lv_area_t*, uint8_t*) { lv_display_flush_ready(display); });
            lv_display_set_color_format(display, previous_format);
            lv_display_set_buffers(display, buffer, nullptr, sizeof(buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
            return pixels;
        }
        void capture(const char* name, int width, int height) {
            const char* directory = getenv("TEMPLATE_WIDGET_PREVIEW_DIR");
            if (!directory) return;
            const auto pixels = render_pixels();
            const int display_width = manager.width;
            const std::string path = std::string(directory) + "/" + name + "-" +
                std::to_string(width) + "x" + std::to_string(height) + ".ppm";
            std::ofstream output(path, std::ios::binary);
            EXPECT_TRUE(output.is_open());
            output << "P6\n" << width << ' ' << height << "\n255\n";
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x) {
                    const size_t offset = (y * display_width + x) * 3;
                    const char rgb[] = {char(pixels[offset + 2]), char(pixels[offset + 1]), char(pixels[offset])};
                    output.write(rgb, 3);
                }
            EXPECT_TRUE(output.good());
        }
    };

    struct Consumer {
        ButtonTile tile{};
        const WidgetType* type = widget_find("template");
        Consumer(int width, int height, const char* id = "health_overview",
                 const PadBinding* aliases = nullptr, uint8_t count = 0) {
            tile.obj = lv_obj_create(lv_screen_active());
            lv_obj_remove_style_all(tile.obj);
            lv_obj_set_size(tile.obj, width, height);
            lv_obj_set_scrollable(tile.obj, false);
            tile.pad_bindings = aliases;
            tile.pad_binding_count = count;
            JsonDocument document;
            document["widget_template_id"] = id;
            EXPECT_TRUE(type->parseOwnedConfig(document.as<JsonObject>(), tile.widget_cfg.data));
            const auto scale = pad_get_scale_info();
            type->createUI(tile.obj, &tile.widget_cfg, &buttons[0], nullptr, &scale, &tile.widget_state);
        }
        ~Consumer() {
            type->onHide(&tile.widget_state);
            type->onHide(&tile.widget_state);
            type->destroyUI(&tile.widget_state);
            type->destroyUI(&tile.widget_state);
            lv_obj_delete(tile.obj);
        }
        void poll() {
            for (int i = 0; i < 8; ++i) {
                lv_tick_inc(100);
                list_source_loop();
                type->tick(tile.obj, &tile.widget_cfg, &tile.widget_state);
            }
            lv_obj_update_layout(tile.obj);
        }
        lv_obj_t* find(const char* text) { return label(tile.obj, text); }
        lv_obj_t* body() {
            auto* title = find("Metric 01");
            return title ? lv_obj_get_parent(lv_obj_get_parent(title)) : nullptr;
        }
    };
};
}

#if HAS_AUDIO
void audio_feedback(const char* pattern) { feedback_patterns.emplace_back(pattern); }
bool audio_submit_tone(const char* pattern, uint16_t, bool, AudioPlaybackGuard,
                       uint32_t, bool, AudioPlaybackFinished, AudioVolumeMode) {
    alert_patterns.emplace_back(pattern);
    return true;
}
void audio_stop() { std::abort(); }
void audio_stop_all() { std::abort(); }
void audio_stop_owned(AudioPlaybackGuard, uint32_t) { std::abort(); }
#endif

void* heap_caps_malloc(size_t size, uint32_t) {
    if (fail_allocations || !fail_after--) return nullptr;
    void* memory = malloc(size);
    if (memory) allocations.insert(memory);
    return memory;
}
bool external_data_get_value(const char* name, const char* path, char* out, size_t out_len) {
    if (preview_mode)
        return binding_value_select_json(preview_data["external"][name].as<JsonVariantConst>(), path, out, out_len);
    return weather_configured && !strcmp(name, "weather") &&
        binding_value_select_json(weather_data.as<JsonVariantConst>(), path, out, out_len);
}
bool external_data_get_stat(const char* name, const char* key, char* out, size_t out_len) {
    if (strcmp(name, "weather")) return false;
    const char* value = !strcmp(key, "state") ? weather_state : !strcmp(key, "age") ? "42" : nullptr;
    if (!value || strlen(value) >= out_len) return false;
    strlcpy(out, value, out_len);
    return true;
}
ExternalDataCollectionState external_data_collection_state(const char* name, uint32_t* revision,
                                                            const char** error) {
    if (revision) *revision = weather_revision;
    if (error) *error = nullptr;
    if (preview_mode) {
        if (preview_data["external"][name].is<JsonObjectConst>()) return ExternalDataCollectionState::Ready;
        preview_unexpected_source_error = true;
        if (error) *error = "external source is missing from preview fixtures";
        return ExternalDataCollectionState::Error;
    }
    if (strcmp(name, "weather") || !weather_configured) {
        if (error) *error = "external source is not configured";
        return ExternalDataCollectionState::Error;
    }
    if (weather_data.is<JsonObjectConst>()) return ExternalDataCollectionState::Ready;
    if (!strcmp(weather_state, "waiting")) return ExternalDataCollectionState::Loading;
    if (error) *error = "external source has no cached data";
    return ExternalDataCollectionState::Error;
}
ExternalDataSnapshot* external_data_snapshot_acquire(const char* name, uint32_t* revision,
                                                     const char** error) {
    if (error) *error = nullptr;
    if (preview_mode) {
        auto value = preview_data["external"][name].as<JsonVariantConst>();
        if (!value.is<JsonObjectConst>()) {
            if (error) *error = "external source is missing from preview fixtures";
            return nullptr;
        }
        auto* snapshot = new(std::nothrow) ExternalDataSnapshot;
        if (!snapshot) {
            if (error) *error = "snapshot allocation failed";
            return nullptr;
        }
        snapshot->revision = weather_revision;
        snapshot->document.set(value);
        if (snapshot->document.overflowed()) {
            delete snapshot;
            if (error) *error = "snapshot allocation failed";
            return nullptr;
        }
        if (revision) *revision = snapshot->revision;
        return snapshot;
    }
    if (strcmp(name, "weather") || !weather_configured ||
        !weather_data.is<JsonObjectConst>()) {
        if (error) *error = "external source snapshot is unavailable";
        return nullptr;
    }
    auto* snapshot = new(std::nothrow) ExternalDataSnapshot;
    if (!snapshot) {
        if (error) *error = "snapshot allocation failed";
        return nullptr;
    }
    snapshot->revision = weather_revision;
    snapshot->document.set(weather_data.as<JsonVariantConst>());
    if (snapshot->document.overflowed()) {
        delete snapshot;
        if (error) *error = "snapshot allocation failed";
        return nullptr;
    }
    if (revision) *revision = snapshot->revision;
    return snapshot;
}
JsonVariantConst external_data_snapshot_root(const ExternalDataSnapshot* snapshot) {
    if (change_weather_revision_on_root) {
        change_weather_revision_on_root = false;
        ++weather_revision;
    }
    return snapshot ? snapshot->document.as<JsonVariantConst>() : JsonVariantConst();
}
void external_data_snapshot_release(ExternalDataSnapshot* snapshot) { delete snapshot; }
void* heap_caps_realloc(void* pointer, size_t size, uint32_t) {
    if (fail_allocations || !fail_after--) return nullptr;
    allocations.erase(pointer);
    void* memory = realloc(pointer, size);
    if (memory) allocations.insert(memory);
    else if (pointer && size) allocations.insert(pointer);
    return memory;
}
void heap_caps_free(void* memory) { allocations.erase(memory); free(memory); }
bool psramFound() { return true; }
size_t heap_caps_get_total_size(uint32_t) { return 1024 * 1024; }

extern "C" const PadConfig* pad_config_acquire(uint8_t pad) {
    if (pad >= 2) return nullptr;
    ++configs[pad].ref_count;
    return &configs[pad];
}
extern "C" void pad_config_release(const PadConfig* pad) {
    if (pad) --const_cast<PadConfig*>(pad)->ref_count;
}
extern "C" uint32_t pad_config_get_generation() { return config_generation; }
void display_manager_show_screen(const char* id, bool* ok, bool interactive) {
    EXPECT_TRUE(interactive);
    EXPECT_STREQ(id, "pad_1");
    ++navigation_requests;
    pending_pad = 1;
    *ok = true;
    if (destroy_on_navigation) {
        PadScreen* previous = destroy_on_navigation;
        PadScreen* next = show_on_navigation;
        destroy_on_navigation = show_on_navigation = nullptr;
        previous->hide();
        next->show();
        next->update();
        previous->destroy();
    }
}
bool swipe_config_copy_action(SwipeDirection direction, ButtonAction& action, ActionStorage& storage) {
    return action_storage_copy_actions(storage, &action,
        direction == SWIPE_RIGHT ? &right_swipe : &vertical_swipe, 1);
}

TEST(TemplateWidgetCatalog, AdvertisesRegisteredTemplate) {
    JsonDocument document;
    JsonArray catalog = document.to<JsonArray>();
    widget_preview_catalog_emit(catalog);

    bool found = false;
    for (JsonObjectConst widget : catalog) {
        if (widget["type"] == "template") {
            found = true;
            EXPECT_EQ(widget["name"].as<std::string>(), "Template");
            EXPECT_EQ(widget["icon"].as<std::string>(), "widgets");
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(TemplateWidget, DISABLED_RenderAuthorPreview) {
    const char* catalog_path = getenv("TEMPLATE_PREVIEW_CATALOG");
    if (!catalog_path) GTEST_SKIP() << "Invoked by the template preview tool";
    const char* fixture_path = getenv("TEMPLATE_PREVIEW_FIXTURES");
    const char* id = getenv("TEMPLATE_PREVIEW_ID");
    const char* width_text = getenv("TEMPLATE_PREVIEW_WIDTH");
    const char* height_text = getenv("TEMPLATE_PREVIEW_HEIGHT");
    ASSERT_TRUE(fixture_path && id && width_text && height_text);
    const int width = atoi(width_text), height = atoi(height_text);
    ASSERT_GE(width, 1);
    ASSERT_LE(width, 1024);
    ASSERT_GE(height, 1);
    ASSERT_LE(height, 1024);

    std::ifstream fixture_input(fixture_path);
    ASSERT_TRUE(fixture_input.is_open()) << fixture_path;
    std::string fixture_text{std::istreambuf_iterator<char>(fixture_input), {}};
    ASSERT_FALSE(deserializeJson(preview_data, fixture_text, DeserializationOption::NestingLimit(24)));
    ASSERT_TRUE(preview_data.is<JsonObjectConst>());
    for (JsonPairConst pair : preview_data["variables"].as<JsonObjectConst>()) {
        ASSERT_TRUE(pair.value().is<const char*>()) << pair.key().c_str();
        const auto result = runtime_variable_set(pair.key().c_str(), pair.value().as<const char*>());
        ASSERT_TRUE(result == RUNTIME_VARIABLE_STORED || result == RUNTIME_VARIABLE_UNCHANGED)
            << "Could not set preview variable: " << pair.key().c_str();
    }
    for (JsonPairConst pair : preview_data["values"].as<JsonObjectConst>())
        showcase_values[pair.key()] = pair.value();
    weather_data.set(preview_data["external"]["weather"]);

    static const ListSourceField preview_event_fields[] = {
        {"id", "ID", ListSourceFieldType::String, false},
        {"title", "Title", ListSourceFieldType::String, false},
    };
    static const ListSourceField group_fields[] = {
        {"id", "ID", ListSourceFieldType::String, false},
        {"title", "Title", ListSourceFieldType::String, false},
        {"events", "Events", ListSourceFieldType::Collection, false, preview_event_fields, 2},
    };
    static const ListSourceDescriptor groups{
        "[preview:groups]", "Preview-only groups", group_fields, 3,
        [] { return source_revision; },
        [](void**, ListSourceSnapshot* snapshot, const char** error) {
            return preview_collection("[preview:groups]", snapshot, error);
        }, [](void*) {}
    };
    ASSERT_TRUE(list_source_register(&groups));
    source.fields = preview_health_fields;
    source.field_count = sizeof(preview_health_fields) / sizeof(preview_health_fields[0]);
    preview_mode = true;
    std::ifstream input(catalog_path, std::ios::binary);
    ASSERT_TRUE(input.is_open()) << catalog_path;
    const std::string catalog{std::istreambuf_iterator<char>(input), {}};
    save_catalog(catalog);
    ASSERT_FALSE(HasFailure());
    TemplateCatalogGeneration* generation = template_catalog_service_acquire();
    ASSERT_NE(generation, nullptr);
    const bool found = template_catalog_find(template_catalog_service_catalog(generation), id) != nullptr;
    template_catalog_service_release(generation);
    ASSERT_TRUE(found) << "Template not found: " << id;
    Fixture fixture(width, height);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x202020), 0);
    lv_obj_set_style_text_color(lv_screen_active(), lv_color_white(), 0);
    TemplateWidgetMetrics before;
    ASSERT_TRUE(template_widget_metrics_snapshot(&before));
    Consumer consumer(width, height, id);
    consumer.poll();
    TemplateWidgetMetrics metrics;
    ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
    ASSERT_FALSE(preview_unexpected_source_error) << metrics.last_error << " at " << metrics.node_path;
    if (!preview_expected_source_error) {
        ASSERT_EQ(metrics.error_count, before.error_count)
            << metrics.last_error << " at " << metrics.node_path
            << " property=" << metrics.property_path << " binding=" << metrics.binding;
        ASSERT_EQ(metrics.source_errors, 0) << metrics.last_error << " at " << metrics.node_path;
    } else {
        ASSERT_STREQ(metrics.last_error, "Source error")
            << metrics.last_error << " at " << metrics.node_path;
    }
    ASSERT_EQ(metrics.source_loading, 0) << "Collection is still loading";
    fixture.capture("preview", width, height);
}

TEST_F(TemplateWidget, GraphicsPrimitivesPaintAndRotateFromBindings) {
    Fixture fixture(120, 120);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(R"({"schema":2,"templates":[{"id":"drawing","name":"Drawing","view":{
      "type":"column","children":[{"type":"overlay","height":"fill","style":{"background":"#102030"},
      "children":[
        {"type":"line","points":[[20,30],[80,30]],"pivot":[50,30],"angle":"[var:rotation]",
         "stroke":3,"color":"#FF0000"},
        {"type":"polygon","points":[[20,60],[40,60],[30,90]],"color":"#00FF00"},
        {"type":"arc","center":[90,90],"radius":15,"start":0,"sweep":360,
         "stroke":3,"color":"#0000FF"}]}]}}]})");
    runtime_variable_set("rotation", "0");
    TemplateWidgetMetrics before;
    ASSERT_TRUE(template_widget_metrics_snapshot(&before));
    Consumer consumer(120, 120, "drawing");
    consumer.poll();
    auto pixels = fixture.render_pixels();
    const auto rgb = [&](int x, int y) {
        const size_t index = (y * 120 + x) * 3;
        return (unsigned(pixels[index + 2]) << 16) | (unsigned(pixels[index + 1]) << 8) | pixels[index];
    };
    EXPECT_EQ(rgb(70, 30), 0xFF0000u);
    EXPECT_EQ(rgb(30, 70), 0x00FF00u);
    EXPECT_EQ(rgb(103, 90), 0x0000FFu);
    EXPECT_EQ(rgb(90, 90), 0x102030u);
    runtime_variable_set("rotation", "90");
    consumer.poll();
    pixels = fixture.render_pixels();
    EXPECT_EQ(rgb(70, 30), 0x102030u);
    EXPECT_EQ(rgb(50, 15), 0xFF0000u);
    TemplateWidgetMetrics after;
    ASSERT_TRUE(template_widget_metrics_snapshot(&after));
    EXPECT_EQ(after.error_count, before.error_count) << after.last_error;
}

TEST_F(TemplateWidget, DrawingsInheritAndUpdateTextColorWithoutChangingExplicitColors) {
    Fixture fixture(100, 100);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(R"({"schema":2,"templates":[{"id":"inherit","name":"Inherit","view":{
      "type":"column","children":[{"type":"overlay","height":"fill","children":[
        {"type":"line","points":[[10,20],[90,20]],"stroke":4},
        {"type":"polyline","points":[[10,30],[50,30],[90,30]],"stroke":4},
        {"type":"polygon","points":[[10,50],[30,50],[30,70],[10,70]]},
        {"type":"arc","center":[70,60],"radius":12,"start":0,"sweep":360,"stroke":4},
        {"type":"line","points":[[10,85],[90,85]],"stroke":4,"color":"#FF0000"}
      ]}]}},{"id":"override","name":"Override","view":{
      "type":"column","children":[{"type":"overlay","height":"fill",
      "style":{"text_color":"[var:ink]"},"children":[
        {"type":"line","points":[[10,20],[90,20]],"stroke":4}
      ]}]}}]})");
    const auto rgb = [](const std::vector<uint8_t>& pixels, int x, int y) {
        const size_t index = (y * 100 + x) * 3;
        return (unsigned(pixels[index + 2]) << 16) | (unsigned(pixels[index + 1]) << 8) | pixels[index];
    };
    {
        Consumer consumer(100, 100, "inherit");
        lv_obj_set_style_bg_color(consumer.tile.obj, lv_color_hex(0x102030), 0);
        lv_obj_set_style_bg_opa(consumer.tile.obj, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(consumer.tile.obj, lv_color_hex(0xABCDEF), 0);
        consumer.poll();
        auto pixels = fixture.render_pixels();
        for (const auto& point : {lv_point_t{50, 20}, lv_point_t{25, 30},
                                  lv_point_t{16, 60}, lv_point_t{80, 60}})
            EXPECT_EQ(rgb(pixels, point.x, point.y), 0xABCDEFu);
        EXPECT_EQ(rgb(pixels, 50, 85), 0xFF0000u);
        EXPECT_EQ(rgb(pixels, 5, 5), 0x102030u);
        lv_obj_set_style_bg_color(consumer.tile.obj, lv_color_hex(0xF0E0D0), 0);
        lv_obj_set_style_text_color(consumer.tile.obj, lv_color_hex(0x123456), 0);
        consumer.poll();
        pixels = fixture.render_pixels();
        for (const auto& point : {lv_point_t{50, 20}, lv_point_t{25, 30},
                                  lv_point_t{16, 60}, lv_point_t{80, 60}})
            EXPECT_EQ(rgb(pixels, point.x, point.y), 0x123456u);
        EXPECT_EQ(rgb(pixels, 50, 85), 0xFF0000u);
        EXPECT_EQ(rgb(pixels, 5, 5), 0xF0E0D0u);
    }
    runtime_variable_set("ink", "#2468AC");
    Consumer override(100, 100, "override");
    lv_obj_set_style_text_color(override.tile.obj, lv_color_hex(0xFFFFFF), 0);
    override.poll();
    auto pixels = fixture.render_pixels();
    EXPECT_EQ(rgb(pixels, 50, 20), 0x2468ACu);
    runtime_variable_set("ink", "#13579B");
    override.poll();
    pixels = fixture.render_pixels();
    EXPECT_EQ(rgb(pixels, 50, 20), 0x13579Bu);
}

TEST_F(TemplateWidget, AspectRatioFitsAvailableSlotAndScalesOverlayText) {
    Fixture fixture(400, 400);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(R"({"schema":2,"templates":[{"id":"fit","name":"Fit","view":{
      "type":"column","style":{"align":"center","justify":"center","font":"@builtin"},"children":[
        {"type":"overlay","height":"fill","aspect_ratio":1,"children":[
          {"type":"label","width":"100%","height":"100%","text":"A",
           "style":{"font_size":{"relative_to":"overlay","scale":0.1,"min":12,"max":36}}}
        ]}
      ]}},{"id":"wide","name":"Wide","view":{
      "type":"column","style":{"align":"center","justify":"center"},"children":[
        {"type":"overlay","height":"fill","aspect_ratio":1.7777778,"children":[
          {"type":"label","text":"Wide"}
        ]}
      ]}}]})");
    Consumer square(320, 240, "fit");
    square.poll();
    auto* label = square.find("A");
    ASSERT_NE(label, nullptr);
    auto* overlay = lv_obj_get_parent(lv_obj_get_parent(label));
    EXPECT_EQ(lv_obj_get_width(overlay), 240);
    EXPECT_EQ(lv_obj_get_height(overlay), 240);
    EXPECT_EQ(lv_obj_get_x(overlay), 40);
    EXPECT_EQ(lv_obj_get_y(overlay), 0);
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), pad_font_by_size(24));
    lv_obj_set_size(square.tile.obj, 160, 320);
    lv_obj_update_layout(square.tile.obj);
    square.poll();
    EXPECT_EQ(lv_obj_get_width(overlay), 160);
    EXPECT_EQ(lv_obj_get_height(overlay), 160);
    EXPECT_EQ(lv_obj_get_x(overlay), 0);
    EXPECT_EQ(lv_obj_get_y(overlay), 80);
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), pad_nearest_bitmap_font(16));

    Consumer wide(320, 240, "wide");
    wide.poll();
    auto* wide_label = wide.find("Wide");
    ASSERT_NE(wide_label, nullptr);
    auto* wide_overlay = lv_obj_get_parent(lv_obj_get_parent(wide_label));
    EXPECT_EQ(lv_obj_get_width(wide_overlay), 320);
    EXPECT_EQ(lv_obj_get_height(wide_overlay), 180);
    EXPECT_EQ(lv_obj_get_y(wide_overlay), 30);
}

TEST_F(TemplateWidget, PercentageStrokeScalesWithOverlay) {
    Fixture fixture(200, 200);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(R"({"schema":2,"templates":[{"id":"stroke","name":"Stroke","view":{
      "type":"column","children":[{"type":"overlay","height":"fill",
      "style":{"background":"#102030"},"children":[
        {"type":"line","points":[["20%","50%"],["80%","50%"]],"stroke":"10%","color":"#FF0000"}
      ]}]}}]})");
    Consumer consumer(100, 100, "stroke");
    consumer.poll();
    auto pixels = fixture.render_pixels();
    const auto rgb = [&](int x, int y) {
        const size_t index = (y * 200 + x) * 3;
        return (unsigned(pixels[index + 2]) << 16) | (unsigned(pixels[index + 1]) << 8) | pixels[index];
    };
    EXPECT_EQ(rgb(50, 54), 0xFF0000u);
    EXPECT_EQ(rgb(50, 58), 0x102030u);
    lv_obj_set_size(consumer.tile.obj, 200, 200);
    lv_obj_update_layout(consumer.tile.obj);
    consumer.poll();
    pixels = fixture.render_pixels();
    EXPECT_EQ(rgb(100, 108), 0xFF0000u);
    EXPECT_EQ(rgb(100, 113), 0x102030u);
}

TEST_F(TemplateWidget, GraphicsSamplesRenderWithFixedTimeAndDifferentAspectRatios) {
    std::ifstream input(TEMPLATE_GRAPHICS);
    ASSERT_TRUE(input.is_open());
    const std::string catalog{std::istreambuf_iterator<char>(input), {}};
    Fixture fixture(480, 360);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(catalog);
    ASSERT_FALSE(HasFailure());
    preview_mode = true;
    preview_data["time"]["%H"] = "10";
    preview_data["time"]["%M"] = "08";
    preview_data["time"]["%S"] = "36";
    preview_data["time"]["%H:%M:%S"] = "10:08:36";
    preview_data["time"]["%a %d %b"] = "Tue 15 Dec";
    for (const auto& size : {lv_point_t{320, 320}, lv_point_t{480, 320}}) {
        for (const char* id : {"clock_classic", "clock_modern", "clock_station", "clock_bauhaus",
                               "clock_aviation", "gauge_target", "line_chart"}) {
            TemplateWidgetMetrics before;
            ASSERT_TRUE(template_widget_metrics_snapshot(&before));
            Consumer consumer(size.x, size.y, id);
            consumer.poll();
            const auto pixels = fixture.render_pixels();
            EXPECT_TRUE(std::any_of(pixels.begin(), pixels.end(),
                                    [](uint8_t pixel) { return pixel != 0; }));
            if (strncmp(id, "clock_", 6) == 0) {
                int left = size.x, right = -1, top = size.y, bottom = -1;
                for (int y = 0; y < size.y; ++y) {
                    for (int x = 0; x < size.x; ++x) {
                        const size_t index = (y * 480 + x) * 3;
                        if (pixels[index] != pixels[0] || pixels[index + 1] != pixels[1] ||
                            pixels[index + 2] != pixels[2]) {
                            left = std::min(left, x); right = std::max(right, x);
                            top = std::min(top, y); bottom = std::max(bottom, y);
                        }
                    }
                }
                const int face = std::min(size.x, size.y);
                EXPECT_GE(right - left + 1, face * 88 / 100) << id;
                EXPECT_GE(bottom - top + 1, face * 88 / 100) << id;
                EXPECT_NEAR((left + right) / 2.0, size.x / 2.0, 2) << id;
                EXPECT_NEAR((top + bottom) / 2.0, size.y / 2.0, 2) << id;
            }
            TemplateWidgetMetrics after;
            ASSERT_TRUE(template_widget_metrics_snapshot(&after));
            EXPECT_EQ(after.error_count, before.error_count)
                << id << " " << after.last_error << " " << after.node_path;
        }
    }
}

TEST_F(TemplateWidget, GaugeSampleFitsCompactButtons) {
    std::ifstream input(TEMPLATE_GRAPHICS);
    ASSERT_TRUE(input.is_open());
    const std::string catalog{std::istreambuf_iterator<char>(input), {}};
    Fixture fixture(320, 480);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(catalog);
    ASSERT_FALSE(HasFailure());
    for (const auto& size : {lv_point_t{120, 120}, lv_point_t{160, 120}, lv_point_t{240, 240},
                             lv_point_t{320, 240}, lv_point_t{320, 480}}) {
        SCOPED_TRACE(std::to_string(size.x) + "x" + std::to_string(size.y));
        TemplateWidgetMetrics before;
        ASSERT_TRUE(template_widget_metrics_snapshot(&before));
        Consumer consumer(size.x, size.y, "gauge_target");
        consumer.poll();
        TemplateWidgetMetrics after;
        ASSERT_TRUE(template_widget_metrics_snapshot(&after));
        EXPECT_EQ(after.error_count, before.error_count) << after.last_error << " " << after.node_path;
        for (const char* text : {"TEMPERATURE", "68 C", "Target 75 C", "0", "100"}) {
            auto* label = consumer.find(text);
            ASSERT_NE(label, nullptr) << text;
            EXPECT_FALSE(lv_obj_is_hidden(label)) << text;
        }
        const auto pixels = fixture.render_pixels();
        unsigned value_pixels = 0, target_pixels = 0;
        for (size_t i = 0; i < pixels.size(); i += 3) {
            const uint32_t color = (unsigned(pixels[i + 2]) << 16) |
                                   (unsigned(pixels[i + 1]) << 8) | pixels[i];
            value_pixels += color == 0x64D6C1;
            target_pixels += color == 0xF6B66C;
        }
        EXPECT_GT(value_pixels, 0u);
        EXPECT_GT(target_pixels, 0u);
    }
}

TEST_F(TemplateWidget, ClockSamplesFollowButtonColorsAndKeepAccents) {
    std::ifstream input(TEMPLATE_GRAPHICS);
    ASSERT_TRUE(input.is_open());
    const std::string catalog{std::istreambuf_iterator<char>(input), {}};
    Fixture fixture(240, 240);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(catalog);
    ASSERT_FALSE(HasFailure());
    preview_mode = true;
    preview_data["time"]["%H"] = "10";
    preview_data["time"]["%M"] = "08";
    preview_data["time"]["%S"] = "36";
    struct Clock { const char* id; uint32_t accent; };
    for (const auto& clock : {Clock{"clock_classic", 0xD64C38}, Clock{"clock_modern", 0xF6B66C},
                              Clock{"clock_station", 0xD13D37}, Clock{"clock_bauhaus", 0xC44335},
                              Clock{"clock_aviation", 0xE8A64B}}) {
        Consumer consumer(240, 240, clock.id);
        lv_obj_set_style_bg_opa(consumer.tile.obj, LV_OPA_COVER, 0);
        for (const auto& colors : {std::pair<uint32_t, uint32_t>{0x102030, 0xF0E0D0},
                                   std::pair<uint32_t, uint32_t>{0xF0E0D0, 0x102030}}) {
            lv_obj_set_style_bg_color(consumer.tile.obj, lv_color_hex(colors.first), 0);
            lv_obj_set_style_text_color(consumer.tile.obj, lv_color_hex(colors.second), 0);
            consumer.poll();
            const auto pixels = fixture.render_pixels();
            unsigned foreground = 0, accent = 0;
            for (size_t i = 0; i < pixels.size(); i += 3) {
                const uint32_t rgb = (unsigned(pixels[i + 2]) << 16) |
                                     (unsigned(pixels[i + 1]) << 8) | pixels[i];
                foreground += rgb == colors.second;
                accent += rgb == clock.accent;
            }
            const uint32_t corner = (unsigned(pixels[2]) << 16) | (unsigned(pixels[1]) << 8) | pixels[0];
            EXPECT_EQ(corner, colors.first) << clock.id;
            EXPECT_GT(foreground, 100u) << clock.id;
            EXPECT_GT(accent, 0u) << clock.id;
        }
    }
}

TEST_F(TemplateWidget, GraphicsRejectInvalidBindingsAndBoundExpandedWork) {
    Fixture fixture(120, 120);
    fixture.pad->hide();
    lv_screen_load(lv_obj_create(nullptr));
    save_catalog(R"({"schema":2,"templates":[{"id":"invalid","name":"Invalid","view":{
      "type":"column","children":[{"type":"overlay","height":"fill","children":[
        {"type":"line","points":[[20,30],[80,30]],"angle":"[var:rotation]","color":"#FF0000"}
      ]}]}},{"id":"polygon","name":"Polygon","view":{"type":"column","children":[
        {"type":"overlay","height":"fill","children":[
          {"type":"polygon","points":[[10,10],[100,10],["[var:vertex]",50],[10,100]],
           "color":"#00FF00"}
        ]}
      ]}},{"id":"budget","name":"Budget","view":{"type":"column","children":[
        {"type":"overlay","height":"fill","children":[
          {"type":"polyline","points":[[1,1],[2,2],[3,3],[4,4],[5,5],[6,6],[7,7],[8,8],[9,9],[10,10]],
           "repeat":60,"step":6,"color":"#FFFFFF"}
        ]}
      ]}}]})");
    runtime_variable_set("rotation", "not a number");
    {
        Consumer consumer(120, 120, "invalid");
        consumer.poll();
        ASSERT_NE(consumer.find("Binding error"), nullptr);
        runtime_variable_set("rotation", "45");
        consumer.poll();
        auto* diagnostic = consumer.find("Binding error");
        EXPECT_TRUE(!diagnostic || !lv_obj_is_visible(diagnostic));
        const auto pixels = fixture.render_pixels();
        const size_t index = (32 * 120 + 74) * 3;
        EXPECT_GT(unsigned(pixels[index + 2]), unsigned(pixels[index + 1]) + 100);
        EXPECT_GT(unsigned(pixels[index + 2]), unsigned(pixels[index]) + 100);
    }
    runtime_variable_set("vertex", "20");
    {
        Consumer polygon(120, 120, "polygon");
        polygon.poll();
        auto* diagnostic = polygon.find("Invalid drawing geometry");
        ASSERT_NE(diagnostic, nullptr);
        EXPECT_TRUE(lv_obj_is_visible(diagnostic));
        runtime_variable_set("vertex", "100");
        polygon.poll();
        EXPECT_FALSE(lv_obj_is_visible(diagnostic));
        const auto pixels = fixture.render_pixels();
        const size_t index = (30 * 120 + 40) * 3;
        EXPECT_EQ(pixels[index + 2], 0);
        EXPECT_EQ(pixels[index + 1], 255);
        EXPECT_EQ(pixels[index], 0);
    }
    Consumer expensive(120, 120, "budget");
    expensive.poll();
    EXPECT_NE(expensive.find("Template resource limit"), nullptr);
}

TEST_F(TemplateWidget, VisibilityUsesExplicitConditionsInRowsColumnsAndOverlays) {
    Fixture fixture(180, 130);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"visibility","name":"Visibility","view":{"type":"column","children":[{"type":"row","height":20,"children":[{"type":"label","width":30,"height":18,"text":"H","visible_if":"[var:visible]","visibility":"hidden"},{"type":"label","width":30,"height":18,"text":"C","visible_if":"[var:visible]","visibility":"collapsed"},{"type":"label","width":30,"height":18,"text":"A"}]},{"type":"column","children":[{"type":"label","height":18,"text":"H","visible_if":"[var:visible]","visibility":"hidden"},{"type":"label","height":18,"text":"C","visible_if":"[var:visible]","visibility":"collapsed"},{"type":"label","height":18,"text":"A"}]},{"type":"overlay","height":40,"children":[{"type":"label","x":0,"width":20,"height":18,"text":"H","visible_if":"[var:visible]","visibility":"hidden"},{"type":"label","x":20,"width":20,"height":18,"text":"C","visible_if":"[var:visible]","visibility":"collapsed"}]}]}}]})");
    runtime_variable_set("visible", "false");
    Consumer consumer(100, 120, "visibility");
    consumer.poll();
    auto* row_after = consumer.find("A");
    ASSERT_NE(row_after, nullptr);
    auto* row_node = lv_obj_get_parent(row_after);
    auto* root = lv_obj_get_parent(row_node);
    ASSERT_NE(root, nullptr);
    auto* column_node = lv_obj_get_child(root, 1);
    auto* overlay = lv_obj_get_child(root, 2);
    auto* column_after = lv_obj_get_child(column_node, 2);
    ASSERT_NE(row_after, nullptr);
    ASSERT_NE(column_after, nullptr);
    EXPECT_EQ(lv_obj_get_x(row_after), 30);
    EXPECT_EQ(lv_obj_get_y(column_after), 18);
    EXPECT_TRUE(lv_obj_is_hidden(lv_obj_get_child(row_node, 0)));
    EXPECT_TRUE(lv_obj_is_hidden(lv_obj_get_child(row_node, 1)));
    EXPECT_TRUE(lv_obj_is_hidden(lv_obj_get_child(column_node, 0)));
    auto* overlay_content = lv_obj_get_child(overlay, 0);
    ASSERT_NE(overlay_content, nullptr);
    EXPECT_TRUE(lv_obj_is_hidden(lv_obj_get_child(overlay_content, 0)));
    EXPECT_TRUE(lv_obj_is_hidden(lv_obj_get_child(overlay_content, 1)));
}

TEST_F(TemplateWidget, PassiveRefreshIsBoundedAndSurvivesClockWrap) {
    Fixture fixture(180, 130);
    fixture.pad->hide();
    save_button_view(R"({"type":"label","text":"[health:status]"})");
    showcase_values["status"] = "First";
    Consumer consumer(160, 100);
    auto tick = [&] {
        consumer.type->tick(consumer.tile.obj, &consumer.tile.widget_cfg, &consumer.tile.widget_state);
    };
    ASSERT_NE(consumer.find("First"), nullptr);
    showcase_resolutions = 0;
    showcase_values["status"] = "Second";
    for (unsigned i = 0; i < 20; ++i) tick();
    lv_tick_inc(99);
    tick();
    EXPECT_EQ(showcase_resolutions, 0u);
    EXPECT_NE(consumer.find("First"), nullptr);
    lv_tick_inc(1);
    tick();
    EXPECT_EQ(showcase_resolutions, 1u);
    EXPECT_NE(consumer.find("Second"), nullptr);

    lv_tick_inc(UINT32_MAX - lv_tick_get() - 49);
    tick();
    showcase_resolutions = 0;
    showcase_values["status"] = "After wrap";
    lv_tick_inc(99);
    tick();
    EXPECT_EQ(showcase_resolutions, 0u);
    lv_tick_inc(1);
    tick();
    EXPECT_EQ(showcase_resolutions, 1u);
    EXPECT_NE(consumer.find("After wrap"), nullptr);
}

TEST_F(TemplateWidget, StructuralChangesAndShowBypassPassiveRefreshDelay) {
    Fixture fixture(200, 140);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"responsive","name":"Responsive",
        "view":{"type":"column","children":[{"type":"label","text":"Small"}]},
        "variants":[{"min_width":140,"view":{"type":"column",
            "children":[{"type":"label","text":"Wide"}]}}]}]})");
    Consumer consumer(100, 100, "responsive");
    auto tick = [&] {
        consumer.type->tick(consumer.tile.obj, &consumer.tile.widget_cfg, &consumer.tile.widget_state);
    };
    ASSERT_NE(consumer.find("Small"), nullptr);
    lv_obj_set_width(consumer.tile.obj, 160);
    lv_obj_update_layout(consumer.tile.obj);
    tick();
    EXPECT_NE(consumer.find("Wide"), nullptr);
    save_catalog(R"({"schema":2,"templates":[{"id":"responsive","name":"Responsive",
        "view":{"type":"column","children":[{"type":"label","text":"Replaced"}]}}]})");
    tick();
    EXPECT_NE(consumer.find("Replaced"), nullptr);
    consumer.type->onHide(&consumer.tile.widget_state);
    consumer.type->onShow(&consumer.tile.widget_state);
    tick();
    EXPECT_NE(consumer.find("Replaced"), nullptr);
}

TEST_F(TemplateWidget, VisibilityConditionsRejectNonBooleanValuesAndRecover) {
    Fixture fixture(150, 100);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"condition","name":"Condition","view":{"type":"column","children":[{"type":"label","text":"Ready","visible_if":"[var:visible]","visibility":"hidden"}]}}]})");
    Consumer consumer(100, 80, "condition");
    runtime_variable_set("visible", "true");
    consumer.poll();
    ASSERT_NE(consumer.find("Ready"), nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(consumer.find("Ready")));
    runtime_variable_set("visible", "True");
    consumer.poll();
    ASSERT_NE(consumer.find("Binding error"), nullptr);
    runtime_variable_set("visible", "false");
    consumer.poll();
    ASSERT_NE(consumer.find("Ready"), nullptr);
    EXPECT_TRUE(lv_obj_is_hidden(consumer.find("Ready")));
}

TEST_F(TemplateWidget, ResponsiveVariantsUseInclusiveContentBreakpointsAndFallback) {
    Fixture fixture(200, 140);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"responsive","name":"Responsive","view":{"type":"column","children":[{"type":"label","text":"fallback"}]},"variants":[{"min_width":140,"min_height":60,"view":{"type":"column","children":[{"type":"label","text":"wide"}]}},{"min_width":100,"view":{"type":"column","children":[{"type":"label","text":"medium"}]}}]}]})");
    struct VariantCase { int width; int height; const char* expected; };
    for (const auto& test : {VariantCase{99, 80, "fallback"}, {100, 80, "medium"},
                             {139, 80, "medium"}, {140, 59, "medium"},
                             {140, 60, "wide"}, {141, 61, "wide"}}) {
        Consumer consumer(test.width, test.height, "responsive");
        consumer.poll();
        EXPECT_NE(consumer.find(test.expected), nullptr)
            << test.width << "x" << test.height;
        EXPECT_EQ(consumer.find("Layout does not fit"), nullptr);
    }
}

TEST_F(TemplateWidget, LabelOverflowPoliciesHandleLongAndShortContent) {
    Fixture fixture(150, 120);
    fixture.pad->hide();
    const char* long_text = "A very long event title that needs multiple lines and continues across the entire week calendar view";
    save_catalog(R"({"schema":2,"templates":[{"id":"wrap","name":"Wrap","view":{"type":"column","style":{"font_size":14},"children":[{"type":"label","text":"A very long event title that needs multiple lines and continues across the entire week calendar view"}]}},{"id":"clip","name":"Clip","view":{"type":"column","style":{"font_size":14},"children":[{"type":"label","height":18,"text":"A very long event title that needs clipping","overflow":"clip"}]}},{"id":"ellipsis","name":"Ellipsis","view":{"type":"column","style":{"font_size":14},"children":[{"type":"label","height":18,"text":"A very long event title that needs ellipsis","overflow":"ellipsis"}]}},{"id":"short","name":"Short","view":{"type":"column","style":{"font_size":14},"children":[{"type":"label","height":18,"text":"OK"}]}},{"id":"wrap_overflow","name":"Wrap overflow","view":{"type":"column","style":{"font_size":14},"children":[{"type":"label","height":18,"text":"A very long event title that cannot fit","overflow":"wrap"}]}}]})");
    {
        Consumer consumer(100, 180, "wrap");
        consumer.poll();
        EXPECT_EQ(consumer.find("Layout does not fit"), nullptr);
        auto* label = consumer.find(long_text);
        ASSERT_NE(label, nullptr);
        EXPECT_EQ(lv_label_get_long_mode(label), LV_LABEL_LONG_WRAP);
        lv_point_t measured;
        lv_text_get_size(&measured, long_text, lv_obj_get_style_text_font(label, LV_PART_MAIN),
                         0, 0, lv_obj_get_width(label), LV_TEXT_FLAG_NONE);
        EXPECT_GT(measured.y, 18) << "tile=" << lv_obj_get_width(consumer.tile.obj)
                                  << " parent=" << lv_obj_get_width(lv_obj_get_parent(label))
                                  << " width=" << lv_obj_get_width(label)
                                  << " measured_width=" << measured.x;
        EXPECT_EQ(lv_obj_get_height(label), measured.y);
    }
    struct OverflowCase { const char* id; const char* text; lv_label_long_mode_t mode; };
    for (const auto& test : {OverflowCase{"clip", "A very long event title that needs clipping", LV_LABEL_LONG_CLIP},
                             {"ellipsis", "A very long event title that needs ellipsis", LV_LABEL_LONG_DOT}}) {
        Consumer consumer(60, 40, test.id);
        consumer.poll();
        auto* text = consumer.find(test.text);
        ASSERT_NE(text, nullptr);
        EXPECT_EQ(lv_label_get_long_mode(text), test.mode);
        EXPECT_EQ(lv_obj_get_height(text), 18);
        EXPECT_EQ(consumer.find("Layout does not fit"), nullptr);
    }
    {
        Consumer consumer(60, 40, "short");
        consumer.poll();
        ASSERT_NE(consumer.find("OK"), nullptr);
        EXPECT_EQ(consumer.find("Layout does not fit"), nullptr);
    }
    {
        Consumer consumer(60, 40, "wrap_overflow");
        consumer.poll();
        ASSERT_NE(consumer.find("Layout does not fit"), nullptr);
        EXPECT_FALSE(lv_obj_is_hidden(consumer.find("Layout does not fit")));
    }
}

TEST_F(TemplateWidget, ResponsiveShowcasesRedistributeSpaceAndScaleTypography) {
    std::ifstream input(TEMPLATE_SHOWCASE, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Fixture fixture(1024, 1024);
    fixture.pad->hide();
    lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x101010), 0);
    lv_obj_set_style_text_color(lv_screen_active(), lv_color_white(), 0);
    source_count = 5;
    ++source_revision;
    showcase_values["1"] = "125";
    showcase_values["1_state"] = "running";
    showcase_values["1_expired"] = "OFF";
    showcase_values["cpu"] = "37";
    showcase_values["heap_internal_used"] = "196608";
    showcase_values["heap_internal_total"] = "393216";
    showcase_values["psram_used"] = "8388608";
    showcase_values["psram_total"] = "33554432";
    showcase_values["uptime"] = "3661";
    showcase_values["wifi_state"] = "connected";
    showcase_values["wifi_ip"] = "192.168.1.123";
    showcase_values["wifi_rssi"] = -62;
    showcase_values["board"] = "esp32-p4-lcd4b-sd";
    showcase_values["chip"] = "ESP32-P4";
    showcase_values["firmware"] = "v1.52.0";
    showcase_values["reset_reason"] = "POWERON";
    save_catalog(text);
    use_sample_font();
    const auto expect_text_fits = [](lv_obj_t* label) {
        lv_point_t measured;
        lv_text_get_size(&measured, lv_label_get_text(label),
            lv_obj_get_style_text_font(label, LV_PART_MAIN), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        EXPECT_LE(measured.x, lv_obj_get_width(label)) << lv_label_get_text(label);
    };
    for (const char* id : {"pad_gallery", "metro_timer", "device_health"}) {
        int small_line_height = 0;
        for (const auto dimensions : {lv_point_t{200, 500}, {240, 320}, {320, 720}, {640, 240}, {720, 720}, {1024, 360}}) {
            SCOPED_TRACE(std::string(id) + " " + std::to_string(dimensions.x) + "x" + std::to_string(dimensions.y));
            Consumer consumer(dimensions.x, dimensions.y, id);
            consumer.poll();
            TemplateWidgetMetrics metrics;
            ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
            auto* layout_error = consumer.find("Layout does not fit");
            const bool layout_failed = layout_error && lv_obj_is_visible(layout_error);
#if !HAS_TOUCH
            if (strcmp(id, "metro_timer") && layout_failed) {
                EXPECT_STREQ(metrics.node_path, "view: scroll_input_unavailable");
                continue;
            }
#endif
            ASSERT_FALSE(layout_failed) << metrics.last_error << ": " << metrics.node_path;
            for (const char* diagnostic : {"Binding error", "Template resource limit"}) {
                auto* error = consumer.find(diagnostic);
                ASSERT_TRUE(!error || !lv_obj_is_visible(error)) << diagnostic << ": " << metrics.node_path;
            }
            if (!strcmp(id, "pad_gallery")) {
                auto* first = consumer.find("Pad 00");
                auto* second = consumer.find("Pad 01");
                auto* last = consumer.find("Pad 04");
                ASSERT_NE(first, nullptr);
                ASSERT_NE(second, nullptr);
                ASSERT_NE(last, nullptr);
                auto* first_card = lv_obj_get_parent(lv_obj_get_parent(first));
                auto* second_card = lv_obj_get_parent(lv_obj_get_parent(second));
                EXPECT_GE(lv_obj_get_width(first_card), 144);
                EXPECT_LE(lv_obj_get_width(first_card), 180);
                if (dimensions.x <= 240)
                    EXPECT_GT(top(second_card), top(first_card));
                else {
                    EXPECT_EQ(top(second_card), top(first_card));
                    EXPECT_NEAR(lv_obj_get_width(first_card), lv_obj_get_width(second_card), 1);
                    auto* last_card = lv_obj_get_parent(lv_obj_get_parent(last));
                    if (dimensions.x == 720) {
                        lv_area_t bounds;
                        lv_obj_get_coords(last_card, &bounds);
                        EXPECT_NEAR((bounds.x1 + bounds.x2 + 1) / 2.0, dimensions.x / 2.0, 1);
                    }
                }
            } else if (!strcmp(id, "metro_timer")) {
                auto* value = consumer.find("2:05");
                auto* toggle = consumer.find("PAUSE");
                auto* reset = consumer.find("RESET");
                ASSERT_NE(value, nullptr);
                ASSERT_NE(toggle, nullptr);
                ASSERT_NE(reset, nullptr);
                auto* toggle_button = lv_obj_get_parent(toggle);
                auto* reset_button = lv_obj_get_parent(reset);
                EXPECT_NEAR(lv_obj_get_width(toggle_button), lv_obj_get_width(reset_button), 1);
                if (dimensions.x < 800) {
                    EXPECT_NEAR(top(toggle_button) + lv_obj_get_height(toggle_button), dimensions.y - 7, 2);
                } else {
                    EXPECT_GT(top(reset_button), top(toggle_button));
                    lv_area_t value_bounds, controls_bounds;
                    lv_obj_get_coords(value, &value_bounds);
                    lv_obj_get_coords(toggle_button, &controls_bounds);
                    EXPECT_GT(controls_bounds.x1, value_bounds.x2);
                }
                const int line_height = lv_font_get_line_height(lv_obj_get_style_text_font(value, LV_PART_MAIN));
                if (dimensions.x == 320) small_line_height = line_height;
#if HAS_TTF_FONTS
                if (dimensions.x == 720) {
                    EXPECT_GT(line_height, small_line_height * 2);
                }
#endif
                showcase_values["1"] = "127";
                consumer.poll();
                EXPECT_EQ(consumer.find("2:07"), value);
                expect_text_fits(value);
                showcase_values["1_state"] = "paused";
                consumer.poll();
                EXPECT_NE(consumer.find("RESUME"), nullptr);
                showcase_values["1_state"] = "running";
                showcase_values["1"] = "-3661";
                showcase_values["1_expired"] = "ON";
                consumer.poll();
                EXPECT_EQ(consumer.find("-61:01"), value);
                EXPECT_NE(consumer.find("OVERTIME"), nullptr);
                expect_text_fits(value);
                showcase_values["1"] = "125";
                showcase_values["1_expired"] = "OFF";
                consumer.poll();
            } else {
                auto* percent = consumer.find("37%");
                auto* ram = consumer.find("50%");
                auto* psram = consumer.find("25%");
                ASSERT_NE(percent, nullptr);
                ASSERT_NE(ram, nullptr);
                ASSERT_NE(psram, nullptr);
                const bool wide = dimensions.x >= 640;
                auto* ram_section = lv_obj_get_parent(ram);
                auto* psram_section = lv_obj_get_parent(psram);
                if (!wide) {
                    ram_section = lv_obj_get_parent(ram_section);
                    psram_section = lv_obj_get_parent(psram_section);
                }
                EXPECT_NEAR(lv_obj_get_height(ram_section), lv_obj_get_height(psram_section), 1);
                EXPECT_NE(consumer.find("192.168.1.123"), nullptr);
                EXPECT_NE(consumer.find("-62 dBm"), nullptr);
                if (!wide) {
                    for (auto* section : {ram_section, psram_section}) {
                        auto* heading = lv_obj_get_child(section, 0);
                        auto* bar = lv_obj_get_child(section, 1);
                        EXPECT_LE(top(bar) - top(heading) - lv_obj_get_height(heading), 6);
                    }
                    auto* memory_bar = lv_obj_get_child(ram_section, 1);
                    auto* caption = consumer.find("192 / 384 KiB used");
                    ASSERT_NE(caption, nullptr);
                    EXPECT_LE(top(caption) - top(memory_bar) - lv_obj_get_height(memory_bar), 6);
                    auto* ram_heading = consumer.find("INTERNAL RAM");
                    ASSERT_NE(ram_heading, nullptr);
                    const auto* font = lv_obj_get_style_text_font(ram_heading, LV_PART_MAIN);
                    EXPECT_EQ(lv_obj_get_height(ram_heading), lv_font_get_line_height(font));
                    expect_text_fits(consumer.find("192.168.1.123"));
                }
                const int line_height = lv_font_get_line_height(lv_obj_get_style_text_font(percent, LV_PART_MAIN));
                if (dimensions.x == 320) small_line_height = line_height;
#if HAS_TTF_FONTS
                if (dimensions.x == 720) {
                    EXPECT_GT(line_height, small_line_height * 1.8);
                }
#endif
                fixture.capture(id, dimensions.x, dimensions.y);
                showcase_values["cpu"] = "100";
                consumer.poll();
                EXPECT_EQ(consumer.find("100%"), percent);
                expect_text_fits(percent);
                auto* gauge = lv_obj_get_child(lv_obj_get_parent(percent), 2);
                ASSERT_TRUE(lv_obj_is_visible(gauge));
                showcase_values["cpu"] = "0";
                consumer.poll();
                EXPECT_EQ(consumer.find("0%"), percent);
                auto* binding_error = consumer.find("Binding error");
                EXPECT_TRUE(!binding_error || !lv_obj_is_visible(binding_error));
                showcase_values.remove("cpu");
                consumer.poll();
                EXPECT_NE(consumer.find("?"), nullptr);
                EXPECT_FALSE(lv_obj_is_visible(gauge));
                showcase_values["cpu"] = "37";
                showcase_values["heap_internal_total"] = "0";
                showcase_values["psram_total"] = "0";
                consumer.poll();
                std::vector<lv_obj_t*> unavailable;
                labels(consumer.tile.obj, "N/A", unavailable);
                ASSERT_EQ(unavailable.size(), 2u);
                for (auto* label : unavailable) EXPECT_TRUE(lv_obj_is_visible(label));
                layout_error = consumer.find("Layout does not fit");
                EXPECT_TRUE(!layout_error || !lv_obj_is_visible(layout_error));
                showcase_values["heap_internal_total"] = "393216";
                showcase_values["psram_total"] = "33554432";
                continue;
            }
            fixture.capture(id, dimensions.x, dimensions.y);
        }
    }
}

#if HAS_TOUCH
TEST_F(TemplateWidget, ShowcaseCompactLayoutsAndTimerState) {
    std::ifstream input(TEMPLATE_SHOWCASE, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Fixture fixture(320, 240);
    fixture.pad->hide();
    source_count = 5;
    ++source_revision;
    showcase_values["1"] = "125";
    showcase_values["1_state"] = "running";
    showcase_values["1_expired"] = "OFF";
    showcase_values["cpu"] = "37";
    showcase_values["heap_internal_used"] = "196608";
    showcase_values["heap_internal_total"] = "393216";
    showcase_values["psram_used"] = "8388608";
    showcase_values["psram_total"] = "33554432";
    save_catalog(text);

    for (const auto dimensions : {lv_point_t{180, 140}, {320, 240}}) {
        for (const char* id : {"pad_gallery", "metro_timer", "device_health"}) {
            SCOPED_TRACE(std::string(id) + " " + std::to_string(dimensions.x) + "x" + std::to_string(dimensions.y));
            Consumer consumer(dimensions.x, dimensions.y, id);
            consumer.poll();
            auto* error = consumer.find("Layout does not fit");
            ASSERT_TRUE(!error || lv_obj_is_hidden(error));
            const char* heading = !strcmp(id, "pad_gallery") ? "PADS" :
                                  !strcmp(id, "metro_timer") ? "TIMER 01" : "DEVICE HEALTH";
            auto* title = consumer.find(heading);
            ASSERT_NE(title, nullptr);
            for (uint32_t color : {0x123456u, 0xf0e0d0u}) {
                lv_obj_set_style_text_color(consumer.tile.obj, lv_color_hex(color), 0);
                EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(title, LV_PART_MAIN)),
                          0xff000000u | color);
            }
            if (!strcmp(id, "metro_timer")) {
                ASSERT_NE(consumer.find("PAUSE"), nullptr);
                showcase_values["1_state"] = "paused";
                consumer.poll();
                EXPECT_NE(consumer.find("RESUME"), nullptr);
                showcase_values["1_state"] = "stopped";
                consumer.poll();
                EXPECT_NE(consumer.find("START"), nullptr);
                showcase_values["1_state"] = "running";
            } else if (!strcmp(id, "device_health")) {
                EXPECT_NE(consumer.find("37%"), nullptr);
                EXPECT_NE(consumer.find("50%"), nullptr);
                EXPECT_NE(consumer.find("25%"), nullptr);
                showcase_values["psram_total"] = "0";
                consumer.poll();
                EXPECT_NE(consumer.find("N/A"), nullptr);
                showcase_values["psram_total"] = "33554432";
            } else {
                EXPECT_NE(consumer.find("Pad 00"), nullptr);
            }
        }
    }
}
#endif

TEST_F(TemplateWidget, WeatherDashboardAdaptsAndRecoversFromMissingData) {
    ASSERT_TRUE(time_service_set_timezone("Europe/Brussels"));
    constexpr int64_t first_hour = 1796252400;
    constexpr int64_t first_day = 1796256000;
    weather_data.clear();
    weather_data["current"]["time"] = first_hour + 12 * 3600 + 45 * 60;
    weather_data["current"]["temperature_2m"] = 6.6;
    weather_data["current"]["relative_humidity_2m"] = 88;
    weather_data["current"]["weather_code"] = 3;
    weather_data["timezone"] = "UTC";
    for (unsigned hour = 0; hour < 48; ++hour) {
        weather_data["hourly"]["time"].add(first_hour + hour * 3600);
        weather_data["hourly"]["temperature_2m"].add(hour == 13 ? 6.7000003 : 6 + int(hour) % 4);
        weather_data["hourly"]["precipitation_probability"].add(20 + hour);
    }
    for (unsigned day = 0; day < 3; ++day) {
        weather_data["daily"]["time"].add(first_day + day * 86400);
        weather_data["daily"]["weather_code"].add(day == 1 ? 71 : 61);
    }
    weather_state = "healthy";
    ++weather_revision;
    std::ifstream input(TEMPLATE_WEATHER_STRESS, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Fixture fixture(1024, 1024);
    fixture.pad->hide();
    lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_HIDDEN);
    save_catalog(text);
    use_sample_font();

    for (const auto dimensions : {lv_point_t{180, 140}, {240, 320}, {279, 239}, {280, 240},
                                  {320, 720},
                                  {400, 300}, {519, 580}, {520, 579}, {520, 580},
                                  {600, 1024}, {720, 720}, {1024, 360}, {1024, 600}}) {
        SCOPED_TRACE(std::to_string(dimensions.x) + "x" + std::to_string(dimensions.y));
        Consumer consumer(dimensions.x, dimensions.y, "berlin_weather");
        consumer.poll();
        ASSERT_TRUE(lv_obj_is_visible(consumer.tile.obj));
        const bool full = dimensions.x >= 520 && dimensions.y >= 580;
        ASSERT_NE(consumer.find("6.6 C"), nullptr);
        EXPECT_NE(consumer.find("Cloudy"), nullptr);
        TemplateWidgetMetrics metrics;
        ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
#if !HAS_TOUCH
        if (full && dimensions.y <= 600) {
            auto* error = consumer.find("Layout does not fit");
            ASSERT_NE(error, nullptr);
            EXPECT_FALSE(lv_obj_is_hidden(error));
            continue;
        }
#endif
        for (const char* diagnostic : {"Binding error", "Layout does not fit", "Template resource limit"}) {
            auto* error = consumer.find(diagnostic);
            EXPECT_TRUE(!error || lv_obj_is_hidden(error)) << diagnostic << ": " << metrics.node_path;
        }
        EXPECT_EQ(consumer.find("NEXT HOURS") != nullptr, full);
        if (full) {
            TemplateWidgetMetrics repeat_metrics;
            ASSERT_TRUE(template_widget_metrics_snapshot(&repeat_metrics));
            EXPECT_NE(consumer.find("2026-12-03 UTC"), nullptr);
            EXPECT_NE(consumer.find("2026-12-04 UTC"), nullptr);
            EXPECT_NE(consumer.find("Rain"), nullptr);
            EXPECT_NE(consumer.find("Snow"), nullptr);
            EXPECT_NE(consumer.find("13:00  6.7 C  33% rain chance"), nullptr)
                << repeat_metrics.last_error << " at " << repeat_metrics.node_path;
            auto* humidity = consumer.find("88%");
            ASSERT_NE(humidity, nullptr);
            auto* conditions = consumer.find("CURRENT CONDITIONS");
            ASSERT_NE(conditions, nullptr);
            auto* humidity_card = lv_obj_get_parent(humidity);
            auto* conditions_card = lv_obj_get_parent(lv_obj_get_parent(conditions));
            EXPECT_NEAR(top(humidity_card) + lv_obj_get_height(humidity_card) / 2.0,
                        top(conditions_card) + lv_obj_get_height(conditions_card) / 2.0, 1);
            EXPECT_NE(consumer.find("Tap / scroll | bars: -20 to 40 C"), nullptr);
            auto* track = lv_obj_get_child(lv_obj_get_parent(humidity), 2);
            auto* fill = lv_obj_get_child(lv_obj_get_child(track, 0), 0);
            ASSERT_NE(fill, nullptr);
            EXPECT_FALSE(lv_obj_is_hidden(fill));
            EXPECT_NEAR(lv_obj_get_width(fill), lv_obj_get_width(track) * 0.88, 1);
        }
        fixture.capture("weather", dimensions.x, dimensions.y);
    }

    Consumer consumer(600, 1024, "berlin_weather");
    consumer.poll();
    auto* temperature = consumer.find("6.6 C");
    ASSERT_NE(temperature, nullptr);
    auto* forecast = consumer.find("13:00  6.7 C  33% rain chance");
    ASSERT_NE(forecast, nullptr);
    auto* forecast_track = lv_obj_get_child(lv_obj_get_parent(lv_obj_get_parent(forecast)), 1);
    ASSERT_NE(forecast_track, nullptr);
    EXPECT_NEAR(top(forecast_track) + lv_obj_get_height(forecast_track) / 2.0,
                top(forecast) + lv_obj_get_height(forecast) / 2.0, 1);
    auto* forecast_fill = lv_obj_get_child(lv_obj_get_child(forecast_track, 0), 0);
    ASSERT_NE(forecast_fill, nullptr);
    EXPECT_NEAR(lv_obj_get_width(forecast_fill), lv_obj_get_width(forecast_track) * 26.7 / 60, 1);
    auto* fourteen = consumer.find("14:00  8.0 C  34% rain chance");
    auto* fifteen = consumer.find("15:00  9.0 C  35% rain chance");
    ASSERT_NE(fourteen, nullptr);
    ASSERT_NE(fifteen, nullptr);
    const int64_t time14 = weather_data["hourly"]["time"][14];
    const int64_t time15 = weather_data["hourly"]["time"][15];
    const int temperature14 = weather_data["hourly"]["temperature_2m"][14];
    const int temperature15 = weather_data["hourly"]["temperature_2m"][15];
    const int rain14 = weather_data["hourly"]["precipitation_probability"][14];
    const int rain15 = weather_data["hourly"]["precipitation_probability"][15];
    weather_data["hourly"]["time"][14] = time15;
    weather_data["hourly"]["time"][15] = time14;
    weather_data["hourly"]["temperature_2m"][14] = temperature15;
    weather_data["hourly"]["temperature_2m"][15] = temperature14;
    weather_data["hourly"]["precipitation_probability"][14] = rain15;
    weather_data["hourly"]["precipitation_probability"][15] = rain14;
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("14:00  8.0 C  34% rain chance"), fourteen);
    EXPECT_EQ(consumer.find("15:00  9.0 C  35% rain chance"), fifteen);
    weather_data["current"]["temperature_2m"] = -7.5;
    weather_data["current"]["weather_code"] = 95;
    weather_data["hourly"]["temperature_2m"][13] = 30;
    weather_state = "stale";
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("-7.5 C"), temperature);
    EXPECT_NE(consumer.find("Storm"), nullptr);
    EXPECT_EQ(consumer.find("13:00  30.0 C  33% rain chance"), forecast);
    EXPECT_NEAR(lv_obj_get_width(forecast_fill), lv_obj_get_width(forecast_track) * 50.0 / 60, 1);
    weather_data["hourly"]["temperature_2m"][13] = -25;
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("13:00  -25.0 C  33% rain chance"), forecast);
    EXPECT_TRUE(lv_obj_is_hidden(forecast_fill));
    weather_data["hourly"]["temperature_2m"][13] = 45;
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("13:00  45.0 C  33% rain chance"), forecast);
    EXPECT_FALSE(lv_obj_is_hidden(forecast_fill));
    EXPECT_NEAR(lv_obj_get_width(forecast_fill), lv_obj_get_width(forecast_track), 1);
    weather_configured = false;
    ++weather_revision;
    consumer.poll();
    EXPECT_NE(consumer.find("Source error"), nullptr);
    weather_configured = true;
    ++weather_revision;
    consumer.poll();
    EXPECT_NE(consumer.find("13:00  45.0 C  33% rain chance"), nullptr);
    weather_data["current"]["time"] = first_hour + 23 * 3600 + 45 * 60;
    ++weather_revision;
    consumer.poll();
    EXPECT_NE(consumer.find("00:00  6.0 C  44% rain chance"), nullptr);
    EXPECT_EQ(consumer.find("13:00  45.0 C  33% rain chance"), nullptr);
    auto* status = consumer.find("stale / obs 12-03 23:45 / cache 42 s");
    ASSERT_NE(status, nullptr);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(status, LV_PART_MAIN)), 0xfff5bb74u);

    weather_data.clear();
    weather_state = "waiting";
    ++weather_revision;
    consumer.poll();
    EXPECT_NE(consumer.find("-- C"), nullptr);
    EXPECT_NE(consumer.find("No conditions"), nullptr);
    EXPECT_NE(consumer.find("Tap / scroll | bars: -20 to 40 C"), nullptr);
    auto* binding_error = consumer.find("Binding error");
    EXPECT_TRUE(!binding_error || lv_obj_is_hidden(binding_error));
    weather_data["current"]["temperature_2m"] = 22.5;
    weather_data["current"]["weather_code"] = 0;
    weather_data["current"]["time"] = first_hour + 12 * 3600 + 45 * 60;
    for (unsigned hour = 0; hour < 48; ++hour) {
        weather_data["hourly"]["time"].add(first_hour + hour * 3600);
        weather_data["hourly"]["temperature_2m"].add(hour == 13 ? -25 : 0);
        weather_data["hourly"]["precipitation_probability"].add(0);
    }
    weather_state = "healthy";
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("22.5 C"), temperature);
    EXPECT_NE(consumer.find("Clear"), nullptr);
    EXPECT_NE(consumer.find("13:00  -25.0 C  0% rain chance"), nullptr);
    {
        Consumer compact(180, 140, "berlin_weather");
        for (const auto& state : {std::pair<const char*, const char*>{"healthy", "Last fetch OK"},
                                  {"stale", "Cached data"}, {"error", "Fetch failed"},
                                  {"waiting", "Waiting for data"}}) {
            weather_state = state.first;
            ++weather_revision;
            compact.poll();
            EXPECT_NE(compact.find(state.second), nullptr);
        }
    }
    weather_data.clear();
    ++weather_revision;
}

TEST_F(TemplateWidget, WeatherDashboardKeepsDistinctInstantsAcrossDst) {
    ASSERT_TRUE(time_service_set_timezone("Europe/Brussels"));
    std::ifstream input(TEMPLATE_WEATHER_STRESS, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Fixture fixture(1024, 1024);
    fixture.pad->hide();
    lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_HIDDEN);
    save_catalog(text);

    constexpr int64_t fold = 1792886400;
    weather_data["current"]["time"] = fold - 60;
    weather_data["current"]["temperature_2m"] = 10;
    weather_data["current"]["relative_humidity_2m"] = 60;
    weather_data["current"]["weather_code"] = 0;
    for (unsigned i = 0; i < 3; ++i) {
        weather_data["hourly"]["time"].add(fold + i * 3600);
        weather_data["hourly"]["temperature_2m"].add(10 + i);
        weather_data["hourly"]["precipitation_probability"].add(i);
    }
    ++weather_revision;
    Consumer consumer(600, 1024, "berlin_weather");
    consumer.poll();
    auto* first = consumer.find("02:00  10.0 C  0% rain chance");
    auto* second = consumer.find("02:00  11.0 C  1% rain chance");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_LT(top(first), top(second));
    EXPECT_NE(consumer.find("03:00  12.0 C  2% rain chance"), nullptr);

    weather_data["hourly"]["time"][0] = fold + 3600;
    weather_data["hourly"]["time"][1] = fold;
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("02:00  10.0 C  0% rain chance"), second);
    EXPECT_EQ(consumer.find("02:00  11.0 C  1% rain chance"), first);
    EXPECT_LT(top(second), top(first));

    constexpr int64_t gap = 1774742400;
    weather_data["current"]["time"] = gap - 60;
    for (unsigned i = 0; i < 3; ++i)
        weather_data["hourly"]["time"][i] = gap + i * 3600;
    ++weather_revision;
    consumer.poll();
    EXPECT_NE(consumer.find("01:00  10.0 C  0% rain chance"), nullptr);
    EXPECT_EQ(consumer.find("02:00  10.0 C  0% rain chance"), nullptr);
    EXPECT_EQ(consumer.find("02:00  11.0 C  1% rain chance"), nullptr);
    EXPECT_NE(consumer.find("03:00  11.0 C  1% rain chance"), nullptr);
}

TEST_F(TemplateWidget, ExternalParallelCollectionsUseBoundedCoherentWindows) {
    static const ListSourceField fields[] = {
        {"id", "ID", ListSourceFieldType::String, false, nullptr, 0, "time"},
        {"time", "Time", ListSourceFieldType::String, false, nullptr, 0, "time"},
        {"temperature", "Temperature", ListSourceFieldType::Number, false, nullptr, 0, "temperature"},
        {"rain", "Rain", ListSourceFieldType::Number, false, nullptr, 0, "rain"},
        {"note", "Note", ListSourceFieldType::String, true, nullptr, 0, "note"}
    };
    static const ListSourceDescriptor source{"[ext:weather;hourly]", "Weather", fields, 5};
    weather_data["current"]["time"] = "2026-12-03T23:45";
    for (unsigned hour = 0; hour < 30; ++hour) {
        char timestamp[24];
        snprintf(timestamp, sizeof(timestamp), "2026-12-%02uT%02u:00",
                 hour < 24 ? 3u : 4u, hour % 24);
        weather_data["hourly"]["time"].add(timestamp);
        weather_data["hourly"]["temperature"].add(hour);
        weather_data["hourly"]["rain"].add(hour * 2);
    }
    ++weather_revision;

    ListSourceSnapshot* snapshot = nullptr;
    const char* error = nullptr;
    ASSERT_TRUE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error)) << (error ? error : "");
    ASSERT_NE(snapshot, nullptr);
    ASSERT_EQ(snapshot->items().size(), 6u);
    EXPECT_STREQ(snapshot->items()[0]["id"], "2026-12-04T00:00");
    EXPECT_STREQ(snapshot->items()[5]["id"], "2026-12-04T05:00");
    EXPECT_EQ(snapshot->items()[0]["temperature"].as<unsigned>(), 24u);
    EXPECT_TRUE(snapshot->items()[0]["note"].isNull());
    snapshot->release();

    ASSERT_TRUE(ota_activity_try_begin());
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));
    ota_activity_finish();

    weather_data["hourly"]["rain"].remove(29);
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));
    EXPECT_NE(error, nullptr);

    weather_data["hourly"]["rain"].add(58);
    weather_data["hourly"].remove("temperature");
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));
    JsonArray temperatures = weather_data["hourly"]["temperature"].to<JsonArray>();
    for (unsigned hour = 0; hour < 30; ++hour) temperatures.add(hour);

    weather_data["hourly"]["temperature"][24] = "invalid";
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));

    weather_data["hourly"]["temperature"][24] = 24;
    weather_data["hourly"]["temperature"][24] = nullptr;
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));

    weather_data["hourly"]["temperature"][24] = 24;
    weather_data["hourly"]["time"][24] = "";
    weather_data["current"]["time"] = "2026-12-03T23:00";
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));

    weather_data["hourly"]["time"][24] = "2026-12-04T00:00";
    weather_data["hourly"]["time"][25] = "";
    weather_data["current"]["time"] = "2026-12-03T23:00";
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));

    weather_data["hourly"]["time"][25] = "2026-12-04T00:00";
    weather_data["current"]["time"] = "2026-12-04T00:00";
    ++weather_revision;
    const bool duplicate_accepted = external_data_collection_build("weather", "hourly", false,
        "current.time", true, 0, 6, &source, weather_revision, &snapshot, &error);
    if (duplicate_accepted) {
        snapshot->release();
    }
    EXPECT_FALSE(duplicate_accepted);

    weather_data["hourly"]["time"][25] = "2026-12-04T01:00";
    ++weather_revision;
    change_weather_revision_on_root = true;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));

    weather_configured = false;
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));
    weather_configured = true;

    fail_after = 0;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 6, &source, weather_revision, &snapshot, &error));
    fail_after = SIZE_MAX;

    JsonArray timestamps = weather_data["hourly"]["time"].as<JsonArray>();
    JsonArray temperatures_after = weather_data["hourly"]["temperature"].as<JsonArray>();
    JsonArray rain_after = weather_data["hourly"]["rain"].as<JsonArray>();
    timestamps.clear();
    temperatures_after.clear();
    rain_after.clear();
    weather_data["current"]["time"] = "2026-03-29T01:45";
    for (const char* timestamp : {"2026-03-29T00:00", "2026-03-29T01:00",
                                  "2026-03-29T03:00", "2026-03-29T04:00"}) {
        timestamps.add(timestamp);
        temperatures_after.add(10);
        rain_after.add(0);
    }
    ++weather_revision;
    ASSERT_TRUE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 2, &source, weather_revision, &snapshot, &error)) << (error ? error : "");
    EXPECT_STREQ(snapshot->items()[0]["id"], "2026-03-29T03:00");
    snapshot->release();

    timestamps.clear();
    temperatures_after.clear();
    rain_after.clear();
    weather_data["current"]["time"] = "2026-10-25T01:45";
    for (const char* timestamp : {"2026-10-25T01:00", "2026-10-25T02:00",
                                  "2026-10-25T02:00", "2026-10-25T03:00"}) {
        timestamps.add(timestamp);
        temperatures_after.add(10);
        rain_after.add(0);
    }
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 4, &source, weather_revision, &snapshot, &error));

    weather_data["current"].remove("time");
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "hourly", false, "current.time",
        true, 0, 4, &source, weather_revision, &snapshot, &error));
}

TEST_F(TemplateWidget, ExternalIntegerIdsAndOrderingAreIndependentAndChecked) {
    static const ListSourceField fields[] = {
        {"id", "ID", ListSourceFieldType::String, false, nullptr, 0, "key", true},
        {"when", "When", ListSourceFieldType::Number, false, nullptr, 0, "when", true}
    };
    static const ListSourceDescriptor source{"[ext:weather;records]", "Records", fields, 2};
    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":0,"records":[{"key":-9223372036854775808,"when":-1},{"key":9223372036854775807,"when":0},{"key":-2,"when":1}]})"));
    ++weather_revision;
    ListSourceSnapshot* snapshot = nullptr;
    const char* error = nullptr;
    const auto build = [&] {
        return external_data_collection_build("weather", "records", true, "anchor", true, 0, 3,
                                              &source, weather_revision, &snapshot, &error, &fields[1]);
    };
    ASSERT_TRUE(build()) << (error ? error : "");
    ASSERT_EQ(snapshot->items().size(), 2u);
    EXPECT_STREQ(snapshot->items()[0]["id"], "9223372036854775807");
    EXPECT_STREQ(snapshot->items()[1]["id"], "-2");
    snapshot->release();

    weather_data["anchor"] = INT64_MIN;
    ++weather_revision;
    ASSERT_TRUE(build()) << (error ? error : "");
    EXPECT_STREQ(snapshot->items()[0]["id"], "-9223372036854775808");
    snapshot->release();

    weather_data["records"][0]["when"] = INT64_MIN;
    weather_data["records"][2]["when"] = INT64_MAX;
    weather_data["anchor"] = INT64_MAX;
    ++weather_revision;
    ASSERT_TRUE(build()) << (error ? error : "");
    ASSERT_EQ(snapshot->items().size(), 1u);
    EXPECT_STREQ(snapshot->items()[0]["id"], "-2");
    snapshot->release();
    weather_data["anchor"] = INT64_MIN;
    weather_data["records"][2]["key"] = INT64_MAX;
    ++weather_revision;
    EXPECT_FALSE(build());
    EXPECT_NE(error, nullptr);
    weather_data["records"][2]["key"] = static_cast<uint64_t>(INT64_MAX) + 1;
    ++weather_revision;
    EXPECT_FALSE(build());
    weather_data["records"][2]["key"] = 1.5;
    ++weather_revision;
    EXPECT_FALSE(build());
    weather_data["records"][2]["key"] = "2";
    ++weather_revision;
    EXPECT_FALSE(build());
    weather_data["records"][2]["key"] = true;
    ++weather_revision;
    EXPECT_FALSE(build());
    weather_data["records"][2]["key"] = -2;
    weather_data["records"][1]["when"] = 1.0;
    ++weather_revision;
    EXPECT_FALSE(build());
    weather_data["records"][1]["when"] = 0;
    weather_data["anchor"] = true;
    ++weather_revision;
    EXPECT_FALSE(build());
    weather_data["anchor"] = 0;
    ++weather_revision;
    change_weather_revision_on_root = true;
    EXPECT_FALSE(build());

    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":0,"records":[{"key":-9223372036854775809,"when":0}]})"));
    ++weather_revision;
    EXPECT_FALSE(build());
    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":9223372036854775808,"records":[{"key":1,"when":0}]})"));
    ++weather_revision;
    EXPECT_FALSE(build());
}

TEST_F(TemplateWidget, ExternalStringOrderingCanDifferFromId) {
    static const ListSourceField fields[] = {
        {"id", "ID", ListSourceFieldType::String, false, nullptr, 0, "key"},
        {"when", "When", ListSourceFieldType::String, false, nullptr, 0, "when"}
    };
    static const ListSourceDescriptor source{"[ext:weather;records]", "Records", fields, 2};
    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":"b","records":[{"key":"z","when":"a"},{"key":"x","when":"b"},{"key":"y","when":"c"}]})"));
    ++weather_revision;
    ListSourceSnapshot* snapshot = nullptr;
    const char* error = nullptr;
    ASSERT_TRUE(external_data_collection_build("weather", "records", true, "anchor", true, 0, 2,
                                              &source, weather_revision, &snapshot, &error, &fields[1]))
        << (error ? error : "");
    ASSERT_EQ(snapshot->items().size(), 2u);
    EXPECT_STREQ(snapshot->items()[0]["id"], "x");
    EXPECT_STREQ(snapshot->items()[1]["id"], "y");
    snapshot->release();

    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":"b\u0000z","records":[{"key":"x","when":"b"}]})"));
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "records", true, "anchor", true, 0, 2,
                                               &source, weather_revision, &snapshot, &error, &fields[1]));
    EXPECT_NE(error, nullptr);
    EXPECT_EQ(snapshot, nullptr);

    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":"b","records":[{"key":"z","when":"a\u0000z"},{"key":"x","when":"b"}]})"));
    ++weather_revision;
    EXPECT_FALSE(external_data_collection_build("weather", "records", true, "anchor", true, 0, 2,
                                               &source, weather_revision, &snapshot, &error, &fields[1]));
    EXPECT_NE(error, nullptr);
    EXPECT_EQ(snapshot, nullptr);
}

TEST_F(TemplateWidget, ExternalOrderingKeepsIndependentIdsOnRefreshAndReorder) {
    const std::string text = R"({"schema":2,"templates":[{"id":"ordered","name":"Ordered","view":{"type":"column","children":[{"type":"repeat","source":{"source":"weather","path":"records","layout":"objects","window":{"from":"anchor","order_by":"when","count":2},"fields":{"id":{"path":"key","type":"integer"},"when":{"path":"when","type":"integer"}}},"as":"row","item":{"type":"label","text":"[item:row.id]"}}]}}]})";
    ASSERT_FALSE(deserializeJson(weather_data,
        R"({"anchor":10,"records":[{"key":1,"when":10},{"key":2,"when":20},{"key":3,"when":30}]})"));
    ++weather_revision;
    Fixture fixture(400, 400);
    save_catalog(text);
    Consumer consumer(300, 300, "ordered");
    consumer.poll();
    auto* one = consumer.find("1");
    auto* two = consumer.find("2");
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);
    weather_data["records"][0]["key"] = 2;
    weather_data["records"][0]["when"] = 20;
    weather_data["records"][1]["key"] = 1;
    weather_data["records"][1]["when"] = 10;
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("1"), one);
    EXPECT_EQ(consumer.find("2"), two);
    EXPECT_LT(top(two), top(one));
    weather_data["anchor"] = 25;
    ++weather_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("1"), nullptr);
    EXPECT_EQ(consumer.find("2"), nullptr);
    EXPECT_NE(consumer.find("3"), nullptr);
}

TEST_F(TemplateWidget, ExternalObjectCollectionsMapReorderedObjectsAndExplicitBoundaries) {
    static const ListSourceField fields[] = {
        {"id", "ID", ListSourceFieldType::String, false, nullptr, 0, "id"},
        {"title", "Title", ListSourceFieldType::String, false, nullptr, 0, "name"}
    };
    static const ListSourceDescriptor source{"[ext:weather;records]", "Records", fields, 2};
    for (const char* id : {"first", "second", "third"}) {
        JsonObject item = weather_data["records"].add<JsonObject>();
        item["id"] = id;
        item["name"] = id;
    }
    ++weather_revision;
    ListSourceSnapshot* snapshot = nullptr;
    const char* error = nullptr;
    ASSERT_TRUE(external_data_collection_build("weather", "records", true, nullptr, false,
        1, 2, &source, weather_revision, &snapshot, &error)) << (error ? error : "");
    ASSERT_NE(snapshot, nullptr);
    ASSERT_EQ(snapshot->items().size(), 2u);
    EXPECT_STREQ(snapshot->items()[0]["id"], "second");
    EXPECT_STREQ(snapshot->items()[1]["id"], "third");
    snapshot->release();

    JsonArray records = weather_data["records"].as<JsonArray>();
    JsonObject first = records[0].as<JsonObject>();
    JsonObject third = records[2].as<JsonObject>();
    char saved_id[16];
    strlcpy(saved_id, first["id"], sizeof(saved_id));
    first["id"] = third["id"];
    first["name"] = third["name"];
    third["id"] = saved_id;
    third["name"] = saved_id;
    ++weather_revision;
    ASSERT_TRUE(external_data_collection_build("weather", "records", true, nullptr, false,
        0, 3, &source, weather_revision, &snapshot, &error)) << (error ? error : "");
    ASSERT_EQ(snapshot->items().size(), 3u);
    EXPECT_STREQ(snapshot->items()[0]["id"], "third");
    snapshot->release();
}

TEST_F(TemplateWidget, ButtonStylesUseRealLayoutAndBoundPressedColors) {
    save_button_view(R"({"type":"row","height":60,"children":[
        {"type":"button","text":"Styled","height":60,"weight":2,"min_width":40,
         "overflow":"ellipsis","style":{"background":"#123456","padding":4,
          "border_color":"#112233","border_width":2,"radius":6,"text_color":"#FFFFFF",
          "pressed_background":"[var:pressed_bg]","pressed_text_color":"#000000",
          "text_align":"center","font_size":18}},
        {"type":"button","text":"Other","height":60}]})");
    runtime_variable_set("pressed_bg", "#ABCDEF");
    Fixture fixture(210, 240);
    auto* label = fixture.find("Styled");
    ASSERT_NE(label, nullptr);
    auto* surface = lv_obj_get_parent(label);
    auto* other = lv_obj_get_parent(fixture.find("Other"));
    EXPECT_GT(lv_obj_get_width(surface), lv_obj_get_width(other));
    EXPECT_EQ(lv_obj_get_height(surface), 60);
    EXPECT_EQ(lv_obj_get_style_pad_left(surface, LV_PART_MAIN), 4);
    EXPECT_EQ(lv_obj_get_style_border_width(surface, LV_PART_MAIN), 2);
    EXPECT_EQ(lv_obj_get_style_radius(surface, LV_PART_MAIN), 6);
    EXPECT_EQ(lv_obj_get_style_text_align(label, LV_PART_MAIN), LV_TEXT_ALIGN_CENTER);
    EXPECT_EQ(lv_label_get_long_mode(label), LV_LABEL_LONG_DOT);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(surface, LV_PART_MAIN)) & 0xFFFFFFu, 0x123456u);
    std::vector<uint8_t> pixels(210 * 240 * 3), draw_buffer(210 * 240 * 3);
    lv_display_set_color_format(fixture.display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(fixture.display, draw_buffer.data(), nullptr, draw_buffer.size(),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_user_data(fixture.display, &pixels);
    lv_display_set_flush_cb(fixture.display, [](lv_display_t* display, const lv_area_t* area, uint8_t* data) {
        auto& pixels = *static_cast<std::vector<uint8_t>*>(lv_display_get_user_data(display));
        const int stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB888);
        for (int y = area->y1; y <= area->y2; ++y)
            memcpy(pixels.data() + (y * 210 + area->x1) * 3,
                   data + (y - area->y1) * stride, lv_area_get_width(area) * 3);
        lv_display_flush_ready(display);
    });
    const auto rendered_background = [&] {
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(fixture.display);
        lv_area_t area; lv_obj_get_coords(surface, &area);
        const size_t index = ((area.y1 + 8) * 210 + area.x1 + 8) * 3;
        return (unsigned(pixels[index + 2]) << 16) | (unsigned(pixels[index + 1]) << 8) | pixels[index];
    };
    EXPECT_EQ(rendered_background(), 0x123456u);
    lv_obj_add_state(surface, LV_STATE_PRESSED);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(surface, LV_PART_MAIN)) & 0xFFFFFFu, 0xABCDEFu);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(label, LV_PART_MAIN)) & 0xFFFFFFu, 0u);
    EXPECT_EQ(rendered_background(), 0xABCDEFu);
    if (const char* path = getenv("TEMPLATE_BUTTON_PREVIEW")) {
        std::ofstream preview(path, std::ios::binary);
        ASSERT_TRUE(preview.is_open());
        preview << "P6\n210 240\n255\n";
        for (size_t index = 0; index < pixels.size(); index += 3) {
            const char rgb[] = {static_cast<char>(pixels[index + 2]),
                                static_cast<char>(pixels[index + 1]), static_cast<char>(pixels[index])};
            preview.write(rgb, sizeof(rgb));
        }
        EXPECT_TRUE(preview.good());
    }
    lv_obj_remove_state(surface, LV_STATE_PRESSED);
    runtime_variable_set("pressed_bg", "not-a-color");
    fixture.settle();
    ASSERT_NE(fixture.find("Binding error"), nullptr);
    runtime_variable_set("pressed_bg", "#445566");
    fixture.settle();
    EXPECT_EQ(label, fixture.find("Styled"));
    EXPECT_TRUE(lv_obj_is_visible(label));
#if !HAS_TOUCH
    EXPECT_FALSE(lv_obj_has_flag(surface, LV_OBJ_FLAG_CLICKABLE));
    EXPECT_FALSE(widget_owns_input(widget_find("template")));
#endif
}

TEST_F(TemplateWidget, ButtonLayoutsPreserveLabelStylesAndInheritedPressedColors) {
    save_button_view(R"({"type":"button","height":110,
        "style":{"padding":10,"border_width":2,"border_color":"#245080",
                 "background":"#14263A","text_color":"#FFFFFF",
                 "pressed_background":"#245080","pressed_text_color":"#74DCCB"},
        "children":[{"type":"column","style":{"gap":6},"children":[
            {"type":"label","text":"TITLE","style":{"font_size":12,"text_color":"#93A6BD"}},
            {"type":"row","height":40,"style":{"gap":4,"align":"center"},"children":[
                {"type":"label","text":"[var:status]","style":{"font_size":32}},
                {"type":"box","width":20,"height":8,"style":{"background":"#86BFFF"}}
            ]}
        ]}]})");
    Fixture fixture(210, 240);
    auto* title = fixture.find("TITLE");
    auto* value = fixture.find("Ready");
    ASSERT_NE(title, nullptr);
    ASSERT_NE(value, nullptr);
    auto* layout = lv_obj_get_parent(title);
    auto* surface = lv_obj_get_parent(layout);
    EXPECT_EQ(lv_obj_get_style_text_font(title, LV_PART_MAIN), pad_font_by_size(12));
    EXPECT_EQ(lv_obj_get_style_text_font(value, LV_PART_MAIN), pad_font_by_size(32));
    EXPECT_EQ(top(title), top(surface) + 12);
    EXPECT_GT(top(value), top(title) + lv_obj_get_height(title));
    EXPECT_EQ(lv_obj_get_width(layout), lv_obj_get_width(surface) - 24);
    EXPECT_FALSE(lv_obj_has_flag(layout, LV_OBJ_FLAG_CLICKABLE));
    EXPECT_FALSE(lv_obj_has_flag(title, LV_OBJ_FLAG_CLICKABLE));
    EXPECT_FALSE(lv_obj_has_flag(value, LV_OBJ_FLAG_CLICKABLE));
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(value, LV_PART_MAIN)) & 0xFFFFFFu, 0xFFFFFFu);
    lv_obj_add_state(surface, LV_STATE_PRESSED);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(surface, LV_PART_MAIN)) & 0xFFFFFFu, 0x245080u);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(title, LV_PART_MAIN)) & 0xFFFFFFu, 0x93A6BDu);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(value, LV_PART_MAIN)) & 0xFFFFFFu, 0x74DCCBu);
    lv_obj_remove_state(surface, LV_STATE_PRESSED);
#if !HAS_TOUCH
    EXPECT_FALSE(lv_obj_has_flag(surface, LV_OBJ_FLAG_CLICKABLE));
#endif
}

TEST_F(TemplateWidget, FontSizesAndFamiliesInheritIndependently) {
    save_catalog(R"({"schema":2,"templates":[{"id":"health_overview","name":"Fonts",
        "view":{"type":"column","children":[
          {"type":"label","text":"Default"},
          {"type":"column","style":{"font_size":13},"children":[
            {"type":"label","text":"Inherited"},
            {"type":"label","text":"Builtin","style":{"font":"@builtin"}},
            {"type":"label","text":"Missing","style":{"font":"missing"}},
            {"type":"label","text":"Explicit","style":{"font":"test-font"}},
            {"type":"label","text":"Explicit again","style":{"font":"test-font"}}
          ]},
          {"type":"column","style":{"font":"@builtin"},"children":[
            {"type":"label","text":"Tie","style":{"font_size":21}},
            {"type":"button","text":"Button","style":{"font_size":15}},
            {"type":"label","text":"Smallest","style":{"font_size":1}},
            {"type":"label","text":"Largest","style":{"font_size":65535}},
            {"type":"label","text":"Broken","style":{"font":"bad","font_size":21}}
          ]},
          {"type":"column","style":{"font":"test-font"},"children":[
            {"type":"label","text":"Child size","style":{"font_size":18}}
          ]}
        ]}}]})");
    device_typography_init("test-font", 21);
#if HAS_TTF_FONTS
    LittleFS.files["/fonts/bad.ttf"] = {0, 1, 2, 3};
#endif
    Fixture fixture(320, 240);
    auto font = [&](const char* text) -> const lv_font_t* {
        lv_obj_t* object = fixture.find(text);
        EXPECT_NE(object, nullptr) << text;
        return object ? lv_obj_get_style_text_font(object, LV_PART_MAIN) : nullptr;
    };
    EXPECT_EQ(font("Default"), pad_resolve_font(LabelStyle{}, pad_get_scale_info().font_small));
    EXPECT_EQ(font("Builtin"), &lv_font_montserrat_14);
    EXPECT_EQ(font("Missing"), &lv_font_montserrat_14);
    EXPECT_EQ(font("Tie"), &lv_font_montserrat_24);
    EXPECT_EQ(font("Button"), &lv_font_montserrat_14);
    EXPECT_EQ(font("Smallest"), &lv_font_montserrat_12);
    EXPECT_EQ(font("Largest"), &lv_font_montserrat_36);
    EXPECT_EQ(font("Broken"), &lv_font_montserrat_24);
#if HAS_TTF_FONTS
    LabelStyle inherited{};
    inherited.font_size = 13;
    EXPECT_EQ(font("Inherited"), pad_resolve_font(inherited, pad_get_scale_info().font_small));
    EXPECT_NE(font("Inherited"), &lv_font_montserrat_14);
    const lv_font_t* explicit_font = font("Explicit");
    ASSERT_NE(explicit_font, nullptr);
    EXPECT_NE(explicit_font, &lv_font_montserrat_14);
    EXPECT_EQ(explicit_font->fallback, &lv_font_montserrat_14);
    EXPECT_EQ(font("Explicit again"), explicit_font);
    ASSERT_NE(font("Child size"), nullptr);
    EXPECT_NE(font("Child size"), &lv_font_montserrat_18);
    EXPECT_EQ(font("Child size")->fallback, &lv_font_montserrat_18);
    lv_font_t* reference = lv_tiny_ttf_create_data_ex(template_font_fixture, sizeof(template_font_fixture),
                                                       13, LV_FONT_KERNING_NORMAL, 16);
    ASSERT_NE(reference, nullptr);
    lv_font_glyph_dsc_t actual_glyph{}, reference_glyph{};
    ASSERT_TRUE(lv_font_get_glyph_dsc(explicit_font, &actual_glyph, 'M', 0));
    ASSERT_TRUE(lv_font_get_glyph_dsc(reference, &reference_glyph, 'M', 0));
    EXPECT_EQ(actual_glyph.adv_w, reference_glyph.adv_w);
    lv_font_glyph_release_draw_data(&actual_glyph);
    lv_font_glyph_release_draw_data(&reference_glyph);
    lv_tiny_ttf_destroy(reference);
    const unsigned opens = LittleFS.opens["/fonts/test-font.ttf"];
    fixture.pad->hide();
    fixture.pad->evict();
    fixture.pad->show();
    fixture.pad->update();
    fixture.settle();
    EXPECT_NE(font("Explicit"), &lv_font_montserrat_14);
    EXPECT_EQ(LittleFS.opens["/fonts/test-font.ttf"], opens + 1);
#else
    EXPECT_EQ(font("Inherited"), &lv_font_montserrat_14);
    EXPECT_EQ(font("Explicit"), &lv_font_montserrat_14);
    EXPECT_EQ(font("Child size"), &lv_font_montserrat_18);
#endif
}

TEST_F(TemplateWidget, RepeatedTextInheritsContainerFont) {
    save_catalog(R"({"schema":2,"templates":[{"id":"health_overview","name":"Repeated fonts",
        "view":{"type":"column","style":{"font":"@builtin","font_size":21},"children":[
          {"type":"repeat","source":"[health:metrics]","as":"metric",
           "item":{"type":"label","text":"[item:metric.title]"}}
        ]}}]})");
    source_count = 1;
    Fixture fixture(320, 240);
    auto* label = fixture.find("Metric 01");
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), &lv_font_montserrat_24);
}

TEST_F(TemplateWidget, RelativeFontsResizeAndInheritWithoutChangingFixedSizes) {
    Fixture fixture(320, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"relative","name":"Relative",
        "view":{"type":"column","style":{"font":"@builtin","font_size":{"relative_to":"height","scale":0.25,"min":12,"max":36}},"children":[
          {"type":"label","text":"[var:status]"},
          {"type":"label","text":"Fixed","style":{"font_size":14}}
        ]}}]})");
    Consumer consumer(200, 80, "relative");
    consumer.poll();
    auto* label = consumer.find("Ready");
    auto* fixed = consumer.find("Fixed");
    ASSERT_NE(label, nullptr);
    ASSERT_NE(fixed, nullptr);
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), &lv_font_montserrat_18);
    EXPECT_EQ(lv_obj_get_style_text_font(fixed, LV_PART_MAIN), &lv_font_montserrat_14);
    runtime_variable_set("status", "Running");
    consumer.poll();
    ASSERT_EQ(consumer.find("Running"), label);
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), &lv_font_montserrat_18);
    lv_obj_set_height(consumer.tile.obj, 120);
    lv_obj_update_layout(consumer.tile.obj);
    consumer.poll();
    EXPECT_EQ(consumer.find("Running"), label);
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), &lv_font_montserrat_32);
    EXPECT_EQ(lv_obj_get_style_text_font(fixed, LV_PART_MAIN), &lv_font_montserrat_14);
    lv_obj_set_height(consumer.tile.obj, 200);
    lv_obj_update_layout(consumer.tile.obj);
    consumer.poll();
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), &lv_font_montserrat_36);
}

#if HAS_TTF_FONTS
TEST_F(TemplateWidget, RelativeTrueTypeFontResolvesOncePerSize) {
    Fixture fixture(320, 240);
    fixture.pad->hide();
    device_typography_init("test-font", 0);
    save_catalog(R"({"schema":2,"templates":[{"id":"relative","name":"Relative",
        "view":{"type":"column","children":[{"type":"label","text":"TTF",
          "style":{"font_size":{"relative_to":"width","scale":0.2,"min":12,"max":40}}}]}}]})");
    Consumer consumer(100, 100, "relative");
    consumer.poll();
    auto* label = consumer.find("TTF");
    ASSERT_NE(label, nullptr);
    const lv_font_t* first = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    ASSERT_NE(first, &lv_font_montserrat_18);
    EXPECT_EQ(first->fallback, &lv_font_montserrat_18);
    consumer.poll();
    EXPECT_EQ(lv_obj_get_style_text_font(label, LV_PART_MAIN), first);
    lv_obj_set_width(consumer.tile.obj, 150);
    lv_obj_update_layout(consumer.tile.obj);
    consumer.poll();
    const lv_font_t* second = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    ASSERT_NE(second, first);
    EXPECT_EQ(second->fallback, &lv_font_montserrat_32);
}

TEST_F(TemplateWidget, RelativeFontResizeInterruptedByOtaRetries) {
    Fixture fixture(320, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"relative","name":"Relative",
        "view":{"type":"column","children":[{"type":"label","text":"TTF",
          "style":{"font_size":{"relative_to":"width","scale":0.2,"min":12,"max":40}}}]}}]})");
    Consumer consumer(100, 100, "relative");
    consumer.poll();
    ASSERT_NE(consumer.find("TTF"), nullptr);
    device_typography_init("test-font", 0);
    LittleFS.read_hook = [](const char* path, size_t) {
        if (strcmp(path, "/fonts/test-font.ttf")) return;
        LittleFS.read_hook = nullptr;
        EXPECT_TRUE(ota_activity_try_begin());
        ota_activity_finish();
    };
    lv_obj_set_width(consumer.tile.obj, 150);
    lv_obj_update_layout(consumer.tile.obj);
    consumer.poll();
    auto* label = consumer.find("TTF");
    ASSERT_NE(label, nullptr);
    EXPECT_TRUE(lv_obj_is_visible(label));
    const lv_font_t* font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    ASSERT_NE(font, &lv_font_montserrat_32);
    EXPECT_EQ(font->fallback, &lv_font_montserrat_32);
}

TEST_F(TemplateWidget, ResponsiveFontLoadInterruptedByOtaRetriesAfterUpdate) {
    Fixture fixture(200, 140);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"responsive","name":"Responsive",
        "view":{"type":"column","style":{"font":"@builtin"},"children":[{"type":"label","text":"Narrow"}]},
        "variants":[{"min_width":140,"view":{"type":"column","children":[{"type":"label","text":"Wide"}]}}]}]})");
    device_typography_init("test-font", 0);
    Consumer consumer(100, 80, "responsive");
    consumer.poll();
    ASSERT_NE(consumer.find("Narrow"), nullptr);
    LittleFS.read_hook = [](const char* path, size_t) {
        if (strcmp(path, "/fonts/test-font.ttf")) return;
        LittleFS.read_hook = nullptr;
        EXPECT_TRUE(ota_activity_try_begin());
        ota_activity_finish();
    };
    lv_obj_set_width(consumer.tile.obj, 160);
    lv_obj_update_layout(consumer.tile.obj);
    consumer.poll();
    auto* label = consumer.find("Wide");
    ASSERT_NE(label, nullptr);
    EXPECT_TRUE(lv_obj_is_visible(label));
    EXPECT_NE(lv_obj_get_style_text_font(label, LV_PART_MAIN), pad_get_scale_info().font_small);
}

TEST_F(TemplateWidget, FontLoadInterruptedByOtaRetriesAfterUpdate) {
    save_button_view(R"({"type":"label","text":"Retry","style":{"font":"test-font","font_size":13}})");
    LittleFS.read_hook = [](const char* path, size_t) {
        if (strcmp(path, "/fonts/test-font.ttf")) return;
        LittleFS.read_hook = nullptr;
        EXPECT_TRUE(ota_activity_try_begin());
        ota_activity_finish();
    };
    Fixture fixture(320, 240);
    fixture.settle();
    auto* label = fixture.find("Retry");
    ASSERT_NE(label, nullptr);
    EXPECT_NE(lv_obj_get_style_text_font(label, LV_PART_MAIN), &lv_font_montserrat_14);
    EXPECT_GE(LittleFS.opens["/fonts/test-font.ttf"], 2u);
}
#endif

TEST_F(TemplateWidget, ButtonAllocationFailuresAndObjectBudgetReleaseEverything) {
    save_button_view(R"({"type":"button","text":"Go","height":44})");
    Fixture fixture(210, 240);
    fixture.pad->hide();
    list_source_loop();
    const size_t baseline = allocations.size();
    for (size_t failure : {size_t(0), size_t(1), size_t(2)}) {
        fail_after = failure;
        {
            Consumer consumer(210, 240);
            consumer.poll();
            fail_after = SIZE_MAX;
            auto* error = consumer.find("Template allocation error");
            ASSERT_NE(error, nullptr);
            EXPECT_FALSE(lv_obj_is_hidden(error)) << failure;
        }
        EXPECT_EQ(allocations.size(), baseline);
    }
    save_button_view(R"({"type":"button","children":[{"type":"column","children":[
        {"type":"label","text":"Title"},{"type":"label","text":"Value"}]}]})");
    for (size_t failure : {size_t(2), size_t(3), size_t(5)}) {
        fail_after = failure;
        {
            Consumer consumer(210, 240);
            consumer.poll();
            fail_after = SIZE_MAX;
            auto* error = consumer.find("Template allocation error");
            ASSERT_NE(error, nullptr);
            EXPECT_FALSE(lv_obj_is_hidden(error)) << failure;
        }
        EXPECT_EQ(allocations.size(), baseline);
    }
    std::string item = R"({"type":"column","children":[)";
    for (unsigned index = 0; index < 13; ++index) {
        if (index) item += ',';
        item += R"({"type":"button","text":"Go","height":20})";
    }
    item += "]}";
    save_button_view(R"({"type":"repeat","source":"[health:metrics]","as":"metric","item":)" + item + "}");
    {
        Consumer consumer(210, 240);
        consumer.poll();
        ASSERT_NE(consumer.find("Template resource limit"), nullptr);
        EXPECT_EQ(consumer.find("Go"), nullptr);
    }
}

#if HAS_TOUCH
TEST_F(TemplateWidget, ScrollbarTracksOverflowPositionAndTextColor) {
    save_button_view(R"({"type":"column","height":120,"scroll":"vertical","children":[
        {"type":"repeat","source":"[health:metrics]","as":"metric",
         "item":{"type":"label","text":"[item:metric.title]"}}]})");
    Fixture fixture(210, 160);
    auto* first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    auto* viewport = lv_obj_get_parent(first);
    lv_area_t horizontal, before, after;
    lv_obj_get_scrollbar_area(viewport, &horizontal, &before);
    ASSERT_EQ(lv_area_get_width(&before), 3);
    EXPECT_EQ(lv_area_get_width(&horizontal), 0);
    lv_area_t first_area;
    lv_obj_get_coords(first, &first_area);
    EXPECT_LT(first_area.x2, before.x1);

    lv_obj_scroll_to_y(viewport, 100, LV_ANIM_OFF);
    lv_obj_update_layout(viewport);
    lv_obj_get_scrollbar_area(viewport, &horizontal, &after);
    EXPECT_GT(after.y1, before.y1);

    auto* container = lv_obj_get_parent(viewport);
    for (uint32_t color : {0x123456u, 0xf0e0d0u}) {
        lv_obj_set_style_text_color(container, lv_color_hex(color), 0);
        fixture.settle();
        EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(viewport, LV_PART_SCROLLBAR)),
                  0xff000000u | color);
    }

    source_count = 1;
    ++source_revision;
    fixture.settle();
    lv_obj_get_scrollbar_area(viewport, &horizontal, &after);
    EXPECT_EQ(lv_area_get_width(&after), 0);
    EXPECT_FALSE(lv_obj_has_flag(viewport, LV_OBJ_FLAG_SCROLLABLE));
    first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(lv_obj_get_width(first), lv_obj_get_content_width(viewport));

    source_count = 20;
    ++source_revision;
    fixture.settle();
    first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    lv_obj_get_coords(first, &first_area);
    lv_obj_get_scrollbar_area(viewport, &horizontal, &after);
    EXPECT_LT(first_area.x2, after.x1);
}

TEST_F(TemplateWidget, ScrollbarStyleControlsColorWidthOpacityAndGutter) {
    runtime_variable_set("thumb", "#123456");
    save_button_view(R"({"type":"column","height":120,"scroll":"vertical",
        "style":{"scrollbar_color":"[var:thumb]","scrollbar_width":12,"scrollbar_opacity":50},
        "children":[{"type":"repeat","source":"[health:metrics]","as":"metric",
        "item":{"type":"label","text":"[item:metric.title]"}}]})");
    Fixture fixture(210, 160);
    auto* first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    auto* viewport = lv_obj_get_parent(first);
    lv_area_t horizontal, thumb, item;
    lv_obj_get_scrollbar_area(viewport, &horizontal, &thumb);
    lv_obj_get_coords(first, &item);
    EXPECT_EQ(lv_area_get_width(&thumb), 12);
    EXPECT_LT(item.x2, thumb.x1);
    EXPECT_EQ(lv_obj_get_style_bg_opa(viewport, LV_PART_SCROLLBAR), 127);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(viewport, LV_PART_SCROLLBAR)) & 0xffffff,
              0x123456u);
    lv_obj_set_style_text_color(lv_obj_get_parent(viewport), lv_color_hex(0xffffff), 0);
    runtime_variable_set("thumb", "#abcdef");
    fixture.settle();
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(viewport, LV_PART_SCROLLBAR)) & 0xffffff,
              0xabcdefu);
    runtime_variable_set("thumb", "invalid");
    fixture.settle();
    auto* error = fixture.find("Binding error");
    ASSERT_NE(error, nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(error));
    runtime_variable_set("thumb", "#456789");
    fixture.settle();
    EXPECT_TRUE(lv_obj_is_hidden(error));
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_bg_color(viewport, LV_PART_SCROLLBAR)) & 0xffffff,
              0x456789u);

    save_button_view(R"({"type":"column","height":120,"scroll":"vertical",
        "style":{"scrollbar_width":16,"scrollbar_opacity":0},
        "children":[{"type":"repeat","source":"[health:metrics]","as":"metric",
        "item":{"type":"label","text":"[item:metric.title]"}}]})");
    fixture.settle();
    first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    viewport = lv_obj_get_parent(first);
    EXPECT_TRUE(lv_obj_has_flag(viewport, LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_get_scrollbar_area(viewport, &horizontal, &thumb);
    EXPECT_EQ(lv_area_get_width(&thumb), 0);
    EXPECT_EQ(lv_obj_get_width(first), lv_obj_get_content_width(viewport));

    save_button_view(R"({"type":"column","height":120,"scroll":"vertical",
        "style":{"scrollbar_width":1,"scrollbar_opacity":1},
        "children":[{"type":"repeat","source":"[health:metrics]","as":"metric",
        "item":{"type":"label","text":"[item:metric.title]"}}]})");
    fixture.settle();
    first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    viewport = lv_obj_get_parent(first);
    lv_obj_get_scrollbar_area(viewport, &horizontal, &thumb);
    EXPECT_EQ(lv_area_get_width(&thumb), 1);
    EXPECT_GT(lv_obj_get_style_bg_opa(viewport, LV_PART_SCROLLBAR), LV_OPA_MIN);
}

TEST_F(TemplateWidget, ScrollbarGutterReportsAndRecoversFromInsufficientWidth) {
    Fixture fixture(210, 160);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"narrow","name":"Narrow",
      "view":{"type":"column","children":[{"type":"column","height":40,"scroll":"vertical",
        "children":[{"type":"repeat","source":"[health:metrics]","as":"metric",
          "item":{"type":"label","width":100,"text":"[item:metric.title]"}}]}]}}]})");
    source_count = 1;
    ++source_revision;
    Consumer consumer(100, 80, "narrow");
    consumer.poll();
    ASSERT_NE(consumer.find("Metric 01"), nullptr);
    source_count = 20;
    ++source_revision;
    consumer.poll();
    auto* error = consumer.find("Layout does not fit");
    ASSERT_NE(error, nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(error));
    source_count = 1;
    ++source_revision;
    consumer.poll();
    EXPECT_TRUE(lv_obj_is_hidden(error));
    EXPECT_NE(consumer.find("Metric 01"), nullptr);
}

TEST_F(TemplateWidget, WeekCalendarStressCatalogRenders) {
    Fixture fixture(480, 320);
    fixture.pad->hide();
    std::ifstream input(TEMPLATE_CALENDAR_STRESS, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>()};
    save_catalog(text);

    Consumer consumer(480, 320, "week_calendar_stress");
    consumer.poll();
    EXPECT_NE(consumer.find("Mon 30"), nullptr);
    EXPECT_NE(consumer.find("Product demo"), nullptr);
    EXPECT_NE(consumer.find("Weekly wrap up and next steps"), nullptr);
    EXPECT_EQ(consumer.find("Binding error"), nullptr);
    EXPECT_EQ(consumer.find("Layout does not fit"), nullptr);
    EXPECT_EQ(consumer.find("Template resource limit"), nullptr);
}

TEST_F(TemplateWidget, GeometryAndLastRowReachability) {
    ASSERT_NE(widget_find("template"), nullptr);
    EXPECT_FALSE(widget_owns_input(widget_find("template")));
    JsonDocument metadata;
    ASSERT_TRUE(widget_schema_emit(metadata.to<JsonArray>(), "template"));
    ASSERT_EQ(metadata[0]["config_fields"].size(), 1u);
    EXPECT_STREQ(metadata[0]["config_fields"][0]["name"], "widget_template_id");
    EXPECT_STREQ(metadata[0]["config_fields"][0]["type"], "string");
    EXPECT_TRUE(metadata[0]["config_fields"][0]["required"].as<bool>());
    EXPECT_EQ(metadata[0]["config_fields"][0]["max_length"], 32);
    JsonDocument button;
    button["widget_template_id"] = "missing_reference";
    const auto* type = widget_find("template");
    EXPECT_EQ(type->validateConfig(button.as<JsonObjectConst>()), nullptr);
    uint8_t data[WIDGET_CONFIG_MAX_BYTES]{};
    ASSERT_TRUE(type->parseOwnedConfig(button.as<JsonObject>(), data));
    EXPECT_STREQ(reinterpret_cast<const char*>(data), "missing_reference");
    for (auto dimensions : {lv_point_t{125,150}, {210,150}, {165,210}, {166,210}, {125,30}}) {
        SCOPED_TRACE(std::to_string(dimensions.x));
        Fixture fixture(dimensions.x, dimensions.y, dimensions.x == 210 ? 2 : 1);
        if (dimensions.y == 30) {
            auto* error = fixture.find("Layout does not fit");
            ASSERT_NE(error, nullptr);
            EXPECT_FALSE(lv_obj_is_hidden(error));
            continue;
        }
        ASSERT_NE(fixture.find("Metric 20"), nullptr);
        auto* body = fixture.body();
        ASSERT_NE(body, nullptr);
        auto* header_label = fixture.find("Health metrics");
        ASSERT_NE(header_label, nullptr);
        auto* header = lv_obj_get_parent(header_label);
        const int header_y = top(header);
        auto* row = lv_obj_get_parent(fixture.find("Metric 01"));
        auto* value = lv_obj_get_child(row, 1);
        EXPECT_EQ(top(value) > top(fixture.find("Metric 01")),
                  lv_obj_get_content_width(row) < 80 + 64 + 8);
        lv_obj_scroll_to_y(body, 9999, LV_ANIM_OFF);
        EXPECT_EQ(top(header), header_y);
        auto* last = lv_obj_get_parent(fixture.find("Metric 20"));
        EXPECT_EQ(top(last) + lv_obj_get_height(last), top(body) + lv_obj_get_height(body));
    }
}

TEST_F(TemplateWidget, HeaderReflowRetainsObjectsAndScroll) {
    Fixture fixture(175, 210);
    auto* body = fixture.body();
    ASSERT_NE(body, nullptr);
    auto* header_label = fixture.find("Health metrics");
    ASSERT_NE(header_label, nullptr);
    auto* header = lv_obj_get_parent(header_label);
    auto* first = fixture.find("Metric 01");
    const int initial_header_height = lv_obj_get_height(header);
    const int initial_body_height = lv_obj_get_height(body);
    runtime_variable_set("status", "Updating: checking device health and connectivity");
    fixture.settle();
    EXPECT_GT(lv_obj_get_height(header), initial_header_height);
    EXPECT_EQ(initial_body_height - lv_obj_get_height(body),
              lv_obj_get_height(header) - initial_header_height);
    lv_obj_scroll_to_y(body, 50, LV_ANIM_OFF);
    for (int i = 0; i < 40; ++i) {
        runtime_variable_set("status", i % 2 ? "Ready" : "Updating: checking device health and connectivity");
        fixture.settle();
        EXPECT_EQ(fixture.find("Metric 01"), first);
        EXPECT_EQ(lv_obj_get_scroll_y(body), 50);
    }
}

TEST_F(TemplateWidget, ShowcaseButtonsPreservePadValuesAndTimerRoutes) {
    std::ifstream input(TEMPLATE_SHOWCASE, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Fixture fixture(720, 720);
    save_catalog(text);
    source_count = 5;
    ++source_revision;
    showcase_values["1"] = "125";
    showcase_values["1_state"] = "running";
    showcase_values["1_expired"] = "OFF";
    JsonDocument document;
    document["widget_template_id"] = "pad_gallery";
    ASSERT_TRUE(widget_find("template")->parseOwnedConfig(document.as<JsonObject>(), buttons[0].widget.data));
    fixture.set_actions(R"([{"op":"variable.set","args":{"name":"selected_pad","value":{"$template":"[event:value]"}}}])");
    fixture.gesture("Pad 01");
    char selected[32];
    ASSERT_EQ(runtime_variable_get("selected_pad", selected, sizeof(selected)), RUNTIME_VARIABLE_FOUND);
    EXPECT_STREQ(selected, "pad_01");

    for (const int width : {720, 1024}) {
        fixture.manager.width = width;
        lv_display_set_resolution(fixture.display, width, 720);
        document["widget_template_id"] = "metro_timer";
        ASSERT_TRUE(widget_find("template")->parseOwnedConfig(document.as<JsonObject>(), buttons[0].widget.data));
        fixture.set_actions(
            R"([{"op":"variable.set","args":{"name":"taps","value":{"$template":"[expr:[var:taps|0]+1;%.0f]"}}}])",
            R"([{"op":"variable.set","args":{"name":"holds","value":{"$template":"[expr:[var:holds|0]+1;%.0f]"}}}])");
        reset_counters();
        fixture.gesture("PAUSE");
        EXPECT_EQ(counter("taps"), 1);
        EXPECT_EQ(counter("holds"), 0);
        fixture.gesture("RESET");
        EXPECT_EQ(counter("taps"), 1);
        EXPECT_EQ(counter("holds"), 1);
        fixture.gesture("RESET", true);
        EXPECT_EQ(counter("holds"), 1);
    }
}

TEST_F(TemplateWidget, WeatherButtonsRouteNotificationMessagesAndCancelScrolledPresses) {
    ASSERT_TRUE(time_service_set_timezone("UTC"));
    weather_data["current"]["time"] = 1796299140;
    weather_data["current"]["temperature_2m"] = 6.6;
    weather_data["current"]["relative_humidity_2m"] = 88;
    weather_data["current"]["weather_code"] = 3;
    for (unsigned hour = 0; hour < 6; ++hour) {
        weather_data["hourly"]["time"].add(1796299200 + hour * 3600);
        weather_data["hourly"]["temperature_2m"].add(6.7);
        weather_data["hourly"]["precipitation_probability"].add(33);
    }
    ++weather_revision;
    std::ifstream input(TEMPLATE_WEATHER_STRESS, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Fixture fixture(600, 620);
    save_catalog(text);
    JsonDocument document;
    document["widget_template_id"] = "berlin_weather";
    ASSERT_TRUE(widget_find("template")->parseOwnedConfig(document.as<JsonObject>(), buttons[0].widget.data));
    fixture.set_actions(R"([
        {"op":"variable.set","args":{"name":"weather_tap","value":{"$template":"[event:value]"}}},
        {"op":"variable.set","args":{"name":"taps","value":{"$template":"[expr:[var:taps|0]+1;%.0f]"}}}
    ])", R"([
        {"op":"variable.set","args":{"name":"weather_hold","value":{"$template":"[event:value]"}}},
        {"op":"variable.set","args":{"name":"holds","value":{"$template":"[expr:[var:holds|0]+1;%.0f]"}}}
    ])");
    fixture.gesture("12:00  6.7 C  33% rain chance");
    char message[192];
    ASSERT_EQ(runtime_variable_get("weather_tap", message, sizeof(message)), RUNTIME_VARIABLE_FOUND);
    EXPECT_STREQ(message, "Forecast 12:00: 6.7 C, 33% rain chance");
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 0);
    fixture.gesture("12:00  6.7 C  33% rain chance", true);
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 0);
    for (bool hold : {false, true}) {
        fixture.gesture(hold ? "6.6 C" : "CURRENT CONDITIONS", hold);
        ASSERT_EQ(runtime_variable_get("weather_hold", message, sizeof(message)), RUNTIME_VARIABLE_FOUND);
        EXPECT_STREQ(message, "Current: 6.6 C, humidity 88%");
        EXPECT_EQ(counter("taps"), 1);
        EXPECT_EQ(counter("holds"), hold ? 2 : 1);
    }
    fixture.gesture("HUMIDITY");
    fixture.gesture("WEATHER DASHBOARD", true);
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 2);
    auto* forecast = fixture.find("12:00  6.7 C  33% rain chance");
    ASSERT_NE(forecast, nullptr);
    auto* surface = lv_obj_get_parent(forecast);
    auto* viewport = lv_obj_get_parent(lv_obj_get_parent(surface));
    lv_area_t area; lv_obj_get_coords(surface, &area);
    const int x = (area.x1 + area.x2) / 2, y = area.y1 + 20;
    fixture.sample(x, y, true);
    fixture.sample(x, y - 15, true);
    fixture.sample(x, y - 35, true);
    fixture.sample(x, y - 35, false);
    EXPECT_GT(lv_obj_get_scroll_y(viewport), 0);
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 2);
}

TEST_F(TemplateWidget, ButtonLayoutsCaptureLabelsDecorationsAndPaddingAsOneTarget) {
    save_button_view(R"({"type":"button","height":124,"tap":"hold","long_tap":"tap",
        "style":{"padding":12,"radius":12,"background":"#14263A"},
        "children":[{"type":"column","style":{"gap":6},"children":[
            {"type":"label","text":"Title","style":{"font_size":12}},
            {"type":"row","height":40,"style":{"gap":6,"align":"center"},"children":[
                {"type":"label","text":"Value","style":{"font_size":32}},
                {"type":"overlay","width":24,"height":8,"children":[
                    {"type":"box","height":8,"style":{"background":"#74DCCB"}}]}
            ]}
        ]}]},{"type":"label","text":"Outside"})");
    Fixture fixture(210, 240);
    fixture.gesture("Title");
    EXPECT_EQ(counter("holds"), 1);
    EXPECT_EQ(counter("taps"), 0);
    fixture.gesture("Value", true);
    EXPECT_EQ(counter("holds"), 1);
    EXPECT_EQ(counter("taps"), 1);
    auto* value = fixture.find("Value");
    ASSERT_NE(value, nullptr);
    auto* overlay = lv_obj_get_child(lv_obj_get_parent(value), 1);
    auto* box = lv_obj_get_child(lv_obj_get_child(overlay, 0), 0);
    ASSERT_NE(box, nullptr);
    lv_area_t area; lv_obj_get_coords(box, &area);
    lv_tick_inc(400);
    fixture.sample((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2, true);
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("holds"), 2);
    auto* surface = lv_obj_get_parent(lv_obj_get_parent(fixture.find("Title")));
    lv_obj_get_coords(surface, &area);
    lv_tick_inc(400);
    fixture.sample((area.x1 + area.x2) / 2, area.y2 - 4, true);
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("holds"), 3);
    EXPECT_EQ(counter("taps"), 1);
    fixture.gesture("Outside");
    EXPECT_EQ(counter("taps"), 1);
}

TEST_F(TemplateWidget, ButtonLayoutPressCancelsOnDescendantTextColorAndVisibilityChanges) {
    runtime_variable_set("card_child_bg", "#14263A");
    runtime_variable_set("card_child_visible", "true");
    save_button_view(R"({"type":"button","height":100,"value":"fixed",
        "children":[{"type":"column","children":[{"type":"label","text":"[var:status]",
            "visible_if":"[var:card_child_visible]","style":{"background":"[var:card_child_bg]"}}]}]})");
    Fixture fixture(210, 240);
    const char* names[] = {"status", "card_child_bg", "card_child_visible"};
    const char* values[] = {"Changed", "#245080", "false"};
    for (unsigned index = 0; index < 3; ++index) {
        runtime_variable_set("status", "Ready");
        runtime_variable_set("card_child_bg", "#14263A");
        runtime_variable_set("card_child_visible", "true");
        fixture.settle();
        auto* label = fixture.find("Ready");
        ASSERT_NE(label, nullptr);
        lv_area_t area; lv_obj_get_coords(label, &area);
        lv_tick_inc(400);
        fixture.sample((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2, true);
        runtime_variable_set(names[index], values[index]);
        if (index) fixture.settle();
        fixture.sample(fixture.point.x, fixture.point.y, false);
        EXPECT_EQ(counter("taps"), 0) << names[index];
        EXPECT_EQ(counter("holds"), 0) << names[index];
    }
    runtime_variable_set("card_child_visible", "true");
    fixture.settle();
    fixture.gesture("Ready");
    EXPECT_EQ(counter("taps"), 1);
}

TEST_F(TemplateWidget, ButtonLayoutsCancelStaleDescendantCollectionsAndRecover) {
    source_count = 2;
    save_button_view(R"({"type":"button","height":120,"children":[
        {"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric",
            "item":{"type":"label","text":"[item:metric.title]"}}]}]})");
    Fixture fixture(210, 240);
    fixture.gesture("Metric 01");
    EXPECT_EQ(counter("taps"), 1);
    for (bool poll : {false, true}) {
        fixture.settle();
        auto* label = fixture.find("Metric 01");
        ASSERT_NE(label, nullptr);
        lv_area_t area; lv_obj_get_coords(label, &area);
        lv_tick_inc(400);
        fixture.sample((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2, true);
        ++source_revision;
        if (poll) fixture.settle();
        fixture.sample(fixture.point.x, fixture.point.y, false);
        EXPECT_EQ(counter("taps"), 1);
    }
    fixture.gesture("Metric 02", true);
    EXPECT_EQ(counter("holds"), 1);
    auto* label = fixture.find("Metric 01");
    ASSERT_NE(label, nullptr);
    lv_area_t area; lv_obj_get_coords(label, &area);
    lv_tick_inc(400);
    fixture.sample((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2, true);
    source_error = true;
    ++source_revision;
    fixture.settle();
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("taps"), 1);
    source_error = false;
    ++source_revision;
    fixture.settle();
    fixture.gesture("Metric 01");
    EXPECT_EQ(counter("taps"), 2);
}

TEST_F(TemplateWidget, ButtonsRouteBothGesturesIndependentlyAndIsolateParent) {
    save_button_view(R"({"type":"label","text":"Outside"},
        {"type":"button","text":"Default","height":40},
        {"type":"button","text":"Swapped","height":40,"tap":"hold","long_tap":"tap"},
        {"type":"button","text":"None","height":40,"tap":"none","long_tap":"none"})");
    Fixture fixture(210, 240);
    for (bool hold : {false, true}) {
        reset_counters();
        fixture.gesture("Default", hold);
        EXPECT_EQ(counter("taps"), hold ? 0 : 1);
        EXPECT_EQ(counter("holds"), hold ? 1 : 0);
        reset_counters();
        fixture.gesture("Swapped", hold);
        EXPECT_EQ(counter("taps"), hold ? 1 : 0);
        EXPECT_EQ(counter("holds"), hold ? 0 : 1);
        reset_counters();
        fixture.gesture("None", hold);
        EXPECT_EQ(counter("taps"), 0);
        EXPECT_EQ(counter("holds"), 0);
        fixture.gesture("Outside", hold);
        EXPECT_EQ(counter("taps"), 0);
        EXPECT_EQ(counter("holds"), 0);
    }
}

TEST_F(TemplateWidget, AuthoredButtonsKeepBackgroundInertWhenHiddenOrRepeatsEmpty) {
    runtime_variable_set("template_button_visible", "false");
    save_button_view(R"({"type":"label","text":"Outside"},
        {"type":"button","text":"Hidden","height":40,"tap":"none","long_tap":"none",
         "visible_if":"[var:template_button_visible]","visibility":"collapsed"})");
    Fixture fixture(210, 240);
    strlcpy(device_config.tap_beep, "1200:10", sizeof(device_config.tap_beep));
    strlcpy(device_config.lp_beep, "800:20", sizeof(device_config.lp_beep));
    for (const char* visible : {"false", "true", "false"}) {
        runtime_variable_set("template_button_visible", visible);
        fixture.settle();
        fixture.gesture("Outside");
        fixture.gesture("Outside", true);
        EXPECT_EQ(counter("taps"), 0);
        EXPECT_EQ(counter("holds"), 0);
        EXPECT_TRUE(feedback_patterns.empty());
    }
    source_count = 0;
    ++source_revision;
    save_button_view(R"({"type":"label","text":"Outside"},
        {"type":"repeat","source":"[health:metrics]","as":"metric",
         "item":{"type":"button","text":"[item:metric.title]","height":40}})");
    fixture.settle();
    ASSERT_NE(fixture.find("No items"), nullptr);
    fixture.gesture("Outside");
    fixture.gesture("No items", true);
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("holds"), 0);
    EXPECT_TRUE(feedback_patterns.empty());
    source_count = 1;
    ++source_revision;
    fixture.settle();
    fixture.gesture("Metric 01");
    EXPECT_EQ(counter("taps"), 1);
    source_count = 0;
    ++source_revision;
    fixture.settle();
    feedback_patterns.clear();
    fixture.gesture("Outside");
    fixture.gesture("Outside", true);
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 0);
    EXPECT_TRUE(feedback_patterns.empty());
}

TEST_F(TemplateWidget, ViewChangesSwitchBackgroundOwnershipAndCancelUnfinishedPresses) {
    save_catalog(R"({"schema":2,"templates":[{"id":"health_overview","name":"Responsive",
        "view":{"type":"column","children":[{"type":"label","text":"Outside"}]},
        "variants":[{"min_width":140,"view":{"type":"column","children":[
            {"type":"label","text":"Outside"},{"type":"button","text":"Inside","height":40}
        ]}}]}]})");
    Fixture fixture(210, 240, 2);
    strlcpy(device_config.tap_beep, "1200:10", sizeof(device_config.tap_beep));
    strlcpy(device_config.lp_beep, "800:20", sizeof(device_config.lp_beep));
    auto* region = lv_obj_get_parent(lv_obj_get_parent(fixture.find("Outside")));
    auto resize = [&](int width) {
        lv_obj_set_width(region, width);
        lv_obj_update_layout(region);
        fixture.settle();
    };
    auto press_background = [&] {
        lv_area_t bounds;
        lv_obj_get_coords(fixture.find("Outside"), &bounds);
        lv_tick_inc(400);
        fixture.sample((bounds.x1 + bounds.x2) / 2, (bounds.y1 + bounds.y2) / 2, true);
    };
    resize(80);
    ASSERT_EQ(fixture.find("Inside"), nullptr);
    for (bool hold : {false, true}) {
        feedback_patterns.clear();
        fixture.gesture("Outside", hold);
        ASSERT_EQ(feedback_patterns.size(), 1u);
        EXPECT_EQ(feedback_patterns.front(), hold ? "800:20" : "1200:10");
    }
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 1);
    reset_counters();
    feedback_patterns.clear();
    press_background();
    resize(180);
    fixture.sample(fixture.point.x, fixture.point.y, false);
    ASSERT_NE(fixture.find("Inside"), nullptr);
    fixture.gesture("Outside");
    fixture.gesture("Outside", true);
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("holds"), 0);
    EXPECT_TRUE(feedback_patterns.empty());
    fixture.gesture("Inside");
    fixture.gesture("Inside", true);
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 1);
    reset_counters();
    feedback_patterns.clear();
    press_background();
    resize(80);
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("holds"), 0);
    EXPECT_TRUE(feedback_patterns.empty());
    fixture.gesture("Outside");
    fixture.gesture("Outside", true);
    EXPECT_EQ(counter("taps"), 1);
    EXPECT_EQ(counter("holds"), 1);
    reset_counters();
    feedback_patterns.clear();
    press_background();
    save_button_view(R"({"type":"label","text":"Outside"},
        {"type":"button","text":"Inside","height":40})");
    fixture.settle();
    fixture.sample(fixture.point.x, fixture.point.y, false);
    fixture.gesture("Outside");
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("holds"), 0);
    EXPECT_TRUE(feedback_patterns.empty());
    fixture.gesture("Inside");
    EXPECT_EQ(counter("taps"), 1);
}

TEST_F(TemplateWidget, ButtonsReuseConfiguredAudioForPhysicalGesturesAndSuppressBackground) {
    save_button_view(R"({"type":"label","text":"Outside"},
        {"type":"button","text":"Default","height":40},
        {"type":"button","text":"Swapped","height":40,"tap":"hold","long_tap":"tap"})");
    Fixture fixture(210, 240);
    strlcpy(device_config.tap_beep, "1200:10", sizeof(device_config.tap_beep));
    strlcpy(device_config.lp_beep, "800:20", sizeof(device_config.lp_beep));
    for (const char* text : {"Default", "Swapped"}) {
        for (bool hold : {false, true}) {
            feedback_patterns.clear();
            fixture.gesture(text, hold);
            ASSERT_EQ(feedback_patterns.size(), 1u) << text;
            EXPECT_EQ(feedback_patterns.front(), hold ? "800:20" : "1200:10") << text;
            EXPECT_TRUE(alert_patterns.empty());
        }
    }
    feedback_patterns.clear();
    fixture.gesture("Outside");
    fixture.gesture("Outside", true);
    EXPECT_TRUE(feedback_patterns.empty());
}

TEST_F(TemplateWidget, ButtonsSuppressDefaultAudioOnlyForSelectedGroupAudioActions) {
    save_button_view(R"({"type":"button","text":"Go","height":40,"tap":"hold","long_tap":"tap"})");
    Fixture fixture(210, 240);
    strlcpy(device_config.tap_beep, "1200:10", sizeof(device_config.tap_beep));
    strlcpy(device_config.lp_beep, "800:20", sizeof(device_config.lp_beep));
    const char* tone = R"([{"op":"audio.alert.tone","args":{"pattern":"1700:30","volume":0}}])";
    const char* variable = R"([{"op":"variable.set","args":{"name":"captured","value":"ran"}}])";
    for (bool tone_in_hold : {false, true}) {
        fixture.set_actions(tone_in_hold ? variable : tone, tone_in_hold ? tone : variable);
        for (bool hold : {false, true}) {
            feedback_patterns.clear();
            alert_patterns.clear();
            fixture.gesture("Go", hold);
            if (tone_in_hold == !hold) {
                EXPECT_TRUE(feedback_patterns.empty());
                ASSERT_EQ(alert_patterns.size(), 1u);
                EXPECT_EQ(alert_patterns.front(), "1700:30");
            } else {
                EXPECT_TRUE(alert_patterns.empty());
                ASSERT_EQ(feedback_patterns.size(), 1u);
                EXPECT_EQ(feedback_patterns.front(), hold ? "800:20" : "1200:10");
            }
        }
    }
}

TEST_F(TemplateWidget, ButtonsStaySilentForCancelledNoneEmptyAndDisabledFeedback) {
    save_button_view(R"({"type":"button","text":"Go","height":40,"value":"[var:status]"},
        {"type":"button","text":"None","height":40,"tap":"none","long_tap":"none"})");
    Fixture fixture(210, 240);
    strlcpy(device_config.tap_beep, "1200:10", sizeof(device_config.tap_beep));
    strlcpy(device_config.lp_beep, "800:20", sizeof(device_config.lp_beep));
    fixture.gesture("None");
    fixture.gesture("None", true);
    lv_area_t bounds;
    lv_obj_get_coords(fixture.find("Go"), &bounds);
    const int x = (bounds.x1 + bounds.x2) / 2, y = (bounds.y1 + bounds.y2) / 2;
    fixture.sample(x, y, true);
    runtime_variable_set("status", "Changed");
    fixture.settle();
    fixture.sample(x, y, false);
    EXPECT_TRUE(feedback_patterns.empty());
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("holds"), 0);
    fixture.set_actions("[]", "[]");
    fixture.gesture("Go");
    fixture.gesture("Go", true);
    EXPECT_TRUE(feedback_patterns.empty());
    const char* increment = R"([{"op":"variable.set","args":{"name":"taps","value":{"$template":"[expr:[var:taps|0]+1;%.0f]"}}}])";
    fixture.set_actions(increment, increment);
    strlcpy(device_config.tap_beep, "none", sizeof(device_config.tap_beep));
    device_config.lp_beep[0] = '\0';
    fixture.gesture("Go");
    fixture.gesture("Go", true);
    EXPECT_TRUE(feedback_patterns.empty());
    EXPECT_EQ(counter("taps"), 2);
}

TEST_F(TemplateWidget, ButtonsExposeStaticBoundAndMissingValuesToEitherGroup) {
    save_button_view(R"({"type":"button","text":"Static","value":"fixed","height":35},
        {"type":"button","text":"Bound","value":"[var:status]","height":35},
        {"type":"button","text":"Missing","height":35},
        {"type":"button","text":"Unavailable","value":"[var:missing_template_value]","height":35})");
    Fixture fixture(210, 240);
    const char* action = R"([{"op":"variable.set","args":{"name":"captured","value":{"$template":"[event:value]"}}}])";
    fixture.set_actions(action, action);
    for (bool hold : {false, true}) {
        fixture.gesture("Static", hold);
        char value[192];
        ASSERT_EQ(runtime_variable_get("captured", value, sizeof(value)), RUNTIME_VARIABLE_FOUND);
        EXPECT_STREQ(value, "fixed");
        fixture.gesture("Bound", hold);
        runtime_variable_get("captured", value, sizeof(value));
        EXPECT_STREQ(value, "Ready");
        fixture.gesture("Missing", hold);
        runtime_variable_get("captured", value, sizeof(value));
        EXPECT_STREQ(value, "Ready");
        fixture.gesture("Unavailable", hold);
        runtime_variable_get("captured", value, sizeof(value));
        EXPECT_STREQ(value, "Ready");
    }
    fixture.set_actions(R"([{"op":"variable.set","args":{"name":"captured","value":"ignored"}}])");
    fixture.gesture("Missing");
    char value[192];
    runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "ignored");
}

TEST_F(TemplateWidget, ButtonContinuationOwnsValueAfterCatalogDeletionAndNavigation) {
    save_button_view(R"({"type":"button","value":"[var:status]","height":44,
        "children":[{"type":"column","children":[{"type":"label","text":"Go"}]}]})");
    Fixture fixture(210, 240);
    fixture.set_actions(R"([
        {"op":"delay.wait","args":{"duration_ms":100}},
        {"op":"variable.set","args":{"name":"captured","value":{"$template":"[event:value]"}}},
        {"op":"screen.open","args":{"target":"pad_1"}}
    ])");
    runtime_variable_set("captured", "before");
    fixture.gesture("Go");
    runtime_variable_set("status", "changed");
    save_catalog(R"({"schema":2,"templates":[]})");
    fixture.settle();
    lv_tick_inc(150);
    action_list_dispatch_continuation(ACTION_CONTINUATION_OWNER_LVGL);
    char value[192];
    runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "Ready");
    EXPECT_EQ(navigation_requests, 1u);
}

TEST_F(TemplateWidget, ButtonPressCancelsOnValueChangesHideReplacementAndMovement) {
    save_button_view(R"({"type":"button","text":"Go","value":"[var:status]","height":44,
        "visible_if":"[var:show_template_button]"})");
    runtime_variable_set("show_template_button", "true");
    Fixture fixture(210, 240);
    auto press = [&] {
        auto* object = fixture.find("Go");
        ASSERT_NE(object, nullptr);
        lv_area_t area; lv_obj_get_coords(object, &area);
        fixture.sample((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2, true);
    };
    fixture.pad->pollLiveData(true);
    press();
    runtime_variable_set("status", "changed");
    fixture.pad->pollLiveData(true);
    EXPECT_FALSE(lv_obj_has_state(fixture.find("Go"), LV_STATE_PRESSED));
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("taps"), 0);
    press();
    runtime_variable_set("show_template_button", "false");
    fixture.settle();
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("taps"), 0);
    runtime_variable_set("show_template_button", "true");
    fixture.settle();
    press();
    fixture.sample(fixture.point.x + 15, fixture.point.y, true);
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(navigation_requests, 0u);
    press();
    save_button_view(R"({"type":"button","text":"New","height":44})");
    fixture.settle();
    fixture.sample(fixture.point.x, fixture.point.y, false);
    EXPECT_EQ(counter("taps"), 0);
    fixture.gesture("New");
    EXPECT_EQ(counter("taps"), 1);
}

TEST_F(TemplateWidget, RepeatButtonsResolveValuesAndCancelReorderedOrUnpublishedData) {
    source_count = 2;
    save_button_view(R"({"type":"repeat","source":"[health:metrics]","as":"metric",
        "item":{"type":"button","value":"[item:metric.id]","height":44,
            "children":[{"type":"column","children":[{"type":"label","text":"[item:metric.title]"}]}]}})");
    Fixture fixture(210, 240);
    fixture.set_actions(R"([{"op":"variable.set","args":{"name":"captured","value":{"$template":"[event:value]"}}}])");
    fixture.gesture("Metric 01");
    char value[192]; runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "metric_01");
    auto* original = fixture.find("Metric 01");
    lv_area_t area; lv_obj_get_coords(original, &area);
    fixture.sample(70, (area.y1 + area.y2) / 2, true);
    runtime_variable_set("captured", "unchanged");
    reverse_items = true;
    ++source_revision;
    fixture.sample(fixture.point.x, fixture.point.y, false);
    runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "unchanged");
    fixture.settle();
    EXPECT_EQ(original, fixture.find("Metric 01"));
    fixture.gesture("Metric 01");
    runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "metric_01");
    EXPECT_EQ(navigation_requests, 0u);
}

TEST_F(TemplateWidget, NestedButtonValuesCaptureAncestorAndCurrentScopes) {
    nested_items = true;
    source_count = 1;
    save_button_view(R"({"type":"repeat","source":"[health:metrics]","as":"day",
        "item":{"type":"column","children":[{"type":"repeat","source":"[item:day.events]","as":"event",
         "item":{"type":"button","text":"[item:event.title]",
                 "value":"[item:day.id]/[item:event.id]","height":44}}]}})");
    Fixture fixture(210, 240);
    const char* action = R"([{"op":"variable.set","args":{"name":"captured","value":{"$template":"[event:value]"}}}])";
    fixture.set_actions(action, action);
    fixture.gesture("Event 1");
    char value[192]; runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "day_01/event_1");
    runtime_variable_set("captured", "before");
    lv_area_t area; lv_obj_get_coords(fixture.find("Event 1"), &area);
    const int x = (area.x1 + area.x2) / 2, y = (area.y1 + area.y2) / 2;
    fixture.sample(x, y, true);
    fixture.settle();
    fixture.sample(x, y, true, 600);
    fixture.sample(x, y, false);
    runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "day_01/event_1");
}

TEST_F(TemplateWidget, ButtonsCancelScrollingResetsAndActionAllocationFailure) {
    save_button_view(R"({"type":"column","height":120,"scroll":"vertical","style":{"padding":8},"children":[
        {"type":"button","text":"First","height":44},
        {"type":"button","text":"Second","height":44},
        {"type":"button","text":"Third","height":44},
        {"type":"button","text":"Last","height":44}]})");
    Fixture fixture(210, 240);
    auto* surface = lv_obj_get_parent(fixture.find("Second"));
    auto* viewport = lv_obj_get_parent(surface);
    lv_area_t bounds; lv_obj_get_coords(viewport, &bounds);
    for (bool hold : {false, true}) {
        lv_tick_inc(400);
        fixture.sample(bounds.x1 + 2, bounds.y1 + 2, true);
        if (hold) fixture.sample(bounds.x1 + 2, bounds.y1 + 2, true, 600);
        fixture.sample(bounds.x1 + 2, bounds.y1 + 2, false);
        EXPECT_EQ(counter("taps"), 0);
        EXPECT_EQ(counter("holds"), 0);
    }
    lv_area_t area; lv_obj_get_coords(surface, &area);
    const int x = (area.x1 + area.x2) / 2, y = area.y1 + 20;
    fixture.sample(x, y, true);
    fixture.sample(x, y - 15, true);
    fixture.sample(x, y - 35, true);
    fixture.sample(x, y - 35, false);
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("holds"), 0);
    EXPECT_EQ(navigation_requests, 0u);
    EXPECT_GT(lv_obj_get_scroll_y(viewport), 0);
    lv_obj_scroll_to_y(viewport, 0, LV_ANIM_OFF);
    fixture.sample(x, y, true);
    lv_indev_reset(fixture.input, nullptr);
    fixture.sample(x, y, false);
    EXPECT_EQ(counter("taps"), 0);
    fixture.sample(x, y, true);
    fail_allocations = true;
    fixture.sample(x, y, false);
    fail_allocations = false;
    EXPECT_EQ(counter("taps"), 0);
    fixture.gesture("First");
    EXPECT_EQ(counter("taps"), 1);
    fixture.sample(x, y, true);
    fixture.pad->hide();
    fixture.sample(x, y, false);
    EXPECT_EQ(counter("taps"), 1);
}

TEST_F(TemplateWidget, ButtonSynchronousNavigationAndUnavailableOverflowValueAreSafe) {
    runtime_variable_set("long_template_value", std::string(110, 'x').c_str());
    save_button_view(R"({"type":"button","text":"Go","height":44,
        "value":"[var:long_template_value][var:long_template_value]"})");
    Fixture fixture(210, 240);
    fixture.set_actions(R"([{"op":"variable.set","args":{"name":"captured",
        "value":{"$template":"[event:value]"}}}])");
    runtime_variable_set("captured", "unchanged");
    fixture.gesture("Go");
    char value[192]; runtime_variable_get("captured", value, sizeof(value));
    EXPECT_STREQ(value, "unchanged");
    fixture.set_actions(R"([{"op":"screen.open","args":{"target":"pad_1"}}])");
    fixture.gesture("Go");
    EXPECT_EQ(navigation_requests, 1u);
    fixture.return_from_navigation();
    EXPECT_NE(fixture.find("Go"), nullptr);
}

TEST_F(TemplateWidget, ButtonActionsCanSynchronouslyDestroyRendererBeforeContinuing) {
    save_button_view(R"({"type":"button","value":"owned","height":44,"children":[
        {"type":"column","children":[{"type":"label","text":"Go"}]}]})");
    const char* actions = R"([
        {"op":"screen.open","args":{"target":"pad_1"}},
        {"op":"delay.wait","args":{"duration_ms":100}},
        {"op":"variable.set","args":{"name":"captured","value":{"$template":"[event:value]"}}}
    ])";
    for (bool hold : {false, true}) {
        Fixture fixture(210, 240);
        fixture.set_actions(actions, actions);
        runtime_variable_set("captured", "before");
        destroy_on_navigation = fixture.pad.get();
        show_on_navigation = fixture.target.get();
        fixture.gesture("Go", hold);
        EXPECT_EQ(navigation_requests, 1u);
        EXPECT_EQ(fixture.find("Go"), nullptr);
        lv_tick_inc(150);
        action_list_dispatch_continuation(ACTION_CONTINUATION_OWNER_LVGL);
        char value[192]; runtime_variable_get("captured", value, sizeof(value));
        EXPECT_STREQ(value, "owned");
    }
}

TEST_F(TemplateWidget, NativeInputUsesRealGuardedActions) {
    unsigned scroll_begins = 0;
    Fixture fixture(210, 240);
    ASSERT_NE(fixture.body(), nullptr);
    for (bool inside : {true, false}) {
        auto* body = fixture.body();
        const int y = inside ? top(body) + 60 : top(fixture.find("Health metrics")) + 8;
        reset_counters();
        lv_tick_inc(400);
        fixture.sample(65, y, true);
        fixture.sample(65, y, false);
        EXPECT_EQ(counter("taps"), 1);
        fixture.sample(65, y, true);
        fixture.sample(65, y, true, 600);
        fixture.sample(65, y, false);
        EXPECT_EQ(counter("holds"), 1);
        fixture.sample(65, y, true);
        fixture.sample(95, y, true);
        fixture.sample(125, y, true);
        fixture.sample(125, y, false);
        EXPECT_EQ(navigation_requests, 1u);
        EXPECT_EQ(counter("taps"), 1);
        fixture.return_from_navigation();
    }
    auto* body = fixture.body();
    lv_obj_add_event_cb(body, [](lv_event_t* event) {
        ++*static_cast<unsigned*>(lv_event_get_user_data(event));
    }, LV_EVENT_SCROLL_BEGIN, &scroll_begins);
    const int inside = top(body) + 60;
    const int extent = lv_obj_get_scroll_y(body) + lv_obj_get_scroll_bottom(body);
    for (int offset : {extent / 2, 0, extent}) {
        reset_counters();
        lv_tick_inc(400);
        lv_obj_scroll_to_y(body, offset, LV_ANIM_OFF);
        const unsigned before_scrolls = scroll_begins;
        const int delta = offset == extent ? -24 : 24;
        fixture.sample(65, inside, true);
        fixture.sample(65, inside + delta, true);
        fixture.sample(65, inside + 2 * delta, true);
        fixture.sample(65, inside + 2 * delta, false);
        EXPECT_EQ(counter("taps"), 0);
        EXPECT_EQ(counter("holds"), 0);
        EXPECT_EQ(counter("verticals"), 0);
        EXPECT_EQ(navigation_requests, 0u);
        EXPECT_EQ(scroll_begins, before_scrolls + 1);
        if (offset == extent / 2) EXPECT_LT(lv_obj_get_scroll_y(body), offset);
        else EXPECT_EQ(lv_obj_get_scroll_y(body), offset);
    }
    reset_counters();
    fixture.sample(65, inside, true);
    fixture.sample(65, inside, true, 600);
    fixture.sample(65, inside + 24, true);
    fixture.sample(65, inside + 48, true);
    fixture.sample(65, inside + 48, false);
    EXPECT_EQ(counter("holds"), 1);
    EXPECT_EQ(counter("taps"), 0);
    EXPECT_EQ(counter("verticals"), 0);
    reset_counters();
    fixture.sample(65, inside, true);
    lv_indev_reset(fixture.input, nullptr);
    fixture.sample(65, inside, false);
    EXPECT_EQ(counter("taps"), 0);
    fixture.sample(65, inside, true);
    fixture.sample(65, inside, false);
    EXPECT_EQ(counter("taps"), 1);
    reset_counters();
    const int outside = top(fixture.find("Health metrics")) + 8;
    lv_tick_inc(400);
    fixture.sample(65, outside, true);
    fixture.sample(65, outside + 30, true);
    fixture.sample(65, outside + 60, true);
    fixture.sample(65, outside + 60, false);
    EXPECT_EQ(counter("verticals"), 1);
    EXPECT_EQ(counter("taps"), 0);
    reset_counters();
    lv_tick_inc(400);
    fixture.sample(65, inside, true);
    save_catalog(catalog_text());
    fixture.settle();
    fixture.sample(65, inside, false);
    EXPECT_EQ(counter("taps"), 0);
    fixture.sample(65, inside, true);
    fixture.sample(65, inside, false);
    EXPECT_EQ(counter("taps"), 1);
}

TEST_F(TemplateWidget, NonOverflowAndOutsideGesturesRemainAvailable) {
    source_count = 2;
    Fixture fixture(210, 240);
    auto* body = fixture.body();
    ASSERT_NE(body, nullptr);
    EXPECT_FALSE(lv_obj_has_flag(body, LV_OBJ_FLAG_SCROLLABLE));
    for (int y : {top(body) + 20, top(fixture.find("Health metrics")) + 8}) {
        reset_counters();
        lv_tick_inc(400);
        fixture.sample(65, y, true);
        fixture.sample(65, y + 30, true);
        fixture.sample(65, y + 60, true);
        fixture.sample(65, y + 60, false);
        EXPECT_EQ(counter("verticals"), 1);
        EXPECT_EQ(counter("taps"), 0);
    }
    save_button_view(R"({"type":"label","text":"Outside"},
        {"type":"button","text":"Inside","height":44})");
    fixture.settle();
    reset_counters();
    lv_tick_inc(400);
    const int y = top(fixture.find("Outside")) + 8;
    fixture.sample(65, y, true);
    fixture.sample(65, y + 30, true);
    fixture.sample(65, y + 60, true);
    fixture.sample(65, y + 60, false);
    EXPECT_EQ(counter("verticals"), 1);
    EXPECT_EQ(counter("taps"), 0);
}

TEST_F(TemplateWidget, RepeatRevisionsAndHideReleaseSnapshots) {
    unsigned deleted = 0;
    Fixture fixture(210, 240);
    auto* first = fixture.find("Metric 01");
    ASSERT_NE(first, nullptr);
    lv_obj_add_event_cb(first, [](lv_event_t* event) {
        ++*static_cast<unsigned*>(lv_event_get_user_data(event));
    }, LV_EVENT_DELETE, &deleted);
    lv_obj_scroll_to_y(fixture.body(), 50, LV_ANIM_OFF);
    for (int i = 0; i < 25; ++i) {
        ++source_revision;
        fixture.settle();
        EXPECT_EQ(fixture.find("Metric 01"), first);
        EXPECT_EQ(deleted, 0u);
    }
    reverse_items = true;
    ++source_revision;
    fixture.settle();
    ASSERT_NE(fixture.body(), nullptr);
    EXPECT_EQ(deleted, 0u);
    EXPECT_EQ(fixture.find("Metric 01"), first);
    ASSERT_NE(fixture.find("Metric 20"), nullptr);
    EXPECT_LT(top(fixture.find("Metric 20")), top(fixture.find("Metric 01")));
    EXPECT_EQ(lv_obj_get_scroll_y(fixture.body()), 50);
    fixture.pad->hide();
    EXPECT_EQ(label(lv_screen_active(), "Metric 01"), nullptr);
    save_catalog(catalog_text());
    save_catalog(catalog_text());
    fixture.pad->show();
    fixture.settle();
    ASSERT_NE(fixture.body(), nullptr);
    EXPECT_EQ(lv_obj_get_scroll_y(fixture.body()), 50);
    source_count = 1;
    ++source_revision;
    fixture.settle();
    EXPECT_EQ(lv_obj_get_scroll_y(fixture.body()), 0);
}

TEST_F(TemplateWidget, NestedOverlayRepeatsResolveCurrentAndAncestorItems) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    source_count = 7;
    nested_items = true;
    ++source_revision;
    save_catalog(R"({"schema":2,"templates":[{"id":"nested","name":"Nested","view":{"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"column","children":[{"type":"label","height":18,"text":"[item:metric.title]"},{"type":"overlay","height":50,"children":[{"type":"repeat","source":"[item:metric.events]","as":"event","item":{"type":"label","x":"[item:event.x]","y":"[item:event.y]","width":"[item:event.width]","height":"[item:event.height]","overflow":"clip","text":"[item:metric.title]:[item:event.title]"}}]}]}}]}}]})");
    Consumer consumer(120, 600, "nested");
    consumer.poll();
    TemplateWidgetMetrics metrics;
    ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
    EXPECT_EQ(metrics.expanded_items, 21u);
    EXPECT_EQ(metrics.source_ready, 8u);
    EXPECT_EQ(metrics.repeat_depth, 2u);
    EXPECT_GE(metrics.peak_expanded_items, metrics.expanded_items);
    auto* first = consumer.find("Day 01:Event 0");
    auto* second = consumer.find("Day 01:Event 1");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(lv_obj_get_x(first), 4);
    EXPECT_EQ(lv_obj_get_y(first), 0);
    EXPECT_EQ(lv_obj_get_width(first), 44);
    EXPECT_EQ(lv_obj_get_height(first), 25);
    EXPECT_EQ(lv_obj_get_x(second), 36);
    EXPECT_EQ(lv_obj_get_y(second), 20);
    EXPECT_EQ(lv_obj_get_width(second), 60);
    EXPECT_EQ(lv_obj_get_height(second), 30);
    EXPECT_NE(consumer.find("Day 07:Event 1"), nullptr);
    EXPECT_EQ(consumer.find("Layout does not fit"), nullptr);

    event_x_offset = 8;
    ++source_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("Day 01:Event 0"), first);
    EXPECT_EQ(lv_obj_get_x(first), 12);

    nested_items = false;
    ++source_revision;
    consumer.poll();
    EXPECT_EQ(consumer.find("Day 01:Event 0"), nullptr);
    EXPECT_NE(consumer.find("No items"), nullptr);

    nested_items = true;
    ++source_revision;
    consumer.poll();
    EXPECT_NE(consumer.find("Day 01:Event 1"), nullptr);
}

TEST_F(TemplateWidget, ExpandedNodeLimitFailsTheWholeRender) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    source_count = 20;
    std::string item = R"({"type":"column","children":[)";
    for (unsigned i = 0; i < 15; ++i) {
        if (i) item += ',';
        item += R"({"type":"label","height":18,"text":"item"})";
    }
    item += "]}}";
    std::string children;
    for (unsigned repeat = 0; repeat < 3; ++repeat) {
        if (repeat) children += ',';
        children += R"({"type":"repeat","source":"[health:metrics]","as":"metric)";
        children += std::to_string(repeat);
        children += R"(","item":)" + item;
    }
    save_catalog(R"({"schema":2,"templates":[{"id":"budget","name":"Budget","view":{"type":"column","children":[)" +
                 children + "]}}]}");
    Consumer consumer(120, 100, "budget");
    consumer.poll();
    ASSERT_NE(consumer.find("Template resource limit"), nullptr);
    TemplateWidgetMetrics metrics;
    ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
    EXPECT_STREQ(metrics.last_error, "Template resource limit");
    EXPECT_STREQ(metrics.template_id, "budget");
    EXPECT_EQ(consumer.find("item"), nullptr);
}

TEST_F(TemplateWidget, MissingDeletedAndSourceDiagnostics) {
    Fixture fixture(210, 240);
    save_catalog(R"({"schema":2,"templates":[]})");
    fixture.settle();
    ASSERT_NE(fixture.find("Template not found"), nullptr);
    save_catalog(catalog_text());
    fixture.settle();
    ASSERT_NE(fixture.find("Metric 20"), nullptr);
    source_count = 0;
    ++source_revision;
    fixture.settle();
    EXPECT_NE(fixture.find("No metrics available"), nullptr);
    EXPECT_NE(fixture.find("Health metrics"), nullptr);
    source_error = true;
    ++source_revision;
    fixture.settle();
    EXPECT_NE(fixture.find("Source error"), nullptr);
    EXPECT_NE(fixture.find("Health metrics"), nullptr);
    TemplateWidgetMetrics metrics;
    ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
    EXPECT_GT(metrics.source_errors, 0u);
    EXPECT_GT(metrics.error_count, 0u);
    EXPECT_STREQ(metrics.last_error, "Source error");
    EXPECT_STREQ(metrics.error_template_id, metrics.template_id);
}

TEST_F(TemplateWidget, RegisteredDiscoveryFindsAliasesItemStylesAndRemovesDeletedDemand) {
    Fixture fixture(210, 240);
    save_catalog(R"({"schema":2,"templates":[{"id":"health_overview","name":"Discovery","view":{"type":"column","children":[{"type":"label","text":"[pad:topic]"},{"type":"overlay","height":20,"children":[{"type":"box","x":"[mqtt:overlay/x]","width":"[ha:sensor.width]","height":10}]},{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"label","text":"[item:metric.title]","style":{"background":"[expr:[ha:sensor.color]>0?\"#112233\":\"#445566\"]","text_color":"[mqtt:item/color]"}}}]}},{"id":"unused","name":"Unused","view":{"type":"column","children":[{"type":"label","text":"[mqtt:unused/topic] [ha:sensor.unused]"}]}}]})");
    PadBinding alias{};
    strlcpy(alias.name, "topic", sizeof(alias.name));
    strlcpy(alias.value, "[expr:[mqtt:header/topic]+[ha:sensor.header]]", sizeof(alias.value));
    configs[0].bindings[0] = alias;
    configs[0].binding_count = 1;
    ASSERT_TRUE(template_reconcile_mqtt());
    EXPECT_TRUE(template_mqtt_saved("header/topic"));
    EXPECT_TRUE(template_mqtt_saved("item/color"));
    EXPECT_TRUE(template_mqtt_saved("overlay/x"));
    EXPECT_FALSE(template_mqtt_saved("unused/topic"));
    const auto entities = template_discover_ha();
    EXPECT_NE(std::find(entities.begin(), entities.end(), "sensor.header"), entities.end());
    EXPECT_NE(std::find(entities.begin(), entities.end(), "sensor.color"), entities.end());
    EXPECT_NE(std::find(entities.begin(), entities.end(), "sensor.width"), entities.end());
    EXPECT_EQ(std::find(entities.begin(), entities.end(), "sensor.unused"), entities.end());
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[]})");
    ASSERT_TRUE(template_reconcile_mqtt());
    EXPECT_FALSE(template_mqtt_saved("header/topic"));
    EXPECT_FALSE(template_mqtt_saved("item/color"));
    EXPECT_FALSE(template_mqtt_saved("overlay/x"));
    EXPECT_TRUE(template_discover_ha().empty());
    configs[0].binding_count = 0;
}

TEST_F(TemplateWidget, EqualShareRoundingFixedWidthsMinimaAndCrossAlignment) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"sizing","name":"Sizing","view":{"type":"column","style":{"font_size":14},"children":[{"type":"row","style":{"gap":1},"children":[{"type":"column","width":20,"children":[{"type":"label","text":"A"}]},{"type":"column","min_width":10,"children":[{"type":"label","text":"B"}]},{"type":"column","min_width":10,"children":[{"type":"label","text":"C"}]}]},{"type":"column","height":"fill","style":{"gap":1},"children":[{"type":"label","height":"fill","min_height":10,"text":"D"},{"type":"label","height":"fill","min_height":10,"text":"E"}]}]}}]})");
    Consumer consumer(101, 82, "sizing");
    consumer.poll();
    ASSERT_NE(consumer.find("C"), nullptr);
    EXPECT_EQ(lv_obj_get_width(consumer.find("A")), 20);
    EXPECT_EQ(lv_obj_get_width(consumer.find("B")), 40);
    EXPECT_EQ(lv_obj_get_width(consumer.find("C")), 39);
    EXPECT_EQ(lv_obj_get_x(lv_obj_get_parent(consumer.find("B"))), 21);
    EXPECT_EQ(lv_obj_get_x(lv_obj_get_parent(consumer.find("C"))), 62);
    EXPECT_EQ(lv_obj_get_height(consumer.find("D")), 33);
    EXPECT_EQ(lv_obj_get_height(consumer.find("E")), 32);
    Consumer narrow(41, 82, "sizing");
    narrow.poll();
    ASSERT_NE(narrow.find("Layout does not fit"), nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(narrow.find("Layout does not fit")));
    save_catalog(R"({"schema":2,"templates":[{"id":"aligned","name":"Aligned","view":{"type":"row","style":{"font_size":14,"align":"end"},"children":[{"type":"label","text":"Left"},{"type":"label","text":"Right"}]}}]})");
    Consumer aligned(101, 82, "aligned");
    aligned.poll();
    ASSERT_NE(aligned.find("Left"), nullptr);
    EXPECT_EQ(lv_obj_get_y(aligned.find("Left")), 66);
    EXPECT_EQ(lv_obj_get_width(aligned.find("Left")), 51);
    EXPECT_EQ(lv_obj_get_width(aligned.find("Right")), 50);
}

TEST_F(TemplateWidget, WeightedFillAndLabelPadding) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"weighted","name":"Weighted","view":{"type":"column","style":{"font_size":14},"children":[{"type":"row","style":{"gap":1},"children":[{"type":"label","width":20,"text":"A"},{"type":"label","min_width":10,"weight":1,"text":"B"},{"type":"label","min_width":10,"weight":2,"text":"C"}]},{"type":"column","height":"fill","style":{"gap":1},"children":[{"type":"label","height":"fill","min_height":10,"weight":1,"text":"D"},{"type":"label","height":"fill","min_height":10,"weight":2,"text":"E"}]}]}}]})");
    Consumer weighted(101, 82, "weighted");
    weighted.poll();
    ASSERT_NE(weighted.find("E"), nullptr);
    EXPECT_EQ(lv_obj_get_width(weighted.find("B")), 30);
    EXPECT_EQ(lv_obj_get_width(weighted.find("C")), 49);
    EXPECT_EQ(lv_obj_get_height(weighted.find("D")), 25);
    EXPECT_EQ(lv_obj_get_height(weighted.find("E")), 40);

    save_catalog(R"({"schema":2,"templates":[{"id":"padding","name":"Padding","view":{"type":"column","style":{"font_size":14},"children":[{"type":"label","text":"Padded","style":{"padding":4,"border_width":1}}]}}]})");
    Consumer padded(101, 82, "padding");
    padded.poll();
    ASSERT_NE(padded.find("Padded"), nullptr);
    EXPECT_EQ(lv_obj_get_height(padded.find("Padded")), 26);
    EXPECT_EQ(lv_obj_get_style_pad_left(padded.find("Padded"), LV_PART_MAIN), 4);
}

TEST_F(TemplateWidget, CappedWidthsRedistributeAndJustifyRowsAndColumns) {
    Fixture fixture(320, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[
      {"id":"weighted","name":"Weighted","view":{"type":"row","style":{"font_size":14},"children":[
        {"type":"label","text":"A","min_width":20,"max_width":100},
        {"type":"label","text":"B","min_width":20,"max_width":60},
        {"type":"label","text":"C","min_width":20}
      ]}},
      {"id":"aligned","name":"Aligned","view":{"type":"column","style":{"gap":3,"justify":"space-between","font_size":14},"children":[
        {"type":"label","text":"Top","height":20,"max_width":80},
        {"type":"label","text":"Bottom","height":20,"max_width":80}
      ]}},
      {"id":"centered","name":"Centered","view":{"type":"row","style":{"gap":5,"justify":"center","font_size":14},"children":[
        {"type":"label","text":"L","width":20},{"type":"label","text":"R","width":30}
      ]}},
      {"id":"spread","name":"Spread","view":{"type":"row","style":{"gap":5,"justify":"space-between","font_size":14},"children":[
        {"type":"label","text":"First","width":30},{"type":"label","text":"Last","width":30}
      ]}}
    ]})");
    Consumer weighted(300, 100, "weighted");
    weighted.poll();
    ASSERT_NE(weighted.find("A"), nullptr);
    ASSERT_NE(weighted.find("B"), nullptr);
    ASSERT_NE(weighted.find("C"), nullptr);
    EXPECT_EQ(lv_obj_get_width(weighted.find("A")), 100);
    EXPECT_EQ(lv_obj_get_width(weighted.find("B")), 60);
    EXPECT_EQ(lv_obj_get_width(weighted.find("C")), 140);
    Consumer aligned(200, 80, "aligned");
    aligned.poll();
    ASSERT_NE(aligned.find("Top"), nullptr);
    ASSERT_NE(aligned.find("Bottom"), nullptr);
    EXPECT_EQ(lv_obj_get_width(aligned.find("Top")), 80);
    EXPECT_EQ(lv_obj_get_y(aligned.find("Top")), 0);
    EXPECT_EQ(lv_obj_get_y(aligned.find("Bottom")), 60);
    Consumer centered(200, 80, "centered");
    centered.poll();
    ASSERT_NE(centered.find("L"), nullptr);
    ASSERT_NE(centered.find("R"), nullptr);
    EXPECT_EQ(lv_obj_get_x(centered.find("L")), 72);
    EXPECT_EQ(lv_obj_get_x(centered.find("R")), 97);
    Consumer spread(200, 80, "spread");
    spread.poll();
    ASSERT_NE(spread.find("First"), nullptr);
    ASSERT_NE(spread.find("Last"), nullptr);
    EXPECT_EQ(lv_obj_get_x(spread.find("First")), 0);
    EXPECT_EQ(lv_obj_get_x(spread.find("Last")), 170);
}

TEST_F(TemplateWidget, WrappedRepeatedCardsRespectMaximumAndCenterLastRow) {
    Fixture fixture(320, 240);
    fixture.pad->hide();
    source_count = 3;
    save_catalog(R"({"schema":2,"templates":[{"id":"gallery","name":"Gallery",
      "view":{"type":"row","wrap":true,"style":{"gap":8,"justify":"center","font_size":14},
        "children":[{"type":"repeat","source":"[pad:pads]","as":"pad","item":{
          "type":"button","width":"fill","min_width":120,"max_width":150,"height":48,"text":"[item:pad.title]"}}]}}]})");
    Consumer gallery(250, 160, "gallery");
    gallery.poll();
    auto* a = gallery.find("Pad 00");
    auto* b = gallery.find("Pad 01");
    auto* c = gallery.find("Pad 02");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(c, nullptr);
    auto* first = lv_obj_get_parent(a);
    auto* second = lv_obj_get_parent(b);
    auto* third = lv_obj_get_parent(c);
    EXPECT_EQ(lv_obj_get_width(first), 121);
    EXPECT_EQ(lv_obj_get_width(second), 121);
    EXPECT_EQ(lv_obj_get_width(third), 150);
    EXPECT_EQ(lv_obj_get_x(third), 50);
    EXPECT_GT(lv_obj_get_y(third), lv_obj_get_y(first));
}

TEST_F(TemplateWidget, OverlayClipsLayersScrollsAndRecoversGeometry) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"overlay","name":"Overlay","view":{"type":"column","style":{"font_size":14,"background":"#112233"},"children":[{"type":"column","height":"fill","scroll":"vertical","children":[{"type":"overlay","height":60,"style":{"padding":2,"background":"#112233"},"children":[{"type":"box","width":"100%","height":20,"style":{"background":"#FF0000"}},{"type":"box","x":"[var:x]","width":"[var:width]%","height":20,"style":{"background":"[var:overlay_color]"}},{"type":"label","y":30,"height":18,"text":"Marker"}]},{"type":"box","height":100}]}]}}]})");
    runtime_variable_set("x", "-10");
    runtime_variable_set("width", "50");
    runtime_variable_set("overlay_color", "#0000FF");
    Consumer consumer(100, 80, "overlay");
    consumer.poll();
    auto* marker = consumer.find("Marker");
    ASSERT_NE(marker, nullptr);
    auto* clip = lv_obj_get_parent(marker);
    auto* overlay = lv_obj_get_parent(clip);
    auto* viewport = lv_obj_get_parent(overlay);
    auto* blue = lv_obj_get_child(clip, 1);
    EXPECT_EQ(lv_obj_get_width(clip), 88);
    EXPECT_EQ(lv_obj_get_width(blue), 44);
    EXPECT_EQ(lv_obj_get_x(blue), -10);

    std::vector<uint8_t> pixels(210 * 240 * 3);
    std::vector<uint8_t> draw_buffer(210 * 240 * 3);
    struct Capture { std::vector<uint8_t>* pixels; int width; unsigned flushes = 0; } capture{&pixels, 210};
    lv_display_set_color_format(fixture.display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(fixture.display, draw_buffer.data(), nullptr, draw_buffer.size(),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_user_data(fixture.display, &capture);
    lv_display_set_flush_cb(fixture.display, [](lv_display_t* display, const lv_area_t* area, uint8_t* data) {
        auto* capture = static_cast<Capture*>(lv_display_get_user_data(display));
        ++capture->flushes;
        const int stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB888);
        for (int y = area->y1; y <= area->y2; ++y)
            memcpy(capture->pixels->data() + (y * capture->width + area->x1) * 3,
                   data + (y - area->y1) * stride, lv_area_get_width(area) * 3);
        lv_display_flush_ready(display);
    });
    ASSERT_TRUE(lv_obj_is_visible(overlay));
    ASSERT_EQ(lv_obj_get_display(overlay), fixture.display);
    ASSERT_NE(lv_display_get_refr_timer(fixture.display), nullptr);
    ASSERT_NE(lv_display_get_buf_active(fixture.display), nullptr);
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(fixture.display);
    ASSERT_GT(capture.flushes, 0u);
    lv_area_t area;
    lv_obj_get_coords(overlay, &area);
    const auto rgb = [&](int x, int y) {
        const size_t index = (y * 210 + x) * 3;
        return (unsigned(pixels[index + 2]) << 16) | (unsigned(pixels[index + 1]) << 8) | pixels[index];
    };
    EXPECT_EQ(rgb(area.x1 + 1, area.y1 + 5), 0x112233u);
    EXPECT_EQ(rgb(area.x1 + 3, area.y1 + 5), 0x0000ffu);
    EXPECT_EQ(rgb(area.x1 + 50, area.y1 + 5), 0xff0000u);

    runtime_variable_set("overlay_color", "invalid");
    for (const char* invalid : {"---", "nan", "4097", "-1"}) {
        runtime_variable_set("width", invalid);
        consumer.poll();
        EXPECT_TRUE(lv_obj_is_hidden(blue)) << invalid;
        EXPECT_FALSE(lv_obj_is_hidden(marker));
        EXPECT_EQ(consumer.find("Binding error"), nullptr);
    }
    runtime_variable_set("width", "0");
    consumer.poll();
    EXPECT_TRUE(lv_obj_is_hidden(blue));
    runtime_variable_set("width", "75");
    runtime_variable_set("overlay_color", "#0000FF");
    runtime_variable_set("x", "15");
    consumer.poll();
    EXPECT_FALSE(lv_obj_is_hidden(blue));
    EXPECT_EQ(lv_obj_get_width(blue), 66);
    EXPECT_EQ(lv_obj_get_x(blue), 15);
    const int before = top(overlay);
    lv_obj_scroll_to_y(viewport, 30, LV_ANIM_OFF);
    EXPECT_EQ(top(overlay), before - 30);
    consumer.poll();
    EXPECT_EQ(lv_obj_get_scroll_y(viewport), 30);
    EXPECT_EQ(top(overlay), before - 30);
    lv_display_set_flush_cb(fixture.display, [](lv_display_t* display, const lv_area_t*, uint8_t*) {
        lv_display_flush_ready(display);
    });
    lv_display_set_user_data(fixture.display, nullptr);
}

TEST_F(TemplateWidget, CalendarOverlayExpressionsAndFallback) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"calendar","name":"Calendar","view":{"type":"column","children":[{"type":"overlay","height":100,"children":[{"type":"row","width":"100%","height":100,"children":[{"type":"label","text":"Grid"}]},{"type":"box","x":"[expr:([var:day]-1)*100/7;%.2f]%","y":"[expr:(([var:hour]*60+[var:minute])-540)*48/60;%.0f]","width":"[var:missing_overlay_width|25]%","height":8}]}]}}]})");
    runtime_variable_set("day", "4");
    runtime_variable_set("hour", "10");
    runtime_variable_set("minute", "30");
    Consumer consumer(100, 120, "calendar");
    consumer.poll();
    auto* grid = consumer.find("Grid");
    ASSERT_NE(grid, nullptr);
    auto* clip = lv_obj_get_parent(lv_obj_get_parent(grid));
    auto* dot = lv_obj_get_child(clip, 1);
    EXPECT_EQ(lv_obj_get_x(dot), 43);
    EXPECT_EQ(lv_obj_get_y(dot), 72);
    EXPECT_EQ(lv_obj_get_width(dot), 25);
    runtime_variable_set("day", "7");
    runtime_variable_set("minute", "45");
    consumer.poll();
    EXPECT_EQ(lv_obj_get_x(dot), 86);
    EXPECT_EQ(lv_obj_get_y(dot), 84);
}

TEST_F(TemplateWidget, TwoVisibleConsumersAdvanceAndReleaseIndependently) {
    Fixture fixture(210, 240);
    Consumer second(210, 240);
    second.poll();
    ASSERT_NE(fixture.find("Metric 20"), nullptr);
    ASSERT_NE(second.find("Metric 20"), nullptr);
    for (int i = 0; i < 12; ++i) {
        ++source_revision;
        fixture.settle();
        second.poll();
    }
    fixture.pad->hide();
    save_catalog(catalog_text());
    second.poll();
    save_catalog(catalog_text());
    second.poll();
    ASSERT_NE(second.find("Metric 20"), nullptr);
    second.type->onHide(&second.tile.widget_state);
    EXPECT_EQ(second.find("Metric 01"), nullptr);
    save_catalog(catalog_text());
    save_catalog(catalog_text());
    second.type->onShow(&second.tile.widget_state);
    second.poll();
    ASSERT_NE(second.find("Metric 20"), nullptr);
}

TEST_F(TemplateWidget, ConsumerAliasValidationAndItemScopedStyles) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    const char* text = R"({"schema":2,"templates":[{"id":"aliased","name":"Aliases","view":{"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"label","text":"[pad:title]","style":{"text_color":"[pad:color]"}}}]}}]})";
    save_catalog(text);
    PadBinding aliases[2]{};
    strlcpy(aliases[0].name, "title", sizeof(aliases[0].name));
    strlcpy(aliases[0].value, "[item:metric.title]", sizeof(aliases[0].value));
    strlcpy(aliases[1].name, "color", sizeof(aliases[1].name));
    strlcpy(aliases[1].value, "[expr:[item:metric.id]==\"metric_01\"?\"#112233\":\"#445566\"]", sizeof(aliases[1].value));
    Consumer good(210, 700, "aliased", aliases, 2);
    Consumer bad(210, 700, "aliased");
    good.poll();
    bad.poll();
    ASSERT_NE(good.find("Metric 01"), nullptr);
    ASSERT_NE(bad.find("Binding error"), nullptr);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(good.find("Metric 01"), LV_PART_MAIN)) & 0xffffff, 0x112233u);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_text_color(good.find("Metric 02"), LV_PART_MAIN)) & 0xffffff, 0x445566u);
    // A changed alias is checked on re-entry even with the same catalog.
    bad.type->onHide(&bad.tile.widget_state);
    bad.tile.pad_bindings = aliases;
    bad.tile.pad_binding_count = 2;
    bad.type->onShow(&bad.tile.widget_state);
    bad.poll();
    ASSERT_NE(bad.find("Metric 01"), nullptr);
    save_catalog(text);
    good.poll();
    bad.poll();
    ASSERT_NE(good.find("Metric 20"), nullptr);
}

TEST_F(TemplateWidget, ReplacementScrollIdentityAndTemplateRenameReset) {
    Fixture fixture(210, 240);
    auto* body = fixture.body();
    ASSERT_NE(body, nullptr);
    lv_obj_scroll_to_y(body, 50, LV_ANIM_OFF);
    save_catalog(catalog_text());
    fixture.settle();
    EXPECT_EQ(lv_obj_get_scroll_y(fixture.body()), 50);
    JsonDocument document;
    ASSERT_FALSE(deserializeJson(document, catalog_text(), DeserializationOption::NestingLimit(24)));
    auto view = document["templates"][1]["view"];
    // Move the viewport by inserting an authored sibling, retaining its source.
    auto children = view["children"].as<JsonArray>();
    auto extra = children.add<JsonObject>();
    extra["type"] = "box";
    extra["height"] = 1;
    JsonDocument copy;
    copy.set(children[1]);
    children[1].set(extra);
    children[2].set(copy.as<JsonObjectConst>());
    std::string replacement;
    serializeJson(document, replacement);
    save_catalog(replacement);
    fixture.settle();
    ASSERT_NE(fixture.body(), nullptr);
    EXPECT_EQ(lv_obj_get_scroll_y(fixture.body()), 0);
    lv_obj_scroll_to_y(fixture.body(), 50, LV_ANIM_OFF);
    document["templates"][1]["view"]["children"][2]["children"][0]["source"] = "[pad:pads]";
    document["templates"][1]["view"]["children"][2]["children"][0]["item"]["children"][1]["text"] = "124 KiB";
    replacement.clear();
    serializeJson(document, replacement);
    save_catalog(replacement);
    fixture.settle();
    auto* pad_title = fixture.find("Pad 00");
    ASSERT_NE(pad_title, nullptr);
    auto* pads_body = lv_obj_get_parent(lv_obj_get_parent(pad_title));
    ASSERT_NE(pads_body, nullptr);
    EXPECT_EQ(lv_obj_get_scroll_y(pads_body), 0);
    document["templates"][1]["id"] = "renamed";
    replacement.clear();
    serializeJson(document, replacement);
    save_catalog(replacement);
    fixture.settle();
    EXPECT_NE(fixture.find("Template not found"), nullptr);
}

TEST_F(TemplateWidget, AllocationFailureCleansPartialTreesAndHiddenGenerations) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    // Warm the reusable source service slot before measuring live ownership.
    { Consumer warm(210, 240); warm.poll(); }
    list_source_loop();
    const size_t baseline = allocations.size();
    for (size_t failure : {size_t(0), size_t(1), size_t(3), size_t(8)}) {
        fail_after = failure;
        {
            Consumer consumer(210, 240);
            consumer.poll();
            fail_after = SIZE_MAX;
            auto* error = consumer.find("Template allocation error");
            ASSERT_NE(error, nullptr) << failure;
            EXPECT_FALSE(lv_obj_is_hidden(error)) << failure;
        }
        list_source_loop();
        EXPECT_EQ(allocations.size(), baseline) << failure;
    }
    {
        Consumer consumer(210, 240);
        for (int i = 0; i < 8; ++i) list_source_loop();
        fail_after = 3;
        lv_tick_inc(100);
        consumer.type->tick(consumer.tile.obj, &consumer.tile.widget_cfg, &consumer.tile.widget_state);
        fail_after = SIZE_MAX;
        auto* error = consumer.find("Template allocation error");
        ASSERT_NE(error, nullptr);
        EXPECT_FALSE(lv_obj_is_hidden(error));
    }
    list_source_loop();
    EXPECT_EQ(allocations.size(), baseline);
    save_catalog(catalog_text());
    save_catalog(catalog_text());
}

TEST_F(TemplateWidget, RuntimeOverflowIsNotUnavailableAndCatalogStatesTransitionAtGenerationZero) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"text","name":"Text","view":{"type":"column","children":[{"type":"label","text":"[var:wide][var:wide]"}]}}]})");
    const std::string wide(100, 'x');
    runtime_variable_set("wide", wide.c_str());
    {
        Consumer consumer(210, 240, "text");
        consumer.poll();
        auto* error = consumer.find("Binding error");
        ASSERT_NE(error, nullptr);
        EXPECT_FALSE(lv_obj_is_hidden(error));
        runtime_variable_set("wide", "Restored");
        consumer.poll();
        ASSERT_NE(consumer.find("RestoredRestored"), nullptr);
        EXPECT_TRUE(lv_obj_is_hidden(error));
    }
    template_catalog_service_reset_for_test();
    Consumer consumer(210, 240, "text");
    consumer.poll();
    ASSERT_NE(consumer.find("Loading"), nullptr);
    LittleFS.files["/config/templates.json"] = {'b','a','d'};
    LittleFS.files.erase("/config/templates.json.bak");
    template_catalog_service_init();
    consumer.poll();
    auto* unavailable = consumer.find("Catalog unavailable");
    ASSERT_NE(unavailable, nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(unavailable));
}

TEST_F(TemplateWidget, InvalidResolvedColorsFailAndRecoverWithoutReplacingObjects) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"color","name":"Color","view":{"type":"column","children":[{"type":"label","text":"Value","style":{"background":"[var:color]"}}]}}]})");
    runtime_variable_set("color", "#112233");
    Consumer consumer(210, 240, "color");
    consumer.poll();
    auto* value = consumer.find("Value");
    ASSERT_NE(value, nullptr);
    runtime_variable_set("color", "not-a-color");
    consumer.poll();
    auto* error = consumer.find("Binding error");
    ASSERT_NE(error, nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(error));
    TemplateWidgetMetrics metrics;
    ASSERT_TRUE(template_widget_metrics_snapshot(&metrics));
    EXPECT_STREQ(metrics.error_template_id, "color");
    EXPECT_NE(metrics.node_path[0], '\0');
    EXPECT_NE(metrics.property_path[0], '\0');
    EXPECT_STREQ(metrics.binding, "[var:color]");
    runtime_variable_set("color", "transparent");
    consumer.poll();
    EXPECT_EQ(consumer.find("Value"), value);
    EXPECT_TRUE(lv_obj_is_hidden(error));
    EXPECT_EQ(lv_obj_get_style_bg_opa(value, LV_PART_MAIN), LV_OPA_TRANSP);
}
#else
TEST_F(TemplateWidget, NoTouchFittingContentWorksAndOverflowIsExplicit) {
    Fixture fixture(210, 240);
    auto* error = fixture.find("Layout does not fit");
    ASSERT_NE(error, nullptr);
    EXPECT_FALSE(lv_obj_is_hidden(error));
    source_count = 2;
    ++source_revision;
    fixture.settle();
    ASSERT_NE(fixture.find("Metric 02"), nullptr);
    EXPECT_TRUE(lv_obj_is_hidden(error));
    EXPECT_EQ(fixture.find("Metric 20"), nullptr);
}

TEST_F(TemplateWidget, NoTouchOverlayFitsAndRecovers) {
    Fixture fixture(210, 240);
    fixture.pad->hide();
    save_catalog(R"({"schema":2,"templates":[{"id":"overlay","name":"Overlay","view":{"type":"column","children":[{"type":"overlay","height":40,"children":[{"type":"label","width":"[var:width]%","height":20,"text":"Dot"}]}]}}]})");
    runtime_variable_set("width", "50");
    Consumer consumer(100, 80, "overlay");
    consumer.poll();
    auto* label = consumer.find("Dot");
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(lv_obj_get_width(label), 50);
    runtime_variable_set("width", "invalid");
    consumer.poll();
    EXPECT_TRUE(lv_obj_is_hidden(label));
    runtime_variable_set("width", "75");
    consumer.poll();
    EXPECT_FALSE(lv_obj_is_hidden(label));
    EXPECT_EQ(lv_obj_get_width(label), 75);
}
#endif
