#!/bin/bash
# Ensure required SD validation completes before Wi-Fi hardware initialization.

set -euo pipefail
cd "$(dirname "$0")/.."

if ! awk '
    /if \(storage_boot_should_halt\(sd_storage_mount\(\)\)\)/ { in_gate = 1; next }
    in_gate && /^[[:space:]]*#endif/ { gate_end = NR; in_gate = 0 }
    /wifi_manager_early_init\(\)/ { wifi_line = NR }
    END { exit !(gate_end && wifi_line > gate_end) }
' src/app/app.ino; then
    echo "FAIL: wifi_manager_early_init() must follow the required-SD validation gate." >&2
    exit 1
fi

echo "PASS: required SD validation precedes Wi-Fi initialization"

# The shared P4 variant powers an SD switch on GPIO45; this board uses it for touch.
printf '%s\n' \
    '#define BOARD_SDMMC_POWER_PIN 45' \
    '#define BOARD_SDMMC_POWER_ON_LEVEL 0' \
    '#define BOARD_SDIO_ESP_HOSTED_D0 14' \
    '#define BOARD_SDIO_ESP_HOSTED_D1 15' \
    '#define BOARD_SDIO_ESP_HOSTED_D2 16' \
    '#define BOARD_SDIO_ESP_HOSTED_D3 17' \
    '#define BOARD_SDIO_ESP_HOSTED_RESET 54' \
    '#include "src/boards/crowpanel-9-advanced/variant_overrides.h"' \
    '#if defined(BOARD_SDMMC_POWER_PIN) || defined(BOARD_SDMMC_POWER_ON_LEVEL)' \
    '#error GPIO45 must not be used as SD power' \
    '#endif' \
    '#if BOARD_SDIO_ESP_HOSTED_D0 != 17 || BOARD_SDIO_ESP_HOSTED_D1 != 16 || BOARD_SDIO_ESP_HOSTED_D2 != 15 || BOARD_SDIO_ESP_HOSTED_D3 != 14 || BOARD_SDIO_ESP_HOSTED_RESET != 32' \
    '#error Incorrect CrowPanel C6 wiring' \
    '#endif' | "${CC:-cc}" -E -x c -I . - >/dev/null

echo "PASS: CrowPanel SD power and hosted pin overrides"