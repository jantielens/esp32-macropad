#pragma once

#include "board_config.h"

#if HAS_HA_ASSIST_SATELLITE
#include "ha_assist_pipeline.h"
#include <stddef.h>
#include <stdint.h>

struct DeviceConfig;

// Captures this boot's Assist transport and key. Later config saves apply after reboot.
void ha_satellite_init(const DeviceConfig& config);
// Starts the encrypted ESPHome native API server when Satellite mode is active.
void ha_satellite_start();
// True when Satellite is this boot's Assist transport, even if it is unavailable.
bool ha_satellite_selected();
bool ha_satellite_allows_start_conversation();
// Why Satellite runs cannot start, or nullptr when HA is connected and subscribed.
const char* ha_satellite_unavailable_reason();
// Adds the _esphomelib._tcp record after MDNS.begin() when Satellite mode can accept HA.
void ha_satellite_add_mdns();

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
void ha_satellite_set_playing(bool playing);
void ha_satellite_media_changed();
#endif
