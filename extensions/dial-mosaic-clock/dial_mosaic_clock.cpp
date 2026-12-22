#include "native_extension_api.h"

extern "C" const NativeExtensionDescriptor native_extension_descriptor = {
    NATIVE_EXTENSION_DESCRIPTOR_MAGIC, NATIVE_EXTENSION_ABI_VERSION,
    NATIVE_EXTENSION_TARGET_ABI, "dial-mosaic-clock", "1.0.0", "Dial Mosaic Clock", 33, 0,
};

namespace {

constexpr uint8_t MAX_INSTANCES = 16;
constexpr uint8_t DIALS = 24;
constexpr uint16_t FACE_SIZE = 96;
constexpr uint32_t RESOLVE_MS = 250;
constexpr uint32_t DEFAULT_COLUMN_DELAY_MS = 150;
constexpr uint32_t MAX_COLUMN_DELAY_MS = 1000;
constexpr uint32_t MIN_TRANSITION_MS = 100;
constexpr uint32_t MAX_TRANSITION_MS = 30000;
constexpr uint32_t MIN_EFFECT_ITERATION_MS = 4000;
constexpr uint32_t MAX_EFFECT_ITERATIONS = 15;
constexpr uint8_t LAST_DIAGONAL = 9;
constexpr float PI = 3.14159265359f;
constexpr uint8_t SEGMENTS[] = {
    0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f,
};

enum Mode : uint8_t { ACTIVE, MEDIUM, QUIET };
enum Behavior : uint8_t { CLOCK, BETWEEN, BEFORE, AFTER, AMBIENT };
enum Effect : uint8_t { CYCLE, BLINDS, FOCAL, PENDULUM, FAN };

struct Instance {
    bool active;
    bool valid_time;
    bool animating;
    bool shadows;
    bool dirty;
    bool clear_canvas;
    bool effect_running;
    bool after_pending;
    bool before_played;
    bool missing_seconds_reported;
    bool has_seconds;
    bool until_minute;
    uint32_t id;
    uint32_t last_resolve;
    uint32_t animation_start;
    uint32_t animation_duration;
    uint32_t column_delay;
    uint32_t effect_duration;
    uint32_t effect_iterations;
    uint32_t active_iterations;
    uint32_t interval;
    uint32_t time_display;
    uint32_t effect_start;
    uint32_t effect_elapsed;
    uint32_t time_shown_since;
    uint32_t second_sample_at;
    uint32_t background;
    uint32_t foreground;
    uint16_t width;
    uint16_t height;
    Mode mode;
    Behavior behavior;
    Effect effect;
    Effect current_effect;
    uint8_t seconds;
    void* canvas;
    void* buffer;
    uint16_t* face;
    char time_binding[96];
    char time[5];
    float from[DIALS][2];
    float target[DIALS][2];
    float current[DIALS][2];
    float velocity[DIALS][2];
    float from_velocity[DIALS][2];
    float effect_angle[DIALS][2];
};

struct Package { Instance instances[MAX_INSTANCES]; };

void copy_text(char* destination, size_t capacity, const char* source) {
    size_t i = 0;
    while (source && source[i] && i + 1 < capacity) {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
}

bool equals(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

const char* config_value(const char* json, const char* key) {
    if (!json) return nullptr;
    for (const char* p = json; *p; ++p) {
        if (*p != '"') continue;
        const char* start = ++p;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) ++p;
            ++p;
        }
        if (!*p) break;
        size_t length = static_cast<size_t>(p - start);
        size_t i = 0;
        while (i < length && key[i] && start[i] == key[i]) ++i;
        if (i != length || key[i]) continue;
        const char* value = p + 1;
        while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') ++value;
        if (*value++ != ':') continue;
        while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') ++value;
        return value;
    }
    return nullptr;
}

bool config_string(const char* value, char* out, size_t capacity) {
    if (!value || *value++ != '"') return false;
    size_t i = 0;
    while (*value && *value != '"') {
        if (*value == '\\' || i + 1 >= capacity) return false;
        out[i++] = *value++;
    }
    if (*value != '"' || !i) return false;
    out[i] = '\0';
    return true;
}

bool config_bool(const char* value, bool* out) {
    if (!value) return false;
    const char* word = nullptr;
    if (value[0] == 't' && value[1] == 'r' && value[2] == 'u' && value[3] == 'e') {
        *out = true;
        word = value + 4;
    } else if (value[0] == 'f' && value[1] == 'a' && value[2] == 'l' &&
               value[3] == 's' && value[4] == 'e') {
        *out = false;
        word = value + 5;
    } else return false;
    return *word == ',' || *word == '}' || *word == ' ' || *word == '\n' ||
           *word == '\r' || *word == '\t' || *word == '\0';
}

bool config_uint(const char* value, uint32_t minimum, uint32_t maximum, uint32_t* out) {
    if (!value || *value < '0' || *value > '9') return false;
    uint32_t number = 0;
    do {
        const uint32_t digit = static_cast<uint32_t>(*value++ - '0');
        if (number > maximum / 10 || (number == maximum / 10 && digit > maximum % 10)) return false;
        number = number * 10 + digit;
    } while (*value >= '0' && *value <= '9');
    if (number < minimum || (*value != ',' && *value != '}' && *value != ' ' &&
                             *value != '\n' && *value != '\r' && *value != '\t' && *value != '\0'))
        return false;
    *out = number;
    return true;
}

bool parse_time(const char* text, char* out, bool* has_seconds, uint8_t* seconds) {
    char digits[7] = {};
    uint8_t count = 0;
    for (; *text; ++text) {
        if (*text >= '0' && *text <= '9') {
            if (count == 6) return false;
            digits[count++] = *text;
        } else if (*text != ':' && *text != ' ') return false;
    }
    if (count != 4 && count != 6) return false;
    const unsigned hour = (digits[0] - '0') * 10u + (digits[1] - '0');
    const unsigned minute = (digits[2] - '0') * 10u + (digits[3] - '0');
    const unsigned second = count == 6 ? (digits[4] - '0') * 10u + (digits[5] - '0') : 0;
    if (hour >= 24 || minute >= 60 || second >= 60) return false;
    for (unsigned i = 0; i < 4; ++i) out[i] = digits[i];
    out[4] = '\0';
    *has_seconds = count == 6;
    *seconds = static_cast<uint8_t>(second);
    return true;
}

Package* package(const NativeExtensionHostApi* host, void* context) {
    return static_cast<Package*>(host->core->context_get_data(context));
}

Instance* find(Package* state, uint32_t id) {
    if (!state) return nullptr;
    for (auto& instance : state->instances)
        if (instance.active && instance.id == id) return &instance;
    return nullptr;
}

uint32_t mix(uint32_t from, uint32_t to, unsigned percent) {
    uint32_t result = 0;
    for (unsigned shift = 0; shift <= 16; shift += 8) {
        const unsigned a = (from >> shift) & 255u;
        const unsigned b = (to >> shift) & 255u;
        result |= ((a * (100u - percent) + b * percent) / 100u) << shift;
    }
    return result;
}

uint16_t color565(uint32_t color, uint16_t x, uint16_t y) {
    constexpr uint8_t thresholds[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5},
    };
    const unsigned threshold = thresholds[y % 4][x % 4];
    unsigned channels[3];
    for (unsigned index = 0; index < 3; ++index) {
        const unsigned value = (color >> (16 - index * 8)) & 255u;
        const unsigned maximum = index == 1 ? 63u : 31u;
        const unsigned scaled = value * maximum;
        channels[index] = scaled / 255u;
        if (channels[index] < maximum && (scaled % 255u) * 16u > threshold * 255u)
            ++channels[index];
    }
    return static_cast<uint16_t>((channels[0] << 11) | (channels[1] << 5) | channels[2]);
}

void build_face(Instance* instance) {
    const uint32_t base = mix(instance->background, 0xffffff, 10);
    for (uint16_t y = 0; y < FACE_SIZE; ++y) {
        for (uint16_t x = 0; x < FACE_SIZE; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f - FACE_SIZE / 2.0f) / (FACE_SIZE * 0.46f);
            const float ny = (static_cast<float>(y) + 0.5f - FACE_SIZE / 2.0f) / (FACE_SIZE * 0.46f);
            const float distance = nx * nx + ny * ny;
            uint32_t color = instance->background;
            if (distance <= 1.0f) {
                float light = 0.75f - (nx + ny) * 0.38f;
                if (light < 0.0f) light = 0.0f;
                if (light > 1.0f) light = 1.0f;
                color = mix(base, 0x000000, static_cast<unsigned>((1.0f - light) * 24));
                color = mix(color, 0xffffff, static_cast<unsigned>(light * 5));
            } else {
                const float sx = nx - 0.06f;
                const float sy = ny - 0.06f;
                const float shadow_distance = sx * sx + sy * sy;
                if (shadow_distance < 1.08f) {
                    float strength = (1.08f - shadow_distance) * 70.0f;
                    if (strength > 12.0f) strength = 12.0f;
                    color = mix(color, 0x000000, static_cast<unsigned>(strength));
                }
            }
            instance->face[static_cast<size_t>(y) * FACE_SIZE + x] =
                color == instance->background
                    ? static_cast<uint16_t>(((color >> 8) & 0xf800u) |
                                            ((color >> 5) & 0x07e0u) |
                                            ((color >> 3) & 0x001fu))
                    : color565(color, x, y);
        }
    }
}

uint32_t face_color(const Instance* instance, int32_t dx, int32_t dy, int32_t spacing) {
    int32_t x = FACE_SIZE / 2 + dx * FACE_SIZE / (2 * spacing);
    int32_t y = FACE_SIZE / 2 + dy * FACE_SIZE / (2 * spacing);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= FACE_SIZE) x = FACE_SIZE - 1;
    if (y >= FACE_SIZE) y = FACE_SIZE - 1;
    const uint16_t color = instance->face[static_cast<size_t>(y) * FACE_SIZE + x];
    return (((color >> 11) & 31u) * 255 / 31 << 16) |
           (((color >> 5) & 63u) * 255 / 63 << 8) | ((color & 31u) * 255 / 31);
}

void targets(Instance* instance, const char* time) {
    for (uint8_t digit = 0; digit < 4; ++digit) {
        const uint8_t segments = SEGMENTS[time[digit] - '0'];
        for (uint8_t row = 0; row < 3; ++row) {
            for (uint8_t col = 0; col < 2; ++col) {
                uint8_t directions = 0;
                if (row == 0 && (segments & 0x01)) directions |= col ? 8 : 2;
                if (row == 1 && (segments & 0x40)) directions |= col ? 8 : 2;
                if (row == 2 && (segments & 0x08)) directions |= col ? 8 : 2;
                if (row < 2 && (segments & (col ? (row ? 0x04 : 0x02) : (row ? 0x10 : 0x20))))
                    directions |= 4;
                if (row > 0 && (segments & (col ? (row == 1 ? 0x02 : 0x04) : (row == 1 ? 0x20 : 0x10))))
                    directions |= 1;
                const uint8_t index = row * 8 + digit * 2 + col;
                uint8_t count = 0;
                constexpr uint8_t left_order[] = {1, 3, 0, 2};
                constexpr uint8_t right_order[] = {0, 2, 1, 3};
                const uint8_t* order = col ? right_order : left_order;
                for (uint8_t position = 0; position < 4; ++position) {
                    const uint8_t direction = order[position];
                    if (count < 2 && (directions & (1u << direction)))
                        instance->target[index][count++] = direction * 90.0f;
                }
                if (!count) instance->target[index][count++] = 225.0f;
                if (count == 1) instance->target[index][1] = instance->target[index][0];
            }
        }
    }
}

float shortest_delta(float from, float to) {
    float delta = to - from;
    while (delta > 180.0f) delta -= 360.0f;
    while (delta < -180.0f) delta += 360.0f;
    return delta;
}

float magnitude(float value) { return value < 0.0f ? -value : value; }

float final_angle(float angle) {
    while (angle < 0.0f) angle += 360.0f;
    while (angle >= 360.0f) angle -= 360.0f;
    return static_cast<int32_t>(angle / 45.0f + 0.5f) % 8 * 45.0f;
}

void assign_hands(const float current[2], float* first, float* second) {
    const float direct = magnitude(shortest_delta(current[0], *first)) +
                         magnitude(shortest_delta(current[1], *second));
    const float swapped = magnitude(shortest_delta(current[0], *second)) +
                          magnitude(shortest_delta(current[1], *first));
    if (swapped < direct) {
        const float temporary = *first;
        *first = *second;
        *second = temporary;
    }
}

void prepare_transition(Instance* instance, const char* time, uint32_t now, bool animate) {
    for (uint8_t i = 0; i < DIALS; ++i)
        for (uint8_t hand = 0; hand < 2; ++hand) {
            instance->from[i][hand] = instance->current[i][hand];
            instance->from_velocity[i][hand] = instance->velocity[i][hand];
        }
    targets(instance, time);
    instance->animation_start = now;
    instance->animating = animate;
    if (animate) {
        for (uint8_t i = 0; i < DIALS; ++i) {
            assign_hands(instance->current[i], &instance->target[i][0], &instance->target[i][1]);
            for (uint8_t hand = 0; hand < 2; ++hand) {
                float delta = shortest_delta(instance->from[i][hand], instance->target[i][hand]);
                if (instance->mode == ACTIVE && (i + hand) % 3 == 0) delta += 360;
                instance->target[i][hand] = instance->from[i][hand] + delta;
            }
        }
    } else {
        for (uint8_t i = 0; i < DIALS; ++i)
            for (uint8_t hand = 0; hand < 2; ++hand) {
                instance->current[i][hand] = instance->target[i][hand];
                instance->velocity[i][hand] = 0.0f;
            }
    }
    instance->dirty = true;
}

void trajectory(float from, float velocity, float to, float duration, float t,
                float* position, float* speed) {
    const float delta = to - from;
    *position = from + delta * t * t * (3.0f - 2.0f * t) +
                velocity * duration * t * (1.0f - t) * (1.0f - t);
    *speed = delta * 6.0f * t * (1.0f - t) / duration +
             velocity * (1.0f - 4.0f * t + 3.0f * t * t);
}

void effect_pose(const NativeExtensionHostApi* host, Effect effect, uint8_t i, float t,
                 float* first, float* second) {
    const float col = i % 8;
    const float row = i / 8;
    const float phase = t * 2.0f * PI;
    if (effect == BLINDS) {
        *first = 180.0f * t + (col - 3.5f) * 12.0f;
        *second = *first + 180.0f;
    } else if (effect == FOCAL) {
        const float x = 3.5f + 2.8f * host->core->math_sin(phase);
        const float y = 1.0f + 0.65f * host->core->math_cos(phase);
        *first = host->core->math_atan2(x - col, row - y) * 180.0f / PI;
        *second = *first;
    } else if (effect == PENDULUM) {
        *first = 180.0f + 65.0f * host->core->math_sin(phase - col * 0.45f);
        *second = *first;
    } else {
        const float opening = 15.0f + 75.0f * (1.0f + host->core->math_sin(phase - (col + row) * 0.4f));
        *first = 180.0f - opening;
        *second = 180.0f + opening;
    }
}

void start_effect(Instance* instance, uint32_t now) {
    for (uint8_t i = 0; i < DIALS; ++i) {
        for (uint8_t hand = 0; hand < 2; ++hand) {
            while (instance->current[i][hand] < 0.0f) instance->current[i][hand] += 360.0f;
            while (instance->current[i][hand] >= 360.0f) instance->current[i][hand] -= 360.0f;
        }
    }
    targets(instance, instance->time);
    instance->current_effect = instance->effect == CYCLE
        ? (instance->current_effect == FAN ? BLINDS : static_cast<Effect>(instance->current_effect + 1))
        : instance->effect;
    instance->effect_start = now;
    instance->active_iterations = 1;
    if (instance->until_minute) {
        instance->effect_duration = (60u - instance->seconds) * 1000u;
        const uint32_t available = instance->effect_duration / MIN_EFFECT_ITERATION_MS;
        instance->active_iterations = available < 1 ? 1 :
            available < instance->effect_iterations ? available : instance->effect_iterations;
    }
    instance->effect_elapsed = 0;
    for (uint8_t i = 0; i < DIALS; ++i)
        for (uint8_t hand = 0; hand < 2; ++hand)
            instance->effect_angle[i][hand] = instance->current[i][hand];
    instance->effect_running = true;
}

void update_effect(const NativeExtensionHostApi* host, Instance* instance, uint32_t now) {
    const uint32_t elapsed = instance->behavior == BEFORE || now - instance->effect_start < instance->effect_duration
        ? now - instance->effect_start : instance->effect_duration;
    const bool returns_to_time = instance->behavior != BEFORE && instance->behavior != AMBIENT;
    const uint32_t exit_start = instance->effect_duration * 3 / 4;
    const uint32_t movement_end = returns_to_time ? exit_start : elapsed;
    // Bounded integration keeps moving targets continuous across angle wraps and near focal points.
    while (instance->effect_elapsed < elapsed && instance->effect_elapsed < movement_end) {
        uint32_t step = elapsed - instance->effect_elapsed;
        if (step > 16) step = 16;
        if (step > movement_end - instance->effect_elapsed) step = movement_end - instance->effect_elapsed;
        instance->effect_elapsed += step;
        const float dt = step / 1000.0f;
        const float t = (instance->effect_elapsed >= instance->effect_duration ? 1.0f
            : static_cast<float>(instance->effect_elapsed) / instance->effect_duration) *
            instance->active_iterations;
        for (uint8_t i = 0; i < DIALS; ++i) {
            float pose[2];
            effect_pose(host, instance->current_effect, i, t, &pose[0], &pose[1]);
            assign_hands(instance->effect_angle[i], &pose[0], &pose[1]);
            for (uint8_t hand = 0; hand < 2; ++hand) {
                instance->effect_angle[i][hand] += shortest_delta(instance->effect_angle[i][hand], pose[hand]);
                float& speed = instance->velocity[i][hand];
                float& position = instance->current[i][hand];
                float acceleration = 36.0f * (instance->effect_angle[i][hand] - position) - 12.0f * speed;
                if (acceleration > 240.0f) acceleration = 240.0f;
                if (acceleration < -240.0f) acceleration = -240.0f;
                const float previous_speed = speed;
                speed += acceleration * dt;
                if (speed > 120.0f) speed = 120.0f;
                if (speed < -120.0f) speed = -120.0f;
                position += (previous_speed + speed) * 0.5f * dt;
            }
        }
        if (returns_to_time && instance->effect_elapsed == exit_start) {
            for (uint8_t i = 0; i < DIALS; ++i) {
                assign_hands(instance->current[i], &instance->target[i][0], &instance->target[i][1]);
                for (uint8_t hand = 0; hand < 2; ++hand) {
                    instance->from[i][hand] = instance->current[i][hand];
                    instance->from_velocity[i][hand] = instance->velocity[i][hand];
                    instance->target[i][hand] = instance->current[i][hand] +
                        shortest_delta(instance->current[i][hand], instance->target[i][hand]);
                }
            }
        }
    }
    if (returns_to_time && elapsed >= exit_start) {
        const float duration = (instance->effect_duration - exit_start) / 1000.0f;
        const float t = static_cast<float>(elapsed - exit_start) / (instance->effect_duration - exit_start);
        for (uint8_t i = 0; i < DIALS; ++i)
            for (uint8_t hand = 0; hand < 2; ++hand)
                trajectory(instance->from[i][hand], instance->from_velocity[i][hand],
                           instance->target[i][hand], duration, t,
                           &instance->current[i][hand], &instance->velocity[i][hand]);
    }
    instance->dirty = true;
    if (elapsed < instance->effect_duration) return;
    if (instance->until_minute) return;
    if (instance->behavior == BEFORE) {
        // Continue following the final pose until the minute arrives, braking rather than freezing.
        return;
    }
    if (instance->behavior == AMBIENT) {
        start_effect(instance, now);
    } else {
        for (uint8_t i = 0; i < DIALS; ++i)
            for (uint8_t hand = 0; hand < 2; ++hand) {
                instance->current[i][hand] = final_angle(instance->target[i][hand]);
                instance->velocity[i][hand] = 0.0f;
            }
        instance->effect_running = false;
        instance->time_shown_since = now;
    }
}

int32_t ceil_coordinate(float value) {
    const int32_t truncated = static_cast<int32_t>(value);
    return truncated + (value > truncated ? 1 : 0);
}

void draw_hand(const NativeExtensionHostApi* host, void* canvas, int32_t x, int32_t y,
               float direction_x, float direction_y, int32_t length, int32_t width, uint32_t color,
               int32_t clip_left, int32_t clip_top, int32_t clip_right, int32_t clip_bottom) {
    const float half = width * 0.5f;
    const float px = -direction_y * half;
    const float py = direction_x * half;
    const float end_x = x + direction_x * length;
    const float end_y = y + direction_y * length;
    const float vx[] = {x + px, end_x + px, end_x - px, x - px};
    const float vy[] = {y + py, end_y + py, end_y - py, y - py};
    float min_y = vy[0], max_y = vy[0];
    for (unsigned i = 1; i < 4; ++i) {
        if (vy[i] < min_y) min_y = vy[i];
        if (vy[i] > max_y) max_y = vy[i];
    }
    int32_t first_row = ceil_coordinate(min_y - 0.5f);
    int32_t last_row = ceil_coordinate(max_y - 0.5f);
    if (first_row < clip_top) first_row = clip_top;
    if (last_row > clip_bottom) last_row = clip_bottom;
    struct Edge { float x, y, end_y, slope; };
    Edge edges[4];
    unsigned edge_count = 0;
    for (unsigned edge = 0; edge < 4; ++edge) {
        const unsigned next = (edge + 1) % 4;
        if (vy[edge] == vy[next]) continue;
        const unsigned first = vy[edge] < vy[next] ? edge : next;
        const unsigned last = first == edge ? next : edge;
        edges[edge_count++] = {vx[first], vy[first], vy[last],
                               (vx[last] - vx[first]) / (vy[last] - vy[first])};
    }
    for (int32_t row = first_row; row < last_row; ++row) {
        const float scan_y = row + 0.5f;
        float left = 0, right = 0;
        unsigned intersections = 0;
        for (unsigned edge = 0; edge < edge_count; ++edge) {
            if (edges[edge].y <= scan_y && scan_y < edges[edge].end_y) {
                const float intersection = edges[edge].x + (scan_y - edges[edge].y) * edges[edge].slope;
                if (!intersections || intersection < left) left = intersection;
                if (!intersections || intersection > right) right = intersection;
                ++intersections;
            }
        }
        if (intersections >= 2) {
            int32_t start = ceil_coordinate(left - 0.5f);
            int32_t end = ceil_coordinate(right - 0.5f);
            if (start < clip_left) start = clip_left;
            if (end > clip_right) end = clip_right;
            if (end > start) host->canvas->canvas_fill_rect(canvas, start, row, end - start, 1, color);
        }
    }
}

void hand_direction(const NativeExtensionHostApi* host, float angle, float* x, float* y) {
    if (angle == 0.0f) { *x = 0; *y = -1; }
    else if (angle == 90.0f) { *x = 1; *y = 0; }
    else if (angle == 180.0f) { *x = 0; *y = 1; }
    else if (angle == 270.0f) { *x = -1; *y = 0; }
    else {
        const float radians = angle * PI / 180.0f;
        *x = host->core->math_sin(radians);
        *y = -host->core->math_cos(radians);
    }
}

void draw(const NativeExtensionHostApi* host, Instance* instance) {
    auto* canvas = host->canvas;
    if (instance->clear_canvas) {
        canvas->canvas_clear(instance->canvas, instance->background);
        instance->clear_canvas = false;
    }
    if (!instance->valid_time) {
        const char* text = "Time unavailable";
        const int32_t text_width = canvas->canvas_measure_text(text, "default", 14);
        canvas->canvas_draw_text(instance->canvas, (instance->width - text_width) / 2,
                                 instance->height / 2 - 7, text, "default", 14, instance->foreground);
        canvas->canvas_invalidate_rect(instance->canvas, 0, 0, instance->width, instance->height);
        return;
    }
    const int32_t spacing = (instance->width / 8 < instance->height / 3)
                                ? instance->width / 8 : instance->height / 3;
    const int32_t left = (instance->width - spacing * 8) / 2;
    const int32_t top = (instance->height - spacing * 3) / 2;
    const int32_t right = left + spacing * 8;
    const int32_t bottom = top + spacing * 3;
    const int32_t radius = spacing * 46 / 100;
    const int32_t length = spacing * 45 / 100;
    const uint8_t stroke = static_cast<uint8_t>(spacing / 14 > 1 ? spacing / 14 : 1);
    const uint32_t edge = mix(instance->background, instance->foreground, 18);
    if (instance->shadows) {
        for (uint8_t row = 0; row < 3; ++row)
            for (uint8_t col = 0; col < 8; ++col)
                canvas->canvas_blit_rgb565(instance->canvas, left + col * spacing, top + row * spacing,
                                           instance->face, FACE_SIZE, FACE_SIZE, spacing, spacing);
    } else {
        canvas->canvas_fill_rect(instance->canvas, left, top, spacing * 8, spacing * 3, instance->background);
    }
    for (uint8_t row = 0; row < 3; ++row) {
        for (uint8_t col = 0; col < 8; ++col) {
            const uint8_t index = row * 8 + col;
            const int32_t x = left + col * spacing + spacing / 2;
            const int32_t y = top + row * spacing + spacing / 2;
            if (!instance->shadows)
                canvas->canvas_draw_circle(instance->canvas, x, y, radius, edge, 1);
            float direction_x[2], direction_y[2];
            for (uint8_t hand = 0; hand < 2; ++hand)
                hand_direction(host, instance->current[index][hand], &direction_x[hand], &direction_y[hand]);
            // Layer shadows by geometry, not by which interchangeable hand reaches a target.
            if (direction_x[0] > direction_x[1] ||
                (direction_x[0] == direction_x[1] && direction_y[0] > direction_y[1])) {
                const float x = direction_x[0], y = direction_y[0];
                direction_x[0] = direction_x[1]; direction_y[0] = direction_y[1];
                direction_x[1] = x; direction_y[1] = y;
            }
            for (uint8_t hand = 0; hand < 2; ++hand) {
                if (hand == 1 && direction_x[1] == direction_x[0] && direction_y[1] == direction_y[0])
                    continue;
                if (instance->shadows) {
                    const int32_t offset = spacing / 25 > 1 ? spacing / 25 : 1;
                    const uint32_t face = face_color(instance, direction_x[hand] * length,
                                                     direction_y[hand] * length, spacing);
                    draw_hand(host, instance->canvas, x + offset, y + offset, direction_x[hand],
                              direction_y[hand], length, stroke + 6, mix(face, 0x000000, 4), left, top, right, bottom);
                    draw_hand(host, instance->canvas, x + offset, y + offset, direction_x[hand],
                              direction_y[hand], length, stroke + 4, mix(face, 0x000000, 8), left, top, right, bottom);
                    draw_hand(host, instance->canvas, x + offset, y + offset, direction_x[hand],
                              direction_y[hand], length, stroke + 2, mix(face, 0x000000, 22), left, top, right, bottom);
                }
            }
            for (uint8_t hand = 0; hand < 2; ++hand) {
                if (hand == 1 && direction_x[1] == direction_x[0] && direction_y[1] == direction_y[0])
                    continue;
                draw_hand(host, instance->canvas, x, y, direction_x[hand], direction_y[hand],
                          length, stroke, instance->foreground, left, top, right, bottom);
            }
        }
    }
    canvas->canvas_invalidate_rect(instance->canvas, left, top, spacing * 8, spacing * 3);
}

}  // namespace

#ifdef DIAL_MOSAIC_PREVIEW
extern "C" bool dial_mosaic_motion_sample(const NativeExtensionHostApi* host, float* positions, float* speeds,
                                         unsigned* effect) {
    const Instance* instance = find(package(host, nullptr), 1);
    if (!instance) return false;
    if (effect) *effect = instance->effect_running ? instance->current_effect : CYCLE;
    for (uint8_t i = 0; i < DIALS; ++i)
        for (uint8_t hand = 0; hand < 2; ++hand) {
            positions[i * 2 + hand] = instance->current[i][hand];
            speeds[i * 2 + hand] = instance->velocity[i][hand];
        }
    return true;
}
#endif

extern "C" bool native_extension_create_instance(const NativeExtensionHostApi* host, void* context,
                                                  uint32_t id, void* root, const char* config) {
    if (!host || !host->core || !host->ui || !host->canvas || !host->binding || !root) return false;
    Package* state = package(host, context);
    if (!state) {
        state = static_cast<Package*>(host->core->alloc(sizeof(Package)));
        if (!state) return false;
        *state = {};
        host->core->context_set_data(context, state);
    }
    Instance* instance = nullptr;
    for (auto& candidate : state->instances)
        if (!candidate.active) { instance = &candidate; break; }
    if (!instance) return false;
    *instance = {};
    instance->active = true;
    instance->id = id;
    instance->shadows = true;
    instance->clear_canvas = true;
    instance->mode = ACTIVE;
    instance->column_delay = DEFAULT_COLUMN_DELAY_MS;
    instance->effect_duration = 8000;
    instance->effect_iterations = 1;
    instance->interval = 20000;
    instance->time_display = 10000;
    copy_text(instance->time_binding, sizeof(instance->time_binding), "[time:%H:%M:%S]");
    const char* value = config_value(config, "time");
    if (value && !config_string(value, instance->time_binding, sizeof(instance->time_binding))) goto invalid;
    value = config_value(config, "shadows");
    if (value && !config_bool(value, &instance->shadows)) goto invalid;
    value = config_value(config, "mode");
    if (value) {
        char mode[16];
        if (!config_string(value, mode, sizeof(mode))) goto invalid;
        if (equals(mode, "active")) instance->mode = ACTIVE;
        else if (equals(mode, "medium")) instance->mode = MEDIUM;
        else if (equals(mode, "quiet")) instance->mode = QUIET;
        else goto invalid;
    }
    instance->animation_duration = instance->mode == MEDIUM ? 3000 : 4000;
    value = config_value(config, "transition_ms");
    if (value && !config_uint(value, MIN_TRANSITION_MS, MAX_TRANSITION_MS, &instance->animation_duration))
        goto invalid;
    value = config_value(config, "column_delay_ms");
    if (value && !config_uint(value, 0, MAX_COLUMN_DELAY_MS, &instance->column_delay))
        goto invalid;
    value = config_value(config, "behavior");
    if (value) {
        char behavior[16];
        if (!config_string(value, behavior, sizeof(behavior))) goto invalid;
        if (equals(behavior, "clock")) instance->behavior = CLOCK;
        else if (equals(behavior, "between")) instance->behavior = BETWEEN;
        else if (equals(behavior, "before")) instance->behavior = BEFORE;
        else if (equals(behavior, "after")) instance->behavior = AFTER;
        else if (equals(behavior, "ambient")) instance->behavior = AMBIENT;
        else goto invalid;
    }
    value = config_value(config, "effect");
    if (value) {
        char effect[16];
        if (!config_string(value, effect, sizeof(effect))) goto invalid;
        if (equals(effect, "cycle")) instance->effect = CYCLE;
        else if (equals(effect, "blinds")) instance->effect = BLINDS;
        else if (equals(effect, "focal")) instance->effect = FOCAL;
        else if (equals(effect, "pendulum")) instance->effect = PENDULUM;
        else if (equals(effect, "fan")) instance->effect = FAN;
        else goto invalid;
    }
    value = config_value(config, "effect_duration_ms");
    if (value) {
        if (*value == '"') {
            char duration[16];
            if (!config_string(value, duration, sizeof(duration)) || !equals(duration, "until_minute") ||
                instance->behavior != AMBIENT) goto invalid;
            instance->until_minute = true;
        } else if (!config_uint(value, 1000, 30000, &instance->effect_duration)) goto invalid;
    }
    value = config_value(config, "effect_iterations");
    if (value && !config_uint(value, 1, MAX_EFFECT_ITERATIONS, &instance->effect_iterations)) goto invalid;
    value = config_value(config, "interval_ms");
    if (value && !config_uint(value, 0, 3600000, &instance->interval)) goto invalid;
    value = config_value(config, "time_display_ms");
    if (value && !config_uint(value, 0, 60000, &instance->time_display)) goto invalid;
    {
        const int32_t width = host->ui->obj_get_width(root);
        const int32_t height = host->ui->obj_get_height(root);
        if (width < 64 || height < 24 || width > 4096 || height > 4096) {
            host->core->log(NATIVE_EXTENSION_LOG_ERROR, "Dial Mosaic Clock: button too small or invalid");
            *instance = {};
            return false;
        }
        instance->width = static_cast<uint16_t>(width);
        instance->height = static_cast<uint16_t>(height);
    }
    instance->background = 0x000000;
    instance->foreground = 0xffffff;
    if (host->button && host->button->get) {
        NativeExtensionButtonSnapshot button = {};
        if (host->button->get(context, id, &button)) {
            instance->background = button.background_rgb;
            instance->foreground = button.foreground_rgb;
        }
    }
    instance->canvas = host->canvas->canvas_create(root);
    instance->buffer = host->core->alloc(host->canvas->canvas_buffer_size(instance->width, instance->height));
    if (instance->shadows)
        instance->face = static_cast<uint16_t*>(host->core->alloc(FACE_SIZE * FACE_SIZE * sizeof(uint16_t)));
    if (!instance->canvas || !instance->buffer ||
        (instance->shadows && !instance->face) ||
        !host->canvas->canvas_set_buffer(instance->canvas, instance->buffer, instance->width, instance->height)) {
        if (instance->buffer) host->core->free(instance->buffer);
        if (instance->face) host->core->free(instance->face);
        if (instance->canvas) host->ui->obj_delete(instance->canvas);
        *instance = {};
        return false;
    }
    if (instance->face) build_face(instance);
    instance->last_resolve = host->core->millis() - RESOLVE_MS;
    instance->dirty = true;
    return true;
invalid:
    host->core->log(NATIVE_EXTENSION_LOG_ERROR, "Dial Mosaic Clock: invalid configuration");
    *instance = {};
    return false;
}

extern "C" void native_extension_destroy_instance(const NativeExtensionHostApi* host, void* context, uint32_t id) {
    Instance* instance = host && host->core ? find(package(host, context), id) : nullptr;
    if (!instance) return;
    if (instance->buffer) host->core->free(instance->buffer);
    if (instance->face) host->core->free(instance->face);
    *instance = {};
}

extern "C" void native_extension_shutdown(const NativeExtensionHostApi* host, void* context) {
    if (!host || !host->core) return;
    Package* state = package(host, context);
    if (state) host->core->free(state);
    host->core->context_set_data(context, nullptr);
}

extern "C" void native_extension_tick(const NativeExtensionHostApi* host, void* context, uint32_t id) {
    Instance* instance = host && host->core ? find(package(host, context), id) : nullptr;
    if (!instance) return;
    const uint32_t now = host->core->millis();
    const bool motion = instance->mode != QUIET && !host->ui->display_disables_animations();
    if (now - instance->last_resolve >= RESOLVE_MS) {
        instance->last_resolve = now;
        char resolved[96] = {};
        char time[5] = {};
        bool has_seconds = false;
        uint8_t seconds = 0;
        const bool valid = host->binding->resolve(context, id, instance->time_binding, resolved, sizeof(resolved)) &&
                           parse_time(resolved, time, &has_seconds, &seconds);
        if (!valid && instance->valid_time) {
            instance->valid_time = false;
            instance->animating = false;
            instance->effect_running = false;
            instance->after_pending = false;
            instance->has_seconds = false;
            instance->clear_canvas = true;
            instance->dirty = true;
        } else if (valid && (!instance->valid_time || !equals(time, instance->time))) {
            const bool had_time = instance->valid_time;
            if (!had_time) instance->clear_canvas = true;
            instance->effect_running = false;
            instance->before_played = false;
            instance->after_pending = had_time && motion && instance->behavior == AFTER;
            prepare_transition(instance, time, now, had_time && motion);
            copy_text(instance->time, sizeof(instance->time), time);
            instance->valid_time = true;
            instance->time_shown_since = now;
        } else if (valid && has_seconds && instance->has_seconds &&
                   (seconds < instance->seconds ||
                    static_cast<uint32_t>(seconds - instance->seconds) >
                        (now - instance->second_sample_at) / 1000 + 2)) {
            if (instance->effect_running) {
                instance->effect_running = false;
                prepare_transition(instance, instance->time, now, motion);
            }
            instance->after_pending = false;
            instance->before_played = (60u - seconds) * 1000u <= instance->effect_duration;
            instance->time_shown_since = now;
        }
        if (valid) {
            instance->has_seconds = has_seconds;
            instance->seconds = seconds;
            instance->second_sample_at = now;
            if ((instance->behavior == BEFORE || instance->until_minute) && !has_seconds) {
                if (!instance->missing_seconds_reported) {
                    host->core->log(NATIVE_EXTENSION_LOG_ERROR,
                                    "Dial Mosaic Clock: minute-scheduled effects require seconds in the time binding");
                    instance->missing_seconds_reported = true;
                }
                if (instance->effect_running) {
                    instance->effect_running = false;
                    prepare_transition(instance, instance->time, now, motion);
                }
            } else {
                instance->missing_seconds_reported = false;
            }
        }
        if (host->button && host->button->get) {
            NativeExtensionButtonSnapshot button = {};
            if (host->button->get(context, id, &button) &&
                (button.background_rgb != instance->background || button.foreground_rgb != instance->foreground)) {
                const bool background_changed = button.background_rgb != instance->background;
                instance->background = button.background_rgb;
                instance->foreground = button.foreground_rgb;
                if (background_changed && instance->face) build_face(instance);
                instance->clear_canvas = true;
                instance->dirty = true;
            }
        }
    }
    if (!motion) {
        instance->after_pending = false;
        if (instance->valid_time && (instance->animating || instance->effect_running)) {
            instance->effect_running = false;
            prepare_transition(instance, instance->time, now, false);
            instance->time_shown_since = now;
        }
    }
    if (instance->animating) {
        const uint32_t elapsed = now - instance->animation_start;
        for (uint8_t i = 0; i < DIALS; ++i) {
            const bool moving = magnitude(instance->from_velocity[i][0]) > 0.01f ||
                                magnitude(instance->from_velocity[i][1]) > 0.01f;
            const uint32_t delay = moving ? 0 : (i / 8 + i % 8) * instance->column_delay;
            const uint32_t dial_elapsed = elapsed > delay ? elapsed - delay : 0;
            const float t = dial_elapsed >= instance->animation_duration ? 1.0f
                                : static_cast<float>(dial_elapsed) / instance->animation_duration;
            for (uint8_t hand = 0; hand < 2; ++hand) {
                trajectory(instance->from[i][hand], instance->from_velocity[i][hand],
                           instance->target[i][hand], instance->animation_duration / 1000.0f, t,
                           &instance->current[i][hand], &instance->velocity[i][hand]);
                if (t >= 1.0f) instance->current[i][hand] = final_angle(instance->target[i][hand]);
            }
        }
        if (elapsed >= instance->animation_duration + LAST_DIAGONAL * instance->column_delay) {
            instance->animating = false;
            instance->time_shown_since = now;
        }
        instance->dirty = true;
    }
    if (motion && instance->valid_time && !instance->animating) {
        if (!instance->effect_running) {
            const uint32_t shown = now - instance->time_shown_since;
            const uint32_t remaining = (60u - instance->seconds) * 1000u;
            const bool between_due = instance->behavior == BETWEEN && shown >= instance->interval &&
                (!instance->has_seconds || remaining > instance->effect_duration + 1000u);
            const bool before_due = instance->behavior == BEFORE && instance->has_seconds &&
                !instance->before_played && remaining <= instance->effect_duration;
            const bool after_due = instance->behavior == AFTER && instance->after_pending && shown >= 1000;
            const bool ambient_due = instance->behavior == AMBIENT && shown >= instance->time_display &&
                (!instance->until_minute || instance->has_seconds);
            if (between_due || before_due || after_due || ambient_due) {
                if (before_due) instance->before_played = true;
                if (after_due) instance->after_pending = false;
                start_effect(instance, now);
            }
        }
        if (instance->effect_running) update_effect(host, instance, now);
    }
    if (instance->dirty) {
        draw(host, instance);
        instance->dirty = false;
    }
}
