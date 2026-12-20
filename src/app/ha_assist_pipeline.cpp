#include "ha_assist_pipeline.h"

#if HAS_HA_ASSIST
#include "utf8_fit.h"
#if HAS_HA_ASSIST_SATELLITE
#include "ha_satellite_proto.h"
#endif
#include <string.h>
#include <strings.h>

namespace ha_assist_pipeline {
namespace {
constexpr uint32_t context_timeout = 300000;
constexpr const char* invalid_event = "Home Assistant returned an incomplete Assist event.";

template<size_t N>
bool copy_field(char (&destination)[N], const char* value) {
    if (!value || strlen(value) >= N) return false;
    strcpy(destination, value);
    return true;
}

template<size_t N>
bool copy_text(char (&destination)[N], const char* value) {
    const size_t length = strlen(value);
    const size_t bytes = utf8_fit(value, length, N - 1);
    memcpy(destination, value, bytes);
    destination[bytes] = '\0';
    return bytes != length;
}

void read_tts(Run& run, JsonObjectConst output) {
    if (output.isNull()) return;
    if (!output["url"].isNull() && !copy_field(run.tts_url, output["url"].as<const char*>()))
        run.tts_url[0] = '\0';
    if (!output["mime_type"].isNull() && !copy_field(run.tts_mime, output["mime_type"].as<const char*>()))
        run.tts_mime[0] = '\0';
}

#if HAS_HA_ASSIST_SATELLITE
template<size_t N>
bool copy_field(char (&destination)[N], const SatelliteText& value) {
    if (!value.data || value.size >= N || memchr(value.data, '\0', value.size)) return false;
    memcpy(destination, value.data, value.size);
    destination[value.size] = '\0';
    return true;
}

template<size_t N>
bool copy_text(char (&destination)[N], const SatelliteText& value) {
    const size_t bytes = utf8_fit(value.data ? value.data : "", value.size, N - 1);
    if (bytes) memcpy(destination, value.data, bytes);
    destination[bytes] = '\0';
    return bytes != value.size;
}

bool text_equals(const SatelliteText& value, const char* expected) {
    const size_t size = strlen(expected);
    return value.data && value.size == size && !memcmp(value.data, expected, size);
}
#endif

const char* stage_error(const char* code) {
    if (!strcmp(code, "timeout")) return "Home Assistant Assist timed out.";
    if (!strcmp(code, "stt-no-text-recognized")) return "No speech recognized. Try speaking again.";
    if (!strcmp(code, "stt-provider-unsupported-metadata")) return "The Assist speech provider rejected the microphone format.";
    if (!strncmp(code, "stt-", 4)) return "Speech recognition failed. Check the Assist pipeline.";
    if (!strncmp(code, "intent-", 7)) return "Conversation failed. Check the Assist pipeline.";
    return "Home Assistant Assist failed. Check the Assist pipeline.";
}
} // namespace

const char* Context::recent(uint32_t now, const char* pipeline) {
    if (strcmp(pipeline_id, pipeline)) {
        id[0] = '\0';
        copy_field(pipeline_id, pipeline);
    }
    return id[0] && now - last_success < context_timeout ? id : nullptr;
}

void Context::remember(const char* conversation_id, uint32_t now) {
    if (!copy_field(id, conversation_id)) id[0] = '\0';
    last_success = now;
}

Send Run::receive(JsonObjectConst message, uint32_t now) {
    if (error || speech_warning) return Send::Nothing;
    const char* type = message["type"];
    if (!type) {
        error = invalid_event;
        return Send::Nothing;
    }
    if (!strcmp(type, "auth_required")) return Send::Auth;
    if (!strcmp(type, "auth_ok")) return Send::Run;
    if (!strcmp(type, "auth_invalid")) {
        error = "Home Assistant rejected the access token. Check Home Assistant settings.";
        return Send::Nothing;
    }
    if (!message["id"].is<uint32_t>() || message["id"].as<uint32_t>() != view.session)
        return Send::Nothing;
    if (!strcmp(type, "result")) {
        acknowledged = message["success"].is<bool>() && message["success"].as<bool>();
        if (!acknowledged) error = "Home Assistant rejected the run. Check the Assist pipeline ID and settings.";
        return Send::Nothing;
    }
    if (strcmp(type, "event")) return Send::Nothing;
    const auto event = message["event"].as<JsonObjectConst>();
    const char* kind = event["type"];
    const auto data = event["data"].as<JsonObjectConst>();
    if (!acknowledged || !kind) {
        error = invalid_event;
    } else if (!strcmp(kind, "error")) {
        const char* code = data["code"] | "";
        if (speak && intent_finished && view.response[0])
            speech_warning = !strcmp(code, "timeout") ? "Speech synthesis timed out." : "Home Assistant speech synthesis failed.";
        else error = stage_error(code);
    } else if (ended) {
        return Send::Nothing;
    } else if (!strcmp(kind, "run-start")) {
        const auto id = data["runner_data"]["stt_binary_handler_id"];
        if (handler || !id.is<uint8_t>()) error = invalid_event;
        else handler = id.as<uint8_t>();
        if (!handler) error = invalid_event;
        if (speak) read_tts(*this, data["tts_output"].as<JsonObjectConst>());
    } else if (!strcmp(kind, "stt-vad-end") || !strcmp(kind, "stt-end")) {
        if (!handler) error = invalid_event;
        end_audio = true;
        if (!strcmp(kind, "stt-end")) {
            const char* text = data["stt_output"]["text"];
            if (!text) error = invalid_event;
            else view.transcript_truncated = copy_text(view.transcript, text);
        }
        view.phase = HaAssistPhase::Thinking;
        ++view.revision;
    } else if (!strcmp(kind, "intent-end")) {
        const auto output = data["intent_output"].as<JsonObjectConst>();
        const auto response = output["response"].as<JsonObjectConst>();
        if (response.isNull()) error = invalid_event;
        else {
            intent_finished = true;
            if (!copy_field(conversation_id, output["conversation_id"].as<const char*>()))
                conversation_id[0] = '\0';
            auto speech = response["speech"]["plain"]["speech"];
            if (!speech.isNull() && !speech.is<const char*>()) error = invalid_event;
            else view.response_truncated = copy_text(view.response, speech | "");
            view.awaiting_speech = speak && view.response[0];
            ++view.revision;
        }
    } else if (!strcmp(kind, "tts-start")) {
        if (speak) {
            view.phase = HaAssistPhase::Answering;
            ++view.revision;
        }
    } else if (!strcmp(kind, "tts-end")) {
        if (speak) {
            read_tts(*this, data["tts_output"].as<JsonObjectConst>());
            tts_finished = true;
        }
    } else if (!strcmp(kind, "run-end")) {
        end_audio = true;
        ended = true;
        end_time = now;
    }
    return Send::Nothing;
}

#if HAS_HA_ASSIST_SATELLITE
void SatelliteEvent::field(const char* name, size_t name_size, const char* value, size_t value_size) {
    const SatelliteText text_value{value, value_size};
    const SatelliteText key{name, name_size};
    if (text_equals(key, "text")) text = text_value;
    else if (text_equals(key, "url")) url = text_value;
    else if (text_equals(key, "conversation_id")) conversation_id = text_value;
    else if (text_equals(key, "speech")) speech = text_value;
    else if (text_equals(key, "code")) code = text_value;
    else if (text_equals(key, "tts_start_streaming")) tts_start_streaming = text_value;
}

void SatelliteRun::accept(bool refused) {
    if (accepted || error) return;
    accepted = !refused;
    if (refused) error = "Home Assistant refused the satellite run. Check the device's Assist pipeline.";
    ++revision;
}

void SatelliteRun::apply(const SatelliteEvent& event, uint32_t now) {
    namespace proto = ha_satellite_proto;
    if (!accepted || error || speech_warning) return;
    if (event.type == proto::EventError) {
        char code[48]{};
        if (!copy_field(code, event.code)) code[0] = '\0';
        if (intent_finished && response[0]) {
            if (speak) speech_warning = !strcmp(code, "timeout") ? "Speech synthesis timed out." :
                "Home Assistant speech synthesis failed.";
        } else error = stage_error(code);
        ++revision;
        return;
    }
    if (ended) return;
    switch (event.type) {
    case proto::EventRunStart:
        if (!copy_field(early_url, event.url)) early_url[0] = '\0';
        break;
    case proto::EventSttVadEnd:
        end_audio = true;
        break;
    case proto::EventSttEnd:
        end_audio = true;
        transcript_truncated = copy_text(transcript, event.text);
        break;
    case proto::EventIntentProgress:
        if (text_equals(event.tts_start_streaming, "1")) stream_tts = true;
        break;
    case proto::EventIntentEnd:
        intent_finished = true;
        if (!copy_field(conversation_id, event.conversation_id)) conversation_id[0] = '\0';
        response_truncated = copy_text(response, event.speech);
        break;
    case proto::EventTtsStart:
        tts_started = true;
        break;
    case proto::EventTtsEnd:
        tts_finished = true;
        if (!copy_field(tts_url, event.url)) tts_url[0] = '\0';
        break;
    case proto::EventRunEnd:
        end_audio = ended = true;
        end_time = now;
        break;
    default:
        return;
    }
    ++revision;
}

void SatelliteRun::disconnect() {
    if (!error) error = "Home Assistant disconnected.";
    ++revision;
}

const char* SatelliteRun::reply_url() const {
    if (stream_tts && early_url[0]) return early_url;
    return tts_finished && tts_url[0] ? tts_url : nullptr;
}

void merge_satellite(Run& run, const SatelliteRun& satellite) {
    auto& view = run.view;
    bool changed = false;
    if (!run.error && satellite.error) run.error = satellite.error;
    if (!run.speech_warning && satellite.speech_warning) run.speech_warning = satellite.speech_warning;
    run.acknowledged = satellite.accepted;
    run.end_audio = satellite.end_audio;
    run.ended = satellite.ended;
    run.end_time = satellite.end_time;
    run.intent_finished = satellite.intent_finished;
    run.tts_finished = satellite.tts_finished;
    strcpy(run.conversation_id, satellite.conversation_id);
    if (strcmp(view.transcript, satellite.transcript)) {
        strcpy(view.transcript, satellite.transcript);
        view.transcript_truncated = satellite.transcript_truncated;
        changed = true;
    }
    if (strcmp(view.response, satellite.response)) {
        strcpy(view.response, satellite.response);
        view.response_truncated = satellite.response_truncated;
        view.awaiting_speech = run.speak && view.response[0] && !view.playing;
        changed = true;
    }
    if (satellite.end_audio && (view.phase == HaAssistPhase::Preparing || view.phase == HaAssistPhase::Listening)) {
        view.phase = HaAssistPhase::Thinking;
        changed = true;
    }
    if (run.speak && satellite.tts_started && view.phase == HaAssistPhase::Thinking) {
        view.phase = HaAssistPhase::Answering;
        changed = true;
    }
    if (changed) ++view.revision;
}

const char* satellite_media_path(const char* url, const char* host, uint16_t port) {
    if (!url || !host || !host[0]) return nullptr;
    if (url[0] == '/') return tts_path(url);
    constexpr size_t scheme_size = 7;
    if (strncasecmp(url, "http://", scheme_size)) return nullptr;
    const char* authority = url + scheme_size;
    const char* path = strchr(authority, '/');
    if (!path) return nullptr;
    const char* colon = static_cast<const char*>(memchr(authority, ':', path - authority));
    const char* host_end = colon ? colon : path;
    const size_t host_size = host_end - authority;
    if (memchr(authority, '@', path - authority) || host_size != strlen(host) ||
        strncasecmp(authority, host, host_size)) return nullptr;
    uint32_t url_port = 80;
    if (colon) {
        if (colon + 1 == path || path - colon > 6) return nullptr;
        url_port = 0;
        for (const char* p = colon + 1; p < path; ++p) {
            if (*p < '0' || *p > '9') return nullptr;
            url_port = url_port * 10 + static_cast<uint32_t>(*p - '0');
        }
    }
    return url_port == port ? tts_path(path) : nullptr;
}

const char* satellite_player_path(const char* url, const char* host, uint16_t port) {
    const char* path = satellite_media_path(url, host, port);
    if (!path) return nullptr;
    const char* segment = path + 1;
    bool query = false;
    for (const char* p = path + 1;; ++p) {
        const char c = *p;
        if (!query && (c == '/' || c == '?' || c == '\0')) {
            const size_t length = p - segment;
            if ((length == 1 && segment[0] == '.') ||
                (length == 2 && segment[0] == '.' && segment[1] == '.')) return nullptr;
            if (c == '/') segment = p + 1;
            if (c == '?') query = true;
        }
        if (!c) break;
        if (c == '%') {
            auto hex = [](char value) -> int {
                if (value >= '0' && value <= '9') return value - '0';
                if (value >= 'a' && value <= 'f') return value - 'a' + 10;
                if (value >= 'A' && value <= 'F') return value - 'A' + 10;
                return -1;
            };
            if (!p[1] || !p[2]) return nullptr;
            const int high = hex(p[1]), low = hex(p[2]);
            if (high < 0 || low < 0) return nullptr;
            const int decoded = high * 16 + low;
            if (decoded <= 0x20 || decoded == 0x7f ||
                (!query && (decoded == '.' || decoded == '/' || decoded == '\\'))) return nullptr;
            p += 2;
        }
    }
    return path;
}
#endif

bool Run::finished(uint32_t now) const {
    // HA can emit its timeout error immediately after run-end.
    return error || speech_warning || (ended && now - end_time >= end_settle);
}

void build_request(JsonDocument& doc, uint32_t id, bool speak, uint32_t sample_rate,
                   const char* conversation_id, const char* pipeline_id) {
    doc["type"] = "assist_pipeline/run";
    doc["id"] = id;
    doc["start_stage"] = "stt";
    doc["end_stage"] = speak ? "tts" : "intent";
    doc["input"]["sample_rate"] = sample_rate;
    doc["timeout"] = session_timeout / 1000;
    if (conversation_id) doc["conversation_id"] = conversation_id;
    if (pipeline_id[0]) doc["pipeline"] = pipeline_id;
}

void pack_mono(uint8_t* output, const int16_t* input, size_t frames, uint8_t channels,
               uint8_t stereo_channel) {
    const uint8_t channel = channels == 1 ? 0 : stereo_channel;
    for (size_t frame = 0; frame < frames; ++frame) {
        const auto sample = static_cast<uint16_t>(input[frame * channels + channel]);
        *output++ = sample & 0xff;
        *output++ = sample >> 8;
    }
}

const char* tts_path(const char* url) {
    if (!url || !url[0]) return nullptr;
    const char* path = url;
    // HA builds absolute URLs from its own internal_url, which may name a
    // different host or scheme than the configured origin. Only the path is
    // used; the token-free download always targets the configured origin.
    for (const char* scheme : {"http://", "https://"}) {
        const size_t length = strlen(scheme);
        if (strncasecmp(url, scheme, length)) continue;
        path = strchr(url + length, '/');
        if (!path) return nullptr;
        break;
    }
    if (path[0] != '/' || path[1] == '/' || !path[1]) return nullptr;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(path); *p; ++p)
        if (*p <= 0x20 || *p >= 0x7f || *p == '\\' || *p == '#') return nullptr;
    return path;
}

bool mp3_mime(const char* mime) {
    if (!mime) return false;
    size_t len = strcspn(mime, ";");
    while (len && mime[len - 1] == ' ') --len;
    return (len == 10 && !strncasecmp(mime, "audio/mpeg", len)) ||
        (len == 9 && !strncasecmp(mime, "audio/mp3", len));
}

bool mp3_http_mime(const char* mime, const char* path, bool satellite_announcement) {
    if (mp3_mime(mime)) return true;
    if (!satellite_announcement || !mime || !path) return false;
    constexpr char proxy[] = "/api/esphome/ffmpeg_proxy/";
    size_t mime_len = strcspn(mime, ";");
    while (mime_len && mime[mime_len - 1] == ' ') --mime_len;
    const size_t path_len = strcspn(path, "?");
    return mime_len == sizeof("application/octet-stream") - 1 &&
        !strncasecmp(mime, "application/octet-stream", mime_len) &&
        path_len > sizeof(proxy) - 1 + 4 &&
        !strncmp(path, proxy, sizeof(proxy) - 1) &&
        !strncmp(path + path_len - 4, ".mp3", 4);
}
} // namespace ha_assist_pipeline
#endif
