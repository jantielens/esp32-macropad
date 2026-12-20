#pragma once

#include "ha_assist.h"

#if HAS_HA_ASSIST
#include <ArduinoJson.h>
#include <stddef.h>

namespace ha_assist_pipeline {

constexpr uint32_t capture_timeout = 30000;
constexpr uint32_t session_timeout = 90000;
constexpr uint32_t end_settle = 250;

struct Context {
    char id[128]{};
    char pipeline_id[HA_ASSIST_PIPELINE_ID_MAX + 1]{};
    uint32_t last_success = 0;

    const char* recent(uint32_t now, const char* pipeline);
    void remember(const char* conversation_id, uint32_t now);
};

enum class Send { Nothing, Auth, Run };

struct Run {
    HaAssistSnapshot view;
    const char* error = nullptr;
    const char* speech_warning = nullptr;
    char conversation_id[128]{};
    char tts_url[512]{};
    char tts_mime[48]{};
    uint32_t end_time = 0;
    uint8_t handler = 0;
    bool speak = false;
    bool acknowledged = false;
    bool end_audio = false;
    bool ended = false;
    bool intent_finished = false;
    bool tts_finished = false;

    Send receive(JsonObjectConst message, uint32_t now);
    bool finished(uint32_t now) const;
};

void build_request(JsonDocument& doc, uint32_t id, bool speak, uint32_t sample_rate,
                   const char* conversation_id, const char* pipeline_id);
void pack_mono(uint8_t* output, const int16_t* input, size_t frames, uint8_t channels,
               uint8_t stereo_channel);

const char* tts_path(const char* url);
bool mp3_mime(const char* mime);
bool mp3_http_mime(const char* mime, const char* path, bool satellite_announcement);

inline bool current(uint32_t epoch, uint32_t current_epoch, bool busy, bool connected) {
    return !busy && connected && epoch == current_epoch;
}

#if HAS_HA_ASSIST_SATELLITE
struct SatelliteText {
    const char* data = nullptr;
    size_t size = 0;
};

// Data pairs from one native VoiceAssistantEventResponse; values point into its payload.
struct SatelliteEvent {
    uint32_t type = 0;
    SatelliteText text, url, conversation_id, speech, code, tts_start_streaming;
    void field(const char* name, size_t name_size, const char* value, size_t value_size);
};

// Native API run progress, updated by the satellite API task and copied by the Assist worker.
struct SatelliteRun {
    uint32_t revision = 0;
    bool speak = false;
    bool accepted = false;
    const char* error = nullptr;
    const char* speech_warning = nullptr;
    bool end_audio = false;
    bool ended = false;
    bool intent_finished = false;
    bool tts_started = false;
    bool tts_finished = false;
    bool stream_tts = false;
    bool transcript_truncated = false;
    bool response_truncated = false;
    uint32_t end_time = 0;
    char transcript[sizeof(HaAssistSnapshot::transcript)]{};
    char response[sizeof(HaAssistSnapshot::response)]{};
    char conversation_id[sizeof(Run::conversation_id)]{};
    char early_url[sizeof(Run::tts_url)]{};
    char tts_url[sizeof(Run::tts_url)]{};

    void accept(bool refused);
    void apply(const SatelliteEvent& event, uint32_t now);
    void disconnect();
    // The URL to stream now, or nullptr while HA has not made one available.
    const char* reply_url() const;
};

// Copies satellite progress into the shared Assist run and snapshot fields.
void merge_satellite(Run& run, const SatelliteRun& satellite);
// Returns the path of an http media URL on the configured origin, or nullptr.
const char* satellite_media_path(const char* url, const char* host, uint16_t port);
const char* satellite_player_path(const char* url, const char* host, uint16_t port);
#endif

} // namespace ha_assist_pipeline
#endif
