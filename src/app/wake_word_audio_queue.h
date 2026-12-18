#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

// Single producer and single consumer; reset only when both have stopped.
class WakeWordAudioQueue {
public:
    static constexpr uint32_t capacity = 14400;

    bool push(const int16_t* input, size_t frames, uint8_t channels, uint8_t channel) {
        const uint32_t write = write_.load(std::memory_order_relaxed);
        const uint32_t used = (write + 2 * capacity - read_.load(std::memory_order_acquire)) % (2 * capacity);
        if (frames > capacity - used) return false;
        for (size_t i = 0; i < frames; ++i)
            samples_[(write + i) % capacity] = input[i * channels + channel];
        const uint32_t queued = used + frames;
        if (queued > high_water_.load(std::memory_order_relaxed))
            high_water_.store(queued, std::memory_order_relaxed);
        write_.store((write + frames) % (2 * capacity), std::memory_order_release);
        return true;
    }

    size_t pop(int16_t* output, size_t limit, size_t alignment) {
        const uint32_t read = read_.load(std::memory_order_relaxed);
        const uint32_t available = (write_.load(std::memory_order_acquire) + 2 * capacity - read) % (2 * capacity);
        size_t count = available < limit ? available : limit;
        count -= count % alignment;
        for (size_t i = 0; i < count; ++i)
            output[i] = samples_[(read + i) % capacity];
        read_.store((read + count) % (2 * capacity), std::memory_order_release);
        return count;
    }

    uint32_t high_water() const { return high_water_.load(std::memory_order_relaxed); }

    void reset() {
        write_.store(0, std::memory_order_relaxed);
        read_.store(0, std::memory_order_relaxed);
        high_water_.store(0, std::memory_order_relaxed);
    }

private:
    std::atomic<uint32_t> write_{0};
    std::atomic<uint32_t> read_{0};
    std::atomic<uint32_t> high_water_{0};
    int16_t samples_[capacity];
};
