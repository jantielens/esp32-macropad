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

TEST(HaAssistPipeline, FiveMinuteConversationContextAndPcm16) {
    Context context;
    EXPECT_EQ(context.recent(100), nullptr);
    constexpr uint32_t success = UINT32_MAX - 10;
    context.remember("abc", success);
    EXPECT_STREQ(context.recent(success + 299999), "abc");
    EXPECT_EQ(context.recent(success + 300000), nullptr);
    const int16_t samples[]{0x2710, -2};
    const uint8_t expected[]{0x10, 0x27, 0xfe, 0xff};
    uint8_t bytes[4];
    pack_pcm16(bytes, samples, 2);
    EXPECT_EQ(memcmp(bytes, expected, sizeof(bytes)), 0);
}

TEST(HaAssistPipeline, RejectsInterruptedEpoch) {
    EXPECT_TRUE(current(10, 10, false, true));
    EXPECT_FALSE(current(10, 10, true, true));
    EXPECT_FALSE(current(10, 12, false, true));
}

TEST(HaAssistPipeline, MediaPathIsSafeAndMimeIsMp3) {
    EXPECT_STREQ(satellite_media_path("/api/tts_proxy/short?token=abc", "ha", 80), "/api/tts_proxy/short?token=abc");
    for (const auto* url : {"", "//else/api/tts_proxy/x", "http://ha", "http://ha//else/x",
                            "ftp://ha/api/tts_proxy/x", "/api/tts_proxy/x#frag",
                            "/api/tts_proxy/x\r\nHost: elsewhere"})
        EXPECT_EQ(satellite_media_path(url, "ha", 80), nullptr) << url;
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
