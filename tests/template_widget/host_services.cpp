#include "screens/pad_screen.h"
#include "device_class.h"
#include "device_dialog.h"
#include "icon_store.h"
#include "touch_manager.h"
#include "widgets/list_config.h"
#include "widgets/list_widget.h"
#include "widgets/option_selector_widget.h"
#include "widgets/text_reader_widget.h"
#include "widgets/slider_widget.h"
#include "widgets/toggle_widget.h"
#include "fs_health.h"
#include <cassert>

extern unsigned refresh_requests;
extern "C" unsigned long millis() { return lv_tick_get(); }
extern "C" unsigned long micros() { return lv_tick_get() * 1000UL; }
int64_t esp_timer_get_time() { return static_cast<int64_t>(lv_tick_get()) * 1000; }
void display_manager_lock_if_needed(bool* locked) { *locked = false; }
void display_manager_unlock_if_needed(bool locked) { assert(!locked); }
void display_manager_request_binding_refresh() { ++refresh_requests; }
void touch_manager_cancel_physical_input() {
    for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
        lv_indev_reset(input, nullptr);
}
void touch_manager_cancel_object_input(lv_obj_t* object) {
    for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
        lv_indev_reset(input, object);
}
void touch_manager_cancel_blocked_input(bool (*)(lv_obj_t*, const lv_point_t&, void*), void*) {}
bool device_dialog_active() { return false; }
unsigned device_class_count() { return 0; }
const DeviceClass* device_class_get(unsigned) { std::abort(); }
void icon_store_collect_retired(uint8_t) {}
bool icon_store_lookup(const char*, IconRef*) { std::abort(); }
void icon_store_build_key(uint8_t, const char*, uint8_t, uint8_t, char*, size_t) { std::abort(); }
void icon_store_build_option_key(uint8_t, const char*, uint8_t, uint8_t, uint8_t, char*, size_t) { std::abort(); }
void list_widget_attach(WidgetState*, lv_event_cb_t, void*) { std::abort(); }
void text_reader_attach(WidgetState*, lv_event_cb_t, void*) { std::abort(); }
void option_selector_attach(WidgetState*, const ButtonAction*, uint8_t, uint8_t,
                            bool, uint8_t, uint8_t, lv_event_cb_t, void*,
                            const PadBinding*, uint8_t) { std::abort(); }
void slider_attach(WidgetState*, const ButtonAction*, uint8_t, lv_event_cb_t,
                   void*, const PadBinding*, uint8_t) { std::abort(); }
void slider_cancel_input(WidgetState*) { std::abort(); }
bool toggle_interactive(const WidgetState*) { std::abort(); }
void toggle_tap(const WidgetConfig*, WidgetState*, const ButtonAction*, uint8_t,
                const ButtonAction*, uint8_t, const PadBinding*, uint8_t) { std::abort(); }
const ListConfig* list_config(const uint8_t*) { std::abort(); }
bool list_widget_command(WidgetState*, const char*) { std::abort(); }
extern "C" void fs_health_get(FSHealthStats* stats) { *stats = {}; }
extern "C" void fs_health_set_storage_usage(uint64_t, uint64_t) {}
