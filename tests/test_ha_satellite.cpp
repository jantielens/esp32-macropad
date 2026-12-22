#include <gtest/gtest.h>

#include "audio_decimator.h"
#include "ha_assist_pipeline.h"
#include "ha_media_http.h"
#include "ha_native_proto.h"
#include "ha_events.h"
#include "ha_satellite.h"

#include <algorithm>
#include <string.h>
#include <string>
#include <vector>

namespace proto = ha_native_proto;
using namespace ha_assist_pipeline;

namespace {
struct MediaBodyFixture {
    explicit MediaBodyFixture(const char* text) : input(text) {}
    std::string input;
    std::string output;
    size_t position = 0;
    size_t fail_at = SIZE_MAX;
    bool fail_write = false;

    HaMediaHttpBody body() {
        return {this,
            [](void* context, uint8_t* data, size_t capacity) {
                auto& fixture = *static_cast<MediaBodyFixture*>(context);
                if (fixture.position >= fixture.fail_at) return -1;
                const size_t count = std::min({capacity, size_t{3}, fixture.input.size() - fixture.position,
                                               fixture.fail_at - fixture.position});
                memcpy(data, fixture.input.data() + fixture.position, count);
                fixture.position += count;
                return static_cast<int>(count);
            },
            [](void* context, const uint8_t* data, size_t size) {
                auto& fixture = *static_cast<MediaBodyFixture*>(context);
                if (fixture.fail_write) return false;
                fixture.output.append(reinterpret_cast<const char*>(data), size);
                return true;
            }};
    }
};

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

TEST(HaMediaHttp, HandlesFiniteAndUnknownLengthShortReads) {
    MediaBodyFixture finite{"abcdef"};
    EXPECT_TRUE(ha_media_http_read_body(finite.body(), false, 6));
    EXPECT_EQ(finite.output, "abcdef");
    MediaBodyFixture live{"abcdefgh"};
    EXPECT_TRUE(ha_media_http_read_body(live.body(), false, -1));
    EXPECT_EQ(live.output, "abcdefgh");
    MediaBodyFixture short_file{"abc"};
    EXPECT_FALSE(ha_media_http_read_body(short_file.body(), false, 4));
}

TEST(HaMediaHttp, DecodesChunkedAndRejectsBrokenOrCancelledStreams) {
    MediaBodyFixture chunked{"3\r\nabc\r\n2;ext=1\r\nde\r\n0\r\nX: y\r\n\r\n"};
    EXPECT_TRUE(ha_media_http_read_body(chunked.body(), true, -1));
    EXPECT_EQ(chunked.output, "abcde");
    MediaBodyFixture malformed{"3\r\nabcXX0\r\n\r\n"};
    EXPECT_FALSE(ha_media_http_read_body(malformed.body(), true, -1));
    MediaBodyFixture truncated{"3\r\nab"};
    EXPECT_FALSE(ha_media_http_read_body(truncated.body(), true, -1));
    MediaBodyFixture cancelled{"3\r\nabc\r\n0\r\n\r\n"};
    cancelled.fail_at = 4;
    EXPECT_FALSE(ha_media_http_read_body(cancelled.body(), true, -1));
    MediaBodyFixture consumer_closed{"abcdef"};
    consumer_closed.fail_write = true;
    EXPECT_FALSE(ha_media_http_read_body(consumer_closed.body(), false, -1));
}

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

TEST(HaEvents, EncodesDiscoveryAndMomentaryEvent) {
    uint8_t payload[512];
    size_t size = 0;
    ASSERT_TRUE(proto::encode_event_info(payload, sizeof(payload), size, proto::automation_event,
                                         ha_event_types(), HA_EVENT_TYPE_COUNT));
    proto::Reader info(payload, size);
    proto::Field field;
    std::vector<std::string> types;
    bool key_seen = false;
    while (info.next(field)) {
        if (field.number == 2) {
            EXPECT_EQ(field.value, proto::automation_event.key);
            key_seen = true;
        }
        if (field.number == 9)
            types.emplace_back(reinterpret_cast<const char*>(field.data), field.size);
    }
    ASSERT_TRUE(key_seen);
    ASSERT_EQ(types.size(), HA_EVENT_TYPE_COUNT);
    EXPECT_EQ(types.front(), "event_01");
    EXPECT_EQ(types.back(), "event_20");
    ASSERT_TRUE(proto::encode_event_state(payload, sizeof(payload), size, proto::automation_event.key, "event_02"));
    proto::Reader state(payload, size);
    ASSERT_TRUE(state.next(field));
    EXPECT_EQ(field.number, 1u);
    EXPECT_EQ(field.value, proto::automation_event.key);
    ASSERT_TRUE(state.next(field));
    EXPECT_EQ(field.number, 2u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(field.data), field.size), "event_02");
    EXPECT_FALSE(state.next(field));
}

TEST(HaEvents, MarksBusEventsWithoutChangingServiceRequests) {
    uint8_t payload[256];
    size_t size = 0;
    const proto::ActionField data[] = {{"event_name", "pressed", false}, {"count", "2", true}};
    for (bool event : {false, true}) {
        ASSERT_TRUE(proto::encode_action_request(payload, sizeof(payload), size, "esphome.macropad", data, 2, event));
        proto::Reader reader(payload, size);
        proto::Field field;
        bool marked = false;
        bool plain = false;
        bool parsed = false;
        while (reader.next(field)) {
            if (field.number == 2) plain = true;
            if (field.number == 3) parsed = true;
            if (field.number == 5) marked = field.value == 1;
        }
        EXPECT_TRUE(plain);
        EXPECT_TRUE(parsed);
        EXPECT_EQ(marked, event);
    }
}

TEST(HaEvents, QueuePreservesDuplicatesAndOrderAndRejectsOverflow) {
    HaEventQueue queue;
    ASSERT_TRUE(queue.push(false, "pressed", "{}", 2));
    ASSERT_TRUE(queue.push(false, "pressed", "{}", 2));
    ASSERT_TRUE(queue.push(true, "event_20", "", 3));
    EXPECT_FALSE(queue.push(true, "event_01", "", 3));
    HaEventRequest event;
    ASSERT_TRUE(queue.pop(event));
    EXPECT_FALSE(event.entity);
    EXPECT_STREQ(event.name, "pressed");
    EXPECT_EQ(event.ota_epoch, 2u);
    EXPECT_TRUE(ha_event_deliverable(event, 2, false));
    EXPECT_FALSE(ha_event_deliverable(event, 2, true));
    EXPECT_FALSE(ha_event_deliverable(event, 3, false));
    ASSERT_TRUE(queue.pop(event));
    EXPECT_STREQ(event.name, "pressed");
    ASSERT_TRUE(queue.pop(event));
    EXPECT_TRUE(event.entity);
    EXPECT_STREQ(event.name, "event_20");
    EXPECT_EQ(event.ota_epoch, 3u);
    EXPECT_FALSE(queue.pop(event));
    HaEventQueue reconnected;
    EXPECT_FALSE(reconnected.pop(event));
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

TEST(HaSatelliteProto, DecodesMediaPlayerCommandsAndDefaults) {
    uint8_t payload[256];
    proto::Writer writer(payload, sizeof(payload));
    writer.fixed32(1, 0x4d505331);
    writer.boolean(4, true);
    writer.float32(5, 0.75f);
    writer.boolean(6, true);
    writer.string(7, "http://ha:8123/api/esphome/ffmpeg_proxy/test/stream.mp3");
    writer.boolean(8, true);
    writer.boolean(9, true);
    proto::MediaPlayerCommand command;
    ASSERT_TRUE(proto::decode_media_player_command(payload, writer.size(), command));
    EXPECT_EQ(command.key, 0x4d505331u);
    EXPECT_FALSE(command.has_command);
    EXPECT_TRUE(command.has_volume);
    EXPECT_FLOAT_EQ(command.volume, 0.75f);
    EXPECT_TRUE(command.has_media_url);
    EXPECT_STREQ(command.media_url, "http://ha:8123/api/esphome/ffmpeg_proxy/test/stream.mp3");
    EXPECT_TRUE(command.has_announcement);
    EXPECT_TRUE(command.announcement);

    proto::Writer zero(payload, sizeof(payload));
    zero.fixed32(1, 0x4d505331);
    zero.boolean(2, true);
    zero.boolean(4, true);
    ASSERT_TRUE(proto::decode_media_player_command(payload, zero.size(), command));
    EXPECT_TRUE(command.has_command);
    EXPECT_EQ(command.command, 0u);
    EXPECT_TRUE(command.has_volume);
    EXPECT_FLOAT_EQ(command.volume, 0);
    EXPECT_FALSE(command.has_media_url);
}

TEST(HaSatelliteProto, RejectsInvalidMediaPlayerCommandsWithoutChangingOutput) {
    proto::MediaPlayerCommand command;
    command.key = 42;
    uint8_t payload[1024];
    proto::Writer oversized(payload, sizeof(payload));
    oversized.fixed32(1, 1);
    oversized.boolean(6, true);
    std::string url(512, 'x');
    oversized.string(7, url.c_str());
    ASSERT_TRUE(oversized.ok());
    EXPECT_FALSE(proto::decode_media_player_command(payload, oversized.size(), command));
    EXPECT_EQ(command.key, 42u);

    proto::Writer invalid_volume(payload, sizeof(payload));
    invalid_volume.fixed32(1, 1);
    invalid_volume.boolean(4, true);
    invalid_volume.fixed32(5, 0x7fc00000); // NaN
    EXPECT_FALSE(proto::decode_media_player_command(payload, invalid_volume.size(), command));

    const uint8_t invalid_type[] = {0x0d, 1, 0, 0, 0, 0x22, 0};
    EXPECT_FALSE(proto::decode_media_player_command(invalid_type, sizeof(invalid_type), command));
    const uint8_t truncated[] = {0x0d, 1, 0, 0, 0, 0x3a, 4, 'x'};
    EXPECT_FALSE(proto::decode_media_player_command(truncated, sizeof(truncated), command));
    const uint8_t embedded_nul[] = {0x0d, 1, 0, 0, 0, 0x30, 1, 0x3a, 3, 'x', 0, 'y'};
    EXPECT_FALSE(proto::decode_media_player_command(embedded_nul, sizeof(embedded_nul), command));
    const uint8_t missing_presence[] = {0x0d, 1, 0, 0, 0, 0x20, 1, 0x48, 1};
    EXPECT_FALSE(proto::decode_media_player_command(missing_presence, sizeof(missing_presence), command));
    EXPECT_EQ(command.key, 42u);
}

TEST(HaSatelliteProto, AdvertisesOnlyProvidedVoiceFeatures) {
    const proto::DeviceInfo info{"test", "Test", "00:00:00:00:00:00", "1", "now", "board", "maker", 0, false};
    const uint32_t announce = proto::voice_feature_voice_assistant | proto::voice_feature_announce;
    for (uint32_t requested : {0u, announce, announce | proto::voice_feature_start_conversation}) {
        uint8_t payload[256];
        size_t size = 0;
        ASSERT_TRUE(proto::encode_device_info(payload, sizeof(payload), size, info, requested));
        proto::Reader reader(payload, size);
        proto::Field field;
        uint32_t flags = 0;
        while (reader.next(field)) if (field.number == 17) flags = static_cast<uint32_t>(field.value);
        EXPECT_FALSE(reader.error());
        EXPECT_EQ(flags, requested);
    }
}

TEST(HaSatellite, OmitsSpeakerFeaturesWithoutPlayback) {
    const uint32_t expected = proto::voice_feature_voice_assistant | proto::voice_feature_api_audio;
    EXPECT_EQ(ha_satellite_advertised_voice_features(false), expected);
    EXPECT_EQ(ha_satellite_advertised_voice_features(true), expected);
}

TEST(HaSatelliteProto, AdvertisesImplementedMediaFormatsAndFeatures) {
    uint8_t payload[256];
    size_t size = 0;
    ASSERT_TRUE(proto::encode_media_player_info(payload, sizeof(payload), size, proto::speaker_media_player));
    proto::Reader reader(payload, size);
    proto::Field field;
    std::vector<uint32_t> purposes;
    uint32_t features = 0;
    while (reader.next(field)) {
        if (field.number == 11) features = static_cast<uint32_t>(field.value);
        if (field.number != 9) continue;
        proto::Reader format(field.data, field.size);
        proto::Field item;
        uint32_t purpose = 0;
        bool mp3 = false;
        while (format.next(item)) {
            if (item.number == 1) mp3 = item.size == 3 && !memcmp(item.data, "mp3", 3);
            if (item.number == 4) purpose = static_cast<uint32_t>(item.value);
        }
        EXPECT_FALSE(format.error());
        EXPECT_TRUE(mp3);
        purposes.push_back(purpose);
    }
    EXPECT_FALSE(reader.error());
    EXPECT_EQ(purposes, (std::vector<uint32_t>{0, 1}));
    EXPECT_EQ(features, proto::media_player_feature_volume_set | proto::media_player_feature_play_media |
                        proto::media_player_feature_stop | proto::media_player_feature_browse_media |
                        proto::media_player_feature_announce);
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

TEST(HaMediaUrl, PreservesSafeQueriesAndRejectsUnsafeUrls) {
    char host[32];
    uint16_t port = 0;
    const char* url = "http://ha.local:8123/api/esphome/ffmpeg_proxy/device/stream.mp3?token=a%2Fb";
    EXPECT_STREQ(ha_media_parse_url(url, host, sizeof(host), port),
                 "/api/esphome/ffmpeg_proxy/device/stream.mp3?token=a%2Fb");
    EXPECT_STREQ(host, "ha.local");
    EXPECT_EQ(port, 8123);
    EXPECT_STREQ(ha_media_parse_url("http://10.0.0.2/a.mp3", host, sizeof(host), port), "/a.mp3");
    EXPECT_EQ(port, 80);
    for (const char* bad : {"https://ha.local:8123/audio.mp3", "http://user@ha.local:8123/audio.mp3",
                            "/audio.mp3", "http://ha.local:0/a", "http://ha.local:65536/a", "http://:80/a",
                            "http://ha.local/audio/../secret", "http://ha.local/audio/%2e%2e/secret",
                            "http://ha.local/audio%2fsecret", "http://ha.local/audio%5csecret",
                            "http://ha.local/audio?token=%00", "http://ha.local/audio?token=%xx",
                            "http://ha.local/audio#fragment", "http://ha.local//other/a"}) {
        EXPECT_EQ(ha_media_parse_url(bad, host, sizeof(host), port), nullptr) << bad;
    }
    EXPECT_EQ(ha_media_parse_url("http://a-very-long-host-name-beyond-limit.local/a", host, 16, port), nullptr);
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
