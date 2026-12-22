#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Windowed-sinc low-pass decimator from an integer multiple of 16 kHz to 16 kHz mono.
// Accepts any frame count up to BlockFrames per call and carries incomplete groups.
template<size_t MaxRatio, size_t BlockFrames>
struct AudioDecimator {
    static constexpr uint32_t target_rate = 16000;
    static constexpr size_t max_taps = 16 * MaxRatio + 1;

    float coeffs[max_taps];
    size_t taps = 0;
    size_t ratio = 1;
    // taps - 1 primed samples, up to ratio - 1 carried samples, and one block.
    float history[max_taps - 1 + MaxRatio - 1 + BlockFrames];
    size_t filled = 0;

    bool init(uint32_t rate) {
        if (rate < target_rate || rate % target_rate || rate / target_rate > MaxRatio) return false;
        ratio = rate / target_rate;
        taps = 16 * ratio + 1;
        const float cutoff = 0.45f / ratio; // Cycles per input sample, below the 8 kHz Nyquist limit.
        float sum = 0;
        for (size_t i = 0; i < taps; ++i) {
            const float x = (float)i - (float)(taps - 1) / 2.0f;
            const float sinc = x == 0 ? 2 * cutoff : sinf(2 * (float)M_PI * cutoff * x) / ((float)M_PI * x);
            const float window = 0.54f - 0.46f * cosf(2 * (float)M_PI * i / (taps - 1));
            coeffs[i] = sinc * window;
            sum += coeffs[i];
        }
        for (size_t i = 0; i < taps; ++i) coeffs[i] /= sum;
        filled = taps - 1;
        memset(history, 0, sizeof(history));
        return true;
    }

    // Consumes up to BlockFrames frames and writes at most BlockFrames samples; returns the count.
    size_t process(const int16_t* pcm, size_t frames, uint8_t channels, uint8_t channel, int16_t* out) {
        if (frames > BlockFrames) return 0;
        for (size_t i = 0; i < frames; ++i) history[filled + i] = pcm[i * channels + channel];
        const size_t total = filled + frames;
        size_t produced = 0;
        for (size_t pos = 0; pos + taps <= total; pos += ratio) {
            float acc = 0;
            for (size_t t = 0; t < taps; ++t) acc += coeffs[t] * history[pos + t];
            out[produced++] = (int16_t)(acc > 32767.f ? 32767.f : (acc < -32768.f ? -32768.f : acc));
        }
        const size_t consumed = produced * ratio;
        filled = total - consumed;
        memmove(history, history + consumed, filled * sizeof(float));
        return produced;
    }
};
