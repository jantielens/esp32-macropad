#include "ha_assist_pipeline.h"

#if HAS_HA_VOICE
#include "utf8_fit.h"
#include "ha_native_proto.h"
#include <string.h>
#include <strings.h>

namespace ha_assist_pipeline {
namespace {
constexpr uint32_t context_timeout = 300000;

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

const char* stage_error(const char* code) {
    if (!strcmp(code, "timeout")) return "Home Assistant Assist timed out.";
    if (!strcmp(code, "stt-no-text-recognized")) return "No speech recognized. Try speaking again.";
    if (!strcmp(code, "stt-provider-unsupported-metadata")) return "The Assist speech provider rejected the microphone format.";
    if (!strncmp(code, "stt-", 4)) return "Speech recognition failed. Check the Assist pipeline.";
    if (!strncmp(code, "intent-", 7)) return "Conversation failed. Check the Assist pipeline.";
    return "Home Assistant Assist failed. Check the Assist pipeline.";
}

// Only the path is used, so downloads always target the configured origin.
const char* safe_path(const char* path) {
    if (!path || path[0] != '/' || path[1] == '/' || !path[1]) return nullptr;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(path); *p; ++p)
        if (*p <= 0x20 || *p >= 0x7f || *p == '\\' || *p == '#') return nullptr;
    return path;
}
} // namespace

const char* Context::recent(uint32_t now) const {
    return id[0] && now - last_success < context_timeout ? id : nullptr;
}

void Context::remember(const char* conversation_id, uint32_t now) {
    if (!conversation_id || strlen(conversation_id) >= sizeof(id)) id[0] = '\0';
    else strcpy(id, conversation_id);
    last_success = now;
}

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
    namespace proto = ha_native_proto;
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
    if (url[0] == '/') return safe_path(url);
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
    return url_port == port ? safe_path(path) : nullptr;
}

bool Run::finished(uint32_t now) const {
    // HA can emit its timeout error immediately after run-end.
    return error || speech_warning || (ended && now - end_time >= end_settle);
}

void pack_pcm16(uint8_t* output, const int16_t* input, size_t samples) {
    for (size_t i = 0; i < samples; ++i) {
        const auto sample = static_cast<uint16_t>(input[i]);
        *output++ = sample & 0xff;
        *output++ = sample >> 8;
    }
}

} // namespace ha_assist_pipeline
#endif
