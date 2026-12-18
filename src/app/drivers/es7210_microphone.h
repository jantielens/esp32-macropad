#pragma once

#include "board_config.h"
#include "i2c_bus.h"
#include "log_manager.h"
#include <Wire.h>

inline bool es7210_init(uint32_t sample_rate) {
    if (sample_rate != 48000) {
        LOGE("Audio", "ES7210 only configured for 48 kHz, got %lu Hz", sample_rate);
        return false;
    }

    struct RegisterWrite { uint8_t reg; uint8_t value; };
    static const RegisterWrite config[] = {
        {0x00, 0xFF}, {0x00, 0x32}, {0x09, 0x30}, {0x0A, 0x30},
        {0x23, 0x2A}, {0x22, 0x0A}, {0x21, 0x2A}, {0x20, 0x0A},
        {0x11, 0x60}, {0x12, 0x00}, {0x40, 0xC3}, {0x41, 0x70},
        {0x42, 0x70}, {0x43, 0x1A}, {0x44, 0x1A}, {0x45, 0x1A},
        {0x46, 0x1A}, {0x47, 0x08}, {0x48, 0x08}, {0x49, 0x08},
        {0x4A, 0x08}, {0x07, 0x20}, {0x02, 0xC1}, {0x04, 0x01},
        {0x05, 0x00}, {0x06, 0x04}, {0x4B, 0x0F}, {0x4C, 0x0F},
        {0x00, 0x71}, {0x00, 0x41},
    };
    for (const RegisterWrite& entry : config) {
        if (!i2c_bus_lock()) {
            LOGE("Audio", "ES7210 I2C lock failed");
            return false;
        }
        Wire.beginTransmission(AUDIO_MIC_ADC_ADDR);
        const bool written = Wire.write(entry.reg) == 1 && Wire.write(entry.value) == 1;
        const bool ok = Wire.endTransmission() == 0 && written;
        i2c_bus_unlock();
        if (!ok) {
            LOGE("Audio", "ES7210 write failed reg=0x%02X", entry.reg);
            return false;
        }
    }
    LOGI("Audio", "ES7210 microphone ADC initialized (Fs=%lu Hz)", sample_rate);
    return true;
}
