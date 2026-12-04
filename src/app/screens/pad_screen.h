#ifndef PAD_SCREEN_H
#define PAD_SCREEN_H

#include "screen.h"
#include "../pad_config.h"
#include "../pad_overlay.h"
#include "../pad_layout.h"
#include "../button_content_lvgl.h"
#include "../binding_template.h"
#include "../widgets/widget.h"
#if HAS_IMAGE_FETCH
#include "../image_fetch.h"
#endif
#if HAS_IMAGE_LIBRARY
#include "../local_image_loader.h"
#endif
#include <lvgl.h>

class DisplayManager;
class PadScreen;

// ============================================================================
// Pad Screen
// ============================================================================
// Renders a single pad screen (0..MAX_PADS-1) with grid-based button tiles.
// Config is loaded lazily from LittleFS on first update() and when the
// generation counter changes.

// Runtime MQTT label binding — template-based
// Labels containing [scheme:params] tokens are resolved on passive refresh.
struct RuntimeLabelBinding {
    char templ[CONFIG_LABEL_MAX_LEN];                 // Original label text (template)
    char last[BINDING_TEMPLATE_MAX_LEN];              // Last rendered result (skip if unchanged)
    uint8_t tileIndex;
    uint8_t labelIndex;
};

// Runtime color binding — a color field that may contain binding templates.
// Resolved on passive refresh; only applies LVGL style on change.
struct RuntimeColorBinding {
    uint8_t tileIndex;                                // index into tiles[]
    char templ[CONFIG_COLOR_MAX_LEN];                 // Original color string (template or static)
    uint32_t defaultColor;                            // Fallback color when unresolved
    uint32_t lastApplied;                             // Last applied color (skip if unchanged)
    uint8_t target;                                   // 0=bg, 1=fg, 2=border, 3-5=labels,
                                                      // 6=badge, 7=icon
    bool active;
    bool hasBindings;                                 // true if template contains [xxx:...] tokens
};

// Runtime button state binding — resolved each poll cycle to determine visibility/interactivity.
struct RuntimeBtnStateBinding {
    uint8_t tileIndex;                                // index into tiles[]
    char templ[CONFIG_BTN_STATE_MAX_LEN];             // Original btn_state string (template or static)
    uint8_t lastState;                                // Last applied BtnState (0xFF = uninitialized)
    bool active;
    bool hasBindings;                                 // true if template contains [xxx:...] tokens
};

// Runtime number binding — a numeric field (border_width, corner_radius) that may contain binding templates.
// Resolved on passive refresh; only applies LVGL style on change.
struct RuntimeNumberBinding {
    uint8_t tileIndex;                                // index into tiles[]
    char templ[CONFIG_BINDABLE_SHORT_LEN];            // Original string (number or binding template)
    lv_coord_t defaultVal;                            // Fallback value when unresolved
    lv_coord_t lastApplied;                           // Last applied value (skip if unchanged)
    uint8_t target;                                   // 0=border_width, 1=corner_radius
    bool active;
    bool hasBindings;                                 // true if template contains [xxx:...] tokens
};

// Runtime state per button tile (kept in memory while screen is active)
struct FillStyleRuntime;

struct ButtonTile {
    lv_obj_t* obj;            // Button container object
    FillStyleRuntime* fill_style;
    lv_obj_t* shadow;         // Opaque shadow plate, or nullptr for no/drop shadow
    bool shadow_follows_background;
    uint8_t shadow_darken_pct;
    lv_obj_t* label_top;      // Top label (Font S) or nullptr
    lv_obj_t* label_center;   // Center label (Font L) or nullptr
    lv_obj_t* label_bottom;   // Bottom label (Font S) or nullptr
    lv_obj_t* icon_img;       // Icon image widget (or nullptr)
    bool icon_is_mono;
    bool icon_follows_text;
    bool content_layout_dirty;
    ButtonContentRuntime content_layout;
    // Per-label text-color override: bit0=top, bit1=center, bit2=bottom. Set when a
    // label has its own `color:` (static or binding) so the fg (target=1) poll does
    // not clobber it.
    uint8_t labelColorOverride;
    uint8_t page;             // Page index (for HA event)
    const PadBinding* pad_bindings; // Owning pad's bindings for extension context
    uint8_t pad_binding_count;
    uint8_t col;              // Grid column (for HA event)
    uint8_t row;              // Grid row (for HA event)
    ButtonAction actions[MAX_BUTTON_ACTIONS];   // Tap actions (sequential)
    uint8_t action_count;
    ButtonAction lp_actions[MAX_BUTTON_ACTIONS]; // Long-press actions (sequential)
    uint8_t lp_action_count;
    // Widget runtime state (non-null widget_type = this tile is a widget)
    const WidgetType* widget_type;
    WidgetConfig widget_cfg;   // Copy of config (needed for update calls)
    WidgetState widget_state;
    // Widget data binding templates (primary + up to 3 extra slots)
    char widget_binding[MAX_WIDGET_BINDINGS][CONFIG_LABEL_MAX_LEN];
    char widget_last[BINDING_TEMPLATE_MAX_LEN * MAX_WIDGET_BINDINGS + MAX_WIDGET_BINDINGS + 1]; // Last resolved combined value (dedup)
    lv_obj_t* tap_overlay;    // Semi-transparent overlay shown briefly on tap
    lv_timer_t* tap_flash_timer;
    lv_coord_t tap_flash_x;
    lv_coord_t tap_flash_y;
    lv_coord_t tap_flash_w;
    lv_coord_t tap_flash_h;
    lv_point_t touch_start;
    bool touch_start_valid;
#if HAS_IMAGE_FETCH
    lv_obj_t* bg_image;       // Background image widget (or nullptr)
    image_slot_t image_slot;  // Image fetch slot (-1 = none)
    char* image_url_template;
    bool image_presentation_dirty;
#endif
#if HAS_IMAGE_LIBRARY
    lv_obj_t* local_bg_image;             // Local background image widget (or nullptr)
    local_image_slot_t local_image_slot;  // Local image loader slot (-1 = none)
    local_image_slot_t local_image_pending_slot; // Fully decoded replacement awaiting presentation
    char local_image_template[CONFIG_BG_IMAGE_PATH_MAX_LEN]; // Configured path or binding template
    char local_image_path[CONFIG_BG_IMAGE_PATH_MAX_LEN]; // Last resolved path
    ImageScaleMode local_image_scale_mode;
    uint16_t local_image_letterbox_color;
    lv_image_dsc_t local_img_dsc;          // Descriptor for the local loader's frame
#endif
#if HAS_IMAGE_FETCH || HAS_IMAGE_LIBRARY
    lv_image_dsc_t img_dsc;   // LVGL image descriptor for current frame.
                              // dsc.data points into the loader's lvgl_buf
                              // (zero-copy hand-off); tile does not own pixels.
#endif
};

class PadScreen : public Screen {
private:
    uint8_t pageIndex;
    DisplayManager* displayMgr;
    const PadConfig* actionConfig = nullptr;

    lv_obj_t* screen;
    lv_obj_t* container;       // Content container (offset by pixel shift margin)
    lv_obj_t* overlayInputShield;

    // --- Lazily allocated arrays (heavy, freed on LRU eviction) ---
    ButtonTile* tiles;
    uint8_t tileCount;
    uint8_t mainButtonCount;
#if HAS_DISPLAY
    static const int16_t NAVIGATION_PAD_ACTION = -2;
    int16_t navigationTile = -1;
    uint8_t navigationZone = 0;
    lv_obj_t* navigationFocus = nullptr;
    lv_obj_t* configError = nullptr;
    void refreshNavigationFocus();
    uint8_t navigationZoneCount(const ButtonTile& tile) const;
    bool navigationZoneAvailable(const ButtonTile& tile, uint8_t zone) const;
    lv_area_t navigationArea(const ButtonTile& tile, uint8_t zone) const;
    bool inputAllowed(const ButtonTile& tile, const lv_point_t& point) const;
    bool isOverlayButton(const ButtonTile* tile) const;
    bool overlayIntersects(const lv_area_t& area, bool disabledOnly = false) const;
    bool pointBlockedByOverlay(const lv_point_t& point) const;
    bool disabledOverlayBlocksPoint(const lv_point_t& point) const;
    bool coveredByOverlay(const ButtonTile& tile) const;
#endif
    PadFontCache fontCache;

    static const int MAX_BINDINGS = MAX_PAD_BUTTONS * 3;
    RuntimeLabelBinding* bindings;
    uint16_t bindingCount;

    // Up to 6 color bindings per button: bg + fg + border + 3 per-label text colors.
    static const int MAX_COLOR_BINDINGS = MAX_PAD_BUTTONS * 8 + 1;
    RuntimeColorBinding* colorBindings;
    uint16_t colorBindingCount;

    static const int MAX_NUMBER_BINDINGS = MAX_PAD_BUTTONS * 2;
    RuntimeNumberBinding* numberBindings;
    uint16_t numberBindingCount;

    RuntimeBtnStateBinding* btnStateBindings;
    uint16_t btnStateBindingCount;

    PadBinding* pageBindings;
    uint8_t pageBindingCount;

    ButtonAction* padActions;
    uint8_t padActionCount;
    lv_obj_t* padActionOverlay;
    lv_timer_t* padActionFlashTimer;

    bool arraysAllocated;      // true when lazy arrays are live

    // --- Lightweight state (kept even when evicted) ---
    uint32_t cachedGeneration; // Last seen pad_config generation
    uint64_t lastPassiveBindingSlot;
    uint64_t lastTimeBindingMinute;
    bool hasTimeBinding;
    bool clockWasSynced;
    bool tilesBuilt;
    // Bitmask (by device-class registration index) of registered device
    // classes whose pad_hold_scheme binding token appears on this pad.
    // Recomputed in buildTiles(); drives engine acquire/release in
    // show()/update()/hide() so a class-owned hardware engine (e.g. the
    // shutter ADC) runs only while a consuming pad is visible. Generic — no
    // device class is named here.
    uint8_t padHoldMask;
    // Bitmask of device classes whose engine this PadScreen instance is
    // currently holding. Kept separate from padHoldMask so acquire/release
    // stay balanced when buildTiles() runs after show() or a config rebuild
    // flips the consumer set while the pad is visible.
    uint8_t padHeldMask;
    char wakeScreen[CONFIG_SCREEN_ID_MAX_LEN]; // Cached wake_screen from config
    char pageBgTemplate[CONFIG_COLOR_MAX_LEN];     // Page background color/binding
    uint32_t pageBgDefault;                        // Fallback page bg color
#if HAS_IMAGE_LIBRARY
    char backgroundPath[CONFIG_BG_IMAGE_PATH_MAX_LEN] = {};
#endif

    // Allocate / free the heavy binding arrays (PSRAM preferred)
    bool allocateArrays();
    void freeArrays();
    bool allocatePadActions();
    bool createOverlayInputShield();
    void destroyOverlayInputShield();
    void clearPadActionOverlay();

    // Build/destroy tile LVGL objects from config
    void buildTiles();
    void clearTiles();
    void pollMqttBindings(bool refreshPassive, bool force);
    void pollColorBindings();
    void pollNumberBindings();
    void pollBtnStateBindings();
    bool containsTimeBinding() const;
#if HAS_IMAGE_FETCH || HAS_IMAGE_LIBRARY
    void pollImageFrames();
#endif

    // Device-class engine-hold helpers (generic pad binding-scheme hold).
    // padHasScheme() scans every binding on this pad for the given token
    // prefix; reconcilePadHold() acquires/releases each class's engine to
    // match padHoldMask; releaseAllPadHold() drops every held engine.
    bool padHasScheme(const char* scheme) const;
    void reconcilePadHold(const char* tag);
    void releaseAllPadHold(const char* tag);

    // Event callbacks
    static void onPress(lv_event_t* e);
    static void onOverlayInputShieldHitTest(lv_event_t* e);
    static void onWidgetPressFeedback(lv_event_t* e);
    static void onTap(lv_event_t* e);
    static void onLongPress(lv_event_t* e);
    static void tapAt(ButtonTile* tile, const lv_point_t& point);
    static void longPressAt(ButtonTile* tile, const lv_point_t& point);
    static void onPadActionTap(lv_event_t* e);
    static void onSwipeGuard(lv_event_t* e);
    static void padActionFlashTimerCb(lv_timer_t* timer);
    void showPadActionFlash();

public:
    static void tapFlashTimerCb(lv_timer_t* timer);
    static void playActionAudioFeedback(const ButtonAction* actions, uint8_t count, bool long_press);
    PadScreen(uint8_t page, DisplayManager* manager);
    ~PadScreen();

    void create() override;
    void destroy() override;
    void show() override;
    void hide() override;
    void update() override;
    void pollLiveData(bool force = false);
    const char* wakeScreenId() const override;

    // LRU eviction: free heavy arrays while keeping LVGL shell alive
    void evict();
    bool isEvicted() const { return !arraysAllocated; }

    uint8_t getPageIndex() const { return pageIndex; }
    bool buttonIsOverlay(const ButtonTile* tile) const { return isOverlayButton(tile); }
#if HAS_DISPLAY
    bool navigateButtons(const char* command);
#if HAS_PSRAM
    bool navigateList(const char* target, const char* command);
#endif
#endif
};

#endif // PAD_SCREEN_H
