#pragma once

#include "board_config.h"

#if HAS_SOUND_PLAYER

#include <ESPAsyncWebServer.h>

// POST /api/sounds/play?name=<name> — play a sound file (for testing)
void handlePostSoundPlay(AsyncWebServerRequest *request);

#endif // HAS_SOUND_PLAYER
