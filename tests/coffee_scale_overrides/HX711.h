#pragma once
inline bool fake_scale_ready = false;
inline long fake_scale_raw = 0;
inline unsigned fake_scale_reads = 0;
class HX711 {
public:
    void begin(int, int) {}
    bool wait_ready_timeout(unsigned long) { return true; }
    bool is_ready() { return fake_scale_ready; }
    long read() { ++fake_scale_reads; return fake_scale_raw; }
    float get_units(int) { ++fake_scale_reads; return 0; }
    void tare(int) {}
    void set_scale(float value) { factor_ = value; }
    void set_offset(long value) { offset_ = value; }
    float get_scale() { return factor_; }
    long get_offset() { return offset_; }
    long get_value(int) { return 0; }
private:
    float factor_ = 1;
    long offset_ = 0;
};
