#pragma once

#include "board_config.h"

#if HAS_HA_VOICE
#include "ha_assist_pipeline.h"
#include "ha_native_proto.h"
#include <stddef.h>
#include <stdint.h>

struct DeviceConfig;
namespace ha_native_api { class Connection; }

// Assist satellite adapter for the shared native API server (ha_native.h).

// Captures this boot's satellite options. Later config saves apply after reboot.
void ha_satellite_init(const DeviceConfig& config);
bool ha_satellite_allows_start_conversation();
inline uint32_t ha_satellite_advertised_voice_features(bool allow_start_conversation) {
    uint32_t features = ha_native_proto::voice_feature_voice_assistant | ha_native_proto::voice_feature_api_audio;
#if HAS_SOUND_PLAYER
    features |= ha_native_proto::voice_feature_announce;
    if (allow_start_conversation) features |= ha_native_proto::voice_feature_start_conversation;
#else
    (void)allow_start_conversation;
#endif
    return features;
}
// Why Satellite runs cannot start, or nullptr when HA is connected and subscribed.
const char* ha_satellite_unavailable_reason();

// Native API server hooks. server_begin runs before the server task starts; the
// others run on the server task with the connection lock held, except link_closed.
void ha_satellite_server_begin();
uint32_t ha_satellite_voice_features();
bool ha_satellite_on_message(ha_native_api::Connection& connection, uint16_t type, const uint8_t* payload,
                             size_t size);
void ha_satellite_link_closed();

// Assist worker interface for one run at a time.
const char* ha_satellite_run_begin(const char* conversation_id, bool speak);
// Copies the run when its revision differs from `revision`; returns true when copied.
bool ha_satellite_run_copy(ha_assist_pipeline::SatelliteRun& out);
bool ha_satellite_send_audio(const uint8_t* pcm, size_t size);
bool ha_satellite_end_audio();
// Ends the local run. `abort` asks HA to cancel its pipeline.
void ha_satellite_run_end(bool abort);
// Tells HA the reply finished so its satellite entity returns to idle.
void ha_satellite_announce_finished(bool success);
bool ha_satellite_complete_announcement(uint32_t request, bool success);
bool ha_satellite_announcement_current(uint32_t request);
#endif
