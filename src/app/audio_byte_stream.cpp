#include "audio_byte_stream.h"
#include "board_config.h"

#if AUDIO_MP3_STREAMING && HAS_SOUND_PLAYER
#include <esp_heap_caps.h>
#include <new>
#include <string.h>

AudioByteStream* AudioByteStream::create(size_t capacity) {
    if (!capacity) return nullptr;
    void* memory = heap_caps_malloc(sizeof(AudioByteStream), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t* data = static_cast<uint8_t*>(heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!memory || !data) {
        heap_caps_free(memory);
        heap_caps_free(data);
        return nullptr;
    }
    auto* stream = new (memory) AudioByteStream;
    stream->data_ = data;
    stream->capacity_ = capacity;
    return stream;
}

void AudioByteStream::retain() { references_.fetch_add(1, std::memory_order_relaxed); }

void AudioByteStream::release() {
    if (references_.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    heap_caps_free(data_);
    this->~AudioByteStream();
    heap_caps_free(this);
}

size_t AudioByteStream::space() const {
    return capacity_ - (written_.load(std::memory_order_relaxed) - read_.load(std::memory_order_acquire));
}

size_t AudioByteStream::write(const uint8_t* data, size_t size) {
    if (finished_.load(std::memory_order_relaxed) || aborted()) return 0;
    const size_t free = space();
    if (size > free) size = free;
    size_t position = written_.load(std::memory_order_relaxed);
    for (size_t copied = 0; copied < size;) {
        const size_t offset = position % capacity_;
        size_t chunk = capacity_ - offset;
        if (chunk > size - copied) chunk = size - copied;
        memcpy(data_ + offset, data + copied, chunk);
        copied += chunk;
        position += chunk;
    }
    written_.store(position, std::memory_order_release);
    return size;
}

void AudioByteStream::finish() { finished_.store(true, std::memory_order_release); }
void AudioByteStream::abort() { aborted_.store(true, std::memory_order_release); }

size_t AudioByteStream::read(uint8_t* out, size_t size) {
    const size_t available = written_.load(std::memory_order_acquire) - read_.load(std::memory_order_relaxed);
    if (size > available) size = available;
    size_t position = read_.load(std::memory_order_relaxed);
    for (size_t copied = 0; copied < size;) {
        const size_t offset = position % capacity_;
        size_t chunk = capacity_ - offset;
        if (chunk > size - copied) chunk = size - copied;
        memcpy(out + copied, data_ + offset, chunk);
        copied += chunk;
        position += chunk;
    }
    read_.store(position, std::memory_order_release);
    return size;
}

bool AudioByteStream::ended() const {
    // Load finished first: once set, written_ no longer changes.
    return finished_.load(std::memory_order_acquire) &&
        written_.load(std::memory_order_acquire) == read_.load(std::memory_order_relaxed);
}
#endif
