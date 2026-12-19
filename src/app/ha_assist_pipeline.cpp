#include "ha_assist_pipeline.h"

#if HAS_HA_ASSIST
#include "utf8_fit.h"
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
} // namespace ha_assist_pipeline
#endif
