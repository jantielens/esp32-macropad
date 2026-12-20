#ifndef BOARD_OVERRIDES_JC4880P443_V3_H
#define BOARD_OVERRIDES_JC4880P443_V3_H

// The referenced P4_V3X panel uses the same ST7701, GT911 and pin assignments.
// Silicon revision selection belongs to this target's ChipVariant build option.
#define HAS_HA_NATIVE_API false
#define HAS_HA_NATIVE_DEVICE_ENTITIES false
#define HAS_HA_MEDIA_PLAYER false
#include "../jc4880p433/board_overrides.h"

#endif // BOARD_OVERRIDES_JC4880P443_V3_H
