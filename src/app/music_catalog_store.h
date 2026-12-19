#pragma once

#include "music_catalog.h"

#include <stdint.h>

struct MusicCatalogStatus {
    bool initialized;
    bool available;
    uint8_t count;
};

// Two PSRAM catalog slots. The audio worker exclusively builds the inactive
// slot and uses the active slot; other tasks read status under a mutex.
bool music_catalog_store_init();
MusicCatalogSnapshot* music_catalog_store_begin_build();
void music_catalog_store_publish(MusicCatalogResult result);
// Only the audio worker may retain this pointer.
const MusicCatalogSnapshot* music_catalog_store_active_for_audio();
bool music_catalog_store_status(MusicCatalogStatus* out);