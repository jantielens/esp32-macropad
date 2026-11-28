#ifndef BOARD_OVERRIDES_CROWPANEL_9_ADVANCED_SD_H
#define BOARD_OVERRIDES_CROWPANEL_9_ADVANCED_SD_H

#include "../crowpanel-9-advanced/board_overrides.h"

#define HAS_SD_CARD true
#define USE_SD_STORAGE true
#define SDMMC_BUS_WIDTH 1
#define SDMMC_MAX_FREQUENCY_KHZ 10000
#define SDMMC_LDO_CHANNEL 4
#define SDMMC_CLK_PIN 43
#define SDMMC_CMD_PIN 44
#define SDMMC_D0_PIN 39

#endif
