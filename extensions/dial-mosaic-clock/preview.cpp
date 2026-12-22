#include "native_extension_api.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" bool native_extension_create_instance(const NativeExtensionHostApi*, void*, uint32_t, void*, const char*);
extern "C" void native_extension_destroy_instance(const NativeExtensionHostApi*, void*, uint32_t);
extern "C" void native_extension_shutdown(const NativeExtensionHostApi*, void*);
extern "C" void native_extension_tick(const NativeExtensionHostApi*, void*, uint32_t);
#ifdef DIAL_MOSAIC_PREVIEW
extern "C" bool dial_mosaic_motion_sample(const NativeExtensionHostApi*, float*, float*, unsigned* = nullptr);
#endif

namespace {

int width = 800, height = 300;
uint32_t now_ms = 0, background = 0xf3f1ec, foreground = 0x171717;
bool no_animations = false;
const char* clock_text = "10:28";
void* package_data = nullptr;
unsigned frames = 0;
unsigned blits = 0;
unsigned errors = 0;
int allocations_before_failure = -1;
std::vector<uint32_t> pixels;

uint32_t millis_now() { return now_ms; }
void log_message(NativeExtensionLogLevel level, const char* text) {
    if (level == NATIVE_EXTENSION_LOG_ERROR) ++errors;
    std::fprintf(stderr, "%s\n", text);
}
void* allocate(size_t size) {
    if (allocations_before_failure == 0) return nullptr;
    if (allocations_before_failure > 0) --allocations_before_failure;
    return std::malloc(size);
}
void* get_data(void*) { return package_data; }
void set_data(void*, void* data) { package_data = data; }
int32_t get_width(void*) { return width; }
int32_t get_height(void*) { return height; }
void* create_canvas(void*) { return &pixels; }
void delete_object(void*) {}
size_t buffer_size(uint32_t w, uint32_t h) { return static_cast<size_t>(w) * h * 2; }
bool set_buffer(void*, void*, uint32_t w, uint32_t h) {
    pixels.assign(static_cast<size_t>(w) * h, background);
    return true;
}
uint32_t rgb565(uint32_t color) {
    const unsigned r = (color >> 19) & 31, g = (color >> 10) & 63, b = (color >> 3) & 31;
    return ((r * 255 / 31) << 16) | ((g * 255 / 63) << 8) | (b * 255 / 31);
}
void pixel(int x, int y, uint32_t color) {
    if (x >= 0 && x < width && y >= 0 && y < height) pixels[static_cast<size_t>(y) * width + x] = rgb565(color);
}
void clear(void*, uint32_t color) { std::fill(pixels.begin(), pixels.end(), rgb565(color)); }
void invalidate(void*, int32_t, int32_t, uint32_t, uint32_t) { ++frames; }
void fill_rect(void*, int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t color) {
    for (uint32_t row = 0; row < h; ++row)
        for (uint32_t col = 0; col < w; ++col) pixel(x + col, y + row, color);
}
void line(void*, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color, uint8_t stroke) {
    int32_t dx = std::abs(x2 - x1), sx = x1 < x2 ? 1 : -1;
    int32_t dy = -std::abs(y2 - y1), sy = y1 < y2 ? 1 : -1;
    int32_t error = dx + dy;
    for (;;) {
        const int half = stroke / 2;
        for (int oy = -half; oy <= half; ++oy)
            for (int ox = -half; ox <= half; ++ox) pixel(x1 + ox, y1 + oy, color);
        if (x1 == x2 && y1 == y2) break;
        const int32_t twice = error * 2;
        if (twice >= dy) { error += dy; x1 += sx; }
        if (twice <= dx) { error += dx; y1 += sy; }
    }
}
void circle(void*, int32_t x, int32_t y, int32_t radius, uint32_t color, uint8_t width_px) {
    int32_t dx = radius, dy = 0, error = 1 - radius;
    while (dx >= dy) {
        for (int32_t s = 0; s < width_px; ++s) {
            pixel(x + dx - s, y + dy, color); pixel(x + dy, y + dx - s, color);
            pixel(x - dy, y + dx - s, color); pixel(x - dx + s, y + dy, color);
            pixel(x - dx + s, y - dy, color); pixel(x - dy, y - dx + s, color);
            pixel(x + dy, y - dx + s, color); pixel(x + dx - s, y - dy, color);
        }
        ++dy;
        if (error < 0) error += 2 * dy + 1;
        else { --dx; error += 2 * (dy - dx + 1); }
    }
}
void blit(void*, int32_t x, int32_t y, const uint16_t* source, uint16_t source_width,
          uint16_t source_height, uint16_t destination_width, uint16_t destination_height) {
    ++blits;
    for (uint16_t dy = 0; dy < destination_height; ++dy) {
        for (uint16_t dx = 0; dx < destination_width; ++dx) {
            const uint16_t color = source[static_cast<size_t>(dy) * source_height / destination_height * source_width +
                                          static_cast<size_t>(dx) * source_width / destination_width];
            const uint32_t r = ((color >> 11) & 31u) * 255 / 31;
            const uint32_t g = ((color >> 5) & 63u) * 255 / 63;
            const uint32_t b = (color & 31u) * 255 / 31;
            if (x + dx >= 0 && x + dx < width && y + dy >= 0 && y + dy < height)
                pixels[static_cast<size_t>(y + dy) * width + x + dx] = (r << 16) | (g << 8) | b;
        }
    }
}
int32_t measure(const char* text, const char*, uint8_t) { return static_cast<int32_t>(std::strlen(text)) * 8; }
void draw_text(void*, int32_t x, int32_t y, const char*, const char*, uint8_t, uint32_t color) {
    for (int i = 0; i < 8; ++i) pixel(x + i, y, color);
}
bool resolve(void*, uint32_t, const char*, char* out, size_t capacity) {
    std::snprintf(out, capacity, "%s", clock_text);
    return true;
}
bool button(void*, uint32_t, NativeExtensionButtonSnapshot* out) {
    out->background_rgb = background;
    out->foreground_rgb = foreground;
    return true;
}
bool disables_animations() { return no_animations; }

NativeExtensionCoreApi core = {};
NativeExtensionUiApi ui = {};
NativeExtensionCanvasApi canvas = {};
NativeExtensionBindingApi binding = {};
NativeExtensionButtonApi button_api = {};
NativeExtensionHostApi host = {};

void setup() {
    core.size = sizeof(core);
    core.millis = millis_now;
    core.log = log_message;
    core.alloc = allocate;
    core.free = std::free;
    core.context_get_data = get_data;
    core.context_set_data = set_data;
    core.math_sin = std::sin;
    core.math_cos = std::cos;
    core.math_sqrt = std::sqrt;
    core.math_atan2 = std::atan2;
    ui.size = sizeof(ui);
    ui.obj_get_width = get_width;
    ui.obj_get_height = get_height;
    ui.obj_delete = delete_object;
    ui.display_disables_animations = disables_animations;
    canvas.size = sizeof(canvas);
    canvas.canvas_create = create_canvas;
    canvas.canvas_buffer_size = buffer_size;
    canvas.canvas_set_buffer = set_buffer;
    canvas.canvas_clear = clear;
    canvas.canvas_fill_rect = fill_rect;
    canvas.canvas_invalidate_rect = invalidate;
    canvas.canvas_draw_line = line;
    canvas.canvas_draw_circle = circle;
    canvas.canvas_blit_rgb565 = blit;
    canvas.canvas_measure_text = measure;
    canvas.canvas_draw_text = draw_text;
    binding.size = sizeof(binding);
    binding.resolve = resolve;
    button_api.size = sizeof(button_api);
    button_api.get = button;
    host.core = &core;
    host.ui = &ui;
    host.canvas = &canvas;
    host.binding = &binding;
    host.button = &button_api;
}

bool start(const char* config) {
    return native_extension_create_instance(&host, nullptr, 1, &host, config);
}
void tick(uint32_t time) {
    now_ms = time;
    native_extension_tick(&host, nullptr, 1);
}
void stop() {
    native_extension_destroy_instance(&host, nullptr, 1);
    native_extension_shutdown(&host, nullptr);
}
bool check(bool condition, const char* message) {
    if (!condition) std::fprintf(stderr, "FAIL: %s\n", message);
    return condition;
}
bool region_changed(const std::vector<uint32_t>& before, int column, int row) {
    for (int y = row * 100; y < (row + 1) * 100; ++y)
        for (int x = column * 100; x < (column + 1) * 100; ++x)
            if (pixels[static_cast<size_t>(y) * width + x] != before[static_cast<size_t>(y) * width + x])
                return true;
    return false;
}

bool test_effects() {
    bool ok = true;
    now_ms = 0;
    clock_text = "10:00:00";
    no_animations = false;
    ok &= check(start("{\"mode\":\"quiet\",\"shadows\":false}"), "create stationary effect reference");
    tick(0);
    const auto clock_1000 = pixels;
    clock_text = "10:01:00";
    tick(250);
    const auto clock_1001 = pixels;
    stop();

    now_ms = 0;
    clock_text = "10:00:00";
    ok &= check(start("{\"behavior\":\"between\",\"effect\":\"blinds\",\"shadows\":false,"
                      "\"interval_ms\":1000,\"effect_duration_ms\":2000}"), "create between clock");
    tick(0);
    tick(999);
    ok &= check(pixels == clock_1000, "between waits for the configured interval");
    tick(1000);
    tick(1500);
    ok &= check(pixels != clock_1000, "between plays the effect");
    tick(3000);
    ok &= check(pixels == clock_1000, "between restores the time within effect duration");
    stop();

    now_ms = 0;
    clock_text = "10:00:50";
    ok &= check(start("{\"behavior\":\"before\",\"effect\":\"focal\",\"shadows\":false,"
                      "\"transition_ms\":1000,\"column_delay_ms\":0,\"effect_duration_ms\":8000}"),
                "create before clock");
    tick(0);
    clock_text = "10:00:51";
    tick(1000);
    ok &= check(pixels == clock_1000, "before waits until the lead time");
    clock_text = "10:00:52";
    tick(2000);
    tick(2500);
    ok &= check(pixels != clock_1000, "before begins with seconds from the time binding");
    clock_text = "10:00:59";
    tick(9000);
    clock_text = "10:01:00";
    tick(10000);
    tick(11000);
    ok &= check(pixels == clock_1001, "minute change interrupts before and shows the new time");
    stop();

    now_ms = 0;
    clock_text = "10:00";
    ok &= check(start("{\"behavior\":\"before\",\"shadows\":false}"), "create before clock without seconds");
    const unsigned errors_before_missing = errors;
    tick(0);
    const unsigned before_missing_frames = frames;
    tick(20000);
    ok &= check(pixels == clock_1000 && frames == before_missing_frames &&
                errors == errors_before_missing + 1,
                "before without seconds reports an error and keeps displaying the time");
    clock_text = "10:00:55";
    tick(20250);
    tick(20750);
    ok &= check(pixels != clock_1000, "before resumes when seconds become available");
    stop();

    now_ms = 0;
    clock_text = "10:00:00";
    ok &= check(start("{\"behavior\":\"after\",\"effect\":\"blinds\",\"shadows\":false,"
                      "\"transition_ms\":1000,\"column_delay_ms\":0,\"effect_duration_ms\":2000}"),
                "create after clock");
    tick(0);
    clock_text = "10:01:00";
    tick(250);
    tick(1250);
    tick(2000);
    ok &= check(pixels == clock_1001, "after displays the new time before the effect");
    tick(2250);
    tick(2750);
    ok &= check(pixels != clock_1001, "after plays its effect");
    tick(4250);
    ok &= check(pixels == clock_1001, "after restores the new time");
    stop();

    now_ms = 0;
    clock_text = "10:00:00";
    ok &= check(start("{\"behavior\":\"ambient\",\"effect\":\"cycle\",\"shadows\":false,"
                      "\"transition_ms\":1000,\"column_delay_ms\":0,"
                      "\"time_display_ms\":1000,\"effect_duration_ms\":1000}"),
                "create ambient clock");
    tick(0);
    tick(999);
    ok &= check(pixels == clock_1000, "ambient initially holds the time");
    tick(1000);
    tick(1500);
    const auto blinds = pixels;
    ok &= check(blinds != clock_1000, "ambient starts animating after the hold");
    tick(2000);
    tick(2500);
    ok &= check(pixels != blinds, "ambient cycles through effects");
    clock_text = "10:01:00";
    tick(2750);
    tick(3750);
    ok &= check(pixels == clock_1001, "ambient shows the latest time after interruption");
    tick(4500);
    ok &= check(pixels == clock_1001, "ambient holds the completed time for its configured duration");
    tick(4750);
    tick(5000);
    ok &= check(pixels != clock_1001, "ambient resumes effects after the hold");
    no_animations = true;
    tick(5033);
    ok &= check(pixels == clock_1001, "disabling animations immediately restores the time");
    const unsigned still_frames = frames;
    tick(7000);
    ok &= check(frames == still_frames, "animation-disabled display does not redraw for effects");
    stop();
    no_animations = false;

    now_ms = 0;
    clock_text = "10:00:00";
    ok &= check(start("{\"behavior\":\"ambient\",\"mode\":\"quiet\",\"shadows\":false,\"time_display_ms\":0}"),
                "create quiet ambient clock");
    tick(0);
    tick(3000);
    ok &= check(pixels == clock_1000, "quiet mode suppresses ambient effects");
    stop();

    now_ms = 0;
    clock_text = "10:00:00";
    ok &= check(start("{\"behavior\":\"ambient\",\"shadows\":false,\"time_display_ms\":0}"),
                "create clock for time correction");
    tick(0);
    tick(500);
    clock_text = "10:00:30";
    tick(750);
    tick(6100);
    ok &= check(pixels == clock_1000, "time correction interrupts an effect and restores the time");
    clock_text = "10:00:99";
    tick(6350);
    ok &= check(pixels != clock_1000, "invalid seconds show time unavailable");
    stop();
    return ok;
}

#ifdef DIAL_MOSAIC_PREVIEW
bool test_until_minute() {
    bool ok = true;
    const int original_width = width, original_height = height;
    width = 320;
    height = 120;
    now_ms = 0;
    no_animations = false;
    char time[16];
    clock_text = time;
    std::snprintf(time, sizeof(time), "10:00:00");
    ok &= check(start("{\"behavior\":\"ambient\",\"effect\":\"cycle\",\"time_display_ms\":5000,"
                      "\"effect_duration_ms\":\"until_minute\",\"transition_ms\":1000,"
                      "\"column_delay_ms\":0,\"shadows\":false}"), "create minute-long ambient effects");
    float positions[48], speeds[48];
    unsigned effect = 0;
    for (uint32_t t = 0; t <= 125000; t += 250) {
        std::snprintf(time, sizeof(time), "10:%02u:%02u", t / 60000, t / 1000 % 60);
        tick(t);
        ok &= check(dial_mosaic_motion_sample(&host, positions, speeds, &effect), "sample minute effect");
        const unsigned expected = t < 5000 ? 0 : t < 60000 ? 1 :
                                  t < 66000 ? 0 : t < 120000 ? 2 : 0;
        ok &= check(effect == expected, "one effect fills each minute after the completed time hold");
    }
    std::snprintf(time, sizeof(time), "10:02:06");
    tick(126000);
    ok &= check(dial_mosaic_motion_sample(&host, positions, speeds, &effect) && effect == 3,
                "cycle advances once per minute to the next effect");
    stop();

    now_ms = 0;
    clock_text = "10:00";
    ok &= check(start("{\"behavior\":\"ambient\",\"time_display_ms\":0,"
                      "\"effect_duration_ms\":\"until_minute\",\"shadows\":false}"),
                "create minute effect without seconds");
    const unsigned previous_errors = errors;
    tick(0);
    tick(1000);
    ok &= check(errors == previous_errors + 1 &&
                dial_mosaic_motion_sample(&host, positions, speeds, &effect) && effect == 0,
                "missing seconds report an error and suppress minute effects");
    clock_text = "10:00:58";
    tick(1250);
    ok &= check(dial_mosaic_motion_sample(&host, positions, speeds, &effect) && effect == 1,
                "minute effect can start late in a minute when seconds recover");
    tick(3750);
    ok &= check(dial_mosaic_motion_sample(&host, positions, speeds, &effect) && effect == 1,
                "elapsed duration alone never cycles a minute-scheduled effect");
    no_animations = true;
    tick(4000);
    const auto still = pixels;
    const unsigned still_frames = frames;
    tick(5000);
    ok &= check(pixels == still && frames == still_frames, "minute effects respect animation-disabled displays");
    stop();
    no_animations = false;
    width = original_width;
    height = original_height;
    clock_text = "10:00:00";
    return ok;
}

bool test_minute_iterations() {
    bool ok = true;
    const int original_width = width, original_height = height;
    width = 320;
    height = 120;
    now_ms = 0;
    char time[16] = "10:00:00";
    clock_text = time;
    ok &= check(start("{\"behavior\":\"ambient\",\"effect\":\"pendulum\",\"time_display_ms\":0,"
                      "\"effect_duration_ms\":\"until_minute\",\"effect_iterations\":6,\"shadows\":false}"),
                "create repeating minute effect");
    float position[48], speed[48], previous[48] = {}, phase_two[48] = {}, phase_middle[48] = {};
    for (uint32_t t = 0; t <= 30000; t += 50) {
        std::snprintf(time, sizeof(time), "10:00:%02u", t / 1000);
        tick(t);
        unsigned effect;
        ok &= check(dial_mosaic_motion_sample(&host, position, speed, &effect) && effect == 3,
                    "repeating effect stays selected");
        if (t) {
            for (unsigned i = 0; i < 48; ++i)
                ok &= check(std::abs(std::remainder(position[i] - previous[i], 360.0f)) < 8.0f,
                            "repeating effect stays continuous at iteration boundaries");
        }
        std::copy(position, position + 48, previous);
        if (t == 20000) std::copy(position, position + 48, phase_two);
        if (t == 25000) std::copy(position, position + 48, phase_middle);
    }
    float repeat_difference = 0, half_difference = 0;
    for (unsigned i = 0; i < 48; ++i) {
        repeat_difference += std::abs(std::remainder(position[i] - phase_two[i], 360.0f));
        half_difference += std::abs(std::remainder(phase_middle[i] - phase_two[i], 360.0f));
    }
    ok &= check(repeat_difference < 30.0f && half_difference > 200.0f,
                "six iterations repeat approximately every ten seconds over one minute");
    stop();

    now_ms = 0;
    std::snprintf(time, sizeof(time), "10:00:52");
    ok &= check(start("{\"behavior\":\"ambient\",\"effect\":\"pendulum\",\"time_display_ms\":0,"
                      "\"effect_duration_ms\":\"until_minute\",\"effect_iterations\":15,\"shadows\":false}"),
                "create late-start repeating effect");
    for (uint32_t t = 0; t <= 7950; t += 50) {
        std::snprintf(time, sizeof(time), "10:00:%02u", 52 + t / 1000);
        tick(t);
        ok &= check(dial_mosaic_motion_sample(&host, position, speed), "sample late-start effect");
        if (t == 4000) std::copy(position, position + 48, phase_two);
        if (t == 6000) std::copy(position, position + 48, phase_middle);
    }
    repeat_difference = 0;
    half_difference = 0;
    for (unsigned i = 0; i < 48; ++i) {
        repeat_difference += std::abs(std::remainder(position[i] - phase_two[i], 360.0f));
        half_difference += std::abs(std::remainder(phase_middle[i] - phase_two[i], 360.0f));
    }
    ok &= check(repeat_difference < 200.0f && half_difference > 200.0f,
                "late start reduces iterations to approximately four seconds each");
    stop();
    width = original_width;
    height = original_height;
    clock_text = "10:00:00";
    return ok;
}

bool test_motion_continuity() {
    bool ok = true;
    const int original_width = width, original_height = height;
    width = 320;
    height = 120;
    const char* effects[] = {"blinds", "focal", "pendulum", "fan", "cycle"};
    for (const char* effect : effects) {
        char config[256];
        std::snprintf(config, sizeof(config),
            "{\"behavior\":\"ambient\",\"effect\":\"%s\",\"effect_duration_ms\":8000,"
            "\"time_display_ms\":1000,\"shadows\":false}", effect);
        now_ms = 0;
        clock_text = "10:00:00";
        ok &= check(start(config), "create clock for continuity measurement");
        tick(0);
        float previous[48], previous_speed[48], positions[48], speeds[48];
        ok &= check(dial_mosaic_motion_sample(&host, previous, previous_speed), "sample initial motion");
        float max_step = 0.0f, max_acceleration = 0.0f;
        // Covers an effect boundary and an interruption while effects are moving.
        for (uint32_t t = 20; t <= 28000; t += 20) {
            if (t == 19000) clock_text = "10:01:00";
            tick(t);
            ok &= check(dial_mosaic_motion_sample(&host, positions, speeds), "sample moving hands");
            for (unsigned i = 0; i < 48; ++i) {
                const float step = std::abs(std::remainder(positions[i] - previous[i], 360.0f));
                const float acceleration = std::abs(speeds[i] - previous_speed[i]) / 0.02f;
                max_step = std::max(max_step, step);
                max_acceleration = std::max(max_acceleration, acceleration);
                if (!std::isfinite(positions[i]) || !std::isfinite(speeds[i]))
                    ok &= check(false, "motion stays finite");
                previous[i] = positions[i];
                previous_speed[i] = speeds[i];
            }
        }
        std::fprintf(stderr, "%s: max 20ms step %.2f degrees, max acceleration %.1f deg/s2\n",
                     effect, max_step, max_acceleration);
        ok &= check(max_step < 6.0f, "effects and clock transitions have no angular jumps");
        ok &= check(max_acceleration < 600.0f, "effect switches and interruptions avoid velocity jumps");
        stop();
    }
    now_ms = 0;
    clock_text = "10:00:00";
    ok &= check(start("{\"behavior\":\"between\",\"effect\":\"focal\",\"interval_ms\":0,\"shadows\":false}"),
                "create clock for effect exit continuity");
    tick(0);
    float previous[48], previous_speed[48], positions[48], speeds[48];
    ok &= check(dial_mosaic_motion_sample(&host, previous, previous_speed), "sample effect exit start");
    for (uint32_t t = 20; t <= 8000; t += 20) {
        tick(t);
        ok &= check(dial_mosaic_motion_sample(&host, positions, speeds), "sample effect exit");
        for (unsigned i = 0; i < 48; ++i) {
            ok &= check(std::abs(std::remainder(positions[i] - previous[i], 360.0f)) < 6.0f,
                        "return from effect has no angular jump");
            ok &= check(std::abs(speeds[i] - previous_speed[i]) / 0.02f < 600.0f,
                        "return from effect preserves velocity continuity");
            previous[i] = positions[i];
            previous_speed[i] = speeds[i];
        }
    }
    stop();
    width = original_width;
    height = original_height;
    return ok;
}
#endif

bool self_test() {
    bool ok = true;
    now_ms = 0;
    frames = 0;
    blits = 0;
    clock_text = "09:59";
    no_animations = false;
    ok &= check(start("{\"mode\":\"active\"}"), "create active clock");
    tick(0);
    auto before = pixels;
    tick(250);
    ok &= check(frames == 1, "unchanged time does not redraw");
    clock_text = "10:00";
    tick(500);
    tick(1000);
    ok &= check(pixels != before && frames >= 3, "active mode animates a minute change");
    tick(3000);
    const unsigned ongoing_frames = frames;
    tick(3500);
    ok &= check(frames > ongoing_frames, "default active wave lasts beyond three seconds");
    tick(5850);
    auto final = pixels;
    tick(6100);
    ok &= check(pixels == final, "animation settles");
    clock_text = "--:--";
    tick(6350);
    ok &= check(pixels != final, "invalid time replaces the old clock");
    stop();

    frames = 0;
    blits = 0;
    now_ms = 0;
    no_animations = true;
    clock_text = "09:59";
    ok &= check(start("{\"mode\":\"active\",\"shadows\":false}"), "create e-paper clock");
    tick(0);
    clock_text = "10:00";
    tick(250);
    const auto epaper = pixels;
    const unsigned frame_count = frames;
    tick(500);
    ok &= check(frames == frame_count && pixels == epaper, "animation-disabled display updates only once");
    ok &= check(blits == 0, "disabled shadows do not draw shaded faces");
    stop();

    now_ms = 0;
    clock_text = "09:59";
    no_animations = false;
    ok &= check(start("{\"mode\":\"active\",\"shadows\":false,\"transition_ms\":1000,\"column_delay_ms\":200}"),
                "create clock with configured wave timing");
    tick(0);
    const auto wave_start = pixels;
    clock_text = "10:00";
    tick(250);
    tick(350);
    ok &= check(region_changed(wave_start, 0, 0), "top-left dial starts first");
    ok &= check(!region_changed(wave_start, 1, 0) && !region_changed(wave_start, 0, 1),
                "next diagonal waits for the configured delay");
    tick(550);
    ok &= check(region_changed(wave_start, 1, 0) && region_changed(wave_start, 0, 1),
                "dials on the same diagonal start together");
    ok &= check(!region_changed(wave_start, 7, 2), "bottom-right dial waits for the wave");
    tick(3049);
    const unsigned last_wave_frame = frames;
    tick(3050);
    ok &= check(frames > last_wave_frame, "last diagonal completes at the configured end time");
    ok &= check(pixels == epaper, "finished animated hands match stationary hands");
    const unsigned finished_frames = frames;
    tick(3100);
    ok &= check(frames == finished_frames, "wave ends after duration plus nine delays");
    stop();

    now_ms = 0;
    clock_text = "09:59";
    ok &= check(start("{\"mode\":\"active\",\"shadows\":false,\"transition_ms\":1000,\"column_delay_ms\":0}"),
                "create simultaneous transition");
    tick(0);
    const auto simultaneous_start = pixels;
    clock_text = "10:00";
    tick(250);
    tick(350);
    ok &= check(region_changed(simultaneous_start, 0, 0) && region_changed(simultaneous_start, 7, 2),
                "zero delay starts distant dials together");
    stop();

    frames = 0;
    blits = 0;
    now_ms = 0;
    no_animations = false;
    clock_text = "10:00";
    ok &= check(start("{\"mode\":\"quiet\",\"shadows\":false}"), "create quiet clock");
    tick(0);
    ok &= check(pixels == epaper, "quiet and animation-disabled displays agree");
    ok &= check(pixels[70 * width + 30] == rgb565(foreground),
                "unused hands point lower-left in the foreground color");
    ok &= check(pixels[70 * width + 70] != rgb565(foreground),
                "unused hands do not point lower-right");
    unsigned diagonal_width = 0, vertical_width = 0;
    for (int offset = -8; offset <= 8; ++offset) {
        diagonal_width += pixels[(70 + offset) * width + 30 + offset] == rgb565(foreground);
        vertical_width += pixels[70 * width + 150 + offset] == rgb565(foreground);
    }
    // A diagonal pixel step spans sqrt(2) pixels perpendicular to the hand.
    ok &= check(diagonal_width >= 4 && diagonal_width <= 6 && vertical_width == 7 &&
                diagonal_width * diagonal_width * 2 <= (vertical_width + 1) * (vertical_width + 1),
                "diagonal and vertical hands have comparable perpendicular widths");
    clock_text = "10:01";
    tick(250);
    const unsigned quiet_frames = frames;
    tick(500);
    ok &= check(frames == quiet_frames, "quiet mode does not animate");
    const char* digit_times[] = {"10:00", "10:01", "10:02", "10:03", "10:04",
                                 "10:05", "10:06", "10:07", "10:08", "10:09"};
    std::vector<std::vector<uint32_t>> digits;
    for (unsigned i = 0; i < 10; ++i) {
        clock_text = digit_times[i];
        tick(750 + i * 250);
        for (const auto& earlier : digits)
            ok &= check(pixels != earlier, "each digit has a distinct rendering");
        digits.push_back(pixels);
    }
    clock_text = "24:00";
    tick(3250);
    ok &= check(pixels != digits.back(), "out-of-range hour is unavailable");
    clock_text = "23:59";
    tick(3500);
    ok &= check(pixels != digits.back(), "clock recovers when time becomes valid");
    stop();
    frames = 0;
    now_ms = 0;
    clock_text = "10:00";
    ok &= check(start("{\"mode\":\"quiet\"}"), "create clock with default shadows");
    tick(0);
    ok &= check(pixels != epaper, "shadows are enabled by default");
    ok &= check(blits == 24, "shaded faces are drawn for all dials");
    const uint32_t left_face = pixels[40 * width + 20];
    const uint32_t right_face = pixels[40 * width + 80];
    ok &= check(left_face != right_face, "dial face has directional shading");
    ok &= check(pixels[30 * width + 20] > pixels[70 * width + 20],
                "dial face shading darkens toward the lower-right");
    ok &= check(pixels[70 * width + 158] < pixels[70 * width + 58],
                "vertical hand casts its shadow to the right");
    const uint32_t previous_background = background;
    background = 0x314251;
    tick(250);
    ok &= check(pixels[40 * width + 20] != left_face, "shaded faces follow button background changes");
    stop();
    background = previous_background;

    width = 600;
    height = 500;
    const char* configs[] = {
        "{\"mode\":\"active\",\"shadows\":true,\"transition_ms\":1000,\"column_delay_ms\":0}",
        "{\"mode\":\"active\",\"shadows\":false,\"transition_ms\":1000,\"column_delay_ms\":0}"
    };
    const char* quiet_configs[] = {
        "{\"mode\":\"quiet\",\"shadows\":true}",
        "{\"mode\":\"quiet\",\"shadows\":false}"
    };
    for (unsigned i = 0; i < 2; ++i) {
        now_ms = 0;
        clock_text = "09:59";
        ok &= check(start(configs[i]), "create clock for redraw comparison");
        tick(0);
        clock_text = "10:00";
        tick(250);
        tick(350);
        tick(450);
        tick(700);
        tick(900);
        const auto repeated_frame = pixels;
        stop();

        now_ms = 0;
        clock_text = "09:59";
        ok &= check(start(configs[i]), "create clock for direct frame comparison");
        tick(0);
        clock_text = "10:00";
        tick(250);
        tick(900);
        ok &= check(pixels == repeated_frame, "intermediate frames leave no motion trails");
        clock_text = "10:01";
        tick(1150);
        tick(1400);
        clock_text = "10:02";
        tick(1650);
        tick(2650);
        const auto interrupted_final = pixels;
        stop();

        now_ms = 0;
        ok &= check(start(quiet_configs[i]), "create stationary clock for comparison");
        tick(0);
        ok &= check(pixels == interrupted_final, "interrupted transitions finish at exact stationary positions");
        stop();
    }
    width = 800;
    height = 300;
    ok &= test_effects();
#ifdef DIAL_MOSAIC_PREVIEW
    ok &= test_until_minute();
    ok &= test_minute_iterations();
    ok &= test_motion_continuity();
#endif
    ok &= check(!start("{\"shadows\":\"yes\"}"), "reject invalid shadow option");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"transition_ms\":0}"), "reject too-short duration");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"transition_ms\":30001}"), "reject too-long duration");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"column_delay_ms\":1001}"), "reject excessive delay");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"column_delay_ms\":1.5}"), "reject fractional delay");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"transition_ms\":99999999999999999999}"), "reject overflowing duration");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"behavior\":\"unknown\"}"), "reject invalid behavior");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"effect\":\"unknown\"}"), "reject invalid effect");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"effect_duration_ms\":999}"), "reject too-short effect duration");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"behavior\":\"between\",\"effect_duration_ms\":\"until_minute\"}"),
                "reject minute duration outside ambient behavior");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"behavior\":\"ambient\",\"effect_duration_ms\":\"invalid\"}"),
                "reject unknown duration string");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"effect_iterations\":0}"), "reject zero iterations");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"effect_iterations\":16}"), "reject excessive iterations");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"interval_ms\":3600001}"), "reject excessive effect interval");
    native_extension_shutdown(&host, nullptr);
    ok &= check(!start("{\"time_display_ms\":60001}"), "reject excessive time hold");
    native_extension_shutdown(&host, nullptr);
    allocations_before_failure = 2;
    ok &= check(!start("{}"), "fail creation when face allocation fails");
    native_extension_shutdown(&host, nullptr);
    allocations_before_failure = -1;
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    setup();
    if (argc == 2 && std::strcmp(argv[1], "--test") == 0) return self_test() ? 0 : 1;
    if (argc == 2 && std::strcmp(argv[1], "--benchmark") == 0) {
        width = 600;
        height = 500;
        clock_text = "23:59";
        if (!start("{}")) return 1;
        tick(0);
        clock_text = "00:00";
        tick(250);
        const auto started = std::chrono::steady_clock::now();
        for (uint32_t t = 300; t <= 5600; t += 50) tick(t);
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - started).count();
        std::fprintf(stderr, "Rendered 107 animation ticks in %lld us (host preview)\n",
                     static_cast<long long>(elapsed));
        stop();
        return 0;
    }
    const char* from = nullptr;
    const char* config = "{}";
    uint32_t phase = 0;
    uint32_t frame_count = 1;
    uint32_t frame_ms = 40;
    for (int i = 1; i < argc; ++i) {
        if (i + 1 >= argc) { std::fprintf(stderr, "Missing option value\n"); return 2; }
        const char* option = argv[i++];
        const char* value = argv[i];
        if (std::strcmp(option, "--time") == 0) clock_text = value;
        else if (std::strcmp(option, "--from") == 0) from = value;
        else if (std::strcmp(option, "--phase") == 0) phase = std::strtoul(value, nullptr, 10);
        else if (std::strcmp(option, "--width") == 0) width = std::atoi(value);
        else if (std::strcmp(option, "--height") == 0) height = std::atoi(value);
        else if (std::strcmp(option, "--background") == 0) background = std::strtoul(value, nullptr, 16);
        else if (std::strcmp(option, "--foreground") == 0) foreground = std::strtoul(value, nullptr, 16);
        else if (std::strcmp(option, "--config") == 0) config = value;
        else if (std::strcmp(option, "--frames") == 0) frame_count = std::strtoul(value, nullptr, 10);
        else if (std::strcmp(option, "--frame-ms") == 0) frame_ms = std::strtoul(value, nullptr, 10);
        else { std::fprintf(stderr, "Unknown option: %s\n", option); return 2; }
    }
    if (!frame_count || frame_count > 10000 || frame_ms < 1 || frame_ms > 1000 ||
        phase > 3600000 || width < 64 || width > 4096 || height < 24 || height > 4096) {
        std::fprintf(stderr, "Invalid preview size, phase, or frame settings\n");
        return 2;
    }
    const char* destination = clock_text;
    if (from) clock_text = from;
    if (!start(config)) return 1;
    tick(0);
    uint32_t rendered_at = 0;
    if (from) {
        clock_text = destination;
        tick(250);
        rendered_at = 250;
    }
    const uint32_t origin = rendered_at;
    for (uint32_t frame = 0; frame < frame_count; ++frame) {
        const uint32_t until = origin + phase + frame * frame_ms;
        while (rendered_at < until) {
            rendered_at = std::min(rendered_at + 20u, until);
            tick(rendered_at);
        }
        std::printf("P6\n%d %d\n255\n", width, height);
        for (uint32_t color : pixels) {
            std::putchar((color >> 16) & 255);
            std::putchar((color >> 8) & 255);
            std::putchar(color & 255);
        }
    }
    stop();
    return std::ferror(stdout) ? 1 : 0;
}
