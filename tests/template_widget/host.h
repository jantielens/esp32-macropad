#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "../Arduino.h"
class String : public std::string {
public:
    using std::string::string;
    String(const std::string& value) : std::string(value) {}
};
#include <esp_heap_caps.h>
size_t heap_caps_get_largest_free_block(uint32_t caps);
inline void* heap_caps_calloc(size_t count, size_t size, uint32_t caps) {
    void* memory = heap_caps_malloc(count * size, caps);
    if (memory) memset(memory, 0, count * size);
    return memory;
}
#include "../board_config.h"
#include "../log_manager.h"
#undef HAS_MQTT
#define HAS_MQTT 0
#undef HAS_BLE_HID
#define HAS_BLE_HID 0
#undef IS_SHUTTER_TESTER
#define IS_SHUTTER_TESTER 0
#undef HAS_HA_HISTORY
#define HAS_HA_HISTORY 0
#ifndef HAS_TOUCH
#define HAS_TOUCH 1
#endif
#define HAS_FILESYSTEM 1
#define USE_SD_STORAGE 0
#ifndef HAS_TTF_FONTS
#define HAS_TTF_FONTS 0
#endif
#define HAS_HA_LIVE 0
// Exercise audio with touch, and audio-disabled compilation in the no-touch profile.
#undef HAS_AUDIO
#define HAS_AUDIO HAS_TOUCH
#define HAS_NATIVE_EXTENSIONS 0
#define HAS_IMAGE_FETCH 0
#define HAS_IMAGE_LIBRARY 0
#define HAS_MCP 1
#define HAS_BUTTON 0
#define DISPLAY_DISABLE_ANIMATIONS 1
#define DISPLAY_BINDING_REFRESH_INTERVAL_MS 0
#define DISPLAY_WIDTH 320
#define DISPLAY_HEIGHT 240
using std::max;
using std::min;
#define DISPLAY_MANAGER_H
class DisplayManager {
public:
    int width = 320;
    int height = 240;
    uint16_t getActiveWidth() const { return width; }
    uint16_t getActiveHeight() const { return height; }
    void interactionChanged(uint64_t) {}
};
extern DisplayManager* displayManager;
void display_manager_show_screen(const char* id, bool* ok, bool interactive = false);
