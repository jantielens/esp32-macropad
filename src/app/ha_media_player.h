#pragma once

#include "board_config.h"

#if HAS_HA_MEDIA_PLAYER
#include <stdint.h>

bool ha_media_player_init();
bool ha_media_player_ready();
// Plays an absolute http:// MP3 URL sent by the authenticated Home Assistant connection.
bool ha_media_player_play(const char* url, bool announcement);
void ha_media_player_stop();
void ha_media_player_stop_generation(uint32_t generation);
uint32_t ha_media_player_generation();
uint32_t ha_media_player_sequence();
bool ha_media_player_active();
void ha_media_player_music_snapshot(uint32_t& sequence, bool& announcement);
// Assist reply playback also reports the media player as playing.
void ha_media_player_set_assist_playing(bool playing);
bool ha_media_player_playing();
#endif
