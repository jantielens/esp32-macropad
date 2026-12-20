#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "freertos/FreeRTOS.h"
using AudioWorkerStackType_t = uint8_t;
#define StackType_t AudioWorkerStackType_t
#include "../src/app/audio.cpp"
#undef StackType_t

#if HAS_AUDIO
#include "../src/app/action_registry.h"
#include "../src/app/action_dispatch.h"

static ActionDispatchContext operation_context = {};
ActionDispatchContext action_dispatch_context() { return operation_context; }
void action_type_register(const ActionTypeDef*) {}

#define ARDUINO 10819
#define ALARM_ENABLED 1
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#include "../src/app/actions/sound_alert_action.cpp"
#include "../src/app/actions/alarm_tone_action.cpp"
#include "../src/app/actions/alarm_mp3_action.cpp"
#pragma GCC diagnostic pop
#undef ALARM_ENABLED
#undef ARDUINO

struct WorkerIdle {};
static TaskFunction_t worker = nullptr;
static std::function<void()> idle_hook;
static std::function<void()> audio_receive_hook;
static bool ota = false;
static uint32_t ota_epoch = 0;
static uint32_t owner_generation = 1;
static unsigned finished_generation = 0;
static int64_t now_us = 1;
static bool amplifier_wake_pending = false;
static bool owner_guard(uint32_t generation) { return generation == owner_generation; }
static void owner_finished(uint32_t generation) { finished_generation = generation; }
#if HAS_HA_MEDIA_PLAYER
static uint32_t media_sequence = 0;
static bool media_active = false;
static bool media_announcement = false;
static bool media_guard(uint32_t generation) { return media_active && generation == media_sequence; }
uint32_t ha_media_player_generation() { return media_active ? media_sequence : 0; }
uint32_t ha_media_player_sequence() { return media_sequence; }
void ha_media_player_music_snapshot(uint32_t& sequence, bool& announcement) {
    sequence = media_sequence;
    announcement = media_active && media_announcement;
}
void ha_media_player_stop_generation(uint32_t generation) {
    if (generation == media_sequence) media_active = false;
}
#endif
bool ota_activity_is_active() { return ota; }
uint32_t ota_activity_epoch() { return ota_epoch; }
int64_t esp_timer_get_time() { return now_us; }
void device_telemetry_log_memory_snapshot(const char*) {}
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 16384; }
void vTaskDelay(TickType_t ticks) {
    const bool output_pending = output_last_write_us && now_us - output_last_write_us < kOutputBufferedUs;
    now_us += ticks * 1000;
    if (amplifier_wake_pending) {
        assert(ticks == pdMS_TO_TICKS(amplifier_policy.load() >> 1));
        amplifier_wake_pending = false;
        return;
    }
    if (output_pending) return;
    if (idle_hook) idle_hook();
    else throw WorkerIdle{};
}
bool rtos_create_task_internal_stack_pinned(TaskFunction_t function, const char*, uint32_t,
    void*, UBaseType_t, TaskHandle_t* handle, RtosTaskInternalAlloc*, BaseType_t) {
    worker = function;
    *handle = reinterpret_cast<TaskHandle_t>(1);
    return true;
}
QueueHandle_t xQueueCreate(size_t capacity, size_t item_size) {
    return new TestAudioQueue{capacity, item_size, {}};
}
BaseType_t xQueueReceive(QueueHandle_t queue, void* item, TickType_t) {
    if (queue == audio_queue && audio_receive_hook) {
        auto hook = std::move(audio_receive_hook);
        audio_receive_hook = nullptr;
        hook();
    }
    if (queue->items.empty()) return pdFALSE;
    memcpy(item, queue->items.front().data(), queue->item_size);
    queue->items.pop_front();
    return pdTRUE;
}
BaseType_t xQueueSend(QueueHandle_t queue, const void* item, TickType_t) {
    if (queue->items.size() >= queue->capacity) return pdFALSE;
    const auto* bytes = static_cast<const uint8_t*>(item);
    queue->items.emplace_back(bytes, bytes + queue->item_size);
    return pdTRUE;
}
void vQueueDelete(QueueHandle_t queue) { delete queue; }

class TestOutput : public AudioOutputDriver {
public:
    struct Tone { uint16_t frequency; uint8_t gain; uint8_t volume; int64_t time; };
    size_t writes = 0;
    uint8_t volume = 0;
    bool fail = false;
    bool end_result = true;
    bool reboot_shutdown = true;
    bool continuous_idle = false;
    bool native_tone = false;
    bool fail_tone = false;
    bool fail_silence = false;
    uint16_t frequency = 0;
    std::vector<Tone> tones;
    unsigned end_count = 0;
    bool muted = true;
    bool fail_unmute = false;
    int64_t amplifier_ready_us = 0;
    std::vector<bool> mute_changes;
    std::vector<int16_t> pcm;
    std::vector<int16_t> audible_pcm;
    std::function<void()> on_write;
    std::function<void(uint8_t)> on_volume;
    std::function<void(uint16_t)> on_tone;
    bool begin(uint32_t) override { return true; }
    bool setVolume(uint8_t value) override {
        if (on_volume) on_volume(value);
        volume = value;
        return true;
    }
    bool setMuted(bool value) override {
        if (!value && fail_unmute) return false;
        muted = value;
        amplifier_wake_pending = !value && (amplifier_policy.load() >> 1) != 0;
        if (!value) amplifier_ready_us = now_us + 120000;
        mute_changes.push_back(value);
        return true;
    }
    bool isAvailable() const override { return true; }
    bool supportsNativeTone() const override { return native_tone; }
    bool setNativeTone(uint16_t hz, uint8_t gain) override {
        if ((!hz && fail_silence) || (hz && fail_tone)) return false;
        frequency = hz;
        tones.push_back({hz, gain, volume, now_us});
        if (on_tone) on_tone(hz);
        return true;
    }
    bool needsContinuousIdleOutput() const override { return continuous_idle; }
    bool needsRebootShutdown() const override { return reboot_shutdown; }
    bool end() override { ++end_count; if (native_tone && end_result) frequency = 0; return end_result; }
    bool write(const int16_t* frames, size_t count) override {
        assert(!muted);
        amplifier_wake_pending = false;
        for (size_t frame = 0; frame < count; ++frame) {
            const bool ready = now_us + static_cast<int64_t>(frame) * 1000000 /
                AUDIO_SAMPLE_RATE >= amplifier_ready_us;
            audible_pcm.push_back(ready ? frames[frame * 2] : 0);
            audible_pcm.push_back(ready ? frames[frame * 2 + 1] : 0);
        }
        now_us += count * 1000000 / AUDIO_SAMPLE_RATE;
        pcm.insert(pcm.end(), frames, frames + count * 2);
        ++writes;
        assert(writes < 1000);
        if (on_write) on_write();
        return !fail;
    }
};
static TestOutput output;
AudioOutputDriver* audio_output_driver_create() { return &output; }

#if HAS_SOUND_PLAYER
struct SoundPlayer {
    std::string path;
    size_t frames = 0;
    SoundPlayerPcmTransform transform = nullptr;
};
static unsigned decoder_count = 0;
static unsigned decoder_peak = 0;
static std::vector<std::string> opened;
static MusicCatalogSnapshot catalog = {};
bool music_catalog_store_init() { return true; }
MusicCatalogSnapshot* music_catalog_store_begin_build() { return &catalog; }
void music_catalog_store_publish(MusicCatalogResult) {}
const MusicCatalogSnapshot* music_catalog_store_active_for_audio() { return &catalog; }
bool music_catalog_store_status(MusicCatalogStatus* out) {
    *out = {};
    out->available = true;
    out->count = catalog.count;
    return true;
}
bool music_catalog_discover(MusicCatalog* builder, MusicCatalogSnapshot* target) {
    builder->begin(target);
    builder->add("/media/first.mp3");
    builder->add("/media/second.mp3");
    builder->publish();
    return true;
}
bool sound_store_exists(const char* name) { return strcmp(name, "missing") != 0; }
char* sound_store_path(const char* name, char* path, size_t capacity) {
    snprintf(path, capacity, "/sounds/%s.mp3", name);
    return path;
}
SoundPlayer* sound_player_begin_path(AudioOutputDriver*, const char* path,
                                     SoundPlayerPcmTransform transform, void*) {
    if (strstr(path, "missing")) return nullptr;
    assert(decoder_count == 0);
    ++decoder_count;
    decoder_peak = std::max(decoder_peak, decoder_count);
    opened.emplace_back(path);
    return new SoundPlayer{path, 0, transform};
}
SoundPlayer* sound_player_begin_memory(AudioOutputDriver* driver, const uint8_t*, size_t) {
    return sound_player_begin_path(driver, "memory", nullptr, nullptr);
}
#if AUDIO_MP3_STREAMING
SoundPlayer* sound_player_begin_stream(AudioOutputDriver* driver, AudioByteStream*) {
    return sound_player_begin_path(driver, "stream", nullptr, nullptr);
}
#endif
SoundPlayerStepResult sound_player_step(SoundPlayer* player) {
    if (strstr(player->path.c_str(), "corrupt")) return SOUND_PLAYER_STEP_ERROR;
    if (player->frames == 3) return SOUND_PLAYER_STEP_COMPLETE;
    int16_t frames[512 * 2];
    std::fill(std::begin(frames), std::end(frames), 10000);
    if (player->transform) player->transform(nullptr, frames, 512);
    AudioStarvationStats stats = {};
    if (!audio_write_with_stats(&output, frames, 512, &stats)) return SOUND_PLAYER_STEP_ERROR;
    ++player->frames;
    return SOUND_PLAYER_STEP_PLAYING;
}
bool sound_player_restart(SoundPlayer* player) {
    if (!player->frames) return false;
    player->frames = 0;
    return true;
}
static bool timing_stalled = false;
bool sound_player_get_timing(const SoundPlayer* player, uint64_t* total, uint64_t* elapsed) {
    *total = 0;
    *elapsed = timing_stalled ? 0 : player->frames * 1000000;
    return true;
}
void sound_player_close(SoundPlayer* player) { --decoder_count; delete player; }
#endif

static void run_worker() {
    try { worker(nullptr); } catch (const WorkerIdle&) {}
}
static void reset() {
    ota = false;
    audio_reboot_state.store(AUDIO_REBOOT_IDLE);
    output = TestOutput{};
    output_muted = true;
    output_last_write_us = 0;
    now_us = 1;
    amplifier_wake_pending = false;
    idle_hook = nullptr;
    audio_receive_hook = nullptr;
    ++owner_generation;
    finished_generation = 0;
    audio_set_volume(70);
    audio_set_amplifier_policy(true, AUDIO_WAKE_DELAY_DEFAULT_MS);
#if HAS_HA_MEDIA_PLAYER
    media_sequence = 0;
    media_active = false;
    media_announcement = false;
#endif
#if HAS_SOUND_PLAYER
    assert(decoder_count == 0);
    opened.clear();
    decoder_peak = 0;
#endif
}

#if AUDIO_MP3_STREAMING && HAS_SOUND_PLAYER
static int live_blocks = 0;
static std::vector<AudioMp3Event> mp3_events;
void* heap_caps_malloc(size_t size, uint32_t) {
    ++live_blocks;
    return malloc(size);
}
size_t heap_caps_get_free_size(uint32_t) { return 0; }
size_t heap_caps_get_minimum_free_size(uint32_t) { return 0; }
size_t heap_caps_get_largest_free_block(uint32_t) { return 0; }
void heap_caps_free(void* ptr) {
    if (ptr) --live_blocks;
    free(ptr);
}
static void observe_mp3(uint32_t, AudioMp3Event event) { mp3_events.push_back(event); }

// Queues a finished 32-byte reply stream; the audio task holds the only reference afterwards.
static bool submit_reply(uint16_t volume_percent, bool media = false, bool announcement = false) {
    AudioByteStream* stream = AudioByteStream::create(64);
    assert(stream);
    const uint8_t data[32] = {};
    assert(stream->write(data, sizeof(data)) == sizeof(data));
    stream->finish();
    const bool queued = audio_submit_mp3_stream(stream, volume_percent, owner_guard, owner_generation, observe_mp3,
                                                media, announcement);
    stream->release();
    return queued;
}

static void test_stream_mp3() {
    for (const bool stale : {false, true}) {
        reset();
        mp3_events.clear();
        assert(submit_reply(70));
        if (stale) ++owner_generation;
        std::vector<uint8_t> volumes;
        output.on_write = [&] {
            volumes.push_back(output.volume);
            if (output.writes == 1) audio_set_volume(0);
            if (output.writes == 2) audio_set_volume(100);
        };
        run_worker();
        assert(live_blocks == 0 && decoder_count == 0);
        if (stale) {
            assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Failed}));
            assert(output.writes == 0);
        } else {
            assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
            assert(output.writes == 3);
            assert((volumes == std::vector<uint8_t>{49, 0, 70}));
        }

    }
    for (const uint16_t volume_percent : {140, 500}) {
        reset();
        assert(submit_reply(volume_percent));
        std::vector<uint8_t> volumes;
        output.on_write = [&] {
            volumes.push_back(output.volume);
            if (output.writes == 1) audio_set_volume(0);
            if (output.writes == 2) audio_set_volume(10);
        };
        run_worker();
        if (volume_percent == 140)
            assert((volumes == std::vector<uint8_t>{98, 0, 14}));
        else
            assert((volumes == std::vector<uint8_t>{100, 0, 50}));
        assert(live_blocks == 0 && decoder_count == 0 && audio_get_volume() == 10);
    }
    reset();
    mp3_events.clear();
    assert(submit_reply(100));
    std::vector<uint8_t> master_volumes;
    output.on_write = [&] {
        master_volumes.push_back(output.volume);
        if (output.writes == 1) audio_set_volume(0);
        if (output.writes == 2) audio_set_volume(35);
    };
    run_worker();
    assert((master_volumes == std::vector<uint8_t>{70, 0, 35}));
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_submit_tone("400:1000", 0, false, owner_guard, owner_generation));
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100));
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_submit_tone("400:20", 0, true, owner_guard, owner_generation, true));
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100));
        if (output.writes == 4) audio_stop();
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Failed}));
    assert(output.writes == 4 && live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(submit_reply(100));
    output.on_write = [&] {
        if (output.writes == 1) {
            ++owner_generation;
            assert(submit_reply(100));
        }
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Failed,
                                                      AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);
    reset();
    mp3_events.clear();
    // A reply shorter than the timing resolution still completes successfully.
    timing_stalled = true;
    assert(submit_reply(70));
    run_worker();
    timing_stalled = false;
    assert(live_blocks == 0 && decoder_count == 0);
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    reset();
    mp3_events.clear();
    const AudioCommand filler{};
    for (size_t i = 0; i < audio_queue->capacity; ++i)
        assert(xQueueSend(audio_queue, &filler, 0) == pdTRUE);
    assert(!submit_reply(70));
    assert(live_blocks == 0 && mp3_events.empty());
    AudioCommand discarded;
    while (xQueueReceive(audio_queue, &discarded, 0) == pdTRUE) {}
}

static void test_media_arbitration() {
    reset();
    mp3_events.clear();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100, true));
    };
    run_worker();
    AudioMusicInfo info = {};
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_STOPPED);
    assert((opened == std::vector<std::string>{"/media/first.mp3", "stream"}));
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [&] {
        if (output.writes == 1) {
            assert(audio_pause_music(owner_guard, owner_generation));
            assert(submit_reply(100, false, true));
        }
    };
    run_worker();
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_PAUSED);
    assert((opened == std::vector<std::string>{"/media/first.mp3", "stream"}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100, true, true));
    };
    run_worker();
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_PAUSED);
    assert((opened == std::vector<std::string>{"/media/first.mp3", "stream"}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100, false, true));
    };
    run_worker();
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_PAUSED);
    assert((opened == std::vector<std::string>{"/media/first.mp3", "stream"}));
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_submit_tone("400:1000", 0, false, owner_guard, owner_generation));
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100, true));
        if (output.writes == 4) audio_stop();
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Failed}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_submit_tone("400:1000", 0, false, owner_guard, owner_generation));
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100, true, true));
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert((opened == std::vector<std::string>{"stream"}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(audio_submit_tone("400:20", 0, true, owner_guard, owner_generation, true));
    output.on_write = [&] {
        if (output.writes == 1) assert(submit_reply(100, true, true));
        if (output.writes == 4) audio_stop();
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Failed}));
    assert(output.writes == 4 && live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(submit_reply(100, true));
    output.on_write = [&] {
        if (output.writes == 1) assert(audio_submit_tone("400:20", 0, false));
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Failed}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(submit_reply(100, true));
    output.on_write = [&] {
        if (output.writes == 1) {
            ++owner_generation;
            assert(submit_reply(100, true));
        }
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Failed,
                                                      AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    mp3_events.clear();
    assert(submit_reply(100, true));
    output.on_write = [&] {
        if (output.writes == 1) ++owner_generation;
    };
    run_worker();
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Failed}));
    assert(live_blocks == 0 && decoder_count == 0);
}

#if HAS_HA_MEDIA_PLAYER
static void test_media_music_commands() {
    reset();
    media_sequence = 1;
    media_active = true;
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    assert(!media_active);
    output.on_write = [&] {
        if (output.writes == 1) assert(audio_music_command(MUSIC_COMMAND_STOP) == AUDIO_MUSIC_SUBMIT_QUEUED);
    };
    run_worker();
    assert((opened == std::vector<std::string>{"/media/first.mp3"}));

    reset();
    media_sequence = 2;
    media_active = true;
    assert(audio_music_command(MUSIC_COMMAND_NEXT) == AUDIO_MUSIC_SUBMIT_QUEUED);
    assert(media_active);
    run_worker();
    assert(opened.empty());

    reset();
    media_sequence = 2;
    media_active = true;
    media_announcement = true;
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_BUSY);
    assert(media_active && music_work_queue->items.empty());

    reset();
    media_sequence = 3;
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    ++media_sequence;
    media_active = true;
    run_worker();
    assert(opened.empty());
}

static void test_media_stop_all() {
    reset();
    media_sequence = 1;
    media_active = true;
    audio_stop();
    assert(media_active);
    audio_stop_all();
    assert(!media_active);

    mp3_events.clear();
    AudioByteStream* stale = AudioByteStream::create(64);
    assert(stale);
    stale->finish();
    assert(audio_submit_mp3_stream(stale, 100, media_guard, 1, observe_mp3, true));
    stale->release();
    ++media_sequence;
    media_active = true;
    run_worker();
    assert(media_active && opened.empty());
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Failed}));
    assert(live_blocks == 0 && decoder_count == 0);

    reset();
    media_sequence = 2;
    media_active = true;
    mp3_events.clear();
    audio_receive_hook = [] {
        audio_stop_all();
        assert(!media_active);
        ++media_sequence;
        media_active = true;
        assert(submit_reply(100, true));
    };
    run_worker();
    assert(media_active);
    assert((mp3_events == std::vector<AudioMp3Event>{AudioMp3Event::Started, AudioMp3Event::Complete}));
    assert(live_blocks == 0 && decoder_count == 0);
}
#endif
#endif

static ActionResult dispatch_sound_operation(const char* id, const ActionResolvedArgument* args) {
    const ActionTypeDef* owners[] = {&kSoundAlertActionType, &kAlarmToneActionType, &kAlarmMp3ActionType};
    for (const auto* owner : owners) {
        if (owner->available && !owner->available()) continue;
        for (uint8_t index = 0; index < owner->operation_count; ++index)
            if (!strcmp(owner->operations[index].id, id))
                return owner->operations[index].dispatch(args, "test", 0);
    }
    return ACTION_FAILED;
}

static void test_sound_operations() {
    operation_context = {true, owner_guard, owner_generation, true, false};
    ActionResolvedArgument args[] = {{"400:20", 0, 0}, {nullptr, 75, 0}};
    assert(dispatch_sound_operation("audio.alert.tone", args) == ACTION_COMPLETE);
    assert(audio_queue->items.size() == 1);
    AudioCommand command = {};
    assert(xQueueReceive(audio_queue, &command, 0) == pdTRUE);
    assert(!strcmp(command.pattern, "400:20") && command.volume_override == 75 &&
           !command.loop && command.guard == owner_guard &&
           command.generation == owner_generation && command.alarm);

    args[0].text = "800:30";
    assert(dispatch_sound_operation("alarm.tone", args) == ACTION_COMPLETE);
    assert(xQueueReceive(audio_queue, &command, 0) == pdTRUE);
    assert(!strcmp(command.pattern, "800:30") && command.loop && command.alarm);
    args[0].text = "broken";
    assert(dispatch_sound_operation("alarm.tone", args) == ACTION_FAILED && audio_queue->items.empty());
    ota = true;
    args[0].text = "400:20";
    assert(dispatch_sound_operation("audio.alert.tone", args) == ACTION_FAILED && audio_queue->items.empty());
    ota = false;
    AudioCommand filler = {};
    for (size_t index = 0; index < audio_queue->capacity; ++index)
        assert(xQueueSend(audio_queue, &filler, 0) == pdTRUE);
    assert(dispatch_sound_operation("audio.alert.tone", args) == ACTION_FAILED);
    while (xQueueReceive(audio_queue, &command, 0) == pdTRUE) {}

#if HAS_SOUND_PLAYER
    args[0].text = "wake";
    assert(dispatch_sound_operation("audio.alert.mp3", args) == ACTION_COMPLETE);
    assert(xQueueReceive(audio_queue, &command, 0) == pdTRUE);
    assert(command.is_sound && !command.loop && !strcmp(command.pattern, "wake") &&
           command.volume_override == 75 && command.guard == owner_guard &&
           command.generation == owner_generation && command.alarm);
    assert(dispatch_sound_operation("alarm.mp3", args) == ACTION_COMPLETE);
    assert(xQueueReceive(audio_queue, &command, 0) == pdTRUE);
    assert(command.is_sound && command.loop && command.alarm);
    args[0].text = "";
    assert(dispatch_sound_operation("audio.alert.mp3", args) == ACTION_FAILED && audio_queue->items.empty());
#else
    assert(dispatch_sound_operation("audio.alert.mp3", args) == ACTION_FAILED);
    assert(dispatch_sound_operation("alarm.mp3", args) == ACTION_FAILED);
#endif

    const uint32_t alert_epoch = g_alert_stop_epoch.load();
    assert(dispatch_sound_operation("audio.alert.stop", nullptr) == ACTION_COMPLETE);
    assert(xQueueReceive(audio_queue, &command, 0) == pdTRUE);
    assert(command.kind == AUDIO_COMMAND_STOP_OWNED && command.guard == owner_guard &&
           command.generation == owner_generation && g_alert_stop_epoch.load() == alert_epoch);
    operation_context = {};
    assert(dispatch_sound_operation("audio.alert.stop", nullptr) == ACTION_COMPLETE);
    assert(g_alert_stop_epoch.load() == alert_epoch + 1);
    const uint32_t all_epoch = g_all_stop_epoch.load();
    assert(dispatch_sound_operation("audio.stop_all", nullptr) == ACTION_COMPLETE);
    assert(g_alert_stop_epoch.load() == alert_epoch + 2 && g_all_stop_epoch.load() == all_epoch + 1);
}

int main() {
    audio_init(70);
    assert(output.muted && output.mute_changes.empty());
    test_sound_operations();
    run_worker();
    assert(output.writes == 0 && output.muted);
#if AUDIO_MP3_STREAMING && HAS_SOUND_PLAYER
    test_stream_mp3();
    test_media_arbitration();
#if HAS_HA_MEDIA_PLAYER
    test_media_music_commands();
    test_media_stop_all();
#endif
#endif
    reset();
    audio_set_volume(65);
    std::vector<uint8_t> relative_volumes;
    output.on_write = [&] {
        relative_volumes.push_back(output.volume);
        if (output.writes == 1) audio_set_volume(0);
        if (output.writes == 2) audio_set_volume(100);
    };
    assert(audio_submit_tone("400:80", 70, false, owner_guard, owner_generation,
                             false, nullptr, AudioVolumeMode::RelativeToMaster));
    run_worker();
    assert(relative_volumes.size() >= 3);
    assert(relative_volumes[0] == 45 && relative_volumes[1] == 0 && relative_volumes[2] == 70);
    assert(audio_get_volume() == 100 && output.volume == 100);
    reset();
    audio_set_volume(1);
    output.on_write = [] { assert(output.volume == 0); };
    assert(audio_submit_tone("400:20", 70, false, owner_guard, owner_generation,
                             false, nullptr, AudioVolumeMode::RelativeToMaster));
    run_worker();
    assert(output.writes > 0 && audio_get_volume() == 1);
    for (const uint16_t volume_percent : {140, 500}) {
        reset();
        std::vector<uint8_t> volumes;
        output.on_write = [&] {
            volumes.push_back(output.volume);
            if (output.writes == 1) audio_set_volume(0);
            if (output.writes == 2) audio_set_volume(10);
            if (output.writes == 3) audio_set_volume(100);
        };
        assert(audio_submit_tone("400:100", volume_percent, false, owner_guard, owner_generation,
                                 false, nullptr, AudioVolumeMode::RelativeToMaster));
        run_worker();
        assert(volumes.size() >= 4);
        assert(volumes[0] == (volume_percent == 140 ? 98 : 100));
        assert(volumes[1] == 0 && volumes[2] == (volume_percent == 140 ? 14 : 50) && volumes[3] == 100);
        assert(audio_get_volume() == 100 && output.volume == 100);
    }
    reset();
    audio_set_amplifier_policy(false, 35);
    run_worker();
    assert(!output.muted && output.writes == 0);
    assert(now_us >= 35001 && now_us < 120000);
    now_us += 1000000;
    run_worker();
    assert(!output.muted);
    audio_set_amplifier_policy(true, 35);
    run_worker();
    assert(output.muted);
    audio_set_amplifier_policy(false, 35);
    run_worker();
    assert(!output.muted);
    ota = true;
    run_worker();
    assert(output.muted);
    ota = false;
    run_worker();
    assert(!output.muted);
    reset();
    output.continuous_idle = true;
    audio_set_amplifier_policy(false, 0);
    output.on_write = [] {
        if (output.writes == 3) audio_set_amplifier_policy(true, 0);
    };
    idle_hook = [] {
        if (output.muted) throw WorkerIdle{};
        assert(now_us - output_last_write_us < kOutputBufferedUs + kOutputIdleGraceUs + 10000);
    };
    run_worker();
    assert(output.writes == 3 && output.muted);
    assert(std::all_of(output.pcm.begin(), output.pcm.end(),
        [](int16_t sample) { return sample == 0; }));
    reset();
    output.continuous_idle = true;
    audio_set_amplifier_policy(false, 0);
    output.on_write = [] {
        if (output.writes == 3) { ota = true; ++ota_epoch; }
    };
    run_worker();
    assert(output.writes == 3 && output.muted);
    reset();
    output.continuous_idle = true;
    audio_set_amplifier_policy(false, 0);
    output.on_write = [] {
        if (output.writes == 3) audio_request_reboot();
    };
    run_worker();
    assert(output.writes == 3 && output.end_count == 1);
    assert(audio_reboot_status() == AUDIO_REBOOT_COMPLETE);
    reset();
    audio_set_amplifier_policy(true, 0);
    audio_feedback("500:20");
    run_worker();
    assert(output.writes > 0 && now_us < 120000);
    reset();
    audio_set_volume(30);
    audio_feedback("500:40");
    run_worker();
    assert(output.writes == 4 && output.volume == 30);
    assert(output.mute_changes == std::vector<bool>{false});
    assert(std::any_of(output.pcm.begin(), output.pcm.begin() + 512 * 2,
        [](int16_t sample) { return sample != 0; }));
    assert(std::any_of(output.pcm.begin() + 1536 * 2, output.pcm.begin() + 1920 * 2,
        [](int16_t sample) { return sample != 0; }));
    assert(output.audible_pcm == output.pcm);
    assert(std::all_of(output.pcm.begin() + 1920 * 2, output.pcm.end(),
        [](int16_t sample) { return sample == 0; }));
    reset();
    audio_feedback("500:120 100 500:120");
    run_worker();
    assert(output.pcm.size() == 32 * 512 * 2);
    assert(output.mute_changes == std::vector<bool>{false});
    assert(output.audible_pcm == output.pcm);
    assert(std::any_of(output.pcm.begin(), output.pcm.begin() + 5760 * 2,
        [](int16_t sample) { return sample != 0; }));
    assert(std::all_of(output.pcm.begin() + 5760 * 2, output.pcm.begin() + 10560 * 2,
        [](int16_t sample) { return sample == 0; }));
    assert(std::any_of(output.pcm.begin() + 15808 * 2, output.pcm.begin() + 16320 * 2,
        [](int16_t sample) { return sample != 0; }));
    assert(std::all_of(output.pcm.begin() + 16320 * 2, output.pcm.end(),
        [](int16_t sample) { return sample == 0; }));
    reset();
    assert(audio_submit_tone("400:20 200 400:20", 0, false));
    idle_hook = [] {
        const int64_t elapsed = now_us - output_last_write_us;
        if (output.muted) {
            assert(elapsed >= kOutputBufferedUs + kOutputIdleGraceUs);
            throw WorkerIdle{};
        }
        assert(elapsed < kOutputBufferedUs + kOutputIdleGraceUs + 10000);
    };
    run_worker();
    assert((output.mute_changes == std::vector<bool>{false, true}));
    reset();
    audio_feedback("1200:20");
    bool repeated_feedback = false;
    idle_hook = [&] {
        if (!repeated_feedback) {
            assert(!output.muted);
            repeated_feedback = true;
            audio_feedback("1200:20");
        } else if (output.muted) throw WorkerIdle{};
    };
    run_worker();
    assert(output.writes == 4);
    assert((output.mute_changes == std::vector<bool>{false, true}));
    reset();
    output.fail_unmute = true;
    assert(audio_submit_tone("400:20", 0, false));
    run_worker();
    assert(output.writes == 0 && output.muted && !audio_is_playing());
    reset();
    assert(audio_submit_tone("400:20 20", 80, true, owner_guard, owner_generation, true, owner_finished));
    output.on_write = [] {
        if (output.writes == 1) {
            audio_feedback("1200:20");
            assert(audio_submit_tone("700:20", 0, false));
            assert(!audio_submit_tone("400:20 broken", 0, false));
            audio_set_volume(22);
        }
        if (output.writes == 10) audio_stop();
    };
    run_worker();
    assert(output.writes >= 10 && finished_generation == owner_generation);
    assert(!audio_is_playing());
    assert(output.volume == 22);
    assert(std::any_of(output.pcm.begin() + 960 * 2, output.pcm.begin() + 1024 * 2,
        [](int16_t sample) { return sample != 0; }));

    reset();
    audio_set_amplifier_policy(false, 0);
    assert(audio_submit_tone("400:20", 10, false));
    unsigned volume_restores = 0;
    output.on_volume = [&](uint8_t volume) {
        if (volume != 70) return;
        assert(output.writes > 0);
        assert(now_us - output_last_write_us >= kOutputBufferedUs);
        ++volume_restores;
    };
    run_worker();
    assert(volume_restores == 1 && output.volume == 70);
    assert(!output.muted);

    reset();
    assert(audio_submit_tone("400:100", 0, false));
    bool device_volume_changed = false;
    output.on_write = [] {
        if (output.writes == 1) audio_set_volume(22);
        if (output.writes == 2) audio_stop();
    };
    output.on_volume = [&](uint8_t volume) {
        if (volume != 22) return;
        assert(now_us - output_last_write_us < kOutputBufferedUs);
        device_volume_changed = true;
    };
    run_worker();
    assert(device_volume_changed && output.writes == 2);

    reset();
    assert(audio_submit_tone("400:100", 10, false));
    bool replaced = false;
    output.on_write = [&] {
        if (!replaced) {
            replaced = true;
            assert(audio_submit_tone("800:20", 20, false));
        }
    };
    output.on_volume = [](uint8_t volume) {
        if (volume == 10) return;
        assert(output.writes > 0);
        assert(now_us - output_last_write_us >= kOutputBufferedUs);
    };
    run_worker();
    assert(replaced && output.volume == 70);

    reset();
    audio_feedback("1000:10000");
    run_worker();
    assert(output.pcm.size() == 94 * 512 * 2);
    assert(std::any_of(output.pcm.begin() + 47500 * 2, output.pcm.begin() + 48000 * 2,
        [](int16_t sample) { return sample != 0; }));
    assert(std::all_of(output.pcm.begin() + 48000 * 2, output.pcm.end(),
        [](int16_t sample) { return sample == 0; }));

    reset();
    assert(audio_submit_tone("400:20", 0, true));
    audio_feedback("1000:20");
    audio_stop_all();
    run_worker();
    assert(output.writes == 0);

    reset();
    assert(audio_submit_tone("400:20", 0, true, owner_guard, owner_generation));
    output.on_write = [] {
        if (output.writes == 1) audio_stop_owned(owner_guard, owner_generation - 1);
        if (output.writes == 5) ++owner_generation;
    };
    run_worker();
    assert(output.writes == 5);

    reset();
    const AudioPlaybackGuard replacement_guard = [](uint32_t) { return true; };
    assert(audio_submit_tone("400:20", 0, true, replacement_guard, 1));
    output.on_write = [replacement_guard] {
        if (output.writes == 1) assert(audio_submit_tone("800:20", 0, true, replacement_guard, 2));
        if (output.writes == 2) audio_stop_owned(replacement_guard, 1);
        if (output.writes == 5) audio_stop_owned(replacement_guard, 2);
    };
    run_worker();
    assert(output.writes == 5);

    reset();
    assert(audio_submit_tone("400:20", 0, true));
    output.on_write = [] {
        if (output.writes == 1) audio_feedback("1200:10000");
        if (output.writes == 3) { ota = true; ++ota_epoch; }
    };
    run_worker();
    assert(output.writes == 3 && !audio_is_playing());
    assert(output.muted);

#if HAS_SOUND_PLAYER
    reset();
    assert(audio_submit_sound("alert", 10));
    volume_restores = 0;
    output.on_volume = [&](uint8_t volume) {
        if (volume != 70) return;
        assert(output.writes == 3);
        assert(now_us - output_last_write_us >= kOutputBufferedUs);
        ++volume_restores;
    };
    run_worker();
    assert(volume_restores == 1 && output.volume == 70);

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        if (output.writes == 1)
            assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
        if (output.writes == 2) audio_stop_all();
    };
    bool resumed_music = false;
    idle_hook = [&] {
        if (!output.muted) return;
        if (!resumed_music) {
            resumed_music = true;
            assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
        } else throw WorkerIdle{};
    };
    run_worker();
    assert(output.writes == 2);
    assert((output.mute_changes == std::vector<bool>{false, true, false, true}));

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        assert(output.volume == (opened.back() == "/sounds/alert.mp3" ? 10 : 70));
        if (output.writes == 1) assert(audio_submit_sound("alert", 10));
    };
    output.on_volume = [](uint8_t) {
        if (output.writes) assert(now_us - output_last_write_us >= kOutputBufferedUs);
    };
    run_worker();
    assert((opened == std::vector<std::string>{"/media/first.mp3", "/sounds/alert.mp3", "/media/first.mp3", "/media/second.mp3"}));
    assert(decoder_peak == 1);

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        if (output.writes == 1) assert(audio_submit_sound("alarm", 0, owner_guard, owner_generation, true));
        if (output.writes == 3) {
            audio_feedback("1200:20");
            assert(audio_submit_sound("ignored", 0));
            assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
        }
        if (output.writes == 10) audio_stop();
    };
    run_worker();
    assert((opened == std::vector<std::string>{"/media/first.mp3", "/sounds/alarm.mp3"}));
    AudioMusicInfo info = {};
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_PAUSED && decoder_peak == 1);

    reset();
    assert(audio_alarm_session(owner_guard, owner_generation));
    assert(audio_submit_sound("missing", 0, owner_guard, owner_generation, false, true));
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    unsigned idle_count = 0;
    idle_hook = [&] {
        audio_get_music_info(&info);
        assert(info.status == AUDIO_MUSIC_INTERRUPTED);
        if (++idle_count == 1) {
            audio_stop();
            assert(audio_submit_tone("700:20", 0, false));
        } else { ++owner_generation; idle_hook = nullptr; }
    };
    run_worker();
    assert(idle_count == 2 && decoder_peak == 1);
    assert(opened.back() == "/media/second.mp3");

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        if (output.writes == 1) assert(audio_submit_sound("alert", 0));
        if (output.writes == 3) audio_stop_all();
    };
    run_worker();
    assert(output.writes == 3);
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_STOPPED);

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        if (output.writes == 1) assert(audio_submit_sound("alert", 0));
        if (output.writes == 2) assert(audio_music_command(MUSIC_COMMAND_STOP) == AUDIO_MUSIC_SUBMIT_QUEUED);
    };
    run_worker();
    assert((opened == std::vector<std::string>{"/media/first.mp3", "/sounds/alert.mp3"}));
    assert(output.writes == 4);
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_STOPPED);

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        if (output.writes == 1) assert(audio_submit_sound("alert", 0));
        if (output.writes == 2) {
            MusicCatalog replacement;
            replacement.begin(&catalog);
            replacement.add("/media/second.mp3");
            replacement.publish();
        }
    };
    run_worker();
    assert((opened == std::vector<std::string>{"/media/first.mp3", "/sounds/alert.mp3"}));
    audio_get_music_info(&info);
    assert(info.status == AUDIO_MUSIC_ERROR);

    reset();
    assert(audio_music_command(MUSIC_COMMAND_PLAY_PAUSE) == AUDIO_MUSIC_SUBMIT_QUEUED);
    output.on_write = [] {
        if (output.writes == 1) assert(audio_submit_sound("corrupt", 0));
    };
    run_worker();
    assert((opened == std::vector<std::string>{"/media/first.mp3", "/sounds/corrupt.mp3", "/media/first.mp3", "/media/second.mp3"}));
    assert(decoder_peak == 1);
#endif
    reset();
    assert(audio_submit_tone("500:1000", 0, true, owner_guard, owner_generation, false, owner_finished));
    output.on_write = [] { audio_reboot_state.store(AUDIO_REBOOT_REQUESTED); };
    run_worker();
    assert(output.writes == 1 && output.end_count == 1);
    assert(finished_generation == owner_generation && !audio_is_playing());
    assert(audio_reboot_state.load() == AUDIO_REBOOT_DONE);

#if HAS_SOUND_PLAYER
    reset();
    assert(audio_submit_sound("alert", 0));
    output.on_write = [] { audio_reboot_state.store(AUDIO_REBOOT_REQUESTED); };
    run_worker();
    assert(output.writes == 1 && output.end_count == 1 && decoder_count == 0);
    assert(audio_reboot_state.load() == AUDIO_REBOOT_DONE);
#endif
    reset();
    audio_feedback("500:20");
    audio_request_reboot();
    assert(audio_reboot_status() == AUDIO_REBOOT_PENDING);
    run_worker();
    assert(audio_reboot_status() == AUDIO_REBOOT_COMPLETE);
    assert(output.end_count == 1 && output.writes == 0);
    run_worker();
    assert(output.end_count == 1 && output.writes == 0);

    reset();
    output.end_result = false;
    audio_request_reboot();
    run_worker();
    assert(audio_reboot_status() == AUDIO_REBOOT_ERROR);
    assert(output.end_count == 1);

    reset();
    output.reboot_shutdown = false;
    audio_request_reboot();
    assert(audio_reboot_status() == AUDIO_REBOOT_COMPLETE);
    run_worker();
    assert(output.end_count == 0);

    reset();
    audio_request_reboot();
    audio_request_reboot();
    assert(audio_reboot_status() == AUDIO_REBOOT_PENDING);
    run_worker();
    assert(audio_reboot_status() == AUDIO_REBOOT_COMPLETE && output.end_count == 1);

    reset();
    output.native_tone = true;
    audio_set_volume(40);
    assert(audio_submit_tone("400:30 20 800:20", 0, false, owner_guard,
                             owner_generation, false, owner_finished));
    idle_hook = [] {
        if (!audio_is_playing() && output.tones.size() >= 4) throw WorkerIdle{};
    };
    run_worker();
    assert(output.writes == 0 && finished_generation == owner_generation);
    assert(output.tones[1].frequency == 400 && output.tones[1].gain == 100 && output.tones[1].volume == 40);
    assert(output.tones[2].frequency == 0 && output.tones[2].time - output.tones[1].time == 30000);
    assert(output.tones[3].frequency == 800 && output.tones[3].time - output.tones[2].time == 20000);
    assert(output.frequency == 0);

    for (const int64_t lateness_us : {0, 17000}) {
        reset();
        output.native_tone = true;
        assert(audio_submit_tone("400:15 5 800:15", 0, false, owner_guard,
                                 owner_generation, false, owner_finished));
        bool delayed = false;
        idle_hook = [&] {
            if (!delayed && output.frequency == 400) {
                now_us += lateness_us;
                delayed = true;
            }
            if (finished_generation) throw WorkerIdle{};
        };
        run_worker();
        const auto start = std::find_if(output.tones.begin(), output.tones.end(),
            [](const TestOutput::Tone& tone) { return tone.frequency == 400; });
        const auto next = std::find_if(output.tones.begin(), output.tones.end(),
            [](const TestOutput::Tone& tone) { return tone.frequency == 800; });
        assert(start != output.tones.end() && next != output.tones.end());
        assert(next->time - start->time == (lateness_us ? 27000 : 20000));
        assert(output.tones.back().time - start->time == 35000);
        assert(output.frequency == 0 && finished_generation == owner_generation);
    }

    reset();
    output.native_tone = true;
    assert(audio_submit_tone("400:1 1 800:1", 0, false));
    idle_hook = [] {
        if (!audio_is_playing() && output.tones.size() >= 4) throw WorkerIdle{};
    };
    run_worker();
    assert(output.tones[2].time - output.tones[1].time == 1000);
    assert(output.tones[3].time - output.tones[2].time == 1000);
    assert(output.tones.back().time - output.tones[1].time == 3000);

    for (const bool cleanup_fails : {false, true}) {
        reset();
        output.native_tone = true;
        assert(audio_submit_tone("400:100", 0, true, owner_guard,
                                 owner_generation, false, owner_finished));
        bool stopped = false;
        idle_hook = [&] {
            if (!stopped && output.frequency) {
                stopped = true;
                output.fail_silence = true;
                output.end_result = !cleanup_fails;
                audio_stop();
            } else if (output.end_count) {
                if (!output.end_result) {
                    assert(output.frequency == 400);
                    output.end_result = true;
                    assert(audio_submit_tone("800:20", 0, false));
                    audio_feedback("900:20");
                } else {
                    assert(output.frequency == 0 && !audio_is_playing());
                    throw WorkerIdle{};
                }
            } else {
                assert(now_us < 200000);
            }
        };
        run_worker();
        assert(cleanup_fails ? output.end_count >= 2 : output.end_count == 1);
        assert(finished_generation == owner_generation && output.frequency == 0);
        assert(std::none_of(output.tones.begin(), output.tones.end(),
            [](const TestOutput::Tone& tone) { return tone.frequency == 800 || tone.frequency == 900; }));
    }

    reset();
    output.native_tone = true;
    audio_feedback("1200:100");
    bool submitted = false;
    idle_hook = [&] {
        if (!submitted) {
            submitted = true;
            assert(audio_submit_tone("400:20", 0, true, owner_guard, owner_generation, true, owner_finished));
        } else if (output.frequency == 400) {
            audio_feedback("900:30");
            audio_stop();
        } else if (finished_generation) throw WorkerIdle{};
    };
    run_worker();
    assert(output.tones[0].frequency == 1200 && output.tones[0].gain == 15);
    assert(finished_generation == owner_generation && output.frequency == 0);
    auto alert_tone = std::find_if(output.tones.begin(), output.tones.end(),
        [](const TestOutput::Tone& tone) { return tone.frequency == 400; });
    assert(alert_tone != output.tones.end() && alert_tone->time - output.tones[0].time == 10000);
    assert(std::none_of(output.tones.begin(), output.tones.end(),
        [](const TestOutput::Tone& tone) { return tone.frequency == 900; }));

    reset();
    output.native_tone = true;
    audio_feedback("500:100");
    bool stopped_feedback = false;
    idle_hook = [&] {
        if (output.frequency && !stopped_feedback) {
            stopped_feedback = true;
            audio_stop();
        } else if (stopped_feedback && output.frequency == 0) throw WorkerIdle{};
    };
    run_worker();
    assert(stopped_feedback && output.frequency == 0);

    reset();
    output.native_tone = true;
    audio_feedback("500:100");
    audio_stop();
    run_worker();
    assert(output.tones.empty() && output.frequency == 0);

    reset();
    output.native_tone = true;
    audio_feedback("500:100");
    ++ota_epoch;
    run_worker();
    assert(output.tones.empty() && output.frequency == 0);

    reset();
    output.native_tone = true;
    assert(audio_submit_tone("400:20 600:20", 0, true, owner_guard,
                             owner_generation, true, owner_finished));
    idle_hook = [] {
        const auto count = std::count_if(output.tones.begin(), output.tones.end(),
            [](const TestOutput::Tone& tone) { return tone.frequency == 400; });
        if (count == 2) ++owner_generation;
        if (!audio_is_playing() && finished_generation) throw WorkerIdle{};
    };
    const uint32_t looping_generation = owner_generation;
    run_worker();
    assert(finished_generation == looping_generation && output.frequency == 0);
    assert(std::any_of(output.tones.begin(), output.tones.end(),
        [](const TestOutput::Tone& tone) { return tone.frequency == 600; }));

    reset();
    output.native_tone = true;
    output.fail_tone = true;
    assert(audio_submit_tone("400:20", 0, false, owner_guard, owner_generation, false, owner_finished));
    run_worker();
    assert(!audio_is_playing() && output.frequency == 0 && finished_generation == owner_generation);

    reset();
    output.native_tone = true;
    assert(audio_submit_tone("400:100", 0, true));
    idle_hook = [] {
        if (output.frequency) { ota = true; ++ota_epoch; }
        else if (ota) throw WorkerIdle{};
    };
    run_worker();
    assert(!audio_is_playing() && output.frequency == 0);

    reset();
    output.native_tone = true;
    assert(audio_submit_tone("400:100", 0, true, owner_guard, owner_generation, true, owner_finished));
    bool interrupted = false;
    idle_hook = [&] {
        if (output.frequency && !interrupted) {
            interrupted = true;
            ++ota_epoch;
        } else if (finished_generation) throw WorkerIdle{};
    };
    run_worker();
    assert(interrupted && finished_generation == owner_generation && output.frequency == 0);

    reset();
    output.native_tone = true;
    assert(audio_submit_tone("400:100", 0, true));
    idle_hook = [] {
        if (output.frequency) audio_request_reboot();
        else if (audio_reboot_status() == AUDIO_REBOOT_COMPLETE) throw WorkerIdle{};
    };
    run_worker();
    assert(output.end_count == 1 && output.frequency == 0 && !audio_is_playing());
    std::puts("audio worker policy: PASS");
}
#else
int main() { std::puts("audio disabled: PASS"); }
#endif