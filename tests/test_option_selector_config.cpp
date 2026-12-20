#include "widgets/option_selector_config.h"
#include "widgets/state_icon_config.h"
#include "list_source.h"
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <cstdlib>
#include <string>

namespace {
bool fail_allocation = false;
unsigned allocations = 0;
unsigned frees = 0;
const ListSourceField test_fields[] = {
    {"id", "ID", ListSourceFieldType::String, false},
};
const ListSourceDescriptor test_source{"[test:items]", "Items", test_fields, 1};
}

const ListSourceDescriptor* list_source_find(const char* token) {
    return token && !strcmp(token, test_source.token) ? &test_source : nullptr;
}

void* heap_caps_malloc(size_t size, uint32_t caps) {
    EXPECT_EQ(caps, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (fail_allocation) return nullptr;
    ++allocations;
    return malloc(size);
}

void heap_caps_free(void* value) {
    ++frees;
    free(value);
}

size_t strlcpy(char* dst, const char* src, size_t size) {
    const size_t length = strlen(src);
    if (size) {
        const size_t copy = length < size - 1 ? length : size - 1;
        memcpy(dst, src, copy);
        dst[copy] = '\0';
    }
    return length;
}

TEST(OptionSelectorConfig, PsramFailureDoesNotFallBack) {
    StaticJsonDocument<512> doc;
    doc["widget_option_label"] = "Auto";
    doc["widget_option_value"] = "auto";
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    const unsigned before = allocations;
    fail_allocation = true;
    EXPECT_FALSE(option_selector_parse_config(doc.as<JsonObject>(), data));
    fail_allocation = false;
    EXPECT_EQ(allocations, before);
    EXPECT_EQ(option_selector_config(data), nullptr);
}

TEST(OptionSelectorConfig, CollectionCannotMixStaticOptions) {
    JsonDocument doc;
    doc["widget_data_binding"] = "[test:items]";
    doc["widget_data_binding_2"] = "[var:selected]";
    doc["widget_option_mode"] = "bound";
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    ASSERT_EQ(option_selector_config(data)->collection, &test_source);
    option_selector_release_config(data);
    doc["widget_option_label"] = "Manual";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
}

TEST(OptionSelectorConfig, SelectedColorsUseProfileDefaultsAndHonorOverrides) {
    StaticJsonDocument<512> doc;
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    const auto* config = option_selector_config(data);
    ASSERT_NE(config, nullptr);
    EXPECT_STREQ(config->selected_foreground, "#FFFFFF");
#if APPEARANCE_PROFILE == APPEARANCE_PROFILE_MONOCHROME
    EXPECT_STREQ(config->selected_background, "#000000");
#else
    EXPECT_STREQ(config->selected_background, "#4CAF50");
#endif
    option_selector_release_config(data);
    doc["widget_option_selected_fg_color"] = "#123456";
    doc["widget_option_selected_bg_color"] = "#ABCDEF";
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    config = option_selector_config(data);
    ASSERT_NE(config, nullptr);
    EXPECT_STREQ(config->selected_foreground, "#123456");
    EXPECT_STREQ(config->selected_background, "#ABCDEF");
    option_selector_release_config(data);
}

TEST(OptionSelectorConfig, CopiesRetainConfigurationUntilLastRelease) {
    StaticJsonDocument<1024> doc;
    doc["widget_option_mode"] = "local";
    doc["widget_option_label"] = "[ha:sensor.fan_name]";
    doc["widget_option_value"] = "auto";
    doc["widget_option_label_5"] = "High";
    doc["widget_option_value_5"] = "high";
    doc["widget_option_fg_color_5"] = "[ha:sensor.fan_color]";
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    uint8_t copy[WIDGET_CONFIG_MAX_BYTES];
    memcpy(copy, data, sizeof(copy));
    option_selector_retain_config(copy);
    const unsigned before = frees;
    option_selector_release_config(data);
    EXPECT_EQ(frees, before);
    const OptionSelectorConfig* config = option_selector_config(copy);
    ASSERT_NE(config, nullptr);
    EXPECT_EQ(config->mode, OptionSelectorMode::Local);
    EXPECT_STREQ(config->slots[0].content.label, "[ha:sensor.fan_name]");
    EXPECT_EQ(config->slots[1].kind, OptionSelectorContent::None);
    EXPECT_STREQ(config->slots[4].value, "high");
    EXPECT_STREQ(config->slots[4].foreground, "[ha:sensor.fan_color]");
    option_selector_release_config(copy);
    EXPECT_EQ(frees, before + 1);
    EXPECT_EQ(option_selector_config(copy), nullptr);
}

TEST(OptionSelectorConfig, ValidatesIdsAndPartialSlots) {
    StaticJsonDocument<1024> doc;
    doc["widget_option_label"] = "Auto";
    EXPECT_EQ(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_mode"] = "local";
    EXPECT_EQ(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_mode"] = "bound";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_mode"] = "none";
    doc["widget_option_value"] = "auto";
    doc["widget_option_label_3"] = "Other";
    doc["widget_option_value_3"] = "AUTO";
    EXPECT_EQ(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_mode"] = "bound";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_value_3"] = "not valid";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_value_3"] = std::string(64, 'x');
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_value_3"] = std::string(63, 'x');
    EXPECT_EQ(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
}

TEST(OptionSelectorConfig, ParsesOptionsWithoutValuesInLocalMode) {
    StaticJsonDocument<1024> doc;
    doc["widget_option_mode"] = "local";
    doc["widget_option_label"] = "Auto";
    JsonObject icon = doc.createNestedObject("widget_option_icon_2");
    icon["source_id"] = "s_0123456789abcdef01234567";
    icon["kind"] = "mono";
    icon["catalog_id"] = "material-symbols:fan";
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    const auto* config = option_selector_config(data);
    ASSERT_NE(config, nullptr);
    EXPECT_EQ(config->slots[0].kind, OptionSelectorContent::Label);
    EXPECT_STREQ(config->slots[0].value, "");
    EXPECT_EQ(config->slots[1].kind, OptionSelectorContent::Icon);
    EXPECT_STREQ(config->slots[1].value, "");
    option_selector_release_config(data);
    doc["widget_option_mode"] = "bound";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_value"] = "auto";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_option_value_2"] = "fan";
    EXPECT_EQ(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    doc.remove("widget_option_label");
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
}

TEST(OptionSelectorConfig, ParsesInsetAndRejectsOutOfRange) {
    StaticJsonDocument<512> doc;
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    EXPECT_EQ(option_selector_config(data)->option_inset, OPTION_SELECTOR_DEFAULT_INSET);
    option_selector_release_config(data);
    doc["widget_option_inset"] = 0;
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    EXPECT_EQ(option_selector_config(data)->option_inset, 0);
    option_selector_release_config(data);
    doc["widget_option_inset"] = OPTION_SELECTOR_MAX_INSET + 1;
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
}

TEST(OptionSelectorConfig, WeightsDistinguishAutomaticOptionsSpacersAndUnusedSlots) {
    JsonDocument doc;
    doc["widget_option_mode"] = "bound";
    doc["widget_option_label"] = "[var:status]";
    doc["widget_option_value"] = "status";
    doc["widget_option_weight_2"] = 7;
    doc["widget_option_label_4"] = "Battery";
    doc["widget_option_value_4"] = "battery";
    doc["widget_option_weight_4"] = 1000;
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    const auto* config = option_selector_config(data);
    EXPECT_EQ(config->slots[0].weight, 1);
    EXPECT_EQ(config->slots[1].weight, 7);
    EXPECT_EQ(config->slots[1].kind, OptionSelectorContent::None);
    EXPECT_EQ(config->slots[2].weight, 0);
    EXPECT_EQ(config->slots[3].weight, 1000);
    option_selector_release_config(data);
    doc["widget_option_value_2"] = "spacer";
    EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
}

TEST(OptionSelectorConfig, RejectsInvalidExplicitWeights) {
    JsonDocument doc;
    for (const char* json : {"0", "-1", "1001", "1.5", "\"2\"", "true", "null"}) {
        JsonDocument value;
        ASSERT_FALSE(deserializeJson(value, json));
        doc["widget_option_weight_5"] = value.as<JsonVariantConst>();
        EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr) << json;
    }
}

TEST(OptionSelectorConfig, ParsesAndValidatesSelectorHeight) {
    StaticJsonDocument<512> doc;
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    EXPECT_EQ(option_selector_config(data)->height_pct, 100);
    option_selector_release_config(data);
    doc["widget_option_height_pct"] = 40;
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    EXPECT_EQ(option_selector_config(data)->height_pct, 40);
    option_selector_release_config(data);
    for (int value : {0, 101, -1}) {
        doc["widget_option_height_pct"] = value;
        EXPECT_NE(option_selector_validate_config(doc.as<JsonObjectConst>()), nullptr);
    }
}

TEST(OptionSelectorConfig, VisitsBoundFieldsAndStableIconSlots) {
    StaticJsonDocument<1024> doc;
    doc["widget_option_group_color"] = "[ha:sensor.group_color]";
    doc["widget_option_background_color"] = "[ha:sensor.background]";
    doc["widget_option_label_2"] = "[ha:sensor.label]";
    doc["widget_option_value_2"] = "two";
    JsonObject icon = doc.createNestedObject("widget_option_icon_5");
    icon["source_id"] = "s_0123456789abcdef01234567";
    icon["kind"] = "mono";
    icon["catalog_id"] = "material-symbols:fan";
    doc["widget_option_value_5"] = "five";
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(option_selector_parse_config(doc.as<JsonObject>(), data));
    struct Found { bool group; bool background; bool label; bool icon; } found{};
    option_selector_visit_resources(data,
        [](WidgetResourceKind kind, const char* field, uint8_t slot, const char* value, void* context) {
            auto& found = *static_cast<Found*>(context);
            if (kind == WidgetResourceKind::Binding && !strcmp(field, "widget_option_group_color"))
                found.group = !strcmp(value, "[ha:sensor.group_color]");
            if (kind == WidgetResourceKind::Binding && !strcmp(field, "widget_option_background_color"))
                found.background = !strcmp(value, "[ha:sensor.background]");
            if (kind == WidgetResourceKind::Binding && !strcmp(field, "widget_option_label_2"))
                found.label = slot == 2 && !strcmp(value, "[ha:sensor.label]");
            if (kind == WidgetResourceKind::MonoIcon && !strcmp(field, "widget_option_icon_5"))
                found.icon = slot == 5 && !strcmp(value, "s_0123456789abcdef01234567");
        }, &found);
    EXPECT_TRUE(found.group);
    EXPECT_TRUE(found.background);
    EXPECT_TRUE(found.label);
    EXPECT_TRUE(found.icon);
    option_selector_release_config(data);
}

static JsonObject state_mapping(JsonDocument& doc, const char* values) {
    JsonArray rows = doc["widget_state_icon_mappings"].as<JsonArray>();
    if (rows.isNull()) rows = doc["widget_state_icon_mappings"].to<JsonArray>();
    JsonObject row = rows.add<JsonObject>();
    row["values"] = std::string(values);
    row["icon"]["source_id"] = "s_0123456789abcdef01234567";
    row["icon"]["kind"] = "mono";
    row["icon"]["catalog_id"] = "material-symbols:fan";
    return row;
}

TEST(StateIconConfig, CsvMatchingAndUnavailableHaveExactSemantics) {
    JsonDocument doc;
    state_mapping(doc, "1, on, \" red,green \", \"say \"\"Hello\"\"\"");
    state_mapping(doc, "1e999, nan, 12px");
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(state_icon_parse(doc.as<JsonObject>(), data));
    const auto* config = state_icon_config(data);
    for (const char* value : {"1.0", "+1e0", " ON ", "red,green", "SAY \"hello\""})
        EXPECT_EQ(state_icon_match(config, value), 0) << value;
    for (const char* value : {"1e999", "NAN", "12PX"})
        EXPECT_EQ(state_icon_match(config, value), 1) << value;
    for (const char* value : std::initializer_list<const char*>{nullptr, "", "unknown", "12", "infinity", "0x1", "unavailable"})
        EXPECT_EQ(state_icon_match(config, value), -1);
    state_icon_release(data);
}

TEST(StateIconConfig, RejectsMalformedEmptyAndOverlappingValues) {
    JsonDocument doc;
    JsonObject row = state_mapping(doc, "off");
    for (const char* text : {"", " ", "on,", ",on", "on,,off", "\"\"", "\"  \"", "\"on", "o\"n",
                            "\"on\"x", "1,1.0", "OFF,off", "\"1\",1e0"}) {
        row["values"] = text;
        EXPECT_NE(state_icon_validate(doc.as<JsonObjectConst>()), nullptr) << text;
    }
    row["values"] = "1";
    state_mapping(doc, " 1.0 ");
    EXPECT_NE(state_icon_validate(doc.as<JsonObjectConst>()), nullptr);
    doc["widget_state_icon_mappings"][1]["values"] = "off";
    EXPECT_EQ(state_icon_validate(doc.as<JsonObjectConst>()), nullptr);
    row["values"] = std::string(192, 'x');
    EXPECT_NE(state_icon_validate(doc.as<JsonObjectConst>()), nullptr);
}

TEST(StateIconConfig, AllSixteenResourcesRetainPsramUntilFinalRelease) {
    JsonDocument doc;
    for (unsigned i = 0; i < STATE_ICON_MAX_MAPPINGS; ++i) {
        const std::string text = std::to_string(i);
        state_mapping(doc, text.c_str());
    }
    uint8_t data[WIDGET_CONFIG_MAX_BYTES] = {};
    ASSERT_TRUE(state_icon_parse(doc.as<JsonObject>(), data));
    unsigned count = 0;
    state_icon_visit(data, [](WidgetResourceKind kind, const char*, uint8_t slot, const char*, void* context) {
        if (kind != WidgetResourceKind::Binding) { EXPECT_EQ(slot, ++*static_cast<unsigned*>(context)); }
    }, &count);
    EXPECT_EQ(count, 16U);
    EXPECT_EQ(state_icon_match(state_icon_config(data), "15.0"), 15);
    uint8_t copy[WIDGET_CONFIG_MAX_BYTES];
    memcpy(copy, data, sizeof(copy));
    state_icon_retain(copy);
    const unsigned before = frees;
    state_icon_release(data);
    EXPECT_EQ(frees, before);
    EXPECT_EQ(state_icon_match(state_icon_config(copy), "6"), 6);
    state_icon_release(copy);
    EXPECT_EQ(frees, before + 1);
    fail_allocation = true;
    EXPECT_FALSE(state_icon_parse(doc.as<JsonObject>(), data));
    fail_allocation = false;
    EXPECT_EQ(state_icon_config(data), nullptr);
    state_mapping(doc, "extra");
    EXPECT_NE(state_icon_validate(doc.as<JsonObjectConst>()), nullptr);
}
