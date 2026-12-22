#include "web_portal_sounds.h"

#if HAS_SOUND_PLAYER

#include "audio.h"
#include "sound_store.h"
#include "web_portal_auth.h"
#include "web_portal_json.h"

void handlePostSoundPlay(AsyncWebServerRequest* request) {
    if (!portal_auth_gate(request)) return;
    if (!request->hasParam("name")) {
        web_portal_send_json_error(request, 400, "Missing name parameter");
        return;
    }

    const String& name = request->getParam("name")->value();
    if (!sound_store_exists(name.c_str())) {
        web_portal_send_json_error(request, 404, "Sound not found");
        return;
    }

    audio_play_sound(name.c_str(), 0);
    request->send(200, "application/json", "{\"status\":\"ok\"}");
}

#endif // HAS_SOUND_PLAYER
