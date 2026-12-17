#pragma once

#include "board_config.h"

#if HAS_WAKE_WORD

#include <stddef.h>
#include <stdint.h>

struct WakeWordModelInfo {
    const char* id;
    const char* phrase;
};

struct WakeWordStatus {
    const char* state;               // Static string such as "listening" or "paused"
    uint32_t detections;
    uint32_t last_detection_age_ms;  // UINT32_MAX when none yet
    uint8_t last_probability;        // Average window probability, 0-255
    uint32_t inference_us;           // Most recent invoke duration
    bool enabled;                    // Runtime switch; starts from the saved setting
    uint8_t load_percent;            // Detector share of real time over the last window
};

size_t wake_word_model_count();
WakeWordModelInfo wake_word_model_at(size_t index);
const char* wake_word_default_model_id();
bool wake_word_model_known(const char* id);

// Runtime on/off switch. Boots from the saved setting; saving the portal page resets it.
bool wake_word_enabled();
void wake_word_set_enabled(bool enabled);

// Any task: waits up to timeout_ms for the detector to release the microphone.
// Call before starting capture when detection may still hold it.
void wake_word_release_microphone(uint32_t timeout_ms);

// Starts the detector task. Detection runs only while enabled.
void wake_word_init();
// Arduino loop only: dispatches configured actions after a detection.
void wake_word_service_loop();
WakeWordStatus wake_word_status();

#endif // HAS_WAKE_WORD
