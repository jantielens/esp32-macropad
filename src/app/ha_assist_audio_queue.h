#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Single producer and single consumer; the producer never overwrites unread audio.
class HaAssistAudioQueue {
public:
    static constexpr size_t frames_per_block = 480;
    static constexpr uint32_t capacity = 512;

    uint8_t* reserve() {
        const uint32_t write = write_.load(std::memory_order_relaxed);
        if (write - read_.load(std::memory_order_acquire) == capacity) return nullptr;
        return blocks_[write % capacity].pcm;
    }

    void commit(uint16_t frames) {
        const uint32_t write = write_.load(std::memory_order_relaxed);
        blocks_[write % capacity].frames = frames;
        write_.store(write + 1, std::memory_order_release);
    }

    uint16_t pop(uint8_t* destination) {
        const uint32_t read = read_.load(std::memory_order_relaxed);
        if (read == write_.load(std::memory_order_acquire)) return 0;
        const Block& block = blocks_[read % capacity];
        memcpy(destination, block.pcm, block.frames * 2);
        const uint16_t frames = block.frames;
        read_.store(read + 1, std::memory_order_release);
        return frames;
    }

private:
    struct Block {
        uint16_t frames;
        uint8_t pcm[frames_per_block * 2];
    };
    std::atomic<uint32_t> write_{0};
    std::atomic<uint32_t> read_{0};
    Block blocks_[capacity];
};
