#include <gtest/gtest.h>

#include "audio_decimator.h"
#include "ha_assist_pipeline.h"
#include "ha_satellite_proto.h"

#include <string.h>
#include <string>
#include <vector>

namespace proto = ha_satellite_proto;
using namespace ha_assist_pipeline;

namespace {
std::vector<uint8_t> event(uint32_t type, std::initializer_list<std::pair<const char*, const char*>> data) {
    std::vector<uint8_t> out(4096);
    proto::Writer writer(out.data(), out.size());
    writer.uint(1, type);
    for (const auto& pair : data) {
        uint8_t nested[1024];
        proto::Writer item(nested, sizeof(nested));
        item.string(1, pair.first);
        item.string(2, pair.second);
        writer.bytes(2, nested, item.size());
    }
    out.resize(writer.size());
    return out;
}

void visit(void* context, const char* name, size_t name_size, const char* value, size_t value_size) {
    static_cast<SatelliteEvent*>(context)->field(name, name_size, value, value_size);
}

SatelliteEvent decode(const std::vector<uint8_t>& payload) {
    SatelliteEvent result;
    EXPECT_TRUE(proto::decode_voice_event(payload.data(), payload.size(), result.type, visit, &result));
    return result;
}

void apply(SatelliteRun& run, uint32_t type, std::initializer_list<std::pair<const char*, const char*>> data,
           uint32_t now = 0) {
    const auto payload = event(type, data);
    run.apply(decode(payload), now);
}
} // namespace

TEST(HaSatelliteProto, DecodesEventDataPairs) {
    const auto payload = event(proto::EventTtsEnd, {{"url", "http://ha:8123/api/tts_proxy/a.mp3"}, {"x", "y"}});
    const auto decoded = decode(payload);
    EXPECT_EQ(decoded.type, static_cast<uint32_t>(proto::EventTtsEnd));
    EXPECT_EQ(std::string(decoded.url.data, decoded.url.size), "http://ha:8123/api/tts_proxy/a.mp3");
    EXPECT_EQ(decoded.text.data, nullptr);
}

TEST(HaSatelliteProto, RejectsMalformedEventsBeforeVisiting) {
    // A valid first pair, then a pair whose nested name length exceeds its container.
    const uint8_t payload[] = {0x08, 0x04, 0x12, 0x06, 0x0a, 0x01, 'a', 0x12, 0x01, 'b',
                               0x12, 0x04, 0x0a, 0x7f, 'a', 'b'};
    uint32_t type = 0;
    int visits = 0;
    const auto count = [](void* context, const char*, size_t, const char*, size_t) { ++*static_cast<int*>(context); };
    EXPECT_FALSE(proto::decode_voice_event(payload, sizeof(payload), type, count, &visits));
    EXPECT_EQ(visits, 0);

    const uint8_t truncated_varint[] = {0x08, 0x80};
    EXPECT_FALSE(proto::decode_voice_event(truncated_varint, sizeof(truncated_varint), type, count, &visits));
    const uint8_t overlong[] = {0x12, 0x05, 0x0a};
    EXPECT_FALSE(proto::decode_voice_event(overlong, sizeof(overlong), type, count, &visits));
}

TEST(HaSatelliteProto, EncodersReportOverflow) {
    uint8_t pcm[960]{};
    uint8_t out[1024];
    size_t size = 0;
    EXPECT_TRUE(proto::encode_voice_audio(out, sizeof(out), size, pcm, sizeof(pcm), false));
    EXPECT_GT(size, sizeof(pcm));
    EXPECT_FALSE(proto::encode_voice_audio(out, 900, size, pcm, sizeof(pcm), false));
    EXPECT_TRUE(proto::encode_voice_audio(out, sizeof(out), size, nullptr, 0, true));
    EXPECT_EQ(size, 2u); // Only end=true.
}

TEST(HaSatelliteProto, DecodesOnlyCanonical32ByteKeys) {
    uint8_t key[32] = {};
    ASSERT_TRUE(proto::decode_key("AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=", key));
    for (int i = 0; i < 32; ++i) EXPECT_EQ(key[i], i);
    memset(key, 0xaa, sizeof(key));
    for (const char* bad : {"", "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8",
                            "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh9=",
                            "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh-=",
                            "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=AAAA"})
        EXPECT_FALSE(proto::decode_key(bad, key)) << bad;
    EXPECT_FALSE(proto::decode_key(nullptr, key));
    EXPECT_EQ(key[0], 0xaa);
}

TEST(HaSatelliteRun, IgnoresEventsUntilAcceptedAndMapsReply) {
    SatelliteRun satellite;
    satellite.speak = true;
    apply(satellite, proto::EventSttEnd, {{"text", "lights on"}});
    EXPECT_FALSE(satellite.end_audio);

    satellite.accept(false);
    apply(satellite, proto::EventRunStart, {{"url", "/api/tts_proxy/early.mp3"}});
    EXPECT_EQ(satellite.reply_url(), nullptr);
    apply(satellite, proto::EventSttVadEnd, {});
    apply(satellite, proto::EventSttEnd, {{"text", "lights on"}});
    apply(satellite, proto::EventIntentEnd, {{"conversation_id", "c1"}, {"speech", "Done"}});
    apply(satellite, proto::EventTtsStart, {{"text", "Done"}});
    apply(satellite, proto::EventTtsEnd, {{"url", "/api/tts_proxy/final.mp3"}});
    EXPECT_STREQ(satellite.reply_url(), "/api/tts_proxy/final.mp3");
    apply(satellite, proto::EventRunEnd, {}, 1000);

    ha_assist_pipeline::Run run;
    run.speak = true;
    run.view.phase = HaAssistPhase::Listening;
    merge_satellite(run, satellite);
    EXPECT_STREQ(run.view.transcript, "lights on");
    EXPECT_STREQ(run.view.response, "Done");
    EXPECT_STREQ(run.conversation_id, "c1");
    EXPECT_EQ(run.view.phase, HaAssistPhase::Answering);
    EXPECT_TRUE(run.view.awaiting_speech);
    EXPECT_TRUE(run.ended && run.intent_finished && run.tts_finished);
    EXPECT_EQ(run.end_time, 1000u);
    EXPECT_EQ(run.error, nullptr);
}

TEST(HaSatelliteRun, StreamsEarlyUrlOnlyWhenAnnounced) {
    SatelliteRun satellite;
    satellite.accept(false);
    apply(satellite, proto::EventRunStart, {{"url", "/api/tts_proxy/early.mp3"}});
    apply(satellite, proto::EventIntentProgress, {{"tts_start_streaming", "1"}});
    EXPECT_STREQ(satellite.reply_url(), "/api/tts_proxy/early.mp3");
}

TEST(HaSatelliteRun, MapsErrorsBySpeechStage) {
    SatelliteRun refused;
    refused.accept(true);
    EXPECT_NE(refused.error, nullptr);

    SatelliteRun stt;
    stt.accept(false);
    apply(stt, proto::EventError, {{"code", "stt-no-text-recognized"}, {"message", "none"}});
    EXPECT_STREQ(stt.error, "No speech recognized. Try speaking again.");

    SatelliteRun speech;
    speech.speak = true;
    speech.accept(false);
    apply(speech, proto::EventIntentEnd, {{"conversation_id", "c"}, {"speech", "Done"}});
    apply(speech, proto::EventError, {{"code", "timeout"}});
    EXPECT_EQ(speech.error, nullptr);
    EXPECT_STREQ(speech.speech_warning, "Speech synthesis timed out.");

    SatelliteRun quiet;
    quiet.accept(false);
    apply(quiet, proto::EventIntentEnd, {{"speech", "Done"}});
    apply(quiet, proto::EventError, {{"code", "tts-failed"}});
    EXPECT_EQ(quiet.error, nullptr);
    EXPECT_EQ(quiet.speech_warning, nullptr);

    SatelliteRun dropped;
    dropped.accept(false);
    dropped.disconnect();
    EXPECT_STREQ(dropped.error, "Home Assistant disconnected.");
}

TEST(HaSatelliteRun, AcceptsOnlyConfiguredHttpOrigin) {
    EXPECT_STREQ(satellite_media_path("/api/tts_proxy/a.mp3", "ha.local", 8123), "/api/tts_proxy/a.mp3");
    EXPECT_STREQ(satellite_media_path("http://HA.local:8123/api/tts_proxy/a.mp3", "ha.local", 8123),
                 "/api/tts_proxy/a.mp3");
    EXPECT_STREQ(satellite_media_path("http://10.0.0.2/a.mp3", "10.0.0.2", 80), "/a.mp3");
    EXPECT_EQ(satellite_media_path("http://10.0.0.2/a.mp3", "10.0.0.2", 8123), nullptr);
    EXPECT_EQ(satellite_media_path("http://other:8123/a.mp3", "ha.local", 8123), nullptr);
    EXPECT_EQ(satellite_media_path("https://ha.local:8123/a.mp3", "ha.local", 8123), nullptr);
    EXPECT_EQ(satellite_media_path("http://user@ha.local:8123/a.mp3", "ha.local", 8123), nullptr);
    EXPECT_EQ(satellite_media_path("http://ha.local:81234/a.mp3", "ha.local", 8123), nullptr);
    EXPECT_EQ(satellite_media_path("//ha.local/a.mp3", "ha.local", 80), nullptr);
}

TEST(AudioDecimator, PartialReadsMatchAlignedBlocks) {
    using Decimator = AudioDecimator<6, 480>;
    for (uint32_t rate : {48000u, 96000u}) {
        std::vector<int16_t> input(4800 * 2);
        for (size_t i = 0; i < input.size(); ++i) input[i] = static_cast<int16_t>((i * 7919) % 20000 - 10000);
        Decimator aligned, partial;
        ASSERT_TRUE(aligned.init(rate));
        ASSERT_TRUE(partial.init(rate));
        std::vector<int16_t> expected, actual;
        int16_t out[480];
        for (size_t frame = 0; frame < 4800; frame += 480) {
            const size_t count = aligned.process(&input[frame * 2], 480, 2, 1, out);
            expected.insert(expected.end(), out, out + count);
        }
        const size_t reads[] = {1, 479, 7, 480, 5, 13, 333, 480, 2};
        size_t frame = 0;
        for (size_t i = 0; frame < 4800; ++i) {
            size_t count = reads[i % (sizeof(reads) / sizeof(reads[0]))];
            if (count > 4800 - frame) count = 4800 - frame;
            const size_t produced = partial.process(&input[frame * 2], count, 2, 1, out);
            ASSERT_LE(produced, 480u);
            actual.insert(actual.end(), out, out + produced);
            frame += count;
        }
        EXPECT_EQ(actual, expected) << rate;
        EXPECT_EQ(expected.size(), 4800 * 16000 / rate);
    }
    Decimator invalid;
    EXPECT_FALSE(invalid.init(44100));
    EXPECT_FALSE(invalid.init(112000));
}
