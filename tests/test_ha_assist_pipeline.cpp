#include "ha_assist_pipeline.h"
#include "ha_assist_audio_queue.h"
#include "ha_media_http.h"
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <thread>

namespace {
using namespace ha_assist_pipeline;

TEST(HaAssistPipeline, AudioQueueRetainsOrderedAudioAndRefusesOverflow) {
    auto queue = std::unique_ptr<HaAssistAudioQueue>(new HaAssistAudioQueue);
    constexpr uint32_t capacity = HaAssistAudioQueue::capacity;
    EXPECT_EQ(capacity * HaAssistAudioQueue::frames_per_block * 1000 / 48000, 5120u);
    uint8_t output[HaAssistAudioQueue::frames_per_block * 2];
    EXPECT_EQ(queue->pop(output), 0);
    for (uint32_t i = 0; i < capacity; ++i) {
        uint8_t* block = queue->reserve();
        ASSERT_NE(block, nullptr);
        memset(block, i & 0xff, sizeof(output));
        block[0] = i & 0xff;
        block[1] = i >> 8;
        queue->commit(HaAssistAudioQueue::frames_per_block);
    }
    EXPECT_EQ(queue->reserve(), nullptr);
    for (uint32_t i = 0; i < 64; ++i) {
        ASSERT_EQ(queue->pop(output), HaAssistAudioQueue::frames_per_block);
        EXPECT_EQ(output[0] | (output[1] << 8), i);
        EXPECT_EQ(output[sizeof(output) - 1], i & 0xff);
    }
    for (uint32_t i = capacity; i < capacity + 64; ++i) {
        uint8_t* block = queue->reserve();
        ASSERT_NE(block, nullptr);
        memset(block, i & 0xff, sizeof(output));
        block[0] = i & 0xff;
        block[1] = i >> 8;
        queue->commit(HaAssistAudioQueue::frames_per_block);
    }
    for (uint32_t i = 64; i < capacity + 64; ++i) {
        ASSERT_EQ(queue->pop(output), HaAssistAudioQueue::frames_per_block);
        EXPECT_EQ(output[0] | (output[1] << 8), i);
        EXPECT_EQ(output[sizeof(output) - 1], i & 0xff);
    }
    EXPECT_EQ(queue->pop(output), 0);
}

TEST(HaAssistPipeline, AudioQueuePublishesBlocksAcrossTasks) {
    auto queue = std::unique_ptr<HaAssistAudioQueue>(new HaAssistAudioQueue);
    constexpr uint32_t count = 10000;
    std::thread producer([&] {
        for (uint32_t i = 0; i < count; ++i) {
            uint8_t* block;
            while (!(block = queue->reserve())) std::this_thread::yield();
            block[0] = i & 0xff;
            block[1] = (i >> 8) & 0xff;
            queue->commit(1);
        }
    });
    uint8_t output[2];
    bool ordered = true;
    for (uint32_t i = 0; i < count; ++i) {
        while (!queue->pop(output)) std::this_thread::yield();
        if ((output[0] | (output[1] << 8)) != static_cast<int>(i)) ordered = false;
    }
    producer.join();
    EXPECT_TRUE(ordered);
}

Send receive(Run& run, const char* message, uint32_t now = 1) {
    JsonDocument doc;
    EXPECT_FALSE(deserializeJson(doc, message));
    return run.receive(doc.as<JsonObjectConst>(), now);
}

void start(Run& run) {
    run.view.session = 27;
    EXPECT_EQ(receive(run, R"({"type":"auth_required"})"), Send::Auth);
    EXPECT_EQ(receive(run, R"({"type":"auth_ok"})"), Send::Run);
    receive(run, R"({"type":"result","success":true,"id":27})");
    receive(run, R"({"type":"event","id":27,"event":{"type":"run-start","data":{"runner_data":{"stt_binary_handler_id":9}}}})");
    ASSERT_EQ(run.handler, 9);
    EXPECT_FALSE(run.end_audio);
}

TEST(HaAssistPipeline, TextRunEndsAudioWithOrWithoutVad) {
    for (const bool vad : {false, true}) {
        ha_assist_pipeline::Run run;
        start(run);
        if (vad) {
            receive(run, R"({"type":"event","id":27,"event":{"type":"stt-vad-end","data":{"timestamp":30}}})");
            EXPECT_TRUE(run.end_audio);
            EXPECT_EQ(run.view.phase, HaAssistPhase::Thinking);
        }
        receive(run, R"({"type":"event","id":27,"event":{"type":"stt-end","data":{"stt_output":{"text":"Front door?"}}}})");
        EXPECT_TRUE(run.end_audio);
        EXPECT_EQ(run.view.phase, HaAssistPhase::Thinking);
        EXPECT_STREQ(run.view.transcript, "Front door?");
        receive(run, R"({"type":"event","id":26,"event":{"type":"error","data":{"code":"timeout"}}})");
        receive(run, R"({"type":"event","id":27,"event":{"type":"intent-end","data":{"intent_output":{"conversation_id":"abc","response":{"speech":{"plain":{"speech":"It's closed."}}}}}}})");
        receive(run, R"({"type":"event","id":27,"event":{"type":"run-end"}})", 100);
        EXPECT_FALSE(run.finished(349));
        EXPECT_TRUE(run.finished(350));
        EXPECT_EQ(run.error, nullptr);
        EXPECT_TRUE(run.intent_finished);
        EXPECT_STREQ(run.conversation_id, "abc");
        EXPECT_STREQ(run.view.response, "It's closed.");
    }
}

TEST(HaAssistPipeline, TimeoutAfterRunEndIsNotSuccess) {
    ha_assist_pipeline::Run run;
    start(run);
    receive(run, R"({"type":"event","id":27,"event":{"type":"run-end"}})", 100);
    EXPECT_FALSE(run.finished(100));
    EXPECT_EQ(receive(run, R"({"type":"event","id":27,"event":{"type":"error","data":{"code":"timeout"}}})", 101),
              Send::Nothing);
    EXPECT_TRUE(run.finished(101));
    EXPECT_STREQ(run.error, "Home Assistant Assist timed out.");
}

TEST(HaAssistPipeline, NativePcmAndFiveMinuteConversationContext) {
    Context context;
    constexpr uint32_t success = UINT32_MAX - 10;
    context.remember("abc", success);
    JsonDocument doc;
    build_request(doc, 1, false, 48000, context.recent(success + 299999, ""), "");
    EXPECT_EQ(doc["input"]["sample_rate"].as<int>(), 48000);
    EXPECT_STREQ(doc["start_stage"].as<const char*>(), "stt");
    EXPECT_STREQ(doc["end_stage"].as<const char*>(), "intent");
    EXPECT_EQ(doc["timeout"].as<int>(), 90);
    EXPECT_STREQ(doc["conversation_id"].as<const char*>(), "abc");
    EXPECT_TRUE(doc["pipeline"].isNull());
    doc.clear();
    build_request(doc, 2, true, 16000, context.recent(success + 300000, ""), "");
    EXPECT_EQ(doc["input"]["sample_rate"].as<int>(), 16000);
    EXPECT_STREQ(doc["end_stage"].as<const char*>(), "tts");
    EXPECT_TRUE(doc["conversation_id"].isNull());
    const int16_t stereo[]{123, 0x2710, 456, -2};
    const int16_t mono[]{0x2710, -2};
    const uint8_t expected[]{0x10, 0x27, 0xfe, 0xff};
    uint8_t bytes[4];
    pack_mono(bytes, stereo, 2, 2, 1);
    EXPECT_EQ(memcmp(bytes, expected, sizeof(bytes)), 0);
    pack_mono(bytes, mono, 2, 1, 1);
    EXPECT_EQ(memcmp(bytes, expected, sizeof(bytes)), 0);
    const uint8_t expected_left[]{0x7b, 0x00, 0xc8, 0x01};
    pack_mono(bytes, stereo, 2, 2, 0);
    EXPECT_EQ(memcmp(bytes, expected_left, sizeof(bytes)), 0);
}

TEST(HaAssistPipeline, SelectsPipelineAndClearsContextWhenItChanges) {
    Context context;
    EXPECT_EQ(context.recent(100, ""), nullptr);
    context.remember("default-conversation", 100);
    EXPECT_STREQ(context.recent(101, ""), "default-conversation");
    EXPECT_EQ(context.recent(102, "pipeline-1"), nullptr);
    context.remember("other-conversation", 102);
    JsonDocument doc;
    build_request(doc, 3, true, 16000, context.recent(103, "pipeline-1"), "pipeline-1");
    EXPECT_STREQ(doc["pipeline"], "pipeline-1");
    EXPECT_STREQ(doc["conversation_id"], "other-conversation");
    EXPECT_EQ(context.recent(104, ""), nullptr);
    EXPECT_EQ(context.recent(105, "pipeline-1"), nullptr);
}

TEST(HaAssistPipeline, TruncatesWithoutSplittingUtf8AndRejectsInterruptedEpoch) {
    ha_assist_pipeline::Run run;
    start(run);
    const std::string text = std::string(1023, 'a') + "\xc3\xa9";
    JsonDocument doc;
    ASSERT_FALSE(deserializeJson(doc,
        R"({"type":"event","id":27,"event":{"type":"stt-end","data":{"stt_output":{"text":""}}}})"));
    doc["event"]["data"]["stt_output"]["text"] = text.c_str();
    run.receive(doc.as<JsonObjectConst>(), 1);
    EXPECT_TRUE(run.view.transcript_truncated);
    EXPECT_EQ(strlen(run.view.transcript), 1023u);
    EXPECT_TRUE(current(10, 10, false, true));
    EXPECT_FALSE(current(10, 10, true, true));
    EXPECT_FALSE(current(10, 12, false, true));
}

TEST(HaAssistPipeline, SpeechUsesEarlyOrFinalUrlAndKeepsAnswerOnFailure) {
    ha_assist_pipeline::Run run;
    run.speak = true;
    run.view.session = 27;
    receive(run, R"({"type":"result","success":true,"id":27})");
    receive(run, R"({"type":"event","id":27,"event":{"type":"run-start","data":{"runner_data":{"stt_binary_handler_id":9},"tts_output":{"url":"/api/tts_proxy/early","mime_type":"audio/mpeg"}}}})");
    receive(run, R"({"type":"event","id":27,"event":{"type":"intent-end","data":{"intent_output":{"response":{"speech":{"plain":{"speech":"It's closed."}}}}}}})");
    EXPECT_TRUE(run.view.awaiting_speech);
    receive(run, R"({"type":"event","id":27,"event":{"type":"tts-end","data":{"tts_output":{"mime_type":"audio/mpeg"}}}})");
    EXPECT_STREQ(run.tts_url, "/api/tts_proxy/early");
    receive(run, R"({"type":"event","id":27,"event":{"type":"tts-end","data":{"tts_output":{"url":"http://ha.local:8123/api/tts_proxy/final","mime_type":"audio/mpeg"}}}})");
    EXPECT_STREQ(tts_path(run.tts_url), "/api/tts_proxy/final");
    receive(run, R"({"type":"event","id":27,"event":{"type":"error","data":{"code":"tts-not-supported"}}})");
    EXPECT_NE(run.speech_warning, nullptr);
    EXPECT_EQ(run.error, nullptr);
    EXPECT_STREQ(run.view.response, "It's closed.");
}

TEST(HaAssistPipeline, TtsUrlUsesOnlyASafePathAndMimeIsMp3) {
    EXPECT_STREQ(tts_path("/api/tts_proxy/short?token=abc"), "/api/tts_proxy/short?token=abc");
    // HA's internal_url may differ from the configured origin; only the path is kept.
    EXPECT_STREQ(tts_path("http://homeassistant.local:8123/api/tts_proxy/x"), "/api/tts_proxy/x");
    EXPECT_STREQ(tts_path("HTTPS://ha.example/api/tts_proxy/x"), "/api/tts_proxy/x");
    for (const auto* url : {"", "//else/api/tts_proxy/x", "http://ha", "http://ha//else/x",
                            "ftp://ha/api/tts_proxy/x", "/api/tts_proxy/x#frag",
                            "/api/tts_proxy/x\r\nHost: elsewhere"})
        EXPECT_EQ(tts_path(url), nullptr) << url;
    EXPECT_TRUE(ha_media_mp3_mime("audio/mpeg"));
    EXPECT_TRUE(ha_media_mp3_mime("audio/mp3; charset=binary"));
    EXPECT_FALSE(ha_media_mp3_mime("audio/wav"));
    EXPECT_FALSE(ha_media_mp3_mime("audio/mpegurl"));
}

TEST(HaAssistPipeline, AcceptsBinaryMimeOnlyForSatelliteMp3Proxy) {
    const char* proxy = "/api/esphome/ffmpeg_proxy/device/clip.mp3";
    EXPECT_TRUE(ha_media_mp3_http_mime("application/octet-stream", proxy, true));
    EXPECT_TRUE(ha_media_mp3_http_mime("Application/Octet-Stream; charset=binary",
                                       "/api/esphome/ffmpeg_proxy/device/clip.mp3?token=x", true));
    EXPECT_FALSE(ha_media_mp3_http_mime("application/octet-stream", proxy, false));
    EXPECT_FALSE(ha_media_mp3_http_mime("application/octet-stream", "/api/tts_proxy/clip.mp3", true));
    EXPECT_FALSE(ha_media_mp3_http_mime("application/octet-stream", "/api/esphome/ffmpeg_proxy/device/clip.wav", true));
    EXPECT_FALSE(ha_media_mp3_http_mime("audio/wav", proxy, true));
    EXPECT_TRUE(ha_media_mp3_http_mime("audio/mpeg", "/api/tts_proxy/clip", false));
}
} // namespace
