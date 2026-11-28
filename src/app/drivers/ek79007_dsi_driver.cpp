// SPDX-FileCopyrightText: 2023-2024 Espressif Systems (Shanghai) CO LTD
// SPDX-License-Identifier: Apache-2.0
// https://www.apache.org/licenses/LICENSE-2.0
#include "ek79007_dsi_driver.h"

// EK79007 two-lane setup and default register values from Espressif's
// esp_lcd_ek79007 component: https://github.com/espressif/esp-iot-solution
static const mipi_dsi_init_cmd_t commands[] = {
    {0x01, nullptr, 0, 20},
    {0xB2, (uint8_t[]){0x10}, 1, 0},
    {0x80, (uint8_t[]){0x8B}, 1, 0},
    {0x81, (uint8_t[]){0x78}, 1, 0},
    {0x82, (uint8_t[]){0x84}, 1, 0},
    {0x83, (uint8_t[]){0x88}, 1, 0},
    {0x84, (uint8_t[]){0xA8}, 1, 0},
    {0x85, (uint8_t[]){0xE3}, 1, 0},
    {0x86, (uint8_t[]){0x88}, 1, 0},
    {0x11, nullptr, 0, 120},
    {0x29, nullptr, 0, 50},
};

const mipi_dsi_init_cmd_t* EK79007_DSI_Driver::getInitCommands() const {
    return commands;
}

size_t EK79007_DSI_Driver::getInitCommandCount() const {
    return sizeof(commands) / sizeof(commands[0]);
}

const char* EK79007_DSI_Driver::getLogTag() const {
    return "EK79007";
}

MipiDsiTimingConfig EK79007_DSI_Driver::getTimingConfig() const {
    return {
        .dpi_clock_hz = 51000000,
        .lane_bit_rate_mbps = 900,
        .hsync_pulse_width = 70,
        .hsync_back_porch = 160,
        .hsync_front_porch = 160,
        .vsync_pulse_width = 10,
        .vsync_back_porch = 23,
        .vsync_front_porch = 12,
        .disable_lp = false,
    };
}
