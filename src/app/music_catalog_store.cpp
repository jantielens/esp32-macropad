#include "music_catalog_store.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {

MusicCatalogSnapshot* g_slots = nullptr;
SemaphoreHandle_t g_mutex = nullptr;
StaticSemaphore_t g_mutex_storage;
uint8_t g_active_slot = 0;
bool g_building = false;
MusicCatalogStatus g_status = {};

bool lock_store() {
    return g_mutex && xSemaphoreTake(g_mutex, portMAX_DELAY) == pdTRUE;
}

void unlock_store() {
    xSemaphoreGive(g_mutex);
}

} // namespace

bool music_catalog_store_init() {
    if (g_status.initialized) return true;
    g_mutex = xSemaphoreCreateMutexStatic(&g_mutex_storage);
    if (!g_mutex) return false;
    g_slots = static_cast<MusicCatalogSnapshot*>(heap_caps_calloc(
        2, sizeof(MusicCatalogSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_slots) return false;
    g_status.initialized = true;
    return true;
}

MusicCatalogSnapshot* music_catalog_store_begin_build() {
    if (!lock_store()) return nullptr;
    MusicCatalogSnapshot* target = nullptr;
    if (g_status.initialized && !g_building) {
        g_building = true;
        target = &g_slots[g_active_slot ^ 1U];
    }
    unlock_store();
    return target;
}

void music_catalog_store_publish(MusicCatalogResult result) {
    if (!lock_store()) return;
    g_building = false;
    if (result == MUSIC_CATALOG_OK) {
        g_active_slot ^= 1U;
        g_status.available = g_slots[g_active_slot].available;
        g_status.count = g_slots[g_active_slot].count;
    }
    unlock_store();
}

const MusicCatalogSnapshot* music_catalog_store_active_for_audio() {
    if (!g_status.initialized) return nullptr;
    return &g_slots[g_active_slot];
}

bool music_catalog_store_status(MusicCatalogStatus* out) {
    if (!out || !lock_store()) return false;
    *out = g_status;
    unlock_store();
    return g_status.initialized;
}