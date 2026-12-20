#pragma once

#include "board_config.h"

#if HAS_HA_ASSIST
#include <stddef.h>
#include <stdint.h>

enum class HaAssistPhase : uint8_t {
    Idle, Preparing, Listening, Thinking, Answering, Complete, Error
};
enum class HaAssistSource : uint8_t { None, Conversation, Announcement };

constexpr uint16_t HA_ASSIST_DEFAULT_VOLUME = 100;
constexpr uint16_t HA_ASSIST_MAX_VOLUME = 500;
constexpr size_t HA_ASSIST_PIPELINE_ID_MAX = 255;

struct HaAssistOptions {
    uint16_t listen_volume = HA_ASSIST_DEFAULT_VOLUME;
    uint16_t thinking_volume = HA_ASSIST_DEFAULT_VOLUME;
    uint16_t reply_volume = HA_ASSIST_DEFAULT_VOLUME;
    char pipeline_id[HA_ASSIST_PIPELINE_ID_MAX + 1]{};
};

struct HaAssistSnapshot {
    uint32_t session = 0;
    uint32_t revision = 0;
    uint32_t completed_at = 0;
    uint32_t playback_started_at = 0;
    HaAssistPhase phase = HaAssistPhase::Idle;
    HaAssistSource source = HaAssistSource::None;
    bool awaiting_speech = false;
    bool playing = false;
    bool transcript_truncated = false;
    bool response_truncated = false;
    HaAssistOptions options;
    char transcript[1025]{};
    char response[1025]{};
    char message[128]{};
};

// Finished results stay visible for this long, then the service returns to Idle.
constexpr uint32_t HA_ASSIST_RESULT_RETENTION_MS = 20000;

constexpr bool ha_assist_active(HaAssistPhase phase) {
    return phase >= HaAssistPhase::Preparing && phase <= HaAssistPhase::Answering;
}

// Call once at boot before Assist is used; later URL or token changes use ha_assist_configure().
void ha_assist_init(const char* url, const char* token);
void ha_assist_configure(const char* url, const char* token);
void ha_assist_service_loop();
bool ha_assist_start(HaAssistOptions options);
#if HAS_HA_ASSIST_SATELLITE
namespace ha_satellite_proto { struct Announcement; }
bool ha_assist_announce(const ha_satellite_proto::Announcement& request, uint32_t request_id);
bool ha_assist_media_origin(char* host, size_t capacity, uint16_t& port, uint32_t& revision);
bool ha_assist_media_origin_current(uint32_t revision);
bool ha_assist_preempt_for_media(uint32_t generation);
#endif
void ha_assist_cancel();
bool ha_assist_is_active();
// True when HA selects the pipeline (Satellite mode); saved Direct pipeline IDs are then ignored.
bool ha_assist_uses_ha_pipeline();
// Cancels an active session, otherwise starts one. Returns false when a start is refused.
bool ha_assist_toggle(HaAssistOptions options);
// LVGL task only: refresh once per display loop, then share with widgets and bindings.
void ha_assist_display_refresh();
const HaAssistSnapshot& ha_assist_display_state();
#endif
