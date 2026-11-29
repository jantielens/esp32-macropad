#pragma once

#include <stdint.h>

struct C6Version {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
};

enum class C6Decision { Unknown, Older, Same, Newer };

inline C6Decision c6_update_decision(bool known, C6Version current, C6Version target) {
    if (!known || !(current.major || current.minor || current.patch)) return C6Decision::Unknown;
    if (current.major != target.major) return current.major < target.major ? C6Decision::Older : C6Decision::Newer;
    if (current.minor != target.minor) return current.minor < target.minor ? C6Decision::Older : C6Decision::Newer;
    if (current.patch != target.patch) return current.patch < target.patch ? C6Decision::Older : C6Decision::Newer;
    return C6Decision::Same;
}

inline bool c6_restore_layout_matches(uint32_t running_address, uint32_t running_size,
                                      uint32_t other_address, uint32_t other_size) {
    constexpr uint32_t slot_size = 0x640000;
    return running_size == slot_size && other_size == slot_size &&
           ((running_address == 0x10000 && other_address == 0x650000) ||
            (running_address == 0x650000 && other_address == 0x10000));
}
