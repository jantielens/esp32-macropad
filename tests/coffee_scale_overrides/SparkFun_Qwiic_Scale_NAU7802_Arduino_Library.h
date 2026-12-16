#pragma once
#include <Wire.h>
#include <stdint.h>
constexpr int NAU7802_GAIN_128 = 0;
constexpr int NAU7802_SPS_40 = 0;
inline bool fake_scale_ready = false;
inline int32_t fake_scale_raw = 0;
inline unsigned fake_scale_reads = 0;
class NAU7802 {
public:
    bool begin(TwoWire&, bool) { return true; }
    bool available() { return fake_scale_ready; }
    int32_t getReading() { ++fake_scale_reads; return fake_scale_raw; }
    void setGain(int) {}
    void setSampleRate(int) {}
    bool calibrateAFE() { return true; }
};
