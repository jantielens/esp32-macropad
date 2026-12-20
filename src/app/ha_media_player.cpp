#include "ha_media_player.h"

#if HAS_HA_MEDIA_PLAYER
#include "audio.h"
#include "audio_byte_stream.h"
#if HAS_HA_ASSIST
#include "ha_assist.h"
#endif
#include "ha_media_http.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <new>
#include <freertos/semphr.h>
#include <string.h>

namespace {
constexpr const char* TAG = "HA Media";
constexpr size_t stream_capacity = 64 * 1024;
constexpr uint32_t stall_timeout_ms = 15000;

struct Job {
    uint32_t generation = 0;
    uint32_t epoch = 0;
    uint16_t port = 0;
    bool announcement = false;
    char host[128]{};
    char path[512]{};
};

StaticSemaphore_t mutex_storage;
SemaphoreHandle_t mutex = nullptr;
TaskHandle_t task = nullptr;
RtosTaskPsramAlloc task_storage{};
std::atomic<bool> initialized{false};
std::atomic<bool> active{false};
std::atomic<bool> assist_playing{false};
Job* pending = nullptr; // PSRAM; allocated by init and never freed.
uint32_t generation = 0;

class Lock {
public:
    Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex); }
};

bool current(uint32_t id) {
    Lock lock;
    return active.load(std::memory_order_relaxed) && generation == id;
}

bool assist_active() {
#if HAS_HA_ASSIST
    return ha_assist_is_active();
#else
    return false;
#endif
}

bool playback_guard(uint32_t id) {
    return current(id) && !assist_active() && !ota_activity_is_active();
}

bool checkpoint(const Job& job, AudioByteStream* stream = nullptr) {
    return current(job.generation) && !ota_activity_is_busy() &&
        ota_activity_epoch() == job.epoch && WiFi.status() == WL_CONNECTED &&
        (!stream || !stream->consumer_closed());
}

void playback_event(uint32_t id, AudioMp3Event event) {
    if (event != AudioMp3Event::Started) ha_media_player_stop_generation(id);
}

class MediaClient : public WiFiClient {
public:
    explicit MediaClient(const Job& job) : job_(job) {}
    uint8_t connected() override { return checkpoint(job_) && WiFiClient::connected(); }
    int available() override { return checkpoint(job_) ? WiFiClient::available() : 0; }
    int read() override { return checkpoint(job_) ? WiFiClient::read() : -1; }
    int read(uint8_t* data, size_t size) override {
        return checkpoint(job_) ? WiFiClient::read(data, size) : -1;
    }
private:
    const Job& job_;
};

int read_some(MediaClient& client, const Job& job, AudioByteStream& stream,
              uint8_t* buffer, size_t capacity, uint32_t& last_read) {
    while (checkpoint(job, &stream)) {
        const int available = client.available();
        if (available > 0) {
            const size_t count = static_cast<size_t>(available) < capacity ?
                static_cast<size_t>(available) : capacity;
            const int received = client.read(buffer, count);
            if (received > 0) {
                last_read = millis();
                return received;
            }
        } else if (!client.connected()) {
            return 0;
        }
        if (millis() - last_read >= stall_timeout_ms) return -1;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return -1;
}

bool write_stream(const Job& job, AudioByteStream& stream, const uint8_t* data, size_t size,
                  uint32_t& last_read) {
    size_t written = 0;
    while (written < size && checkpoint(job, &stream)) {
        const size_t count = stream.write(data + written, size - written);
        written += count;
        if (!count) {
            vTaskDelay(pdMS_TO_TICKS(5));
            last_read = millis();
        }
    }
    return written == size;
}

struct Download {
    MediaClient& client;
    const Job& job;
    AudioByteStream& stream;
    uint32_t last_read;
};

bool download(const Job& job, AudioByteStream& stream) {
    MediaClient client(job);
    HTTPClient http;
    http.setConnectTimeout(2500);
    http.setTimeout(1500);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http.setReuse(false);
    if (!http.begin(client, job.host, job.port, job.path, false)) return false;
    const char* headers[] = {"Content-Type", "Content-Encoding", "Transfer-Encoding"};
    http.collectHeaders(headers, 3);
    if (http.GET() != HTTP_CODE_OK || !checkpoint(job, &stream)) return false;
    if (!ha_media_mp3_http_mime(http.header("Content-Type").c_str(), job.path, true)) return false;
    const String encoding = http.header("Content-Encoding");
    if (encoding.length() && !encoding.equalsIgnoreCase("identity")) return false;
    const String transfer = http.header("Transfer-Encoding");
    const bool chunked = transfer.equalsIgnoreCase("chunked");
    if (transfer.length() && !chunked && !transfer.equalsIgnoreCase("identity")) return false;
    Download download{client, job, stream, millis()};
    const HaMediaHttpBody body{
        &download,
        [](void* context, uint8_t* data, size_t size) {
            auto& current = *static_cast<Download*>(context);
            return read_some(current.client, current.job, current.stream, data, size, current.last_read);
        },
        [](void* context, const uint8_t* data, size_t size) {
            auto& current = *static_cast<Download*>(context);
            return write_stream(current.job, current.stream, data, size, current.last_read);
        }
    };
    const bool complete = ha_media_http_read_body(body, chunked, http.getSize());
    http.end();
    return complete && checkpoint(job, &stream);
}

void run(const Job& job) {
    if (!checkpoint(job)) {
        ha_media_player_stop_generation(job.generation);
        return;
    }
#if HAS_HA_ASSIST_SATELLITE
    if (job.announcement && !ha_assist_preempt_for_media(job.generation)) {
        if (current(job.generation)) LOGW(TAG, "Could not preempt the active Assist session");
        ha_media_player_stop_generation(job.generation);
        return;
    }
#endif
    AudioByteStream* stream = AudioByteStream::create(stream_capacity);
    if (!stream) {
        LOGE(TAG, "Not enough PSRAM for media playback");
        ha_media_player_stop_generation(job.generation);
        return;
    }
    if (!checkpoint(job)) {
        stream->release();
        ha_media_player_stop_generation(job.generation);
        return;
    }
    bool queued = false;
    {
        Lock lock;
        if (active.load(std::memory_order_relaxed) && generation == job.generation)
            queued = audio_submit_mp3_stream(stream, 100, playback_guard, job.generation, playback_event, true,
                                             job.announcement);
    }
    if (!queued) {
        if (current(job.generation)) LOGW(TAG, "Could not queue media playback");
        stream->release();
        ha_media_player_stop_generation(job.generation);
        return;
    }
    const bool ok = download(job, *stream);
    if (ok) stream->finish();
    else stream->abort();
    if (!ok && checkpoint(job)) LOGW(TAG, "Media download failed or stalled");
    stream->release();
    if (!ok) {
        ha_media_player_stop_generation(job.generation);
        return;
    }
    while (checkpoint(job)) vTaskDelay(pdMS_TO_TICKS(20));
    ha_media_player_stop_generation(job.generation);
}

void worker(void*) {
    uint32_t handled = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        Job job;
        {
            Lock lock;
            if (!active.load(std::memory_order_relaxed) || pending->generation == handled) continue;
            job = *pending;
            handled = job.generation;
        }
        run(job);
    }
}
} // namespace

bool ha_media_player_init() {
    if (initialized.load(std::memory_order_acquire)) return true;
    if (!pending) {
        void* memory = heap_caps_malloc(sizeof(Job), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) {
            LOGE(TAG, "Not enough PSRAM for the media player");
            return false;
        }
        pending = new (memory) Job;
    }
    if (!mutex) mutex = xSemaphoreCreateMutexStatic(&mutex_storage);
    if (!mutex || !rtos_create_task_psram_stack(worker, "ha_media", 8192, nullptr, 1, &task, &task_storage)) {
        LOGE(TAG, "Could not start media worker");
        return false;
    }
    initialized.store(true, std::memory_order_release);
    return true;
}

bool ha_media_player_ready() { return initialized.load(std::memory_order_acquire); }

bool ha_media_player_play(const char* url, bool announcement) {
    if (!initialized.load(std::memory_order_acquire) || !url || ota_activity_is_busy() ||
        WiFi.status() != WL_CONNECTED || (!announcement && assist_active())) return false;
    Job job;
    const char* path = ha_media_parse_url(url, job.host, sizeof(job.host), job.port);
    if (!path || strlen(path) >= sizeof(job.path)) {
        LOGW(TAG, "Rejected an unsupported media URL; only http:// URLs are supported");
        return false;
    }
    strcpy(job.path, path);
    job.announcement = announcement;
    job.epoch = ota_activity_epoch();
    {
        Lock lock;
        if (active.load(std::memory_order_relaxed) && pending->announcement && !announcement) return false;
        if (!++generation) ++generation;
        job.generation = generation;
        *pending = job;
        active.store(true, std::memory_order_release);
    }
    xTaskNotifyGive(task);
    return true;
}

void ha_media_player_stop_generation(uint32_t id) {
    if (!initialized.load(std::memory_order_acquire) || !id) return;
    Lock lock;
    if (active.load(std::memory_order_relaxed) && generation == id) active.store(false, std::memory_order_release);
}

void ha_media_player_stop() {
    ha_media_player_stop_generation(ha_media_player_generation());
}

uint32_t ha_media_player_generation() {
    if (!initialized.load(std::memory_order_acquire)) return 0;
    Lock lock;
    return active.load(std::memory_order_relaxed) ? generation : 0;
}

uint32_t ha_media_player_sequence() {
    if (!initialized.load(std::memory_order_acquire)) return 0;
    Lock lock;
    return generation;
}

bool ha_media_player_active() { return active.load(std::memory_order_acquire); }

void ha_media_player_music_snapshot(uint32_t& sequence, bool& announcement) {
    sequence = 0;
    announcement = false;
    if (!initialized.load(std::memory_order_acquire)) return;
    Lock lock;
    sequence = generation;
    announcement = active.load(std::memory_order_relaxed) && pending->announcement;
}

void ha_media_player_set_assist_playing(bool playing) { assist_playing.store(playing, std::memory_order_release); }

bool ha_media_player_playing() {
    return active.load(std::memory_order_acquire) || assist_playing.load(std::memory_order_acquire);
}
#endif
