#include "sound_store.h"

#if HAS_SOUND_PLAYER

#include "storage.h"
#include <stdio.h>
#include <string.h>
#include "log_manager.h"

#define TAG "SoundStore"

static const char* SOUND_DIR = "/sounds";

void sound_store_init() {
    const StorageMutationGuard guard;
    if (!guard) return;
    if (!Storage.exists(SOUND_DIR)) {
        Storage.mkdir(SOUND_DIR);
        LOGI(TAG, "Created %s directory", SOUND_DIR);
    }
}

bool sound_store_validate_name(const char* name) {
    if (!name || !name[0]) return false;
    size_t len = strlen(name);
    if (len >= SOUND_NAME_MAX_LEN) return false;
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

char* sound_store_path(const char* name, char* out, size_t out_len) {
    snprintf(out, out_len, "%s/%s.mp3", SOUND_DIR, name);
    return out;
}

bool sound_store_exists(const char* name) {
    char path[48];
    sound_store_path(name, path, sizeof(path));
    return Storage.exists(path);
}

#endif // HAS_SOUND_PLAYER
