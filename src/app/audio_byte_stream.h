#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

// Bounded single-producer, single-consumer byte stream for network-to-audio
// playback. Both sides hold a reference; the last release frees the stream.
class AudioByteStream {
public:
    // Allocates the ring in PSRAM; the caller owns the first reference.
    static AudioByteStream* create(size_t capacity);
    void retain();
    void release();

    // Producer: copies as many bytes as fit and returns that count.
    size_t write(const uint8_t* data, size_t size);
    size_t space() const;
    void finish();
    void abort();
    bool consumer_closed() const { return consumer_closed_.load(std::memory_order_acquire); }

    // Consumer: copies up to size bytes. ended() is true only after finish() and once drained.
    size_t read(uint8_t* out, size_t size);
    bool ended() const;
    bool aborted() const { return aborted_.load(std::memory_order_acquire); }
    void close_consumer() { consumer_closed_.store(true, std::memory_order_release); }

private:
    AudioByteStream() = default;
    uint8_t* data_ = nullptr;
    size_t capacity_ = 0;
    std::atomic<size_t> written_{0};
    std::atomic<size_t> read_{0};
    std::atomic<uint8_t> references_{1};
    std::atomic<bool> finished_{false};
    std::atomic<bool> aborted_{false};
    std::atomic<bool> consumer_closed_{false};
};
