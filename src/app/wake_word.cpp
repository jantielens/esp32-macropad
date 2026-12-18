#include "wake_word.h"

#if HAS_WAKE_WORD

#include "audio_input.h"
#include "ha_assist.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"
#include "wake_word_audio_queue.h"
#include "wake_word_config.h"

#include <Arduino.h>
#include <Chirale_TensorFlowLite.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <math.h>
#include <new>
#include <string.h>
#include <tensorflow/lite/experimental/microfrontend/lib/frontend.h>
#include <tensorflow/lite/experimental/microfrontend/lib/frontend_util.h>
#include <tensorflow/lite/micro/micro_allocator.h>
#include <tensorflow/lite/micro/micro_interpreter.h>
#include <tensorflow/lite/micro/micro_mutable_op_resolver.h>
#include <tensorflow/lite/micro/micro_resource_variable.h>

// Streaming models from the ESPHome microWakeWord collection (Apache-2.0).
// See wake_word_models/NOTICE.txt.
#include "wake_word_models/okay_computer.inc"
#include "wake_word_models/okay_nabu.inc"

namespace {

constexpr const char* TAG = "WakeWord";

struct ModelDescriptor {
    WakeWordModelInfo info;
    const uint8_t* data;
    uint8_t cutoff;  // 0-255 average probability required
    uint8_t window;  // sliding window length in inferences
    size_t arena_size;
};

const ModelDescriptor kModels[] = {
    {{"okay_computer", "Okay Computer"}, kOkayComputerModel, 247, 5, 30000},
    {{"okay_nabu", "Okay Nabu"}, kOkayNabuModel, 247, 5, 21 * 1024},
};

constexpr uint32_t kTargetRate = 16000;
constexpr size_t kFeatureSize = 40;
constexpr uint32_t kWarmupInferences = 100;  // Let the frontend noise estimate settle after (re)start
constexpr size_t kBlockFrames = 480;         // 10 ms at 48 kHz
constexpr size_t kMaxRatio = 6;
constexpr uint32_t kResumeCooldownMs = 1500;
constexpr uint32_t kVarArenaSize = 1024;

std::atomic<bool> s_enabled{false};
std::atomic<uint8_t> s_load_percent{0};
std::atomic<bool> s_pending{false};
std::atomic<uint32_t> s_resume_at{0};  // 0 means no cooldown is active
std::atomic<bool> s_mic_held{false};
std::atomic<uint32_t> s_detections{0};
std::atomic<uint32_t> s_last_detection_ms{0};
std::atomic<uint8_t> s_last_probability{0};
std::atomic<uint32_t> s_inference_us{0};
std::atomic<const char*> s_state{"idle"};
TaskHandle_t s_task = nullptr;
RtosTaskPsramAlloc s_task_storage = {};

struct Engine {
    tflite::MicroMutableOpResolver<20> resolver;
    uint8_t* arena = nullptr;
    size_t arena_size = 0;
    uint8_t* var_arena = nullptr;
    tflite::MicroInterpreter* interpreter = nullptr;
    const ModelDescriptor* model = nullptr;
    uint8_t probabilities[16] = {};
    uint8_t probability_index = 0;
    uint8_t stride_step = 0;
    uint32_t warmup = kWarmupInferences;
    FrontendState frontend = {};
    bool frontend_ready = false;
};

Engine* s_engine = nullptr;

uint8_t* alloc_buffer(size_t size) {
    void* memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return static_cast<uint8_t*>(memory);
}

// The arena is touched on every inference. PSRAM saves internal RAM but costs
// CPU and microphone overruns; boards choose with WAKE_WORD_ARENA_IN_PSRAM.
uint8_t* alloc_arena(size_t size) {
#if WAKE_WORD_ARENA_IN_PSRAM
    void* memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory) {
        LOGI(TAG, "Tensor arena allocated in PSRAM");
    } else {
        LOGW(TAG, "PSRAM unavailable for tensor arena; falling back to internal RAM");
        memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return static_cast<uint8_t*>(memory);
#else
    void* memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return static_cast<uint8_t*>(memory);
#endif
}

bool register_ops(tflite::MicroMutableOpResolver<20>& r) {
    return r.AddCallOnce() == kTfLiteOk && r.AddVarHandle() == kTfLiteOk && r.AddReshape() == kTfLiteOk &&
           r.AddReadVariable() == kTfLiteOk && r.AddStridedSlice() == kTfLiteOk &&
           r.AddConcatenation() == kTfLiteOk && r.AddAssignVariable() == kTfLiteOk &&
           r.AddConv2D() == kTfLiteOk && r.AddMul() == kTfLiteOk && r.AddAdd() == kTfLiteOk &&
           r.AddMean() == kTfLiteOk && r.AddFullyConnected() == kTfLiteOk && r.AddLogistic() == kTfLiteOk &&
           r.AddQuantize() == kTfLiteOk && r.AddDepthwiseConv2D() == kTfLiteOk &&
           r.AddAveragePool2D() == kTfLiteOk && r.AddMaxPool2D() == kTfLiteOk && r.AddPad() == kTfLiteOk &&
           r.AddPack() == kTfLiteOk && r.AddSplitV() == kTfLiteOk;
}

const ModelDescriptor* find_model(const char* id) {
    for (const auto& model : kModels)
        if (id && !strcmp(model.info.id, id)) return &model;
    return nullptr;
}

void unload_engine() {
    if (!s_engine) return;
    delete s_engine->interpreter;
    if (s_engine->frontend_ready) FrontendFreeStateContents(&s_engine->frontend);
    heap_caps_free(s_engine->arena);
    heap_caps_free(s_engine->var_arena);
    delete s_engine;
    s_engine = nullptr;
}

bool load_engine(const ModelDescriptor& model) {
    s_engine = new (std::nothrow) Engine();
    if (!s_engine) return false;
    Engine& e = *s_engine;
    e.model = &model;
    if (!register_ops(e.resolver)) {
        LOGE(TAG, "Failed to register TFLite ops");
        return false;
    }
    e.arena_size = model.arena_size;
    e.arena = alloc_arena(e.arena_size);
    e.var_arena = alloc_buffer(kVarArenaSize);
    if (!e.arena || !e.var_arena) {
        LOGE(TAG, "Failed to allocate tensor arena");
        return false;
    }
    const tflite::Model* tflite_model = tflite::GetModel(model.data);
    if (tflite_model->version() != TFLITE_SCHEMA_VERSION) {
        LOGE(TAG, "Unsupported model schema");
        return false;
    }
    tflite::MicroAllocator* allocator = tflite::MicroAllocator::Create(e.var_arena, kVarArenaSize);
    tflite::MicroResourceVariables* variables = tflite::MicroResourceVariables::Create(allocator, 20);
    e.interpreter = new (std::nothrow) tflite::MicroInterpreter(tflite_model, e.resolver, e.arena,
                                                               e.arena_size, variables);
    if (!e.interpreter || e.interpreter->AllocateTensors() != kTfLiteOk) {
        LOGE(TAG, "AllocateTensors failed (arena %u bytes)", (unsigned)e.arena_size);
        return false;
    }
    TfLiteTensor* input = e.interpreter->input(0);
    TfLiteTensor* output = e.interpreter->output(0);
    if (input->type != kTfLiteInt8 || input->dims->size != 3 || input->dims->data[2] != (int)kFeatureSize ||
        output->type != kTfLiteUInt8 || output->dims->size != 2 || output->dims->data[1] != 1 ||
        model.window > sizeof(e.probabilities)) {
        LOGE(TAG, "Unexpected model tensor layout");
        return false;
    }

    FrontendConfig config = {};
    config.window.size_ms = 30;
    config.window.step_size_ms = 10;
    config.filterbank.num_channels = kFeatureSize;
    config.filterbank.lower_band_limit = 125.0f;
    config.filterbank.upper_band_limit = 7500.0f;
    config.noise_reduction.smoothing_bits = 10;
    config.noise_reduction.even_smoothing = 0.025f;
    config.noise_reduction.odd_smoothing = 0.06f;
    config.noise_reduction.min_signal_remaining = 0.05f;
    config.pcan_gain_control.enable_pcan = 1;
    config.pcan_gain_control.strength = 0.95f;
    config.pcan_gain_control.offset = 80.0f;
    config.pcan_gain_control.gain_bits = 21;
    config.log_scale.enable_log = 1;
    config.log_scale.scale_shift = 6;
    if (!FrontendPopulateState(&config, &e.frontend, kTargetRate)) {
        LOGE(TAG, "Failed to initialize the audio frontend");
        FrontendFreeStateContents(&e.frontend); // Populate leaves partial allocations behind
        return false;
    }
    e.frontend_ready = true;
    LOGI(TAG, "Model %s loaded: arena used %u of %u bytes, stride %d", model.info.id,
         (unsigned)e.interpreter->arena_used_bytes(), (unsigned)e.arena_size, input->dims->data[1]);
    return true;
}

void reset_stream(Engine& e) {
    FrontendReset(&e.frontend);
    memset(e.probabilities, 0, sizeof(e.probabilities));
    e.probability_index = 0;
    e.stride_step = 0;
    e.warmup = kWarmupInferences;
}

// Returns true when the sliding-window average crosses the model cutoff.
bool feed_features(Engine& e, const int8_t* features, uint8_t* average, uint32_t& max_inference_us) {
    TfLiteTensor* input = e.interpreter->input(0);
    const uint8_t stride = input->dims->data[1];
    e.stride_step %= stride;
    memcpy(input->data.int8 + kFeatureSize * e.stride_step, features, kFeatureSize);
    if (++e.stride_step < stride) return false;

    const uint32_t started = micros();
    const TfLiteStatus status = e.interpreter->Invoke();
    const uint32_t elapsed = micros() - started;
    if (elapsed > max_inference_us) max_inference_us = elapsed;
    s_inference_us.store(elapsed, std::memory_order_relaxed);
    if (status != kTfLiteOk) {
        LOGW(TAG, "Invoke failed");
        return false;
    }
    e.probability_index = (e.probability_index + 1) % e.model->window;
    e.probabilities[e.probability_index] = e.interpreter->output(0)->data.uint8[0];
    if (e.warmup) {
        --e.warmup;
        return false;
    }
    uint32_t sum = 0;
    for (uint8_t i = 0; i < e.model->window; ++i) sum += e.probabilities[i];
    *average = sum / e.model->window;
    return sum > (uint32_t)e.model->cutoff * e.model->window;
}

int8_t scale_feature(uint16_t value) {
    // Matches the microWakeWord training pipeline: (value * 256 / 666) - 128.
    int32_t scaled = ((int32_t)value * 256 + 333) / 666 - 128;
    return (int8_t)(scaled < -128 ? -128 : (scaled > 127 ? 127 : scaled));
}

struct Decimator {
    float coeffs[16 * kMaxRatio + 1];
    size_t taps = 0;
    size_t ratio = 1;
    float history[16 * kMaxRatio + kBlockFrames];
    size_t filled = 0;

    bool init(uint32_t rate) {
        if (rate < kTargetRate || rate % kTargetRate || rate / kTargetRate > kMaxRatio) return false;
        ratio = rate / kTargetRate;
        taps = 16 * ratio + 1;
        const float cutoff = 0.45f / ratio;  // cycles per input sample, below the 8 kHz Nyquist limit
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

    // Consumes frames (a multiple of ratio) and writes 16 kHz samples; returns the output count.
    size_t process(const int16_t* pcm, size_t frames, uint8_t channels, uint8_t channel, int16_t* out) {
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

// Returns a nonzero deadline; 0 is reserved for "none" so an old value never reads as future.
uint32_t deadline_after(uint32_t delay_ms) {
    const uint32_t deadline = millis() + delay_ms;
    return deadline ? deadline : 1;
}

// True while the deadline is still ahead; clears it once expired.
bool deadline_pending(uint32_t& deadline) {
    if (!deadline) return false;
    if ((int32_t)(millis() - deadline) < 0) return true;
    deadline = 0;
    return false;
}

bool cooldown_pending() {
    uint32_t resume_at = s_resume_at.load(std::memory_order_acquire);
    if (deadline_pending(resume_at)) return true;
    s_resume_at.compare_exchange_strong(resume_at, 0, std::memory_order_acq_rel);
    return false;
}

bool should_listen() {
    return s_enabled.load(std::memory_order_relaxed) && !ota_activity_is_active() && !ha_assist_is_active() &&
           !s_pending.load(std::memory_order_acquire) &&
           !cooldown_pending();
}

enum class CaptureFailure : uint8_t { None, Busy, Driver, Overrun, QueueFull };

struct Scratch {
    int16_t pcm[kBlockFrames * 2];
    int16_t input[kBlockFrames];
    int16_t mono[kBlockFrames];
    Decimator decimator;
    WakeWordAudioQueue* queue = nullptr;
    AudioInputWorkerJob job{};
    AudioInputFormat format{};
    std::atomic<bool> stop{false};
    std::atomic<bool> started{false};
    std::atomic<CaptureFailure> failure{CaptureFailure::None};
    std::atomic<uint32_t> max_read_gap_us{0};
    std::atomic<uint32_t> max_read_us{0};
    uint32_t max_processing_us = 0;
    uint32_t max_inference_us = 0;
    std::atomic<uint32_t> overruns{0};
    std::atomic<uint32_t> queue_overflows{0};
    uint32_t overrun_gap_us = 0;
    uint32_t overrun_previous_read_us = 0;
    uint32_t overrun_previous_push_us = 0;
    uint32_t overrun_read_us = 0;
    uint32_t queue_high_water = 0;
};

void update_max(std::atomic<uint32_t>& maximum, uint32_t value) {
    uint32_t current = maximum.load(std::memory_order_relaxed);
    while (value > current &&
           !maximum.compare_exchange_weak(current, value, std::memory_order_relaxed)) {}
}

void capture_task(void* context) {
    auto& scratch = *static_cast<Scratch*>(context);
    if (!scratch.stop.load(std::memory_order_acquire) && should_listen()) {
        if (!audio_input_start_capture()) {
            scratch.failure.store(CaptureFailure::Busy, std::memory_order_release);
        } else {
            uint32_t last_read_us = 0;
            uint32_t previous_read_duration_us = 0;
            uint32_t previous_push_duration_us = 0;
            const AudioInputFormat format = audio_input_format();
            if (format.sample_rate != scratch.format.sample_rate ||
                format.channels != scratch.format.channels ||
                format.bits_per_sample != scratch.format.bits_per_sample) {
                scratch.failure.store(CaptureFailure::Driver, std::memory_order_release);
            } else {
                scratch.started.store(true, std::memory_order_release);
                const uint8_t channel = format.channels == 2 ? HA_ASSIST_STEREO_CHANNEL : 0;
                while (!scratch.stop.load(std::memory_order_acquire) && should_listen()) {
                    const uint32_t read_started = micros();
                    const uint32_t read_gap = last_read_us ? read_started - last_read_us : 0;
                    if (last_read_us) update_max(scratch.max_read_gap_us, read_gap);
                    last_read_us = read_started;
                    const AudioInputReadResult read = audio_input_read_frames(scratch.pcm, kBlockFrames, 100);
                    const uint32_t read_duration = micros() - read_started;
                    update_max(scratch.max_read_us, read_duration);
                    if (read.status == AudioInputReadStatus::Overrun) {
                        scratch.overrun_gap_us = read_gap;
                        scratch.overrun_previous_read_us = previous_read_duration_us;
                        scratch.overrun_previous_push_us = previous_push_duration_us;
                        scratch.overrun_read_us = read_duration;
                        scratch.overruns.fetch_add(1, std::memory_order_relaxed);
                        scratch.failure.store(CaptureFailure::Overrun, std::memory_order_release);
                        break;
                    }
                    if (read.status == AudioInputReadStatus::Error || read.frames > kBlockFrames) {
                        scratch.failure.store(CaptureFailure::Driver, std::memory_order_release);
                        break;
                    }
                    previous_read_duration_us = read_duration;
                    previous_push_duration_us = 0;
                    if (read.frames) {
                        const uint32_t push_started = micros();
                        const bool pushed = scratch.queue->push(scratch.pcm, read.frames, format.channels, channel);
                        previous_push_duration_us = micros() - push_started;
                        if (!pushed) {
                            scratch.queue_overflows.fetch_add(1, std::memory_order_relaxed);
                            scratch.failure.store(CaptureFailure::QueueFull, std::memory_order_release);
                            break;
                        }
                    }
                    if (!read.frames) vTaskDelay(1);
                }
            }
        }
    }
    while (audio_input_capture_owned() && !audio_input_stop_capture())
        vTaskDelay(pdMS_TO_TICKS(10));
}

void detector_task(void*) {
    Scratch* scratch = nullptr;
    uint32_t allocation_retry_at = 0;
    while (!scratch) {
        const bool enabled = s_enabled.load(std::memory_order_relaxed);
        if (!enabled) {
            allocation_retry_at = 0;
            s_state.store("disabled", std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (ota_activity_is_active()) {
            s_state.store("paused", std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (deadline_pending(allocation_retry_at)) {
            s_state.store("error", std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        void* scratch_memory = heap_caps_malloc(sizeof(Scratch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (scratch_memory) {
            scratch = new (scratch_memory) Scratch();
            void* queue_memory = heap_caps_malloc(sizeof(WakeWordAudioQueue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (queue_memory) {
                scratch->queue = new (queue_memory) WakeWordAudioQueue;
                break;
            }
            scratch->~Scratch();
            heap_caps_free(scratch);
            scratch = nullptr;
        }
        LOGE(TAG, "Failed to allocate wake-word buffers in PSRAM; retrying");
        s_state.store("error", std::memory_order_relaxed);
        allocation_retry_at = deadline_after(10000);
    }
    int16_t* mono = scratch->mono;
    Decimator& decimator = scratch->decimator;
    bool capturing = false;
    char model_id[24] = {};
    uint32_t retry_at = 0;  // 0 means no retry delay is active
    auto release_capture = [&] {
        scratch->stop.store(true, std::memory_order_release);
        while (!scratch->job.done.load(std::memory_order_acquire)) vTaskDelay(pdMS_TO_TICKS(5));
        capturing = false;
        s_mic_held.store(false, std::memory_order_release);
        const uint32_t high_water = scratch->queue->high_water();
        if (high_water > scratch->queue_high_water) scratch->queue_high_water = high_water;
    };
    auto report_failure = [&](CaptureFailure failure) {
        LOGW(TAG, "Capture %s; restarting (overruns=%u queue_overflows=%u gap_max=%u read_max=%u processing_max=%u inference_max=%u us)",
             failure == CaptureFailure::Overrun ? "overrun" :
             failure == CaptureFailure::QueueFull ? "queue full" :
             failure == CaptureFailure::Busy ? "busy" : "stopped",
             (unsigned)scratch->overruns.load(std::memory_order_relaxed),
             (unsigned)scratch->queue_overflows.load(std::memory_order_relaxed),
             (unsigned)scratch->max_read_gap_us.load(std::memory_order_relaxed),
             (unsigned)scratch->max_read_us.load(std::memory_order_relaxed), (unsigned)scratch->max_processing_us,
             (unsigned)scratch->max_inference_us);
        if (failure == CaptureFailure::Overrun) {
            const uint32_t known = scratch->overrun_previous_read_us + scratch->overrun_previous_push_us;
            const uint32_t other = scratch->overrun_gap_us >= known ? scratch->overrun_gap_us - known : 0;
            LOGW(TAG, "Overrun timing: prior_gap=%u prior_read=%u push=%u other=%u failing_read=%u us (wall time)",
                 (unsigned)scratch->overrun_gap_us, (unsigned)scratch->overrun_previous_read_us,
                 (unsigned)scratch->overrun_previous_push_us, (unsigned)other, (unsigned)scratch->overrun_read_us);
        }
        retry_at = deadline_after(failure == CaptureFailure::Overrun || failure == CaptureFailure::QueueFull ? 100 : 1000);
    };
    uint32_t busy_us = 0;
    uint32_t report_ms = millis();

    for (;;) {
        if (!should_listen()) {
            if (capturing) release_capture();
            const bool enabled = s_enabled.load(std::memory_order_relaxed);
            if (!enabled) unload_engine();
            s_state.store(enabled ? "paused" : "disabled", std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (deadline_pending(retry_at)) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        char wanted[24] = {};
        wake_word_config_model(wanted, sizeof(wanted));
        if (s_engine && strcmp(wanted, model_id)) {
            if (capturing) release_capture();
            unload_engine();
        }
        if (!s_engine) {
            const ModelDescriptor* model = find_model(wanted);
            if (!model || !load_engine(*model)) {
                unload_engine();
                s_state.store("error", std::memory_order_relaxed);
                retry_at = deadline_after(10000);
                continue;
            }
            strlcpy(model_id, wanted, sizeof(model_id));
        }
        if (!capturing) {
            const AudioInputFormat format = audio_input_format();
            if (format.bits_per_sample != 16 || (format.channels != 1 && format.channels != 2) ||
                !decimator.init(format.sample_rate)) {
                LOGE(TAG, "Unsupported microphone format: %u Hz, %u ch", (unsigned)format.sample_rate,
                     (unsigned)format.channels);
                s_state.store("error", std::memory_order_relaxed);
                retry_at = deadline_after(10000);
                continue;
            }
            reset_stream(*s_engine);
            scratch->queue->reset();
            scratch->stop.store(false, std::memory_order_relaxed);
            scratch->started.store(false, std::memory_order_relaxed);
            scratch->failure.store(CaptureFailure::None, std::memory_order_relaxed);
            scratch->format = format;
            scratch->job.run = capture_task;
            scratch->job.context = scratch;
            s_mic_held.store(true, std::memory_order_release);
            if (!audio_input_submit_worker_job(&scratch->job)) {
                s_mic_held.store(false, std::memory_order_release);
                s_state.store("microphone busy", std::memory_order_relaxed);
                retry_at = deadline_after(1000);
                continue;
            }
            capturing = true;
            while (!scratch->started.load(std::memory_order_acquire) &&
                   !scratch->job.done.load(std::memory_order_acquire) && should_listen())
                vTaskDelay(pdMS_TO_TICKS(5));
            if (!should_listen() || scratch->job.done.load(std::memory_order_acquire)) {
                release_capture();
                if (should_listen()) {
                    const CaptureFailure failure = scratch->failure.load(std::memory_order_acquire);
                    s_state.store(failure == CaptureFailure::Busy ? "microphone busy" : "error",
                                  std::memory_order_relaxed);
                    report_failure(failure);
                }
                continue;
            }
            LOGI(TAG, "Listening at %u Hz", (unsigned)format.sample_rate);
        }

        s_state.store("listening", std::memory_order_relaxed);
        if (scratch->failure.load(std::memory_order_acquire) != CaptureFailure::None ||
            scratch->job.done.load(std::memory_order_acquire)) {
            release_capture();
            const CaptureFailure failure = scratch->failure.load(std::memory_order_acquire);
            if (failure != CaptureFailure::None || should_listen()) report_failure(failure);
            continue;
        }
        const size_t frames = scratch->queue->pop(scratch->input, kBlockFrames, decimator.ratio);
        if (!frames) {
            vTaskDelay(1);
            continue;
        }

        const uint32_t block_started = micros();
        const size_t samples = decimator.process(scratch->input, frames, 1, 0, mono);
        size_t offset = 0;
        bool detected = false;
        uint8_t average = 0;
        while (offset < samples && !detected) {
            size_t processed = 0;
            FrontendOutput out = FrontendProcessSamples(&s_engine->frontend, mono + offset, samples - offset,
                                                        &processed);
            offset += processed ? processed : samples - offset;
            if (out.size == kFeatureSize) {
                int8_t features[kFeatureSize];
                for (size_t i = 0; i < kFeatureSize; ++i) features[i] = scale_feature(out.values[i]);
                detected = feed_features(*s_engine, features, &average, scratch->max_inference_us);
            }
        }
        const uint32_t processing_us = micros() - block_started;
        if (processing_us > scratch->max_processing_us) scratch->max_processing_us = processing_us;
        busy_us += processing_us;
        if (millis() - report_ms >= 10000) {
            s_load_percent.store((uint8_t)(busy_us / ((millis() - report_ms) * 10UL)), std::memory_order_relaxed);
            LOGD(TAG, "Load %u%% of real time, last inference %u us, window %u ms",
                 (unsigned)(busy_us / ((millis() - report_ms) * 10UL)),
                 (unsigned)s_inference_us.load(std::memory_order_relaxed), (unsigned)(millis() - report_ms));
            const uint32_t queue_high_water = scratch->queue->high_water();
            if (queue_high_water > scratch->queue_high_water) scratch->queue_high_water = queue_high_water;
            const uint32_t max_read_gap = scratch->max_read_gap_us.exchange(0, std::memory_order_relaxed);
            const uint32_t max_read = scratch->max_read_us.exchange(0, std::memory_order_relaxed);
            LOGD(TAG, "Timing: gap_max=%u read_max=%u processing_max=%u inference_max=%u us, overruns=%u queue_max=%u/%u queue_overflows=%u",
                 (unsigned)max_read_gap, (unsigned)max_read,
                 (unsigned)scratch->max_processing_us, (unsigned)scratch->max_inference_us,
                 (unsigned)scratch->overruns.load(std::memory_order_relaxed), (unsigned)scratch->queue_high_water,
                 (unsigned)WakeWordAudioQueue::capacity,
                 (unsigned)scratch->queue_overflows.load(std::memory_order_relaxed));
            scratch->max_processing_us = scratch->max_inference_us = 0;
            busy_us = 0;
            report_ms = millis();
        }
        if (!detected) continue;

        release_capture();
        const CaptureFailure failure = scratch->failure.load(std::memory_order_acquire);
        if (failure != CaptureFailure::None) {
            report_failure(failure);
            continue;
        }
        if (!should_listen())
            continue;
        s_detections.fetch_add(1, std::memory_order_relaxed);
        s_last_probability.store(average, std::memory_order_relaxed);
        s_last_detection_ms.store(millis(), std::memory_order_relaxed);
        LOGI(TAG, "Wake word detected (avg probability %u/255, invoke %u us)", average,
             (unsigned)s_inference_us.load(std::memory_order_relaxed));
        s_pending.store(true, std::memory_order_release);
    }
}

} // namespace

size_t wake_word_model_count() { return sizeof(kModels) / sizeof(kModels[0]); }
WakeWordModelInfo wake_word_model_at(size_t index) { return kModels[index < wake_word_model_count() ? index : 0].info; }
const char* wake_word_default_model_id() { return kModels[0].info.id; }
bool wake_word_model_known(const char* id) { return find_model(id) != nullptr; }

void wake_word_release_microphone(uint32_t timeout_ms) {
    for (uint32_t waited = 0; s_mic_held.load(std::memory_order_acquire) && waited < timeout_ms; waited += 10)
        vTaskDelay(pdMS_TO_TICKS(10));
}

bool wake_word_enabled() { return s_enabled.load(std::memory_order_relaxed); }
void wake_word_set_enabled(bool enabled) { s_enabled.store(enabled, std::memory_order_relaxed); }

void wake_word_init() {
    if (s_task) return;
    s_enabled.store(wake_word_config_enabled(), std::memory_order_relaxed);
    if (!rtos_create_task_psram_stack(detector_task, "wake_word", 12288, nullptr, 2, &s_task, &s_task_storage))
        LOGE(TAG, "Failed to start detector task");
}

void wake_word_service_loop() {
    if (!s_pending.load(std::memory_order_acquire)) return;
    wake_word_config_dispatch();
    s_resume_at.store(deadline_after(kResumeCooldownMs), std::memory_order_release);
    s_pending.store(false, std::memory_order_release);
}

WakeWordStatus wake_word_status() {
    WakeWordStatus status = {};
    status.state = s_state.load(std::memory_order_relaxed);
    status.detections = s_detections.load(std::memory_order_relaxed);
    status.last_probability = s_last_probability.load(std::memory_order_relaxed);
    status.inference_us = s_inference_us.load(std::memory_order_relaxed);
    status.enabled = s_enabled.load(std::memory_order_relaxed);
    status.load_percent = s_load_percent.load(std::memory_order_relaxed);
    status.last_detection_age_ms = status.detections ? millis() - s_last_detection_ms.load(std::memory_order_relaxed)
                                                     : UINT32_MAX;
    return status;
}

#endif // HAS_WAKE_WORD
