#include <cstring>
#include <string>
#include <gtest/gtest.h>

#include "brew_template_dsl.h"

TEST(BrewTemplateDsl, ParsesSerializesAndRejectsOverflow) {
    const char* json = R"json({
        "v": 1,
        "name": "test_brew",
        "idle_instruction": "Tap Start to begin.",
        "done_instruction": "Brew complete.",
        "stages": [
            {"name": "Ready", "type": "manual", "target_time_s": 210},
            {"name": "Bloom", "type": "auto_time", "target_time_s": 45}
        ]
    })json";

    BrewTemplate* tmpl = nullptr;
    BrewStage* stages = nullptr;
    char error[80];
    ASSERT_EQ(brew_dsl_parse(json, std::strlen(json), &tmpl, &stages, error, sizeof(error)), BREW_DSL_OK);
    ASSERT_NE(tmpl, nullptr); ASSERT_NE(stages, nullptr);
    EXPECT_STREQ(tmpl->idle_instruction, "Tap Start to begin."); EXPECT_STREQ(tmpl->done_instruction, "Brew complete.");
    EXPECT_EQ(tmpl->stages[0].target_time_ms, 210000u); EXPECT_EQ(tmpl->stages[1].target_time_ms, 45000u);

    char serialized[1024];
    ASSERT_GT(brew_dsl_serialize(tmpl, serialized, sizeof(serialized)), 0);
    EXPECT_NE(std::strstr(serialized, "\"idle_instruction\""), nullptr); EXPECT_NE(std::strstr(serialized, "\"done_instruction\""), nullptr);
    EXPECT_NE(std::strstr(serialized, "\"target_time_s\":210"), nullptr); EXPECT_NE(std::strstr(serialized, "\"target_time_s\":45"), nullptr);
    EXPECT_EQ(std::strstr(serialized, "\"auto_time_s\""), nullptr);

    delete[] stages;
    delete tmpl;

    const char* oversized_time = R"json({
        "v": 1,
        "name": "bad_time",
        "stages": [{"name": "Wait", "type": "auto_time", "target_time_s": 4294968}]
    })json";
    tmpl = nullptr;
    stages = nullptr;
    EXPECT_EQ(brew_dsl_parse(oversized_time, std::strlen(oversized_time), &tmpl, &stages, error, sizeof(error)), BREW_DSL_ERR_TARGET_TIME);
    EXPECT_EQ(tmpl, nullptr); EXPECT_EQ(stages, nullptr);
}

TEST(BrewTemplateDsl, RoundTripsPlannedIntervalsAndFlowPolicy) {
    const char* json = R"({
        "v":1,"name":"visuals","stages":[
            {"name":"Legacy","type":"manual"},
            {"name":"Pour","type":"auto_time","target_weight":150,
             "weight_progress_start":50,"target_flow_rate":4,
             "flow_guidance":"until_weight_target","target_time_s":45}
        ]})";
    BrewTemplate* tmpl = nullptr;
    BrewStage* stages = nullptr;
    char error[96];
    ASSERT_EQ(brew_dsl_parse(json, strlen(json), &tmpl, &stages, error, sizeof(error)), BREW_DSL_OK);
    EXPECT_EQ(stages[0].flow_guidance, FLOW_GUIDANCE_STAGE);
    EXPECT_FLOAT_EQ(stages[0].weight_progress_start, 0);
    char serialized[1024];
    ASSERT_GT(brew_dsl_serialize(tmpl, serialized, sizeof(serialized)), 0);
    delete[] stages;
    delete tmpl;
    ASSERT_EQ(brew_dsl_parse(serialized, strlen(serialized), &tmpl, &stages, error, sizeof(error)), BREW_DSL_OK);
    EXPECT_FLOAT_EQ(stages[1].weight_progress_start, 50);
    EXPECT_FLOAT_EQ(stages[1].target_weight, 150);
    EXPECT_EQ(stages[1].flow_guidance, FLOW_GUIDANCE_UNTIL_WEIGHT_TARGET);
    delete[] stages;
    delete tmpl;
}

TEST(BrewTemplateDsl, RejectsInvalidIntervalsAndFlowGuidance) {
    struct Invalid {
        const char* fields;
        int error;
    };
    for (const Invalid& invalid : {
        Invalid{R"("weight_progress_start":-1,"target_weight":150)", BREW_DSL_ERR_WEIGHT_PROGRESS},
        Invalid{R"("weight_progress_start":150,"target_weight":150)", BREW_DSL_ERR_WEIGHT_PROGRESS},
        Invalid{R"("weight_progress_start":"50","target_weight":150)", BREW_DSL_ERR_WEIGHT_PROGRESS},
        Invalid{R"("weight_progress_start":50)", BREW_DSL_ERR_WEIGHT_PROGRESS},
        Invalid{R"("weight_progress_start":1e100,"target_weight":150)", BREW_DSL_ERR_WEIGHT_PROGRESS},
        Invalid{R"("flow_guidance":"unknown")", BREW_DSL_ERR_FLOW_GUIDANCE},
        Invalid{R"("flow_guidance":true)", BREW_DSL_ERR_FLOW_GUIDANCE},
        Invalid{R"("flow_guidance":"until_weight_target","target_weight":50)", BREW_DSL_ERR_FLOW_GUIDANCE},
        Invalid{R"("flow_guidance":"until_weight_target","target_weight":50,"target_flow_rate":0)", BREW_DSL_ERR_FLOW_GUIDANCE},
        Invalid{R"("flow_guidance":"until_weight_target","target_weight":"50","target_flow_rate":4)", BREW_DSL_ERR_FLOW_GUIDANCE},
        Invalid{R"("flow_guidance":"until_weight_target","target_weight":50,"target_flow_rate":1e100)", BREW_DSL_ERR_FLOW_GUIDANCE},
    }) {
        const std::string json = std::string(R"({"v":1,"name":"bad","stages":[{"name":"Pour","type":"manual",)") +
            invalid.fields + "}]}";
        BrewTemplate* tmpl = nullptr;
        BrewStage* stages = nullptr;
        char error[96];
        EXPECT_EQ(brew_dsl_parse(json.c_str(), json.size(), &tmpl, &stages, error, sizeof(error)), invalid.error)
            << invalid.fields;
        EXPECT_EQ(tmpl, nullptr);
        EXPECT_EQ(stages, nullptr);
        EXPECT_NE(error[0], '\0');
    }
}