#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
using std::min;
#include "../src/app/sound_player.cpp"
#if HAS_HA_ASSIST
#include "../src/app/audio_byte_stream.h"
#endif

std::map<std::string, std::string> storage_test_files;
bool storage_test_fail_open = false;
size_t storage_test_write_limit = SIZE_MAX;
FakeLittleFS LittleFS;
static bool ota = false;
static bool guard_valid = true;
static volatile bool stopped = false;
bool ota_activity_is_active() { return ota; }
static bool playback_guard(uint32_t generation) { return guard_valid && generation == 7; }
void audio_log_starvation(const AudioStarvationStats&) {}
char* sound_store_path(const char* name, char* output, size_t capacity) {
    snprintf(output, capacity, "/sounds/%s.mp3", name);
    return output;
}

class TestOutput : public AudioOutputDriver {
public:
    size_t frames = 0;
    size_t interrupt_after = SIZE_MAX;
    unsigned interruption = 0;
    bool fail = false;
    bool begin(uint32_t) override { return true; }
    bool setVolume(uint8_t) override { return true; }
    bool setMuted(bool) override { return true; }
    bool isAvailable() const override { return true; }
    bool end() override { return true; }
    bool write(const int16_t*, size_t count) override {
        frames += count;
        if (frames >= interrupt_after) {
            if (interruption == 1) stopped = true;
            if (interruption == 2) guard_valid = false;
            if (interruption == 3) ota = true;
        }
        return !fail;
    }
};
bool audio_write_with_stats(AudioOutputDriver* driver, const int16_t* frames,
                            size_t count, AudioStarvationStats*) {
    return driver->write(frames, count);
}

int main() {
    uint64_t duration_us = 0;
    assert(sound_player_duration_add(&duration_us, 1152, 44100));
    assert(duration_us > 0);
    std::string frame(417, '\0');
    frame[0] = char(0xff);
    frame[1] = char(0xfb);
    frame[2] = char(0x90);
    storage_test_files["/sounds/clip.mp3"] = frame + frame + frame;
    TestOutput output;
    assert(sound_player_play(&output, "clip", &stopped, playback_guard, 7));
    const size_t clip_frames = output.frames;
    assert(clip_frames > 0);
    SoundPlayer* incremental = sound_player_begin_path(&output, "/sounds/clip.mp3");
    assert(incremental && !sound_player_restart(incremental));
    while (sound_player_step(incremental) == SOUND_PLAYER_STEP_PLAYING) {}
    assert(sound_player_restart(incremental));
    const size_t before_restart = output.frames;
    while (sound_player_step(incremental) == SOUND_PLAYER_STEP_PLAYING) {}
    assert(output.frames - before_restart == clip_frames);
    sound_player_close(incremental);
    for (unsigned interruption = 1; interruption <= 3; ++interruption) {
        stopped = ota = false;
        guard_valid = true;
        output = TestOutput();
        output.interrupt_after = clip_frames + 1;
        output.interruption = interruption;
        sound_player_play(&output, "clip", &stopped, playback_guard, 7, true);
        assert(output.frames > clip_frames && output.frames <= clip_frames * 2);
        assert(interruption != 1 || stopped);
        assert(interruption != 2 || !guard_valid);
        assert(interruption != 3 || ota);
    }
    stopped = ota = false;
    guard_valid = true;
    output = TestOutput();
    output.fail = true;
    assert(!sound_player_play(&output, "clip", &stopped, playback_guard, 7, true));
    output = TestOutput();
    storage_test_files["/sounds/empty.mp3"] = "";
    assert(!sound_player_play(&output, "empty", &stopped, playback_guard, 7, true));
    storage_test_files["/sounds/corrupt.mp3"] = std::string(100, '\0');
    assert(!sound_player_play(&output, "corrupt", &stopped, playback_guard, 7, true));
    assert(!sound_player_play(&output, "missing", &stopped, playback_guard, 7, true));
    assert(output.frames == 0);
#if HAS_HA_ASSIST
    const std::string clip = frame + frame + frame;
    std::string tag("ID3\x04\x00\x00\x00\x00\x00\x14", 10);
    tag += std::string(20, 'T');
    // Feeds bytes in small chunks through a ring smaller than the clip, stepping
    // the player like the audio task. Waiting must never be reported as an error.
    const auto stream_frames = [&](const std::string& bytes, bool finish, bool abort_midway) {
        AudioByteStream* stream = AudioByteStream::create(512);
        assert(stream);
        TestOutput streamed;
        SoundPlayer* player = sound_player_begin_stream(&streamed, stream);
        assert(player);
        size_t offset = 0;
        unsigned waits = 0;
        SoundPlayerStepResult step = SOUND_PLAYER_STEP_WAITING;
        while (step == SOUND_PLAYER_STEP_PLAYING || step == SOUND_PLAYER_STEP_WAITING) {
            if (offset < bytes.size())
                offset += stream->write(reinterpret_cast<const uint8_t*>(bytes.data()) + offset,
                                        std::min<size_t>(37, bytes.size() - offset));
            else if (abort_midway) stream->abort();
            else if (finish) stream->finish();
            else if (waits > 1000) break;
            step = sound_player_step(player);
            if (step == SOUND_PLAYER_STEP_WAITING) ++waits;
        }
        sound_player_close(player);
        stream->release();
        assert(waits > 0);
        return std::make_pair(step, streamed.frames);
    };
    auto result = stream_frames(tag + clip, true, false);
    assert(result.first == SOUND_PLAYER_STEP_COMPLETE && result.second == clip_frames);
    result = stream_frames(clip, false, false);
    assert(result.first == SOUND_PLAYER_STEP_WAITING); // No EOF yet: keep waiting, not an error.
    result = stream_frames(clip, false, true);
    assert(result.first == SOUND_PLAYER_STEP_ERROR);
    result = stream_frames(std::string(100, '\0') + clip, true, false);
    assert(result.first == SOUND_PLAYER_STEP_COMPLETE && result.second == clip_frames);
    result = stream_frames(std::string(100, '\0'), true, false);
    assert(result.first == SOUND_PLAYER_STEP_ERROR && result.second == 0);

    AudioByteStream* live = AudioByteStream::create(512);
    assert(live);
    TestOutput live_output;
    SoundPlayer* live_player = sound_player_begin_stream(&live_output, live);
    assert(live_player);
    size_t live_offset = 0;
    SoundPlayerStepResult live_step = SOUND_PLAYER_STEP_WAITING;
    while (live_offset < clip.size()) {
        live_offset += live->write(reinterpret_cast<const uint8_t*>(clip.data()) + live_offset,
                                   std::min<size_t>(37, clip.size() - live_offset));
        live_step = sound_player_step(live_player);
        assert(live_step == SOUND_PLAYER_STEP_PLAYING || live_step == SOUND_PLAYER_STEP_WAITING);
    }
    do {
        live_step = sound_player_step(live_player);
    } while (live_step == SOUND_PLAYER_STEP_PLAYING);
    assert(live_step == SOUND_PLAYER_STEP_WAITING && live_output.frames > 0);
    const size_t before_recovery = live_output.frames;
    live_offset = 0;
    while (live_offset < clip.size()) {
        live_offset += live->write(reinterpret_cast<const uint8_t*>(clip.data()) + live_offset,
                                   std::min<size_t>(37, clip.size() - live_offset));
        live_step = sound_player_step(live_player);
        assert(live_step == SOUND_PLAYER_STEP_PLAYING || live_step == SOUND_PLAYER_STEP_WAITING);
    }
    live->finish();
    do {
        live_step = sound_player_step(live_player);
    } while (live_step == SOUND_PLAYER_STEP_PLAYING);
    assert(live_step == SOUND_PLAYER_STEP_COMPLETE && live_output.frames > before_recovery);
    sound_player_close(live_player);
    live->release();

    AudioByteStream* ring = AudioByteStream::create(8);
    const uint8_t bytes[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    uint8_t out[12] = {};
    assert(ring->write(bytes, 12) == 8 && ring->space() == 0);
    assert(ring->read(out, 5) == 5 && ring->write(bytes + 8, 4) == 4);
    assert(ring->read(out + 5, 12) == 7 && !memcmp(out, bytes, 12));
    assert(!ring->ended());
    ring->finish();
    assert(ring->ended() && ring->write(bytes, 1) == 0);
    ring->retain();
    ring->release();
    ring->release();
#endif
    std::puts("sound player loop: PASS");
}