#include "template_catalog.h"
#include "binding_template.h"
#include "expr_binding.h"
#include "item_binding.h"
#include "list_source.h"
#include "pad_binding.h"
#include "pad_composition.h"

#include <ArduinoJson.h>
#include <algorithm>
#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {
size_t live_allocations = 0;
size_t allocation_calls = 0;
size_t fail_at = 0;
uintptr_t binding_validation_stack_address = 0;
uintptr_t field_allocation_stack_address = 0;
bool capture_field_allocation_stack = false;

bool probe_binding_stack(const char*, size_t) {
    unsigned char marker = 0;
    binding_validation_stack_address = reinterpret_cast<uintptr_t>(&marker);
    return true;
}

BindingResolverStatus unavailable(const char*, char*, size_t) {
    return BINDING_RESOLVER_UNAVAILABLE;
}
uint8_t health_key_count() { return 1; }
const char* health_key_at(uint8_t index) { return index == 0 ? "heap_free" : nullptr; }

class CatalogEnvironment : public ::testing::Environment {
    void SetUp() override {
        static const ListSourceField event_fields[] = {
            {"id", "ID", ListSourceFieldType::String, false},
            {"title", "Title", ListSourceFieldType::String, false},
        };
        static const ListSourceField health_fields[] = {
            {"id", "ID", ListSourceFieldType::String, false},
            {"title", "Title", ListSourceFieldType::String, false},
            {"value", "Value", ListSourceFieldType::Scalar, true},
            {"unit", "Unit", ListSourceFieldType::String, false},
            {"events", "Events", ListSourceFieldType::Collection, true, event_fields, 2},
        };
        static const ListSourceField pad_fields[] = {
            {"id", "ID", ListSourceFieldType::String, false},
            {"title", "Title", ListSourceFieldType::String, false},
        };
        static const ListSourceDescriptor health{"[health:metrics]", "Health", health_fields, 5};
        static const ListSourceDescriptor pads{"[pad:pads]", "Pads", pad_fields, 2};
        ASSERT_TRUE(list_source_register(&health));
        ASSERT_TRUE(list_source_register(&pads));
        ASSERT_TRUE(binding_template_register("health", unavailable,
            {1, 2, 2, 1, BINDING_VALIDATION_STANDARD, false, health_key_count, health_key_at}));
        ASSERT_TRUE(binding_template_register("time", unavailable,
            {1, 2, 2, -1, BINDING_VALIDATION_STANDARD, true}));
        ASSERT_TRUE(binding_template_register("var", unavailable,
            {1, 2, 2, 1, BINDING_VALIDATION_STANDARD, true}));
        ASSERT_TRUE(binding_template_register("ha", unavailable,
            {1, 3, 3, 2, BINDING_VALIDATION_STANDARD, true}));
        ASSERT_TRUE(binding_template_register("color", unavailable,
            {1, 1, 1, -1, BINDING_VALIDATION_STANDARD, true}));
        BindingSchemeSpec probe{1, 1, 1, -1, BINDING_VALIDATION_STRUCTURAL_ONLY, true};
        probe.validate_first_param = probe_binding_stack;
        ASSERT_TRUE(binding_template_register("stack_probe", unavailable, probe));
        expr_binding_init();
        pad_binding_init();
        item_binding_init();
    }
};

::testing::Environment* environment = ::testing::AddGlobalTestEnvironment(new CatalogEnvironment);

bool valid(const std::string& input, TemplateCatalogError* error = nullptr) {
    return template_catalog_validate_json(input.data(), input.size(), error);
}

std::string definition(const std::string& id, const std::string& node) {
    return "{\"id\":\"" + id + "\",\"name\":\"Name\",\"view\":" + node + "}";
}
std::string catalog(const std::string& entries) {
    return "{\"schema\":2,\"templates\":[" + entries + "]}";
}
std::string labels(unsigned count) {
    std::string result;
    for (unsigned i = 0; i < count; ++i) {
        if (i) result += ',';
        result += R"({"type":"label","text":"ok"})";
    }
    return result;
}
std::string tree(unsigned count) {
    if (count == 2)
        return R"({"type":"column","children":[{"type":"label","text":"ok"}]})";
    std::string result = R"({"type":"column","children":[)";
    unsigned remaining = count - 1;
    while (remaining) {
        if (remaining != count - 1) result += ',';
        const unsigned leaf_count = remaining > 17 ? 16 : remaining - 1;
        result += R"({"type":"column","children":[)" + labels(leaf_count) + "]}";
        remaining -= leaf_count + 1;
    }
    return result + "]}";
}
bool prepared(const std::string& input, TemplateCatalogError* error = nullptr) {
    TemplateCatalog* result = template_catalog_prepare(input.data(), input.size(), error);
    if (!result) return false;
    template_catalog_destroy(result);
    return true;
}
}

void* heap_caps_malloc(size_t size, uint32_t caps) {
    EXPECT_TRUE(caps & MALLOC_CAP_SPIRAM);
    if (capture_field_allocation_stack && size == 2 * sizeof(ListSourceField)) {
        unsigned char marker = 0;
        field_allocation_stack_address = reinterpret_cast<uintptr_t>(&marker);
    }
    if (++allocation_calls == fail_at) return nullptr;
    void* memory = malloc(size);
    if (memory) ++live_allocations;
    return memory;
}
void* heap_caps_realloc(void* pointer, size_t size, uint32_t caps) {
    EXPECT_TRUE(caps & MALLOC_CAP_SPIRAM);
    if (!size) {
        if (pointer) --live_allocations;
        free(pointer);
        return nullptr;
    }
    if (++allocation_calls == fail_at) return nullptr;
    void* result = realloc(pointer, size);
    if (result && !pointer) ++live_allocations;
    return result;
}
void heap_caps_free(void* pointer) {
    if (pointer) --live_allocations;
    free(pointer);
}
bool psramFound() { return true; }
size_t heap_caps_get_total_size(uint32_t) { return 1024 * 1024; }
TEST(TemplateCatalog, ApprovedExamplesHaveValidJsonSyntax) {
    std::ifstream file(TEMPLATE_CATALOG_SAMPLE, std::ios::binary);
    ASSERT_TRUE(file.is_open());
    const std::string input((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_TRUE(valid(input));
}

TEST(TemplateCatalog, WeekCalendarStressCatalogUsesCurrentSchema) {
    std::ifstream file(TEMPLATE_CALENDAR_STRESS, std::ios::binary);
    ASSERT_TRUE(file.is_open());
    const std::string input((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    TemplateCatalogError error;
    TemplateCatalog* prepared_catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(prepared_catalog, nullptr) << error.code << ": " << error.message << " " << error.path;
    ASSERT_EQ(template_catalog_count(prepared_catalog), 1u);
    const TemplateDefinition* definition =
        template_catalog_find(prepared_catalog, "week_calendar_stress");
    EXPECT_NE(definition, nullptr);
    template_catalog_destroy(prepared_catalog);
}

TEST(TemplateCatalog, PreparedExamplesOwnTheirDataAfterParserDestruction) {
    std::ifstream file(TEMPLATE_CATALOG_SAMPLE, std::ios::binary);
    ASSERT_TRUE(file.is_open());
    std::string input((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    TemplateCatalogError error;
    TemplateCatalog* catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(catalog, nullptr) << error.code << ": " << error.message << " " << error.path;
    input.assign(input.size(), 'x');
    ASSERT_EQ(template_catalog_count(catalog), 3u);
    const TemplateDefinition* definition = template_catalog_at(catalog, 1);
    ASSERT_NE(definition, nullptr);
    EXPECT_STREQ(definition->id, "health_overview");
    EXPECT_STREQ(definition->name, "Health metrics list");
    const TemplateNode* root = template_catalog_node(catalog, definition->root);
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(root->type, TemplateNodeType::Column);
    EXPECT_EQ(root->child_count, 2);
    size_t length = 0;
    EXPECT_NE(strstr(template_catalog_text(catalog, &length), "health_overview"), nullptr);
    EXPECT_EQ(length, input.size());
    template_catalog_destroy(catalog);
    EXPECT_EQ(live_allocations, 0u);
}

TEST(TemplateCatalog, PreparationAllocationFailuresReleaseAllMemory) {
    const std::string input = catalog(definition("x",
        R"({"type":"column","children":[{"type":"label","text":")" + std::string(191, 'x') + R"("}]})"));
    allocation_calls = 0;
    TemplateCatalog* successful = template_catalog_prepare(input.data(), input.size(), nullptr);
    ASSERT_NE(successful, nullptr);
    const size_t total = allocation_calls;
    template_catalog_destroy(successful);
    ASSERT_EQ(live_allocations, 0u);
    for (size_t i = 1; i <= total; ++i) {
        allocation_calls = 0;
        fail_at = i;
        TemplateCatalogError error;
        TemplateCatalog* catalog = template_catalog_prepare(input.data(), input.size(), &error);
        fail_at = 0;
        EXPECT_EQ(catalog, nullptr) << i;
        if (catalog) template_catalog_destroy(catalog);
        EXPECT_STREQ(error.code, "out_of_memory") << i;
        EXPECT_EQ(live_allocations, 0u) << i;
    }
}

TEST(TemplateCatalog, StringAndNumericBoundaries) {
    for (unsigned length : {32u, 33u}) {
        EXPECT_EQ(prepared(catalog(definition(std::string(length, 'a'), tree(3)))), length == 32);
    }
    for (unsigned length : {64u, 65u}) {
        const std::string entry = R"({"id":"x","name":")" + std::string(length, 'a') +
            R"(","view":{"type":"column","children":[{"type":"label","text":"x"}]}})";
        EXPECT_EQ(prepared(catalog(entry)), length == 64);
    }
    for (unsigned length : {191u, 192u}) {
        const std::string node = R"({"type":"column","children":[{"type":"label","text":")" +
            std::string(length, 'a') + R"("}]})";
        EXPECT_EQ(prepared(catalog(definition("x", node))), length == 191);
    }
    for (const char* width : {"1", "4096"}) {
        EXPECT_TRUE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"label","text":"x","width":)" + std::string(width) + "}]}"))));
    }
    for (const char* width : {"0", "4097", "-1", "1.5", "\"3\"", "true", "null"}) {
        EXPECT_FALSE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"label","text":"x","width":)" + std::string(width) + "}]}")))) << width;
    }
    for (const char* padding : {"0", "32", "33", "-1", "1.0"}) {
        const bool expected = !strcmp(padding, "0") || !strcmp(padding, "32");
        EXPECT_EQ(prepared(catalog(definition("x", R"({"type":"column","style":{"padding":)" + std::string(padding) +
            R"(},"children":[{"type":"label","text":"x"}]})"))), expected) << padding;
    }
    struct Range { const char* property; unsigned max; bool style; };
    for (const Range range : {Range{"height", 4096, false}, Range{"min_width", 4096, false},
                              Range{"min_height", 4096, false}, Range{"gap", 32, true},
                              Range{"border_width", 8, true}, Range{"radius", 64, true}}) {
        const unsigned minimum = !strcmp(range.property, "height") ? 1 : 0;
        for (unsigned value : {minimum, range.max, range.max + 1}) {
            std::string node = R"({"type":"column",)";
            if (range.style) node += "\"style\":{";
            node += "\"" + std::string(range.property) + "\":" + std::to_string(value);
            if (range.style) node += "}";
            node += R"(,"children":[{"type":"label","text":"x"}]})";
            // Root fixed height is not allowed, so put the test node beneath a root.
            node = R"({"type":"column","children":[)" + node + "]}";
            EXPECT_EQ(prepared(catalog(definition("x", node))), value <= range.max)
                << range.property << " " << value;
        }
    }
}

TEST(TemplateCatalog, ScrollbarStyleValidation) {
    const auto viewport = [](const std::string& style) {
        return catalog(definition("x", R"({"type":"column","children":[{"type":"column","height":40,"scroll":"vertical","style":)" +
            style + R"(,"children":[{"type":"label","text":"x"}]}]})"));
    };
    for (const char* style : {
             R"({"scrollbar_width":1,"scrollbar_opacity":0,"scrollbar_color":"#123456"})",
             R"({"scrollbar_width":16,"scrollbar_opacity":100,"scrollbar_color":"[var:thumb]"})"}) {
        EXPECT_TRUE(prepared(viewport(style))) << style;
    }
    for (const char* style : {
             R"({"scrollbar_width":0})", R"({"scrollbar_width":17})",
             R"({"scrollbar_width":1.5})", R"({"scrollbar_opacity":101})",
             R"({"scrollbar_opacity":-1})", R"({"scrollbar_color":"transparent"})",
             R"({"scrollbar_color":"#xyzxyz"})"}) {
        EXPECT_FALSE(prepared(viewport(style))) << style;
    }
    EXPECT_FALSE(prepared(catalog(definition("x",
        R"({"type":"column","style":{"scrollbar_width":3},"children":[{"type":"label","text":"x"}]})"))));
    const std::string input = viewport(R"({"scrollbar_color":"[pad:thumb]"})");
    TemplateCatalogError error;
    TemplateCatalog* result = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(result, nullptr) << error.message;
    const auto* entry = template_catalog_find(result, "x");
    ASSERT_NE(entry, nullptr);
    EXPECT_FALSE(template_catalog_validate_consumer_bindings(result, entry, nullptr, 0, &error));
    EXPECT_STREQ(error.path, "$.templates[0].view.children[0].style.scrollbar_color");
    template_catalog_destroy(result);
}

TEST(TemplateCatalog, BindingAndLayoutExamples) {
    const std::string valid_node = R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"label","text":"[expr:[item:metric.value|0]/2;%.0f]","style":{"background":"[item:metric.title]","border_color":"[item:metric.title]","text_color":"[item:metric.title]"}}}]})";
    EXPECT_TRUE(prepared(catalog(definition("x", valid_node))));
    for (const char* node : {
             R"({"type":"column","children":[{"type":"box","height":2,"style":{"background":"#xyzxyz"}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font_size":0}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font_size":1.5}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font_size":-1}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font_size":null}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font":"Invalid"}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font":"@other"}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font":""}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"font":"a\u0000b"}}]})",
             R"({"type":"column","children":[{"type":"box","height":2,"style":{"font":"@builtin"}}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","style":{"radius":-1}}]})",
             R"({"type":"column","children":[{"type":"box","height":2,"style":{"text_color":"#ffffff"}}]})",
             R"({"type":"column","children":[{"type":"label","text":"[health:heap_free"}]})",
             R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics|none]","item":{"type":"label","text":"x"}}]})",
             R"({"type":"column","children":[{"type":"column","children":[{"type":"label","text":"x","height":"fill"}]}]})",
             R"({"type":"column","children":[{"type":"column","height":"fill","scroll":"vertical","children":[{"type":"label","text":"x","height":"fill"}]}]})",
             R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics]","item":{"type":"column","children":[{"type":"label","text":"x","height":"fill"}]}}]})"}) {
        EXPECT_FALSE(prepared(catalog(definition("x", node)))) << node;
    }
    for (unsigned font : {1u, 13u, 36u, 65535u, 65536u}) {
        const std::string node = R"({"type":"column","children":[{"type":"label","text":"x","style":{"font_size":)" +
            std::to_string(font) + "}}]}";
        EXPECT_EQ(prepared(catalog(definition("x", node))), font <= 65535) << font;
    }
    for (const char* font : {"@builtin", "my-font_1"}) {
        const std::string node = R"({"type":"column","style":{"font":")" + std::string(font) +
            R"("},"children":[{"type":"label","text":"x"}]})";
        EXPECT_TRUE(prepared(catalog(definition("x", node)))) << font;
    }
    for (unsigned depth : {5u, 6u}) {
        std::string expression = "1";
        for (unsigned i = 0; i < depth; ++i) expression = "[expr:" + expression + "]";
        const std::string node = R"({"type":"column","children":[{"type":"label","text":")" +
            expression + R"("}]})";
        EXPECT_EQ(prepared(catalog(definition("x", node))), depth == 5);
    }
}

TEST(TemplateCatalog, ResponsiveLayoutPropertiesValidate) {
    const auto wrap = [](const std::string& child) {
        return catalog(definition("responsive", R"({"type":"column","children":[)" + child + "]}"));
    };
    EXPECT_TRUE(prepared(wrap(R"({"type":"row","style":{"justify":"space-between"},"children":[{"type":"label","text":"x","min_width":20,"max_width":100,"style":{"font_size":{"relative_to":"height","scale":0.3,"min":12,"max":100}}}]})")));
    for (const char* child : {
        R"({"type":"label","text":"x","max_width":0})",
        R"({"type":"label","text":"x","width":40,"max_width":100})",
        R"({"type":"label","text":"x","min_width":101,"max_width":100})",
        R"({"type":"label","text":"x","style":{"justify":"center"}})",
        R"({"type":"row","style":{"justify":"between"},"children":[{"type":"label","text":"x"}]})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"parent","scale":0.3,"min":12,"max":100}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":0,"min":12,"max":100}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":4.1,"min":12,"max":100}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":0.3,"min":0,"max":100}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":0.3,"min":101,"max":100}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":0.3,"min":12}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":"0.3","min":12,"max":100}}})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"width","scale":0.3,"min":12,"max":100,"extra":1}}})"
    }) EXPECT_FALSE(prepared(wrap(child))) << child;
}

TEST(TemplateCatalog, ButtonsValidateRoutesValuesStylesAndTextFormBoundaries) {
    auto wrap = [](const std::string& child) {
        return catalog(definition("buttons", R"({"type":"column","children":[)" + child + "]}"));
    };
    for (const char* route : {"tap", "hold", "none"}) {
        EXPECT_TRUE(prepared(wrap(std::string(R"({"type":"button","text":"Go","tap":")") +
            route + R"(","long_tap":")" + route + R"(","value":"[var:target]"})")));
    }
    const auto text = wrap(R"({"type":"button","text":"Go","value":"",
        "style":{"pressed_background":"transparent","pressed_text_color":"[color:accent]",
                 "padding":32,"border_width":8,"radius":64,"font_size":36,"text_align":"right"},
        "overflow":"ellipsis","min_height":44})");
    TemplateCatalogError error;
    TemplateCatalog* result = template_catalog_prepare(text.data(), text.size(), &error);
    ASSERT_NE(result, nullptr) << error.path << ": " << error.message;
    const auto* definition = template_catalog_at(result, 0);
    const auto* root = template_catalog_node(result, definition->root);
    const auto* button = template_catalog_node(result, root->children[0]);
    EXPECT_EQ(button->tap, TemplateActionGroup::Tap);
    EXPECT_EQ(button->long_tap, TemplateActionGroup::Hold);
    template_catalog_destroy(result);
    for (const char* child : {
        R"({"type":"button","text":"Go","tap":"click"})",
        R"({"type":"button","text":"Go","long_tap":null})",
        R"({"type":"button","text":"Go","value":42})",
        R"({"type":"button","text":"Go","value":"[var:oops"})",
        R"({"type":"button","text":"Go","children":[]})",
        R"({"type":"button","text":"Go","disabled":true})",
        R"({"type":"button","text":"Go","style":{"pressed_text_color":"transparent"}})",
        R"({"type":"button","text":"Go","style":{"gap":2}})",
        R"({"type":"button"})",
        R"({"type":"label","text":"Go","tap":"tap"})",
        R"({"type":"label","text":"Go","style":{"pressed_background":"#123456"}})"
    }) EXPECT_FALSE(prepared(wrap(child))) << child;
    for (size_t length : {191u, 192u}) {
        EXPECT_EQ(prepared(wrap(R"({"type":"button","text":"Go","value":")" +
            std::string(length, 'v') + "\"}")), length == 191);
    }
}

TEST(TemplateCatalog, ButtonsAcceptOnePassiveLayoutAndRejectAmbiguousOrInteractiveContent) {
    auto wrap = [](const std::string& child) {
        return catalog(definition("buttons", R"({"type":"column","children":[)" + child + "]}"));
    };
    for (const char* type : {"row", "column"}) {
        EXPECT_TRUE(prepared(wrap(std::string(R"({"type":"button","children":[{"type":")") +
            type + R"(","children":[{"type":"label","text":"Title"},
                {"type":"box","height":8}]}]})")));
    }
    for (const char* child : {
        R"({"type":"button","children":[]})",
        R"({"type":"button","children":null})",
        R"({"type":"button","text":"Title","children":[{"type":"column","children":[{"type":"label","text":"Value"}]}]})",
        R"({"type":"button","children":[{"type":"label","text":"Title"}]})",
        R"({"type":"button","children":[{"type":"column","children":[{"type":"label","text":"A"}]},{"type":"row","children":[{"type":"label","text":"B"}]}]})",
        R"({"type":"button","children":[{"type":"column","children":[{"type":"button","text":"Nested"}]}]})",
        R"({"type":"button","children":[{"type":"column","height":80,"scroll":"vertical","children":[{"type":"label","text":"Value"}]}]})",
        R"({"type":"button","children":[{"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"button","text":"Nested"}}]}]})",
        R"({"type":"button","children":[{"type":"column","children":[{"type":"column","height":80,"scroll":"vertical","children":[{"type":"label","text":"Value"}]}]}]})",
        R"({"type":"button","overflow":"ellipsis","children":[{"type":"column","children":[{"type":"label","text":"Value"}]}]})",
        R"({"type":"button","style":{"text_align":"center"},"children":[{"type":"column","children":[{"type":"label","text":"Value"}]}]})"
    }) EXPECT_FALSE(prepared(wrap(child))) << child;
}

TEST(TemplateCatalog, ButtonResourcesIncludeValuesAndPressedColorsInRepeatScopes) {
    const auto text = catalog(definition("buttons", R"({"type":"column","children":[
        {"type":"repeat","source":"[health:metrics]","as":"metric","item":
          {"type":"button","value":"[item:metric.id]",
           "style":{"pressed_background":"[color:accent]","pressed_text_color":"[color:text]"},
           "children":[{"type":"column","children":[{"type":"label","text":"[item:metric.title]"}]}]}}
    ]})"));
    TemplateCatalogError error;
    auto* result = template_catalog_prepare(text.data(), text.size(), &error);
    ASSERT_NE(result, nullptr) << error.path << ": " << error.message;
    std::vector<std::string> paths;
    template_catalog_visit_bindings(result, template_catalog_at(result, 0),
        [](const char*, const ListSourceDescriptor* source, const ItemBindingScopeSpec* scopes,
           const char* path, void* context) {
            EXPECT_NE(source, nullptr);
            EXPECT_NE(scopes, nullptr);
            static_cast<std::vector<std::string>*>(context)->emplace_back(path);
        }, &paths);
    EXPECT_EQ(paths.size(), 4u);
    EXPECT_NE(std::find(paths.begin(), paths.end(), "$.templates[0].view.children[0].item.value"), paths.end());
    EXPECT_NE(std::find(paths.begin(), paths.end(),
        "$.templates[0].view.children[0].item.children[0].children[0].text"), paths.end());
    template_catalog_destroy(result);
}

TEST(TemplateCatalog, TemplateAndNodeCountBoundaries) {
    for (unsigned count : {16u, 17u}) {
        std::string entries;
        for (unsigned i = 0; i < count; ++i) {
            if (i) entries += ',';
            entries += definition("x" + std::to_string(i), tree(3));
        }
        EXPECT_EQ(prepared(catalog(entries)), count == 16);
    }
    for (unsigned count : {64u, 65u})
        EXPECT_EQ(prepared(catalog(definition("x", tree(count)))), count == 64);
    for (unsigned count : {64u, 65u}) {
        const std::string entry = R"({"id":"responsive","name":"Responsive","view":)" +
            tree(64) + R"(,"variants":[{"min_width":1,"view":)" + tree(count) + "}]}";
        EXPECT_EQ(prepared(catalog(entry)), count == 64) << count;
    }
    const std::string many_views =
        R"({"id":"many_views","name":"Many views","view":)" + tree(64) +
        R"(,"variants":[{"min_width":1,"view":)" + tree(64) +
        R"(},{"min_height":1,"view":)" + tree(64) + "}]}";
    EXPECT_TRUE(prepared(catalog(many_views)));

    for (unsigned total : {512u, 513u}) {
        std::string entries;
        for (unsigned i = 0; i < 8; ++i) {
            if (i) entries += ',';
            entries += definition("x" + std::to_string(i), tree(total == 513 && i == 7 ? 63 : 64));
        }
        if (total == 513) entries += "," + definition("extra", R"({"type":"column","children":[{"type":"label","text":"ok"}]})");
        EXPECT_EQ(prepared(catalog(entries)), total == 512);
    }

    for (unsigned total : {512u, 513u}) {
        std::string entries;
        const unsigned base_counts[] = {64, 64, 64, total == 512 ? 64u : 63u,
                                        total == 512 ? 0u : 2u};
        const unsigned variant_counts[] = {64, 64, 64, 64, 0};
        for (unsigned i = 0; i < 5; ++i) {
            if (!base_counts[i]) continue;
            if (!entries.empty()) entries += ',';
            entries += R"({"id":"variant_)" + std::to_string(i) +
                R"(","name":"Variant","view":)" + tree(base_counts[i]);
            if (variant_counts[i]) {
                entries += R"(,"variants":[{"min_width":1,"view":)" +
                    tree(variant_counts[i]) + "}]";
            }
            entries += "}";
        }
        EXPECT_EQ(prepared(catalog(entries)), total == 512) << total;
    }
}

TEST(TemplateCatalog, OverlayAndWeightedGeometryValidation) {
    const auto wrap = [](const std::string& child) {
        return catalog(definition("x", R"({"type":"column","children":[)" + child + "]}"));
    };
    EXPECT_TRUE(prepared(wrap(R"({"type":"label","text":"x","style":{"padding":32}})")));
    EXPECT_TRUE(prepared(wrap(R"({"type":"row","children":[{"type":"label","text":"x","weight":3},{"type":"label","text":"y"}]})")));
    EXPECT_TRUE(prepared(wrap(R"({"type":"overlay","height":40,"children":[{"type":"box","x":"[var:x|0]","y":"-20%","width":"[var:width|50]%","height":10}]})")));
    EXPECT_TRUE(prepared(wrap(R"({"type":"overlay","height":12,"style":{"background":"[color:track]"},"children":[{"type":"box","x":0,"y":0,"width":"[expr:clamp([pad:progress],0,100);%.0f]%","height":12,"style":{"background":"[color:accent]"}}]})")));
    EXPECT_TRUE(prepared(wrap(R"({"type":"overlay","height":432,"children":[{"type":"box","x":"[expr:([time:%u]-1)*100/7;%.2f]%","y":"[expr:(([time:%H]*60+[time:%M])-540)*48/60;%.0f]","width":8,"height":8,"style":{"background":"[color:accent]","radius":4}}]})")));
    EXPECT_TRUE(prepared(wrap(R"({"type":"overlay","height":"fill","aspect_ratio":1.7778,"children":[{"type":"label","text":"x","style":{"font_size":{"relative_to":"overlay","scale":0.1,"min":8,"max":64}}}]})")));
    for (const char* node : {
        R"({"type":"label","text":"x","weight":0})",
        R"({"type":"label","text":"x","weight":1})",
        R"({"type":"row","children":[{"type":"label","text":"x","width":20,"weight":2}]})",
        R"({"type":"overlay","children":[{"type":"box","height":10}]})",
        R"({"type":"overlay","height":40,"children":[{"type":"box","x":"NaN","height":10}]})",
        R"({"type":"overlay","height":40,"children":[{"type":"box","width":"-1%","height":10}]})",
        R"({"type":"overlay","height":40,"children":[{"type":"box","x":4097,"height":10}]})",
        R"({"type":"overlay","height":"fill","aspect_ratio":0,"children":[{"type":"box","height":10}]})",
        R"({"type":"overlay","height":"fill","aspect_ratio":101,"children":[{"type":"box","height":10}]})",
        R"({"type":"overlay","height":"fill","width":40,"aspect_ratio":1,"children":[{"type":"box","height":10}]})",
        R"({"type":"overlay","height":40,"aspect_ratio":1,"children":[{"type":"box","height":10}]})",
        R"({"type":"label","text":"x","style":{"font_size":{"relative_to":"overlay","scale":0.1,"min":8,"max":64}}})",
        R"({"type":"overlay","height":40,"children":[{"type":"overlay","height":10,"children":[{"type":"box","height":1}]}]})",
        R"({"type":"overlay","height":40,"children":[{"type":"column","height":20,"scroll":"vertical","children":[{"type":"label","text":"x"}]}]})"}) {
        EXPECT_FALSE(prepared(wrap(node))) << node;
    }
}

TEST(TemplateCatalog, DrawingPrimitivesValidateAndDiscoverBindings) {
    const auto wrap = [](const std::string& child) {
        return catalog(definition("x", R"({"type":"column","children":[{"type":"overlay","height":100,"children":[)" +
            child + "]}]}"));
    };
    for (const char* node : {
        R"({"type":"line","points":[["50%","50%"],["50%","10%"]],"color":"#ffffff","stroke":2,"pivot":["50%","50%"],"angle":"[var:angle]","repeat":12,"step":30,"rounded":true})",
        R"({"type":"arc","center":["50%","50%"],"radius":"40%","start":-90,"sweep":"[var:sweep]","color":"#00ff00","stroke":3,"rounded":false})",
        R"({"type":"polygon","points":[["48%","50%"],["50%","10%"],["52%","50%"]],"color":"#ffffff","pivot":["50%","50%"],"angle":90})",
        R"({"type":"polyline","points":[[0,"90%"],["25%","40%"],["50%","60%"],["100%",0]],"color":"#00ff00","stroke":2,"rounded":true})"}) {
        TemplateCatalogError error;
        EXPECT_TRUE(prepared(wrap(node), &error)) << node << " " << error.message << " " << error.path;
    }
    EXPECT_TRUE(prepared(wrap(R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","stroke":"2.5%"})")));
    EXPECT_TRUE(prepared(wrap(R"({"type":"line","points":[[0,0],[1,1]]})")));
    for (const char* node : {
        R"({"type":"line","points":[[0,0],[1,1]],"color":null})",
        R"({"type":"line","points":[[0,0],[1,1],[2,2]],"color":"#ffffff"})",
        R"({"type":"line","points":[[0,0],[1,null]],"color":"#ffffff"})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","repeat":0})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","repeat":61})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","stroke":0})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","stroke":"0%"})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","stroke":0.5})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","angle":"nan"})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","angle":"[unknown:x]"})",
        R"({"type":"line","points":[[0,0],[1,1]],"color":"#ffffff","rounded":"true"})",
        R"({"type":"arc","center":[0,0],"radius":0,"start":0,"sweep":90,"color":"#ffffff"})",
        R"({"type":"arc","center":[0,0],"radius":10,"start":0,"sweep":361,"color":"#ffffff"})",
        R"({"type":"arc","center":[0,0],"radius":10,"start":0,"color":"#ffffff"})",
        R"({"type":"polygon","points":[[0,0],[1,1]],"color":"#ffffff"})",
        R"({"type":"polygon","points":[[0,0],[1,1],[2,2]],"color":"#ffffff","stroke":1})",
        R"({"type":"polygon","points":[[0,0],[1,1],[2,2]],"color":"#ffffff","rounded":true})"}) {
        EXPECT_FALSE(prepared(wrap(node))) << node;
    }
    std::string points;
    for (unsigned i = 0; i < 17; ++i) {
        if (i) points += ",";
        points += "[0,0]";
    }
    EXPECT_FALSE(prepared(wrap(R"({"type":"polyline","points":[)" + points +
                               R"(],"color":"#ffffff"})")));
    EXPECT_FALSE(prepared(catalog(definition("x",
        R"({"type":"column","children":[{"type":"line","points":[[0,0],[1,1]],"color":"#ffffff"}]})"))));

    const std::string input = wrap(
        R"({"type":"line","points":[["[ha:sensor.chart_x]","50%"],[1,2]],"color":"[pad:ink]","angle":"[pad:angle]"})");
    TemplateCatalogError error;
    TemplateCatalog* result = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(result, nullptr) << error.message;
    const auto* entry = template_catalog_find(result, "x");
    std::vector<std::string> paths;
    ASSERT_TRUE(template_catalog_visit_bindings(result, entry,
        [](const char*, const ListSourceDescriptor*, const ItemBindingScopeSpec*, const char* path, void* context) {
            static_cast<std::vector<std::string>*>(context)->emplace_back(path);
        }, &paths));
    auto has_suffix = [&](const char* suffix) {
        return std::any_of(paths.begin(), paths.end(), [&](const std::string& path) {
            return path.size() >= strlen(suffix) && path.compare(path.size() - strlen(suffix), strlen(suffix), suffix) == 0;
        });
    };
    EXPECT_TRUE(has_suffix(".points[0][0]"));
    EXPECT_TRUE(has_suffix(".color"));
    EXPECT_TRUE(has_suffix(".angle"));
    EXPECT_FALSE(template_catalog_validate_consumer_bindings(result, entry, nullptr, 0, &error));
    EXPECT_STREQ(error.code, "invalid_binding");
    template_catalog_destroy(result);
    EXPECT_EQ(live_allocations, 0u);
}

TEST(TemplateCatalog, DrawingAllocationFailureDoesNotLeak) {
    const std::string input = catalog(definition("x",
        R"({"type":"column","children":[{"type":"overlay","height":50,"children":[{"type":"line","points":[[0,0],[1,1]],"color":"#ffffff"},{"type":"arc","center":[2,2],"radius":2,"start":0,"sweep":90,"color":"#ffffff"}]}]})"));
    allocation_calls = 0;
    TemplateCatalog* result = template_catalog_prepare(input.data(), input.size(), nullptr);
    ASSERT_NE(result, nullptr);
    const size_t total = allocation_calls;
    template_catalog_destroy(result);
    ASSERT_EQ(live_allocations, 0u);
    for (size_t i = 1; i <= total; ++i) {
        allocation_calls = 0;
        fail_at = i;
        TemplateCatalogError error;
        result = template_catalog_prepare(input.data(), input.size(), &error);
        fail_at = 0;
        EXPECT_EQ(result, nullptr) << i;
        if (result) template_catalog_destroy(result);
        EXPECT_STREQ(error.code, "out_of_memory") << i;
        EXPECT_EQ(live_allocations, 0u) << i;
    }
}

TEST(TemplateCatalog, DrawingNumericPivotOverridesPercentDefaults) {
    const std::string input = catalog(definition("x",
        R"({"type":"column","children":[{"type":"overlay","height":100,"children":[{"type":"line","points":[[20,30],[80,30]],"pivot":[50,"30%"],"color":"#ffffff"}]}]})"));
    TemplateCatalog* result = template_catalog_prepare(input.data(), input.size(), nullptr);
    ASSERT_NE(result, nullptr);
    const auto* definition = template_catalog_find(result, "x");
    const auto* root = template_catalog_node(result, definition->root);
    const auto* overlay = template_catalog_node(result, root->children[0]);
    const auto* line = template_catalog_node(result, overlay->children[0]);
    ASSERT_NE(line->drawing, nullptr);
    EXPECT_EQ(line->drawing->pivot[0].value, 50);
    EXPECT_FALSE(line->drawing->pivot[0].percent);
    EXPECT_EQ(line->drawing->pivot[1].value, 30);
    EXPECT_TRUE(line->drawing->pivot[1].percent);
    template_catalog_destroy(result);
}

TEST(TemplateCatalog, OverlayGeometryNumericConversions) {
    float value;
    bool percent;
    int32_t pixels;
    ASSERT_TRUE(template_geometry_decode("-12.5%", true, &value, &percent));
    ASSERT_TRUE(template_geometry_pixels(value, percent, 80, true, &pixels));
    EXPECT_EQ(pixels, -10);
    EXPECT_FALSE(template_geometry_decode("nan", true, &value, &percent));
    EXPECT_FALSE(template_geometry_decode("1e3", true, &value, &percent));
    EXPECT_FALSE(template_geometry_decode("1001%", true, &value, &percent));
    EXPECT_FALSE(template_geometry_decode("-1", false, &value, &percent));
}

TEST(TemplateCatalog, ChildAndDepthBoundaries) {
    for (unsigned count : {16u, 17u}) {
        const std::string node = R"({"type":"column","children":[)" + labels(count) + "]}";
        EXPECT_EQ(prepared(catalog(definition("x", node))), count == 16);
    }
    for (unsigned depth : {8u, 9u}) {
        std::string node = R"({"type":"label","text":"ok"})";
        for (unsigned i = 1; i < depth; ++i)
            node = R"({"type":"column","children":[)" + node + "]}";
        EXPECT_EQ(prepared(catalog(definition("x", node))), depth == 8);
    }
}

TEST(TemplateCatalog, BindingValidationStackDoesNotGrowWithNodeDepth) {
    std::string expression = "[stack_probe:value]";
    for (unsigned i = 0; i < 5; ++i) expression = "[expr:" + expression + "]";
    uintptr_t shallow_address = 0;
    for (unsigned depth : {2u, 8u}) {
        std::string node = R"({"type":"label","text":")" + expression + R"("})";
        for (unsigned i = 1; i < depth; ++i)
            node = R"({"type":"column","children":[)" + node + "]}";
        binding_validation_stack_address = 0;
        TemplateCatalogError error;
        ASSERT_TRUE(prepared(catalog(definition("stack", node)), &error)) << error.message;
        ASSERT_NE(binding_validation_stack_address, 0u);
        if (depth == 2) {
            shallow_address = binding_validation_stack_address;
        } else {
            const uintptr_t difference = shallow_address > binding_validation_stack_address
                ? shallow_address - binding_validation_stack_address
                : binding_validation_stack_address - shallow_address;
            EXPECT_LE(difference, 256u);
        }
    }
}

TEST(TemplateCatalog, NodePropertyParsingStackDoesNotGrowWithNodeDepth) {
    uintptr_t shallow_address = 0;
    for (unsigned depth : {3u, 8u}) {
        std::string node = R"({"type":"repeat","source":{"source":"weather","path":"hourly",)"
            R"("layout":"objects","window":{"offset":0,"count":6},)"
            R"("fields":{"id":{"path":"id","type":"string"},"title":{"path":"title","type":"string"}}},)"
            R"("as":"hour","item":{"type":"label","text":"[item:hour.title]"}})";
        for (unsigned i = 2; i < depth; ++i)
            node = R"({"type":"column","children":[)" + node + "]}";
        const auto text = catalog(definition("stack", node));
        field_allocation_stack_address = 0;
        capture_field_allocation_stack = true;
        TemplateCatalogError error;
        const bool ok = prepared(text, &error);
        capture_field_allocation_stack = false;
        ASSERT_TRUE(ok) << error.message << " " << error.path;
        ASSERT_NE(field_allocation_stack_address, 0u);
        if (depth == 3) shallow_address = field_allocation_stack_address;
        else {
            const uintptr_t difference = shallow_address > field_allocation_stack_address
                ? shallow_address - field_allocation_stack_address
                : field_allocation_stack_address - shallow_address;
            EXPECT_LE(difference, 256u);
        }
    }
    EXPECT_EQ(live_allocations, 0u);
}

TEST(TemplateCatalog, DeepVariantGeometryRetainsBindingLimitsScopesAndErrorPaths) {
    auto input = [](const char* field, unsigned expression_depth) {
        std::string expression = std::string("[item:") + field + "]";
        for (unsigned i = 0; i < expression_depth; ++i)
            expression = "[expr:" + expression + "]";
        std::string node = R"({"type":"box","height":20,"width":")" + expression + R"(%",)"
            R"("style":{"background":"[item:metric.title]"}})";
        node = R"({"type":"overlay","height":20,"children":[)" + node + "]}";
        for (unsigned i = 0; i < 3; ++i)
            node = R"({"type":"column","children":[)" + node + "]}";
        node = R"({"type":"repeat","source":"[health:metrics]","as":"metric","item":)" + node + "}";
        node = R"({"type":"column","height":"fill","scroll":"vertical","children":[)" + node + "]}";
        node = R"({"type":"column","children":[)" + node + "]}";
        const std::string base = R"({"type":"column","children":[{"type":"label","text":"Base"}]})";
        return catalog(definition("first", base) + "," +
            R"({"id":"deep","name":"Deep","view":)" + base +
            R"(,"variants":[{"min_width":520,"view":)" + node + "}]}");
    };
    TemplateCatalogError error;
    ASSERT_TRUE(prepared(input("metric.value", 5), &error)) << error.code << ": " << error.message;
    for (const auto& invalid : {
             std::make_pair(input("metric.missing", 5), "invalid_item_field"),
             std::make_pair(input("other.value", 5), "invalid_binding"),
             std::make_pair(input("metric.value", 6), "invalid_binding")}) {
        EXPECT_FALSE(prepared(invalid.first, &error));
        EXPECT_STREQ(error.code, invalid.second);
        EXPECT_STREQ(error.template_id, "deep");
        EXPECT_STREQ(error.path, "$.templates[1].variants[0].view.children[0].children[0].item"
                                 ".children[0].children[0].children[0].children[0].width");
    }
}

TEST(TemplateCatalog, RepeatAndItemScopeValidation) {
    const std::string repeat = R"({"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"label","text":"[item:metric.title]","style":{"text_color":"[item:metric.value|#000000]"}}})";
    for (unsigned count : {4u, 5u}) {
        std::string children;
        for (unsigned i = 0; i < count; ++i) {
            if (i) children += ',';
            children += repeat;
        }
        EXPECT_EQ(prepared(catalog(definition("x", R"({"type":"column","children":[)" + children + "]}"))), count == 4);
    }
    TemplateCatalogError error;
    EXPECT_FALSE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"label","text":"[item:metric.title]"}]})")), &error));
    EXPECT_STREQ(error.code, "invalid_binding");
    EXPECT_STREQ(error.path, "$.templates[0].view.children[0].text");
    EXPECT_STREQ(error.template_id, "x");
    EXPECT_FALSE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"repeat","source":"[pad:pads]","as":"pad","item":{"type":"label","text":"[item:pad.name]"}}]})")), &error));
    EXPECT_STREQ(error.code, "invalid_item_field");
    EXPECT_STREQ(error.path, "$.templates[0].view.children[0].item.text");
}

TEST(TemplateCatalog, ExternalCollectionDefinitionsRequireBoundedTypedStableIds) {
    const std::string repeat = R"({"type":"repeat","source":{"source":"weather","path":"hourly","layout":"parallel","window":{"from":"current.time","count":6},"fields":{"id":{"path":"time","type":"string"},"temperature":{"path":"temperature_2m","type":"number"}}},"as":"hour","item":{"type":"label","text":"[item:hour.temperature]"}})";
    const std::string entry = R"({"id":"external","name":"External","view":{"type":"column","children":[)" +
        repeat + R"(]}})";
    EXPECT_TRUE(prepared(catalog(entry)));

    std::string no_id = repeat;
    no_id.replace(no_id.find(R"("id":{"path":"time","type":"string"},)"),
                  strlen(R"("id":{"path":"time","type":"string"},)"), "");
    EXPECT_FALSE(prepared(catalog(R"({"id":"external","name":"External","view":{"type":"column","children":[)" +
                                  no_id + R"(]}})")));

    std::string oversized = repeat;
    oversized.replace(oversized.find(R"("count":6)"), strlen(R"("count":6)"), R"("count":21)");
    EXPECT_FALSE(prepared(catalog(R"({"id":"external","name":"External","view":{"type":"column","children":[)" +
                                  oversized + R"(]}})")));

    std::string integer = repeat;
    integer.replace(integer.find(R"("from":"current.time")"), strlen(R"("from":"current.time")"),
                    R"("from":"current.time","order_by":"time")");
    integer.replace(integer.find(R"("id":{"path":"time","type":"string"})"),
                    strlen(R"("id":{"path":"time","type":"string"})"),
                    R"("id":{"path":"key","type":"integer"},"time":{"path":"time","type":"integer"})");
    const auto wrap = [](const std::string& value) {
        return catalog(R"({"id":"external","name":"External","view":{"type":"column","children":[)" +
                       value + R"(]}})");
    };
    EXPECT_TRUE(prepared(wrap(integer)));
    std::string invalid = integer;
    invalid.replace(invalid.find(R"("order_by":"time")"), strlen(R"("order_by":"time")"),
                    R"("order_by":"temperature")");
    EXPECT_FALSE(prepared(wrap(invalid)));
    invalid = integer;
    invalid.replace(invalid.find(R"(,"order_by":"time")"), strlen(R"(,"order_by":"time")"), "");
    EXPECT_FALSE(prepared(wrap(invalid)));
    invalid = integer;
    invalid.replace(invalid.find(R"("time":{"path":"time","type":"integer"})"),
                    strlen(R"("time":{"path":"time","type":"integer"})"),
                    R"("time":{"path":"time","type":"integer","optional":true})");
    EXPECT_FALSE(prepared(wrap(invalid)));
}

TEST(TemplateCatalog, NestedRepeatsValidateAndVisitAncestorScopes) {
    const std::string nested =
        R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"column","children":[{"type":"repeat","source":"[item:metric.events]","as":"event","item":{"type":"label","text":"[item:metric.title] [item:event.title]"}}]}}]})";
    TemplateCatalogError error;
    const std::string input = catalog(definition("nested", nested));
    TemplateCatalog* prepared_catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(prepared_catalog, nullptr) << error.code << ": " << error.message << " " << error.path;
    const auto* template_def = template_catalog_find(prepared_catalog, "nested");
    ASSERT_NE(template_def, nullptr);
    bool found_nested_scope = false;
    ASSERT_TRUE(template_catalog_visit_bindings(prepared_catalog, template_def,
        [](const char*, const ListSourceDescriptor*, const ItemBindingScopeSpec* scopes,
           const char* path, void* context) {
            if (strstr(path, ".item.text") && scopes && scopes->previous &&
                !strcmp(scopes->name, "event") && !strcmp(scopes->previous->name, "metric"))
                *static_cast<bool*>(context) = true;
        }, &found_nested_scope));
    EXPECT_TRUE(found_nested_scope);
    template_catalog_destroy(prepared_catalog);

    const std::string scalar_source =
        R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"repeat","source":"[item:metric.title]","as":"event","item":{"type":"label","text":"[item:event.title]"}}}]})";
    EXPECT_FALSE(prepared(catalog(definition("nested", scalar_source)), &error));
    EXPECT_STREQ(error.code, "invalid_source");

    for (const char* source : {"[expr:[expr:[item:metric.events]]]",
                               "[item:other.events]", "[item:metric.events;%.0f]"}) {
        std::string invalid_source = nested;
        const size_t start = invalid_source.find("[item:metric.events]");
        invalid_source.replace(start, strlen("[item:metric.events]"), source);
        EXPECT_FALSE(prepared(catalog(definition("nested", invalid_source)), &error)) << source;
        EXPECT_STREQ(error.path, "$.templates[0].view.children[0].item.children[0].source");
    }

    const std::string unknown_ancestor =
        R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"repeat","source":"[item:metric.events]","as":"event","item":{"type":"label","text":"[item:other.title]"}}}]})";
    EXPECT_FALSE(prepared(catalog(definition("nested", unknown_ancestor)), &error));
    EXPECT_STREQ(error.code, "invalid_binding");

    const std::string duplicate_scope =
        R"({"type":"column","children":[{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"repeat","source":"[item:metric.events]","as":"metric","item":{"type":"label","text":"[item:metric.title]"}}}]})";
    EXPECT_FALSE(prepared(catalog(definition("nested", duplicate_scope)), &error));
    EXPECT_STREQ(error.code, "invalid_property");
}

TEST(TemplateCatalog, VisitsReferencedPropertiesAndValidatesComposedAliases) {
    const std::string node = R"({"type":"column","children":[{"type":"label","text":"[pad:header]"},{"type":"repeat","source":"[health:metrics]","as":"metric","item":{"type":"label","text":"[expr:[pad:metric];%.0f]","style":{"background":"[pad:color]","border_color":"[item:metric.title]","text_color":"[item:metric.unit]"}}}]})";
    const std::string unused = R"({"type":"column","children":[{"type":"label","text":"[pad:missing]"}]})";
    const std::string input = catalog(definition("used", node) + "," + definition("unused", unused));
    TemplateCatalogError error;
    TemplateCatalog* prepared_catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(prepared_catalog, nullptr) << error.message;
    const TemplateDefinition* used = template_catalog_find(prepared_catalog, "used");
    ASSERT_NE(used, nullptr);
    EXPECT_EQ(template_catalog_find(prepared_catalog, "missing"), nullptr);

    struct Seen {
        std::vector<std::string> paths;
        std::vector<const ListSourceDescriptor*> sources;
        std::vector<std::string> scopes;
    } seen;
    ASSERT_TRUE(template_catalog_visit_bindings(prepared_catalog, used,
        [](const char*, const ListSourceDescriptor* source, const ItemBindingScopeSpec* item_scopes,
           const char* path, void* opaque) {
            auto& result = *static_cast<Seen*>(opaque);
            result.paths.emplace_back(path);
            result.sources.push_back(source);
            result.scopes.emplace_back(item_scopes ? item_scopes->name : "");
        }, &seen));
    ASSERT_EQ(seen.paths.size(), 5u);
    EXPECT_EQ(seen.paths[0], "$.templates[0].view.children[0].text");
    EXPECT_EQ(seen.paths[1], "$.templates[0].view.children[1].item.text");
    EXPECT_EQ(seen.paths[2], "$.templates[0].view.children[1].item.style.background");
    EXPECT_EQ(seen.paths[3], "$.templates[0].view.children[1].item.style.border_color");
    EXPECT_EQ(seen.paths[4], "$.templates[0].view.children[1].item.style.text_color");
    EXPECT_EQ(seen.sources[0], nullptr);
    EXPECT_EQ(seen.sources[1], list_source_find("[health:metrics]"));
    EXPECT_EQ(seen.scopes[0], "");
    EXPECT_EQ(seen.scopes[1], "metric");

    JsonDocument inherited;
    ASSERT_EQ(deserializeJson(inherited, R"({"bindings":{"header":"Ready","metric":"[pad:inner]","inner":"[item:metric.value|0]","color":"[item:metric.title]"}})"), DeserializationError::Ok);
    JsonDocument good;
    ASSERT_EQ(deserializeJson(good, R"({"bindings":{}})"), DeserializationError::Ok);
    PadComposedContext good_context;
    ASSERT_EQ(pad_compose_context(good.as<JsonObjectConst>(), inherited.as<JsonObjectConst>(), good_context), nullptr);
    EXPECT_TRUE(template_catalog_validate_consumer(prepared_catalog, used, good_context, &error)) << error.message;
    EXPECT_TRUE(template_catalog_validate_consumer_bindings(prepared_catalog, used,
        good_context.bindings, good_context.binding_count, &error)) << error.message;
    JsonDocument bad;
    ASSERT_EQ(deserializeJson(bad, R"({"bindings":{"color":"[item:metric.unknown]"}})"), DeserializationError::Ok);
    PadComposedContext bad_context;
    ASSERT_EQ(pad_compose_context(bad.as<JsonObjectConst>(), inherited.as<JsonObjectConst>(), bad_context), nullptr);
    EXPECT_FALSE(template_catalog_validate_consumer(prepared_catalog, used, bad_context, &error));
    EXPECT_STREQ(error.code, "invalid_item_field");
    EXPECT_STREQ(error.path, "$.templates[0].view.children[1].item.style.background");
    EXPECT_FALSE(template_catalog_validate_consumer_bindings(prepared_catalog, used,
        bad_context.bindings, bad_context.binding_count, &error));
    EXPECT_STREQ(error.path, "$.templates[0].view.children[1].item.style.background");
    EXPECT_FALSE(template_catalog_validate_consumer_bindings(prepared_catalog, used, nullptr, 1, &error));
    EXPECT_STREQ(error.code, "invalid_binding");
    EXPECT_TRUE(template_catalog_validate_consumer(prepared_catalog, used, good_context, &error));
    EXPECT_FALSE(template_catalog_validate_consumer(prepared_catalog,
        template_catalog_find(prepared_catalog, "unused"), good_context, &error));
    EXPECT_STREQ(error.code, "invalid_binding");
    template_catalog_destroy(prepared_catalog);
}

TEST(TemplateCatalog, ConsumerRejectsAliasCyclesAndItemOutsideRepeat) {
    const std::string input = catalog(definition("x",
        R"({"type":"column","children":[{"type":"label","text":"[pad:a]"}]})"));
    TemplateCatalogError error;
    TemplateCatalog* prepared_catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(prepared_catalog, nullptr);
    const TemplateDefinition* definition = template_catalog_find(prepared_catalog, "x");
    for (const char* json : {R"({"bindings":{"a":"[pad:b]","b":"[pad:a]"}})",
                             R"({"bindings":{"a":"[item:title]"}})",
                             R"({"bindings":{"a":"[pad:missing|fallback]"}})"}) {
        JsonDocument pad;
        ASSERT_EQ(deserializeJson(pad, json), DeserializationError::Ok);
        PadComposedContext context;
        ASSERT_EQ(pad_compose_context(pad.as<JsonObjectConst>(), JsonObjectConst(), context), nullptr);
        EXPECT_FALSE(template_catalog_validate_consumer(prepared_catalog, definition, context, &error)) << json;
        EXPECT_STREQ(error.code, "invalid_binding");
    }
    template_catalog_destroy(prepared_catalog);
}

TEST(TemplateCatalog, ReferencedConsumersVisitTheirOwnResourcesOnly) {
    const std::string input = catalog(
        definition("visible", R"({"type":"column","children":[{"type":"label","text":"[pad:topic]"}]})") + "," +
        definition("hidden", R"({"type":"column","children":[{"type":"label","text":"[expr:[pad:topic]]"}]})") + "," +
        definition("unused", R"({"type":"column","children":[{"type":"label","text":"[ha:sensor.unused]"}]})"));
    TemplateCatalogError error;
    TemplateCatalog* prepared_catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(prepared_catalog, nullptr) << error.message;
    std::vector<std::string> entities;
    for (const auto& consumer : {std::pair<const char*, const char*>{"visible", "[ha:sensor.visible]"},
                                 {"hidden", "[ha:sensor.hidden]"}}) {
        JsonDocument pad;
        pad["bindings"]["topic"] = consumer.second;
        PadComposedContext context;
        ASSERT_EQ(pad_compose_context(pad.as<JsonObjectConst>(), JsonObjectConst(), context), nullptr);
        const TemplateDefinition* definition = template_catalog_find(prepared_catalog, consumer.first);
        ASSERT_NE(definition, nullptr);
        ASSERT_TRUE(template_catalog_validate_consumer(prepared_catalog, definition, context, &error));
        PadBindingScope scope(context.bindings, context.binding_count);
        ASSERT_TRUE(template_catalog_visit_bindings(prepared_catalog, definition,
            [](const char* value, const ListSourceDescriptor*, const ItemBindingScopeSpec*,
               const char*, void* context) {
                binding_template_visit_tokens(value,
                    [](const char* scheme, size_t length, const char* params, void* nested) {
                        if (length == 2 && !strncmp(scheme, "ha", length)) {
                            const size_t entity_length = strcspn(params, ";");
                            static_cast<std::vector<std::string>*>(nested)->emplace_back(
                                params, entity_length);
                        }
                    }, context);
            }, &entities));
    }
    EXPECT_EQ(entities, (std::vector<std::string>{"sensor.visible", "sensor.hidden"}));
    template_catalog_destroy(prepared_catalog);
}

TEST(TemplateCatalog, SchemaAndPropertyValidation) {
    TemplateCatalogError error;
    EXPECT_FALSE(prepared(catalog(definition("", tree(3))), &error));
    EXPECT_STREQ(error.code, "invalid_id");
    EXPECT_FALSE(prepared(catalog(definition("bad id", tree(3))), &error));
    EXPECT_STREQ(error.code, "invalid_id");
    EXPECT_FALSE(prepared(R"({"schema":2,"templates":[{"id":"x","name":"","view":{"type":"column","children":[{"type":"label","text":"x"}]}}]})", &error));
    EXPECT_FALSE(prepared(R"({"schema":1,"templates":[]})", &error));
    EXPECT_STREQ(error.code, "unsupported_schema");
    EXPECT_FALSE(prepared(R"({"schema":2,"templates":[],"unexpected":1})", &error));
    EXPECT_STREQ(error.code, "invalid_property");
    EXPECT_STREQ(error.path, "$.unexpected");
    EXPECT_FALSE(prepared(R"({"schema":2,"templates":[],"a.b":1})", &error));
    EXPECT_STREQ(error.path, "$[\"a.b\"]");
    EXPECT_FALSE(prepared(catalog(definition("x", tree(3)) + "," + definition("x", tree(3))), &error));
    EXPECT_STREQ(error.code, "duplicate_id");
    EXPECT_FALSE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"label","text":"[health:not_a_key]"}]})")), &error));
    EXPECT_STREQ(error.code, "invalid_binding");
    EXPECT_FALSE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"label","text":"[unknown:key]"}]})")), &error));
    EXPECT_STREQ(error.code, "invalid_binding");
    for (const char* type : {"flex", "grid"}) {
        std::string unsupported = "{\"type\":\"" + std::string(type) +
            "\",\"children\":[{\"type\":\"label\",\"text\":\"x\"}]}";
        EXPECT_FALSE(prepared(catalog(definition("x", unsupported)), &error)) << type;
        EXPECT_STREQ(error.code, "invalid_property");
    }
    EXPECT_TRUE(prepared(catalog(definition("x", R"({"type":"column","children":[{"type":"label","text":"ok","height":"fill"}]})")), &error)) << error.message;
    EXPECT_FALSE(prepared(catalog(definition("x", R"({"type":"row","children":[{"type":"label","text":"ok","height":"fill"}]})")), &error));
    EXPECT_STREQ(error.code, "invalid_layout");
}

TEST(TemplateCatalog, ResponsiveVariantsAreOrderedInclusiveAndHaveFallback) {
    const std::string input = catalog(
        R"({"id":"responsive","name":"Responsive","view":{"type":"column","children":[{"type":"label","text":"base"}]},"variants":[)"
        R"({"min_width":140,"min_height":60,"view":{"type":"column","children":[{"type":"label","text":"wide"}]}},)"
        R"({"min_width":100,"view":{"type":"column","children":[{"type":"label","text":"medium"}]}}]})");
    TemplateCatalogError error;
    TemplateCatalog* prepared_catalog = template_catalog_prepare(input.data(), input.size(), &error);
    ASSERT_NE(prepared_catalog, nullptr) << error.message << " " << error.path;
    const TemplateDefinition* definition = template_catalog_find(prepared_catalog, "responsive");
    ASSERT_NE(definition, nullptr);
    ASSERT_EQ(definition->variant_count, 2u);
    const auto text_at = [&](int width, int height) {
        const uint16_t root = template_catalog_select_view(definition, width, height);
        const auto* node = template_catalog_node(prepared_catalog, root);
        if (!node || !node->child_count) return "";
        return template_catalog_node(prepared_catalog, node->children[0])->text;
    };
    EXPECT_STREQ(text_at(99, 80), "base");
    EXPECT_STREQ(text_at(100, 80), "medium");
    EXPECT_STREQ(text_at(139, 80), "medium");
    EXPECT_STREQ(text_at(140, 59), "medium");
    EXPECT_STREQ(text_at(140, 60), "wide");
    EXPECT_STREQ(text_at(141, 61), "wide");
    template_catalog_destroy(prepared_catalog);
}

TEST(TemplateCatalog, VisibilityAndOverflowPropertiesRejectAmbiguousValues) {
    for (const char* overflow : {"wrap", "clip", "ellipsis"}) {
        const std::string node = R"({"type":"column","children":[{"type":"label","text":"value","overflow":")" +
            std::string(overflow) + R"("}]})";
        EXPECT_TRUE(prepared(catalog(definition("x", node)))) << overflow;
    }
    for (const char* visibility : {"hidden", "collapsed"}) {
        const std::string node = R"({"type":"column","children":[{"type":"label","text":"value","visible_if":"[var:visible]","visibility":")" +
            std::string(visibility) + R"("}]})";
        EXPECT_TRUE(prepared(catalog(definition("x", node)))) << visibility;
    }
    for (const char* node : {
             R"({"type":"column","children":[{"type":"label","text":"x","overflow":"truncate"}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","visibility":"collapsed"}]})",
             R"({"type":"column","children":[{"type":"label","text":"x","visible_if":"[var:visible]","visibility":"shown"}]})",
             R"({"type":"column","children":[{"type":"box","height":2,"overflow":"clip"}]})"}) {
        TemplateCatalogError error;
        EXPECT_FALSE(prepared(catalog(definition("x", node)), &error)) << node;
        EXPECT_STREQ(error.path, strstr(node, "overflow") ? "$.templates[0].view.children[0].overflow" :
                     "$.templates[0].view.children[0].visibility");
    }
    const std::string base =
        R"({"id":"x","name":"X","view":{"type":"column","children":[{"type":"label","text":"base"}]},"variants":[)";
    for (const std::string& variants : {
             std::string(R"({"min_width":0,"min_height":0,"view":{"type":"column","children":[{"type":"label","text":"x"}]}})"),
             std::string(R"({"min_width":10,"view":{"type":"column","children":[{"type":"label","text":"x"}]}},{"min_width":10,"view":{"type":"column","children":[{"type":"label","text":"y"}]}})")}) {
        EXPECT_FALSE(prepared("{\"schema\":2,\"templates\":[" + base + variants + "]}]}")) << variants;
    }
}

TEST(TemplateCatalog, StrictJsonRejectsNonstandardAndTrailingInput) {
    EXPECT_TRUE(valid(R"({"a":[true,false,null,-12.5e+2],"a":"duplicate keys"})"));
    for (const char* input : {"{'a':1}", "{a:1}", "{\"a\":1,}", "[1,]",
                              "01", "1.", "1e", "true false", "{} // comment",
                              "\"bad\\x20\"", "\"line\nbreak\""}) {
        TemplateCatalogError error;
        EXPECT_FALSE(valid(input, &error)) << input;
        EXPECT_STREQ(error.code, "invalid_json");
    }
}

TEST(TemplateCatalog, RejectsInvalidUnicodeAndEmbeddedNul) {
    EXPECT_TRUE(valid(R"({"name":"\uD83D\uDE00"})"));
    for (const std::string& input : {
             std::string("\"a\0b\"", 5), std::string("\"\xc0\x80\"", 4),
             std::string("\"\xed\xa0\x80\"", 5), std::string("\"\xf4\x90\x80\x80\"", 6),
             std::string(R"("\u0000")"), std::string(R"("\ud800")"),
             std::string(R"("\udc00")")}) {
        TemplateCatalogError error;
        EXPECT_FALSE(valid(input, &error));
        EXPECT_STREQ(error.code, "invalid_utf8");
    }
}

TEST(TemplateCatalog, InputAndJsonNestingBoundaries) {
    const std::string maximum = "\"" + std::string(TEMPLATE_CATALOG_MAX_BYTES - 2, 'x') + "\"";
    EXPECT_TRUE(valid(maximum));
    TemplateCatalogError error;
    EXPECT_FALSE(valid(maximum + " ", &error));
    EXPECT_STREQ(error.code, "input_limit");
    const std::string empty = R"({"schema":2,"templates":[]})";
    EXPECT_TRUE(prepared(empty + std::string(TEMPLATE_CATALOG_MAX_BYTES - empty.size(), ' ')));
    EXPECT_FALSE(prepared(empty + std::string(TEMPLATE_CATALOG_MAX_BYTES - empty.size() + 1, ' '), &error));
    EXPECT_STREQ(error.code, "input_limit");

    for (unsigned depth : {24u, 25u}) {
        const std::string input = std::string(depth, '[') + "0" + std::string(depth, ']');
        JsonDocument document;
        const auto result = deserializeJson(document, input.data(), input.size(),
                                            DeserializationOption::NestingLimit(24));
        EXPECT_EQ(valid(input), depth == 24);
        EXPECT_EQ(result == DeserializationError::Ok, depth == 24);
    }
}
