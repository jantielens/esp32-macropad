#!/usr/bin/env python3
import pathlib
import subprocess
import tempfile


root = pathlib.Path(__file__).resolve().parents[1]
source = (root / "src/app/screens/pad_screen.cpp").read_text()
update_start = source.index("void PadScreen::update()")
update_end = source.index("\nvoid PadScreen::pollLiveData(", update_start)
update = source[update_start:update_end]
start = source.index("void PadScreen::pollLiveData(")
end = source.index("\nstatic bool widget_has_scheme", start)
poll = source[start:end]
state_source = (root / "src/app/screens/pad_screen_poll.cpp").read_text()
state_start = state_source.index("static void apply_btn_state(")
state_end = state_source.index("\nvoid PadScreen::pollBtnStateBindings", state_start)
apply_state = state_source[state_start:state_end]
event_source = (root / "src/app/screens/pad_screen_events.cpp").read_text()
feedback_start = event_source.index("void PadScreen::onWidgetPressFeedback(")
feedback_end = event_source.index("\n// Pixel offsets are relative", feedback_start)
press_feedback = event_source[feedback_start:feedback_end]
builder_source = (root / "src/app/screens/pad_tile_builder.cpp").read_text()
fade_start = builder_source.index("static bool button_overlay_uses_fade(")
fade_end = builder_source.index("\nstatic bool button_shadow_enabled(", fade_start)
fade_helper = builder_source[fade_start:fade_end]
clear_start = builder_source.index("void PadScreen::clearTiles()")
clear_end = builder_source.index("\nvoid PadScreen::buildTiles()", clear_start)
clear_tiles = builder_source[clear_start:clear_end]

harness = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <sys/time.h>
#define HAS_MQTT 1
#define HAS_DISPLAY 1
#define HAS_PSRAM 1
#define HAS_IMAGE_LIBRARY 1
#define HAS_IMAGE_FETCH 1
#define millis test_millis
#define gettimeofday test_gettimeofday
static uint64_t now_ms = 1000;
static bool synced = false;
static bool minute_refresh = true;
static uint32_t interval_ms = 100;
static uint32_t generation = 1;
static uint32_t pad_config_get_generation() { return generation; }
enum BtnState { BTN_STATE_ENABLED, BTN_STATE_DISABLED, BTN_STATE_HIDDEN };
constexpr unsigned LV_OBJ_FLAG_HIDDEN = 1;
constexpr unsigned LV_STATE_DISABLED = 2;
constexpr unsigned LV_STATE_USER_1 = 4;
struct lv_obj_t {
    unsigned flags = 0;
    unsigned states = 0;
    bool deleted = false;
    lv_obj_t* child = nullptr;
};
static bool lv_obj_has_flag(lv_obj_t* obj, unsigned flag) { return obj->flags & flag; }
static bool lv_obj_has_state(lv_obj_t* obj, unsigned state) { return obj->states & state; }
static void lv_obj_clear_flag(lv_obj_t* obj, unsigned flag) {
    assert(!obj->deleted);
    obj->flags &= ~flag;
}
static void lv_obj_add_flag(lv_obj_t* obj, unsigned flag) { obj->flags |= flag; }
static void lv_obj_clear_state(lv_obj_t* obj, unsigned state) { obj->states &= ~state; }
static void lv_obj_add_state(lv_obj_t* obj, unsigned state) { obj->states |= state; }
static void lv_obj_remove_state(lv_obj_t* obj, unsigned state) { obj->states &= ~state; }
struct WidgetState { lv_obj_t* obj; unsigned shows = 0; unsigned hides = 0; };
struct WidgetType {
    void (*onShow)(WidgetState*);
    void (*onHide)(WidgetState*);
    const char* name = "";
    void (*destroyUI)(WidgetState*) = nullptr;
    void (*releaseConfig)(void*) = nullptr;
};
struct lv_timer_t { bool deleted = false; };
constexpr int IMAGE_SLOT_INVALID = -1;
constexpr int LOCAL_IMAGE_SLOT_INVALID = -1;
struct ButtonTile {
    lv_obj_t* obj;
    const WidgetType* widget_type;
    WidgetState widget_state;
    lv_obj_t* tap_overlay = nullptr;
    lv_timer_t* tap_flash_timer = nullptr;
    lv_obj_t* shadow = nullptr;
    struct { const char* type = ""; void* data = nullptr; } widget_cfg = {};
    bool icon_is_mono = false;
    unsigned labelColorOverride = 0;
    lv_obj_t* bg_image = nullptr;
    lv_obj_t* local_bg_image = nullptr;
    int image_slot = IMAGE_SLOT_INVALID;
    int local_image_slot = LOCAL_IMAGE_SLOT_INVALID;
    int local_image_pending_slot = LOCAL_IMAGE_SLOT_INVALID;
    char* image_url_template = nullptr;
    char local_image_template[8] = {};
    char local_image_path[8] = {};
    struct { const void* data; } local_img_dsc = {}, img_dsc = {};
};
static void lv_obj_delete(lv_obj_t* object) {
    assert(!object->deleted);
    if (object->child) lv_obj_delete(object->child);
    object->deleted = true;
}
static void lv_image_set_src(lv_obj_t*, const void*) {}
static unsigned image_cancels = 0, local_image_cancels = 0;
static void image_fetch_cancel(int slot) { assert(slot >= 0); ++image_cancels; }
static void local_image_loader_cancel(int slot) { assert(slot >= 0); ++local_image_cancels; }
static void pad_config_release(const void*) {}
static void icon_store_collect_retired(uint8_t) {}
enum lv_event_code_t { LV_EVENT_PRESSED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST };
struct lv_event_t { void* user_data; void* param; };
static void* lv_event_get_user_data(lv_event_t* event) { return event->user_data; }
static void* lv_event_get_param(lv_event_t* event) { return event->param; }
static void lv_obj_remove_flag(lv_obj_t* object, unsigned flag) { lv_obj_clear_flag(object, flag); }
static unsigned flashes = 0, timer_deletes = 0, overlay_restores = 0;
static bool animations_disabled = false;
#define DISPLAY_DISABLE_ANIMATIONS animations_disabled
static lv_timer_t flash_timer;
static void lv_timer_delete(lv_timer_t* timer) {
    assert(timer && !timer->deleted);
    timer->deleted = true;
    ++timer_deletes;
}
static void restore_tap_overlay(ButtonTile*) { ++overlay_restores; }
static void do_tap_flash(ButtonTile* tile) {
    ++flashes;
    lv_obj_clear_flag(tile->tap_overlay, LV_OBJ_FLAG_HIDDEN);
    flash_timer.deleted = false;
    tile->tap_flash_timer = &flash_timer;
}
[[maybe_unused]] static uint32_t test_millis() { return static_cast<uint32_t>(now_ms); }
[[maybe_unused]] static bool time_binding_is_synced() { return synced; }
[[maybe_unused]] static int test_gettimeofday(timeval* value, void*) {
    value->tv_sec = now_ms / 1000;
    value->tv_usec = now_ms % 1000 * 1000;
    return 0;
}
struct EpaperRefreshSettings {
    uint32_t epaper_binding_refresh_interval_ms;
    bool epaper_refresh_clock_on_minute_boundary;
};
[[maybe_unused]] static EpaperRefreshSettings config_manager_get_epaper_refresh_settings() {
    return {interval_ms, minute_refresh};
}
static bool context_active = false;
static void pad_binding_set_bindings(const void* bindings, uint8_t) { context_active = bindings; }
static void mqtt_sub_store_clear_dirty() { assert(context_active); }
struct DisplayManager {
    uint16_t getActiveWidth() const { return 320; }
    uint16_t getActiveHeight() const { return 240; }
};
static DisplayManager display_manager;
static void pad_background_update(lv_obj_t*, const char*, uint16_t, uint16_t) {}
struct PadScreen {
    lv_obj_t screen_object;
    lv_obj_t* screen = &screen_object;
    DisplayManager* displayMgr = &display_manager;
    char backgroundPath[1] = "";
    bool tilesBuilt = false;
    uint32_t cachedGeneration = 0;
    uint8_t tileCount = 0;
    ButtonTile tile_storage[4]{};
    ButtonTile* tiles = tile_storage;
    lv_obj_t* configError = nullptr;
    lv_obj_t* navigationFocus = nullptr;
    void* padActions = nullptr;
    const void* actionConfig = nullptr;
    uint8_t padActionCount = 0, mainButtonCount = 0, pageIndex = 0;
    uint16_t bindingCount = 0, colorBindingCount = 0;
    uint16_t numberBindingCount = 0, btnStateBindingCount = 0;
    struct { void clear() {} } fontCache;
    void destroyOverlayInputShield() {}
    void clearPadActionOverlay() {}
    void clearTiles();
    uint64_t lastPassiveBindingSlot = UINT64_MAX;
    uint64_t lastTimeBindingMinute = UINT64_MAX;
    bool clockWasSynced = false;
    bool hasTimeBinding = true;
    const void* pageBindings = this;
    uint8_t pageBindingCount = 1;
    int visibility = 0;
    int live = 0;
    int passive = 0;
    int colors = 0;
    int numbers = 0;
    int images = 0;
    unsigned reader_shows_at_poll = 0;
    void update();
    void buildTiles() { tilesBuilt = true; }
    void reconcilePadHold(const char*) {}
    void refreshNavigationFocus() {}
    void pollLiveData(bool force = false);
    static void onWidgetPressFeedback(lv_event_t* event);
    void pollBtnStateBindings() { assert(context_active); ++visibility; }
    void pollMqttBindings(bool refresh, bool = false) {
        assert(context_active);
        if (tileCount) reader_shows_at_poll = tiles[0].widget_state.shows;
        ++live;
        if (refresh) ++passive;
    }
    void pollColorBindings() { assert(context_active); ++colors; }
    void pollNumberBindings() { assert(context_active); ++numbers; }
    void pollImageFrames() { assert(!context_active); ++images; }
};
'''
harness += update
harness += poll
harness += apply_state
harness += fade_helper
harness += press_feedback
harness += clear_tiles
harness += r'''
int main() {
    // Rebuilding an overlay-backed slot as a native button must not reuse
    // its deleted overlay or carry its old label/icon overrides forward.
    PadScreen editing;
    lv_obj_t old_overlay, old_button;
    old_button.child = &old_overlay;
    editing.tileCount = 1;
    editing.tiles[0].obj = &old_button;
    editing.tiles[0].tap_overlay = &old_overlay;
    editing.tiles[0].icon_is_mono = true;
    editing.tiles[0].labelColorOverride = 7;
    editing.tiles[0].image_slot = 2;
    editing.tiles[0].local_image_slot = 3;
    editing.tiles[0].local_image_pending_slot = 4;
    editing.clearTiles();
    assert(old_button.deleted && old_overlay.deleted);
    assert(image_cancels == 1 && local_image_cancels == 2);
    assert(editing.tiles[0].image_slot == IMAGE_SLOT_INVALID);
    assert(editing.tiles[0].local_image_slot == LOCAL_IMAGE_SLOT_INVALID);
    assert(editing.tiles[0].local_image_pending_slot == LOCAL_IMAGE_SLOT_INVALID);
    assert(!editing.tiles[0].icon_is_mono && !editing.tiles[0].labelColorOverride);
    lv_obj_t native_button;
    editing.tiles[0].obj = &native_button;
    editing.tileCount = 1;
    lv_event_code_t rebuilt_feedback = LV_EVENT_PRESSED;
    lv_event_t rebuilt_event{&editing.tiles[0], &rebuilt_feedback};
    PadScreen::onWidgetPressFeedback(&rebuilt_event);
    assert(flashes == 0);
    editing.clearTiles();
    assert(image_cancels == 1 && local_image_cancels == 2);

    lv_obj_t button;
    lv_obj_t overlay;
    overlay.flags = LV_OBJ_FLAG_HIDDEN;
    ButtonTile feedback_tile{&button, nullptr, {&button}, &overlay};
    lv_event_code_t feedback = LV_EVENT_PRESSED;
    lv_event_t event{&feedback_tile, &feedback};
    PadScreen::onWidgetPressFeedback(&event);
    assert(!lv_obj_has_flag(&overlay, LV_OBJ_FLAG_HIDDEN));
    assert(!feedback_tile.tap_flash_timer && flashes == 0);
    feedback = LV_EVENT_RELEASED;
    PadScreen::onWidgetPressFeedback(&event);
    assert(feedback_tile.tap_flash_timer && flashes == 1);
    feedback = LV_EVENT_PRESSED;
    PadScreen::onWidgetPressFeedback(&event);
    assert(!feedback_tile.tap_flash_timer && timer_deletes == 1 && overlay_restores == 1);
    assert(!lv_obj_has_flag(&overlay, LV_OBJ_FLAG_HIDDEN));
    feedback = LV_EVENT_PRESS_LOST;
    PadScreen::onWidgetPressFeedback(&event);
    assert(lv_obj_has_flag(&overlay, LV_OBJ_FLAG_HIDDEN) && flashes == 1);
    feedback = LV_EVENT_RELEASED;
    PadScreen::onWidgetPressFeedback(&event);
    feedback = LV_EVENT_PRESS_LOST;
    PadScreen::onWidgetPressFeedback(&event);
    assert(!feedback_tile.tap_flash_timer && timer_deletes == 2 && overlay_restores == 2);
    assert(lv_obj_has_flag(&overlay, LV_OBJ_FLAG_HIDDEN) && flashes == 2);
    animations_disabled = true;
    feedback = LV_EVENT_PRESSED;
    PadScreen::onWidgetPressFeedback(&event);
    assert(lv_obj_has_flag(&overlay, LV_OBJ_FLAG_HIDDEN) && flashes == 2);
    animations_disabled = false;
    feedback_tile.widget_cfg.type = "gamepad_button";
    feedback = LV_EVENT_PRESSED;
    PadScreen::onWidgetPressFeedback(&event);
    assert(lv_obj_has_state(&overlay, LV_STATE_USER_1));
    feedback = LV_EVENT_PRESS_LOST;
    PadScreen::onWidgetPressFeedback(&event);
    assert(!lv_obj_has_state(&overlay, LV_STATE_USER_1));
    const WidgetType widget = {
        [](WidgetState* state) {
            assert(!lv_obj_has_flag(state->obj, LV_OBJ_FLAG_HIDDEN));
            assert(!lv_obj_has_state(state->obj, LV_STATE_DISABLED));
            ++state->shows;
        },
        [](WidgetState* state) { ++state->hides; }
    };
    const WidgetType reader = {widget.onShow, widget.onHide, "text_reader"};
    const WidgetType list = {widget.onShow, widget.onHide, "list"};
    lv_obj_t fresh_button, disabled_button, hidden_button, list_button;
    disabled_button.states = LV_STATE_DISABLED;
    hidden_button.flags = LV_OBJ_FLAG_HIDDEN;
    PadScreen rebuilt;
    rebuilt.tileCount = 4;
    rebuilt.tiles[0] = {&fresh_button, &reader, {&fresh_button}};
    rebuilt.tiles[1] = {&disabled_button, &reader, {&disabled_button}};
    rebuilt.tiles[2] = {&hidden_button, &reader, {&hidden_button}};
    rebuilt.tiles[3] = {&list_button, &list, {&list_button}};
    rebuilt.update();
    assert(rebuilt.tiles[0].widget_state.shows == 1);
    assert(rebuilt.reader_shows_at_poll == 1);
    assert(rebuilt.tiles[1].widget_state.shows == 0);
    assert(rebuilt.tiles[2].widget_state.shows == 0);
    assert(rebuilt.tiles[3].widget_state.shows == 1);
    rebuilt.update();
    assert(rebuilt.tiles[0].widget_state.shows == 1);
    ++generation;
    rebuilt.update();
    assert(rebuilt.tiles[0].widget_state.shows == 2);
    assert(rebuilt.tiles[1].widget_state.shows == 0);
    assert(rebuilt.tiles[2].widget_state.shows == 0);
    assert(rebuilt.tiles[3].widget_state.shows == 2);
    ButtonTile tile{&button, &widget, {&button}};
    apply_btn_state(tile, BTN_STATE_ENABLED);
    assert(tile.widget_state.shows == 0);
    apply_btn_state(tile, BTN_STATE_DISABLED);
    assert(tile.widget_state.hides == 1);
    apply_btn_state(tile, BTN_STATE_ENABLED);
    assert(tile.widget_state.shows == 1);
    apply_btn_state(tile, BTN_STATE_HIDDEN);
    apply_btn_state(tile, BTN_STATE_DISABLED);
    apply_btn_state(tile, BTN_STATE_ENABLED);
    assert(tile.widget_state.shows == 2 && tile.widget_state.hides == 3);
    apply_btn_state(tile, BTN_STATE_ENABLED);
    assert(tile.widget_state.shows == 2);
    tile.widget_type = nullptr;
    apply_btn_state(tile, BTN_STATE_HIDDEN);
    apply_btn_state(tile, BTN_STATE_ENABLED);
    tile.obj = nullptr;
    apply_btn_state(tile, BTN_STATE_ENABLED);
    PadScreen pad;
    pad.pollLiveData();
    assert(pad.passive == 1 && pad.live == 1 && !context_active);
    now_ms = 1020;
    pad.pollLiveData();
#if HAS_LVGL_EPAPER
    assert(pad.live == 1 && pad.images == 1 && pad.visibility == 1);
    assert(pad.passive == 1);
#else
    assert(pad.live == 2 && pad.images == 2 && pad.visibility == 2);
    assert(pad.passive == (DISPLAY_BINDING_REFRESH_INTERVAL_MS ? 1 : 2));
#endif
    const int previous = pad.passive;
    pad.pollLiveData(true);
    assert(pad.passive == previous + 1);
    now_ms = 1100;
    pad.pollLiveData();
    assert(pad.passive == previous + 2);
    const int before_sync = pad.passive;
    synced = true;
    now_ms = 1101;
    pad.pollLiveData();
    assert(pad.passive == before_sync + 1);
    interval_ms = 60000;
    now_ms = 59999;
    pad.pollLiveData();
    const int before_minute = pad.passive;
    now_ms = 60000;
    pad.pollLiveData();
    assert(pad.passive == before_minute + 1);
    pad.lastPassiveBindingSlot = UINT64_MAX;
    const int before_show = pad.passive;
    pad.pollLiveData();
    assert(pad.passive == before_show + 1);
    assert(pad.colors == pad.passive && pad.numbers == pad.passive);
    assert(!context_active);
#if HAS_LVGL_EPAPER
    interval_ms = 1000;
    synced = false;
    now_ms = 2000;
    PadScreen local;
    local.pollLiveData();
    const int initial = local.passive;
    now_ms = 2010;
    local.pollLiveData();
    assert(local.passive == initial);
    local.pollLiveData(true);
    assert(local.passive == initial + 1);
    now_ms = 2020;
    local.pollLiveData();
    assert(local.passive == initial + 1);
    now_ms = 3000;
    local.pollLiveData();
    assert(local.passive == initial + 2);
#endif
}
'''

with tempfile.TemporaryDirectory() as directory:
    test_source = pathlib.Path(directory) / "schedule.cpp"
    test_source.write_text(harness)
    for epaper, interval in ((0, 0), (0, 100), (1, 0)):
        executable = pathlib.Path(directory) / f"schedule-{epaper}-{interval}"
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        f"-DHAS_LVGL_EPAPER={epaper}",
                        f"-DDISPLAY_BINDING_REFRESH_INTERVAL_MS={interval}",
                        str(test_source), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)
print("PASS: pad refresh scheduling, button teardown/reuse, widget re-enable lifecycle, and held-button overlay feedback")