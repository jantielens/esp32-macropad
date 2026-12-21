#pragma once

#include "ha_assist.h"

#if HAS_HA_VOICE
#include <stddef.h>

namespace ha_assist_pipeline {

constexpr uint32_t capture_timeout = 30000;
constexpr uint32_t session_timeout = 90000;
constexpr uint32_t end_settle = 250;

constexpr size_t url_max = 512;

// Recent conversation reused by the next run; HA selects the satellite pipeline.
struct Context {
    char id[128]{};
    uint32_t last_success = 0;

    const char* recent(uint32_t now) const;
    void remember(const char* conversation_id, uint32_t now);
};

// Satellite progress merged into the published snapshot.
struct Run {
    HaAssistSnapshot view;
    const char* error = nullptr;
    const char* speech_warning = nullptr;
    char conversation_id[128]{};
    uint32_t end_time = 0;
    bool speak = false;
    bool acknowledged = false;
    bool end_audio = false;
    bool ended = false;
    bool intent_finished = false;
    bool tts_finished = false;

    bool finished(uint32_t now) const;
};

// Writes 16-bit samples as little-endian bytes.
void pack_pcm16(uint8_t* output, const int16_t* input, size_t samples);

inline bool current(uint32_t epoch, uint32_t current_epoch, bool busy, bool connected) {
    return !busy && connected && epoch == current_epoch;
}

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
    char early_url[url_max]{};
    char tts_url[url_max]{};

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

} // namespace ha_assist_pipeline
#endif
