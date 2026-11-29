#ifndef TAB5_C6_POWER_H
#define TAB5_C6_POWER_H

#include <Arduino.h>
#include <Wire.h>
#include <esp32-hal-hosted.h>

namespace tab5_c6_power_detail {
constexpr uint8_t expander_address = 0x44;
constexpr uint8_t wifi_power_mask = 0x01;

inline bool update_register(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(expander_address);
    const bool register_written = Wire.write(reg) == 1;
    const uint8_t select_status = Wire.endTransmission(false);
    if (!register_written || select_status != 0) {
        Serial.printf("ERROR: Tab5 C6 expander 0x%02x register 0x%02x select failed (I2C %u).\n",
                      expander_address, reg, select_status);
        return false;
    }
    if (Wire.requestFrom(expander_address, uint8_t(1)) != 1) {
        Serial.printf("ERROR: Tab5 C6 expander 0x%02x register 0x%02x read failed.\n",
                      expander_address, reg);
        return false;
    }
    const int current = Wire.read();
    if (current < 0) {
        Serial.printf("ERROR: Tab5 C6 expander 0x%02x register 0x%02x returned no data.\n",
                      expander_address, reg);
        return false;
    }

    Wire.beginTransmission(expander_address);
    const bool reg_written = Wire.write(reg) == 1;
    const bool value_written = Wire.write(uint8_t((current & ~wifi_power_mask) |
                                                   (value & wifi_power_mask))) == 1;
    const uint8_t write_status = Wire.endTransmission();
    if (!reg_written || !value_written || write_status != 0) {
        Serial.printf("ERROR: Tab5 C6 expander 0x%02x register 0x%02x write failed (I2C %u).\n",
                      expander_address, reg, write_status);
        return false;
    }
    return true;
}

inline bool update_boot_register(uint8_t reg, uint8_t value) {
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        if (update_register(reg, value)) {
            if (attempt > 1) {
                Serial.printf("Tab5 C6 expander register 0x%02x recovered on attempt %u.\n",
                              reg, attempt);
            }
            return true;
        }
        if (attempt < 3) delay(10);
    }
    Serial.printf("ERROR: Tab5 C6 power initialization failed at register 0x%02x after 3 attempts; "
                  "check the shared I2C bus and power expander before retrying.\n", reg);
    return false;
}
}

// Call once before WiFi starts, with no other users of Wire.
// Unlike full board initialization, this leaves charging and display/touch/
// amplifier reset controls untouched and does not initialize other peripherals.
inline bool tab5_c6_power_init() {
    pinMode(22, OUTPUT);
    digitalWrite(22, LOW);
    if (!hostedSetPins(12, 13, 11, 10, 9, 8, 15)) {
        Serial.println("ERROR: Tab5 C6 SDIO pin configuration failed; do not start Wi-Fi.");
        return false;
    }
    if (!Wire.begin(31, 32, 100000)) {
        Serial.println("ERROR: Tab5 shared I2C initialization failed; check SDA 31 and SCL 32.");
        return false;
    }

    pinMode(23, OUTPUT);
    digitalWrite(23, HIGH);
    const bool ready =
        tab5_c6_power_detail::update_boot_register(0x05, tab5_c6_power_detail::wifi_power_mask) &&
        tab5_c6_power_detail::update_boot_register(0x07, 0) &&
        tab5_c6_power_detail::update_boot_register(0x03, tab5_c6_power_detail::wifi_power_mask);
    pinMode(23, INPUT);
    return ready;
}

#endif
