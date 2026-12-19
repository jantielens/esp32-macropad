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

constexpr size_t tts_limit = 1024 * 1024;
const char* tts_path(const char* url);
bool mp3_mime(const char* mime);

inline bool current(uint32_t epoch, uint32_t current_epoch, bool busy, bool connected) {
    return !busy && connected && epoch == current_epoch;
}

} // namespace ha_assist_pipeline
#endif
