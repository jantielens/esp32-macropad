#pragma once

#include "board_config.h"

#if HAS_HA_ASSIST_SATELLITE
#include <stdint.h>

bool ha_media_player_init();
bool ha_media_player_play(const char* url, bool announcement);
void ha_media_player_stop();
void ha_media_player_stop_generation(uint32_t generation);
uint32_t ha_media_player_generation();
uint32_t ha_media_player_sequence();
bool ha_media_player_active();
void ha_media_player_music_snapshot(uint32_t& sequence, bool& announcement);
#endif
