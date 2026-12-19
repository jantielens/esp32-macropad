#pragma once

#include <cstddef>
#include <cstdint>

class ChunkPrint {
public:
    ChunkPrint(uint8_t* output, size_t skip, size_t size) : output_(output), skip_(skip), size_(size) {}
    size_t write(uint8_t value) {
        if (position_ >= skip_ && position_ - skip_ < size_) output_[position_ - skip_] = value;
        ++position_;
        return 1;
    }
    size_t write(const uint8_t* values, size_t count) {
        for (size_t index = 0; index < count; ++index) write(values[index]);
        return count;
    }
private:
    uint8_t* output_;
    size_t skip_;
    size_t size_;
    size_t position_ = 0;
};
