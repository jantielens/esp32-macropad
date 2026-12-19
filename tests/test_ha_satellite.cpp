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

TEST(HaSatelliteProto, DecodesAnnouncementAndOptionalFields) {
    uint8_t payload[128];
    proto::Writer writer(payload, sizeof(payload));
    writer.string(1, "/speech.mp3");
    writer.string(2, "Hello");
    writer.string(3, "/chime.mp3");
    writer.boolean(4, true);
    proto::Announcement request;
    ASSERT_TRUE(proto::decode_announcement(payload, writer.size(), request));
    EXPECT_STREQ(request.media_id, "/speech.mp3");
    EXPECT_STREQ(request.text, "Hello");
    EXPECT_STREQ(request.preannounce_media_id, "/chime.mp3");
    EXPECT_TRUE(request.start_conversation);
    ASSERT_TRUE(proto::decode_announcement(payload, 0, request));
    EXPECT_FALSE(request.start_conversation);
    EXPECT_STREQ(request.media_id, "");
}

TEST(HaSatelliteProto, AdvertisesOnlyAllowedStartConversation) {
    const proto::DeviceInfo info{"test", "Test", "00:00:00:00:00:00", "1", "now", "board", "maker"};
    for (bool allowed : {false, true}) {
        uint8_t payload[256];
        size_t size = 0;
        ASSERT_TRUE(proto::encode_device_info(payload, sizeof(payload), size, info, allowed));
        proto::Reader reader(payload, size);
        proto::Field field;
        uint32_t flags = 0;
        while (reader.next(field)) if (field.number == 17) flags = static_cast<uint32_t>(field.value);
        EXPECT_FALSE(reader.error());
        EXPECT_NE(flags & proto::voice_feature_announce, 0u);
        EXPECT_EQ((flags & proto::voice_feature_start_conversation) != 0, allowed);
    }
}

TEST(HaSatelliteProto, EncodesAnnouncementCompletion) {
    uint8_t payload[8];
    size_t size = 0;
    ASSERT_TRUE(proto::encode_announce_finished(payload, sizeof(payload), size, false));
    EXPECT_EQ(size, 0u);
    ASSERT_TRUE(proto::encode_announce_finished(payload, sizeof(payload), size, true));
    proto::Reader reader(payload, size);
    proto::Field field;
    ASSERT_TRUE(reader.next(field));
    EXPECT_EQ(field.number, 1u);
    EXPECT_EQ(field.value, 1u);
}

TEST(HaSatelliteProto, RejectsInvalidAnnouncementWithoutChangingOutput) {
    proto::Announcement request;
    strcpy(request.text, "unchanged");
    const uint8_t truncated[] = {0x0a, 0x03, 'a'};
    EXPECT_FALSE(proto::decode_announcement(truncated, sizeof(truncated), request));
    const uint8_t embedded_nul[] = {0x12, 0x03, 'a', 0, 'b'};
    EXPECT_FALSE(proto::decode_announcement(embedded_nul, sizeof(embedded_nul), request));
    const uint8_t wrong_type[] = {0x22, 0x00};
    EXPECT_FALSE(proto::decode_announcement(wrong_type, sizeof(wrong_type), request));
    const uint8_t truncated_varint[] = {0x20, 0x80};
    EXPECT_FALSE(proto::decode_announcement(truncated_varint, sizeof(truncated_varint), request));
    std::vector<uint8_t> payload(1100);
    proto::Writer writer(payload.data(), payload.size());
    std::string too_long(1025, 'x');
    writer.string(2, too_long.c_str());
    ASSERT_TRUE(writer.ok());
    EXPECT_FALSE(proto::decode_announcement(payload.data(), writer.size(), request));
    EXPECT_STREQ(request.text, "unchanged");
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
