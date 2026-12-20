#ifndef BOARD_OVERRIDES_JC4880P433_SD_H
#define BOARD_OVERRIDES_JC4880P433_SD_H

#include "../jc4880p433/board_overrides.h"

// The SD target also enables ESPHome when included by JC4880P443 v3 SD.
#undef HAS_HA_NATIVE_API
#define HAS_HA_NATIVE_API true
// Device entities and the speaker are enabled only on the base and darkroom targets.
#undef HAS_HA_NATIVE_DEVICE_ENTITIES
#define HAS_HA_NATIVE_DEVICE_ENTITIES false
#undef HAS_HA_MEDIA_PLAYER
#define HAS_HA_MEDIA_PLAYER false

// On-board MicroSD slot: ESP32-P4 SDMMC slot 0, 4-bit at 20 MHz.
// GPIO45 powers the card when driven low; LDO4 supplies the slot.
#define HAS_SD_CARD true
#define USE_SD_STORAGE true
#define SDMMC_BUS_WIDTH 4
#define SDMMC_MAX_FREQUENCY_KHZ 20000
#define SDMMC_POWER_PIN 45
#define SDMMC_POWER_ACTIVE_LOW true
#define SDMMC_POWER_SETTLE_MS 10
#define SDMMC_LDO_CHANNEL 4

#endif // BOARD_OVERRIDES_JC4880P433_SD_H