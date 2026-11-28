#include <gtest/gtest.h>
#include "widgets/state_icon_widget.cpp"
#include <cstdlib>
#include <string>

static bool fail_psram = false;
static unsigned lookups = 0;
static const char* live_value = nullptr;
static lv_image_dsc_t images[2]{};
static uint8_t image_pixels[40 * 40 * 4]{};

void widget_register(const WidgetType*) {}
void* heap_caps_malloc(size_t size, uint32_t caps) {
    EXPECT_EQ(caps, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return fail_psram ? nullptr : malloc(size);
}
void heap_caps_free(void* memory) { free(memory); }
bool psramFound() { return true; }
uint32_t pad_widget_icon_render_key(JsonObjectConst, JsonObjectConst, uint8_t, unsigned, unsigned) {
    return 1;
}
void icon_store_build_option_key(uint8_t, const char*, uint8_t, uint8_t, uint8_t slot,
                                 char* output, size_t size) {
    snprintf(output, size, "%u", slot);
}
bool icon_store_lookup(const char* key, IconRef* ref) {
    ++lookups;
    const int index = atoi(key) - 1;
    if (index > 1) return false;
    ref->dsc = &images[index];
    ref->kind = index ? ICON_KIND_COLOR : ICON_KIND_MONO;
    return true;
}

class StateIconWidget : public testing::Test {
protected:
    lv_display_t* display;
    lv_obj_t* parent;
    WidgetConfig config{};
    WidgetState runtime{};
    JsonDocument doc;
    bool created = false;
    auto& state() { return *reinterpret_cast<state_icon_widget_impl::State*>(runtime.data); }
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            ASSERT_TRUE(binding_template_register("state", [](const char*, char* out, size_t size) {
                if (!live_value) return BINDING_RESOLVER_UNAVAILABLE;
                strlcpy(out, live_value, size);
                return BINDING_RESOLVER_RESOLVED;
            }, nullptr, {1, 1, 1, -1, BINDING_VALIDATION_STANDARD, true}));
            initialized = true;
        }
        display = lv_display_create(320, 240);
        parent = lv_obj_create(lv_screen_active());
        lv_obj_set_size(parent, 200, 180);
        lv_obj_set_style_pad_all(parent, 0, 0);
        lv_obj_set_style_border_width(parent, 0, 0);
        lv_obj_set_style_text_color(parent, lv_color_hex(0x123456), 0);
        live_value = nullptr;
        lookups = 0;
        for (auto& image : images) {
            image.header.magic = LV_IMAGE_HEADER_MAGIC;
            image.header.cf = LV_COLOR_FORMAT_ARGB8888;
            image.header.w = image.header.h = 40;
            image.header.stride = 40 * 4;
            image.data = image_pixels;
            image.data_size = sizeof(image_pixels);
        }
        JsonArray mappings = doc["widget_state_icon_mappings"].to<JsonArray>();
        for (const char* value : {"on", "off", "missing"}) {
            JsonObject row = mappings.add<JsonObject>();
            row["values"] = value;
            row["icon"]["source_id"] = "s_0123456789abcdef01234567";
            row["icon"]["kind"] = !strcmp(value, "off") ? "color" : "mono";
            if (strcmp(value, "off")) row["icon"]["catalog_id"] = "material-symbols:fan";
        }
        ASSERT_TRUE(state_icon_parse(doc.as<JsonObject>(), config.data));
        strlcpy(config.data_binding[0], "[state:value]", sizeof(config.data_binding[0]));
    }
    void create() {
        state_icon_widget_impl::create(parent, &config, nullptr, nullptr, nullptr, &runtime);
        state_icon_widget_impl::attach(&runtime, 0, false, 0, 0);
        created = true;
        lv_obj_update_layout(parent);
    }
    void tick(const char* value) {
        live_value = value;
        state_icon_widget_impl::tick(parent, &config, &runtime);
    }
    void TearDown() override {
        fail_psram = false;
        if (created) state_icon_widget_impl::destroy(&runtime);
        lv_display_delete(display);
        state_icon_release(config.data);
    }
};

TEST_F(StateIconWidget, SwitchesOnlyOneCachedImageAndLeavesUnavailableRegionEmpty) {
    create();
    ASSERT_NE(state().image, nullptr);
    EXPECT_FALSE(widget_owns_input(&state_icon_widget_type));
    EXPECT_EQ(lv_obj_get_child_count(parent), 1U);
    const unsigned initial_lookups = lookups;
    tick("ON");
    EXPECT_EQ(lv_image_get_src(state().image), &images[0]);
    EXPECT_EQ(lv_obj_get_style_image_recolor_opa(state().image, LV_PART_MAIN), LV_OPA_COVER);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_image_recolor(state().image, LV_PART_MAIN)) & 0xffffffu, 0x123456u);
    tick("off");
    EXPECT_EQ(lv_image_get_src(state().image), &images[1]);
    EXPECT_EQ(lv_obj_get_style_image_recolor_opa(state().image, LV_PART_MAIN), LV_OPA_TRANSP);
    for (const char* value : std::initializer_list<const char*>{nullptr, "other", "missing"}) {
        tick(value);
        EXPECT_TRUE(lv_obj_has_flag(state().image, LV_OBJ_FLAG_HIDDEN));
        EXPECT_EQ(lv_obj_get_width(parent), 200);
    }
    tick("on");
    EXPECT_FALSE(lv_obj_has_flag(state().image, LV_OBJ_FLAG_HIDDEN));
    EXPECT_EQ(lookups, initial_lookups);
    unsigned invalidations = 0;
    lv_display_add_event_cb(display, [](lv_event_t* event) {
        ++*static_cast<unsigned*>(lv_event_get_user_data(event));
    }, LV_EVENT_INVALIDATE_AREA, &invalidations);
    tick(" ON ");
    EXPECT_EQ(invalidations, 0U);
}

TEST_F(StateIconWidget, ResizesAndUpdatesInheritedColorWithoutReplacingCachedSource) {
    create();
    tick("on");
    const auto initial_scale = lv_image_get_scale_x(state().image);
    lv_obj_set_size(parent, 100, 90);
    lv_obj_update_layout(parent);
    lv_obj_set_style_text_color(parent, lv_color_hex(0xabcdef), 0);
    tick("on");
    EXPECT_LT(lv_image_get_scale_x(state().image), initial_scale);
    EXPECT_EQ(lv_image_get_src(state().image), &images[0]);
    EXPECT_EQ(lv_color_to_u32(lv_obj_get_style_image_recolor(state().image, LV_PART_MAIN)) & 0xffffffu, 0xabcdefu);
}

TEST_F(StateIconWidget, RuntimePsramFailureKeepsSpaceWithoutLookupOrFallback) {
    fail_psram = true;
    create();
    EXPECT_EQ(state().image, nullptr);
    EXPECT_EQ(lookups, 0U);
    tick("on");
    EXPECT_EQ(lv_obj_get_width(parent), 200);
}
