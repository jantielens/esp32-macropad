#include <gtest/gtest.h>
#include <string>

#include "ha_media_player_overrides/WiFi.h"
#include "../src/app/ha_media_player.cpp"

int test_wifi_status = WL_CONNECTED;
TestWiFi WiFi;
std::string test_http_body = "mp3";
int test_http_status = HTTP_CODE_OK;
int test_http_length = 3;
bool test_http_paused = false;
bool test_http_open = false;
void (*test_http_on_read)() = nullptr;

namespace {
uint32_t now_ms = 0;
uint32_t ota_epoch = 1;
bool ota = false;
bool assist = false;
unsigned allocated_blocks = 0;
AudioByteStream* consumer = nullptr;
AudioPlaybackGuard consumer_guard = nullptr;
AudioMp3Observer consumer_observer = nullptr;
uint32_t consumer_generation = 0;
bool accept_audio = true;
unsigned audio_submissions = 0;
unsigned assist_preemptions = 0;
bool native_announcement = false;
bool submitted_announcement = false;
void (*delay_hook)() = nullptr;
void (*allocation_hook)() = nullptr;

void service_consumer() {
    if (!consumer) return;
    uint8_t bytes[128];
    if (consumer_guard(consumer_generation)) {
        while (consumer->read(bytes, sizeof(bytes))) {}
        if (!consumer->ended() && !consumer->aborted()) return;
    }
    const bool success = consumer->ended() && !consumer->aborted();
    consumer->close_consumer();
    consumer->release();
    consumer = nullptr;
    consumer_observer(consumer_generation, success ? AudioMp3Event::Complete : AudioMp3Event::Failed);
}

void replace_on_read() {
    test_http_on_read = nullptr;
    EXPECT_TRUE(ha_media_player_play("http://ha:8123/next.mp3", false));
}

void stop_on_read() {
    test_http_on_read = nullptr;
    ha_media_player_stop();
}

void disconnect_on_read() {
    test_http_on_read = nullptr;
    test_wifi_status = 0;
}

void ota_on_read() {
    test_http_on_read = nullptr;
    ota = true;
}

void recover_stream() {
    delay_hook = nullptr;
    test_http_paused = false;
    test_http_open = false;
}

class MediaPlayerTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_wifi_status = WL_CONNECTED;
        ota = assist = false;
        test_http_status = HTTP_CODE_OK;
        test_http_body = "mp3";
        test_http_length = 3;
        test_http_paused = test_http_open = false;
        test_http_on_read = nullptr;
        delay_hook = nullptr;
        allocation_hook = nullptr;
        accept_audio = true;
        audio_submissions = assist_preemptions = 0;
        native_announcement = submitted_announcement = false;
        ASSERT_TRUE(ha_media_player_init());
        allocated_blocks = 0; // The player's permanent job slot is not a per-test allocation.
        ha_media_player_stop();
        service_consumer();
    }
    void TearDown() override {
        ha_media_player_stop();
        service_consumer();
        EXPECT_EQ(consumer, nullptr);
        EXPECT_EQ(allocated_blocks, 0u);
    }
};
} // namespace

extern "C" unsigned long millis() { return now_ms; }
void* heap_caps_malloc(size_t size, uint32_t) {
    void* memory = malloc(size);
    if (memory) ++allocated_blocks;
    if (allocation_hook) {
        auto hook = allocation_hook;
        allocation_hook = nullptr;
        hook();
    }
    return memory;
}
void heap_caps_free(void* memory) {
    if (memory) --allocated_blocks;
    free(memory);
}
void vTaskDelay(TickType_t ticks) {
    now_ms += ticks;
    if (delay_hook) delay_hook();
    service_consumer();
}
uint32_t ulTaskNotifyTake(BaseType_t, TickType_t) { return 0; }
void xTaskNotifyGive(TaskHandle_t) {}

bool rtos_create_task_psram_stack(TaskFunction_t, const char*, uint32_t, void*, UBaseType_t,
                                  TaskHandle_t* out, RtosTaskPsramAlloc*) {
    *out = reinterpret_cast<TaskHandle_t>(1);
    return true;
}
bool ota_activity_is_busy() { return ota; }
bool ota_activity_is_active() { return ota; }
uint32_t ota_activity_epoch() { return ota_epoch; }
bool ha_assist_is_active() { return assist; }
bool ha_assist_preempt_for_media(uint32_t generation) {
    if (ha_media_player_generation() != generation || native_announcement) return false;
    if (assist) {
        ++assist_preemptions;
        assist = false;
    }
    return true;
}
bool audio_submit_mp3_stream(AudioByteStream* stream, uint16_t, AudioPlaybackGuard guard,
                             uint32_t generation, AudioMp3Observer observer, bool media, bool announcement) {
    if (!accept_audio) return false;
    ++audio_submissions;
    EXPECT_TRUE(media);
    submitted_announcement = announcement;
    EXPECT_EQ(consumer, nullptr);
    stream->retain();
    consumer = stream;
    consumer_guard = guard;
    consumer_generation = generation;
    consumer_observer = observer;
    return true;
}

TEST_F(MediaPlayerTest, AcceptsAnyHttpHostAndRejectsOtherUrls) {
    ASSERT_TRUE(ha_media_player_play("http://192.168.1.20:8123/api/esphome/ffmpeg_proxy/x/a.mp3", false));
    EXPECT_STREQ(pending->host, "192.168.1.20");
    EXPECT_EQ(pending->port, 8123);
    EXPECT_STREQ(pending->path, "/api/esphome/ffmpeg_proxy/x/a.mp3");
    ha_media_player_stop();
    for (const char* bad : {"/relative.mp3", "https://ha:8123/a.mp3", "http://user@ha/a.mp3"})
        EXPECT_FALSE(ha_media_player_play(bad, false)) << bad;
}

TEST_F(MediaPlayerTest, AnnouncementPreemptsAssistButOrdinaryMediaDoesNot) {
    assist = true;
    EXPECT_FALSE(ha_media_player_play("http://ha:8123/ordinary.mp3", false));
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/announcement.mp3", true));
    EXPECT_TRUE(ha_media_player_active());
    EXPECT_TRUE(assist);
    run(*pending);
    EXPECT_FALSE(assist);
    EXPECT_EQ(assist_preemptions, 1u);
    EXPECT_TRUE(submitted_announcement);
    EXPECT_FALSE(ha_media_player_active());
}

TEST_F(MediaPlayerTest, NativeAnnouncementKeepsItsOwnPriority) {
    assist = native_announcement = true;
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/announcement.mp3", true));
    run(*pending);
    EXPECT_TRUE(assist);
    EXPECT_EQ(assist_preemptions, 0u);
    EXPECT_EQ(audio_submissions, 0u);
    EXPECT_FALSE(ha_media_player_active());
}

TEST_F(MediaPlayerTest, CancellationBeforeSubmissionPreservesNewRequest) {
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/stale.mp3", false));
    const Job stale = *pending;
    allocation_hook = [] {
        ha_media_player_stop_generation(ha_media_player_generation());
        EXPECT_TRUE(ha_media_player_play("http://ha:8123/new.mp3", false));
    };
    run(stale);
    EXPECT_EQ(audio_submissions, 0u);
    EXPECT_EQ(allocated_blocks, 0u);
    ASSERT_TRUE(ha_media_player_active());
    EXPECT_NE(ha_media_player_generation(), stale.generation);
    run(*pending);
    EXPECT_EQ(audio_submissions, 1u);
    EXPECT_FALSE(ha_media_player_active());
}

TEST_F(MediaPlayerTest, CompletesFiniteAndUnknownLengthStreams) {
    for (const int length : {3, -1}) {
        test_http_length = length;
        ASSERT_TRUE(ha_media_player_play("http://ha:8123/stream.mp3", false));
        EXPECT_TRUE(ha_media_player_active());
        run(*pending);
        EXPECT_FALSE(ha_media_player_active());
        EXPECT_EQ(consumer, nullptr);
    }
}

TEST_F(MediaPlayerTest, ReplacementCancelsOldDownloadWithoutStoppingNewOwner) {
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/first.mp3", false));
    const Job first = *pending;
    test_http_on_read = replace_on_read;
    run(first);
    ASSERT_TRUE(ha_media_player_active());
    EXPECT_NE(ha_media_player_generation(), first.generation);
    service_consumer();
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());
}

TEST_F(MediaPlayerTest, RecoversFromStarvationAndStopsOnStallOrCancellation) {
    test_http_length = -1;
    test_http_paused = test_http_open = true;
    delay_hook = recover_stream;
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/live.mp3", false));
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());
    EXPECT_EQ(consumer, nullptr);

    test_http_paused = test_http_open = true;
    const uint32_t started = now_ms;
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/stalled.mp3", false));
    run(*pending);
    EXPECT_GE(now_ms - started, 15000u);
    EXPECT_FALSE(ha_media_player_active());
    service_consumer();

    test_http_paused = test_http_open = false;
    test_http_on_read = stop_on_read;
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/cancel.mp3", false));
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());
    service_consumer();
}

TEST_F(MediaPlayerTest, FailuresStopPlaybackAndAnnouncementBlocksOrdinaryMedia) {
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/announcement.mp3", true));
    EXPECT_FALSE(ha_media_player_play("http://ha:8123/ordinary.mp3", false));
    accept_audio = false;
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());

    accept_audio = true;
    test_http_status = 500;
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/broken.mp3", false));
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());
    service_consumer();

    ASSERT_TRUE(ha_media_player_play("http://ha:8123/stopped.mp3", false));
    ha_media_player_stop();
    EXPECT_FALSE(ha_media_player_active());
}

TEST_F(MediaPlayerTest, ConnectionAndOtaFailuresReleaseTheOwner) {
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/wifi.mp3", false));
    test_http_on_read = disconnect_on_read;
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());
    service_consumer();
    test_wifi_status = WL_CONNECTED;
    ASSERT_TRUE(ha_media_player_play("http://ha:8123/ota.mp3", false));
    test_http_on_read = ota_on_read;
    run(*pending);
    EXPECT_FALSE(ha_media_player_active());
    service_consumer();
}
