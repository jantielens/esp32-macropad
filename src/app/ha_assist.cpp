#include "ha_assist.h"

#if HAS_HA_ASSIST
#include "ha_assist_audio_queue.h"
#include "ha_assist_pipeline.h"
#include "ha_http_origin.h"
#include "ha_live_state.h"
#include "audio.h"
#include "audio_input.h"
#include "bounded_psram_json_allocator.h"
#include "config_manager.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"

#include <WebSocketsClient.h>
#include <WiFi.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <new>
#if HAS_AUDIO && HAS_SOUND_PLAYER
#include "mp3_metadata.h"
#include <HTTPClient.h>
#endif
#if HAS_WAKE_WORD
#include "wake_word.h"
#endif
#if HAS_HA_ASSIST_SATELLITE
#include "audio_byte_stream.h"
#include "audio_decimator.h"
#include "ha_satellite.h"
#endif

namespace {
using namespace ha_assist_pipeline;
using Phase = HaAssistPhase;
constexpr const char* TAG = "HA Assist";
constexpr size_t message_limit = 15 * 1024;
constexpr size_t frames_per_read = HaAssistAudioQueue::frames_per_block;
static_assert(WEBSOCKETS_MAX_DATA_SIZE == message_limit, "Review Assist frame budget");

struct Settings {
    char host[CONFIG_HA_URL_MAX_LEN]{};
    char token[CONFIG_HA_TOKEN_MAX_LEN]{};
    uint16_t port = 80;
    uint32_t revision = 0;
    const char* error = "Set the Home Assistant URL and access token first.";
};

enum class CaptureCommand : uint8_t { None, Reserve, Resume };
enum class CaptureFailure : uint8_t { None, Overrun, Driver, QueueFull, Timeout, Stop };

struct Session {
    Run run;
    Settings settings;
    AudioInputFormat format{};
    uint32_t queued_at = 0;
    uint32_t epoch = 0;
    char conversation[sizeof(Context::id)]{};
    bool abandoned = false;
    bool mic_owned = false;
    AudioInputWorkerJob capture_job{};
    std::atomic<CaptureCommand> capture_command{CaptureCommand::None};
    std::atomic<bool> capture_command_done{false};
    std::atomic<bool> capture_stop{false};
    std::atomic<CaptureFailure> capture_failure{CaptureFailure::None};
    bool capture_command_ok = false;
    HaAssistAudioQueue audio_queue;
    uint32_t capture_started = 0;
    uint32_t capture_stopped = 0;
    uint32_t frames_sent = 0;
    uint32_t read_timeouts = 0;
    uint32_t last_read_at = 0;
    uint32_t max_read_gap_ms = 0;
    uint32_t max_read_ms = 0;
    uint32_t max_socket_ms = 0;
    uint32_t max_send_ms = 0;
    uint32_t last_thinking_cue = 0;
    int16_t pcm[frames_per_read * 2];
#if HAS_HA_ASSIST_SATELLITE
    struct SatelliteCapture* satellite = nullptr; // Set only for native API sessions.
#endif
};

// Direct websocket buffers, allocated only for Direct mode sessions.
struct DirectSession : Session {
    char message[message_limit + 1];
    HaLiveMessage frame{message, message_limit};
    BoundedPsramJsonAllocator json{64 * 1024};
    uint8_t packet[1 + frames_per_read * 2];
};

#if HAS_HA_ASSIST_SATELLITE
// Native API audio is 16 kHz mono; full queue blocks are filled across partial reads.
struct SatelliteCapture {
    AudioDecimator<6, frames_per_read> decimator;
    int16_t mono[frames_per_read];
    size_t block_frames = 0;
};

struct SatelliteSession : Session {
    SatelliteCapture capture;
    SatelliteRun progress;
    bool begun = false;
    uint8_t packet[frames_per_read * 2];
};
#endif

// A mutex, not a spinlock: snapshot copies are ~2 KB and must not run with
// interrupts disabled.
StaticSemaphore_t mutex_storage;
SemaphoreHandle_t mutex = nullptr;
class Lock {
public:
    Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex); }
};

// Shared service state lives in PSRAM to keep it out of internal RAM.
struct State {
    HaAssistSnapshot snapshot;
    HaAssistSnapshot display; // LVGL task copy, refreshed only on change.
    Settings settings;
    Context context;
#if HAS_HA_ASSIST_SATELLITE
    Context satellite_context; // HA owns Satellite conversations; never mixed with Direct IDs.
#endif
};
constexpr HaAssistSnapshot idle_snapshot{};
std::atomic<bool> ready{false};
State* state = nullptr; // Published by ha_assist_init() before ready; never freed.
bool pending = false;
bool occupied = false;
uint32_t next_session = 0, queued_at = 0, queued_epoch = 0;
TaskHandle_t task = nullptr; // Arduino loop owns task creation and notification.
RtosTaskPsramAlloc task_storage{};

void log_memory(const char* stage) {
    LOGI(TAG, "Memory %s: internal free=%u min=%u largest=%u, PSRAM free=%u", stage,
         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
         (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
         (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void set_phase_locked(Phase phase, const char* message, uint32_t now) {
    auto& snapshot = state->snapshot;
    snapshot.phase = phase;
    snapshot.completed_at = now;
    snapshot.playing = false;
    snapshot.awaiting_speech = false;
    snapshot.transcript[0] = snapshot.response[0] = '\0';
    snapshot.transcript_truncated = snapshot.response_truncated = false;
    strlcpy(snapshot.message, message, sizeof(snapshot.message));
    ++snapshot.revision;
}

bool session_current_locked(const Session& session) {
    return session.run.view.session == state->snapshot.session && ha_assist_active(state->snapshot.phase) &&
        session.settings.revision == state->settings.revision;
}

bool checkpoint(Session& session) {
    const auto epoch = ota_activity_epoch();
    const bool busy = ota_activity_is_busy();
    const bool online = WiFi.status() == WL_CONNECTED;
    {
        Lock lock;
        if (!session_current_locked(session) || !current(session.epoch, epoch, busy, online))
            session.abandoned = true;
    }
    if (!session.abandoned && !session.run.error && millis() - session.queued_at >= session_timeout) {
        if (session.run.speak && session.run.intent_finished && session.run.view.response[0])
            session.run.speech_warning = "Speech reply timed out.";
        else
            session.run.error = "Home Assistant Assist timed out.";
        return false;
    }
    return !session.abandoned && !session.run.error;
}

void publish(const Session& session) {
    Lock lock;
    if (session_current_locked(session)) state->snapshot = session.run.view;
}

class AssistSocket : public WebSocketsClient {
public:
    explicit AssistSocket(DirectSession& session) : session_(session) { _client.cWsHeaderDecode = {}; }
    ~AssistSocket() override {
        onEvent(nullptr);
        WebSocketsClient::clientDisconnect(&_client);
    }

    bool open() {
        onEvent([this](WStype_t type, uint8_t* bytes, size_t size) { receive(type, bytes, size); });
        begin(session_.settings.host, session_.settings.port, "/api/websocket", "");
        setReconnectInterval(0);
        loop();
        setReconnectInterval(session_timeout + 1000);
        return _client.status != WSC_NOT_CONNECTED;
    }

protected:
    void clientDisconnect(WSclient_t* client) override {
        if (client->cWsHeaderDecode.payloadLen > message_limit)
            session_.run.error = "Home Assistant Assist message is too large.";
        WebSocketsClient::clientDisconnect(client);
    }

private:
    void receive(WStype_t type, uint8_t* bytes, size_t size) {
        if (!checkpoint(session_) || session_.run.speech_warning ||
            type == WStype_CONNECTED || type == WStype_PING || type == WStype_PONG) return;
        if (type == WStype_DISCONNECTED) {
            session_.run.error = "Home Assistant disconnected.";
            return;
        }
        const bool start = type == WStype_TEXT || type == WStype_FRAGMENT_TEXT_START;
        const bool more = type == WStype_FRAGMENT_TEXT_START || type == WStype_FRAGMENT;
        if ((!start && !more && type != WStype_FRAGMENT_FIN) ||
            session_.frame.append(bytes, size, start, more)) {
            session_.run.error = "Invalid Home Assistant Assist message.";
            return;
        }
        if (more) return;
        JsonDocument doc(&session_.json);
        if (deserializeJson(doc, session_.frame.data, session_.frame.size,
                            DeserializationOption::NestingLimit(16)) || !doc.is<JsonObject>()) {
            session_.run.error = "Could not read the Home Assistant Assist message.";
            return;
        }
        const auto revision = session_.run.view.revision;
        const auto phase = session_.run.view.phase;
        const auto send = session_.run.receive(doc.as<JsonObjectConst>(), millis());
        if (session_.run.view.revision != revision) publish(session_);
        if (session_.run.view.phase != phase)
            log_memory(session_.run.view.phase == Phase::Thinking ? "thinking" : "answering");
        if (send == Send::Nothing) return;
        doc.clear();
        if (send == Send::Auth && !auth_sent_) {
            doc["type"] = "auth";
            doc["access_token"] = session_.settings.token;
            auth_sent_ = true;
        } else if (send == Send::Run && auth_sent_ && !run_sent_) {
            build_request(doc, session_.run.view.session, session_.run.speak, session_.format.sample_rate,
                          session_.conversation[0] ? session_.conversation : nullptr,
                          session_.run.view.options.pipeline_id);
            run_sent_ = true;
        } else {
            session_.run.error = "Unexpected Home Assistant authentication response.";
            return;
        }
        char request[384];
        size_t length = 0;
        if (doc.overflowed() || measureJson(doc) >= sizeof(request) ||
            !(length = serializeJson(doc, request)) || !sendTXT(request, length))
            session_.run.error = "Could not send the Home Assistant Assist request.";
    }

    DirectSession& session_;
    bool auth_sent_ = false;
    bool run_sent_ = false;
};

bool capture_current(const Session& session) {
    if (ota_activity_is_busy() || ota_activity_epoch() != session.epoch ||
        WiFi.status() != WL_CONNECTED || millis() - session.queued_at >= session_timeout) return false;
    Lock lock;
    return session_current_locked(session);
}

#if HAS_HA_ASSIST_SATELLITE
bool queue_satellite_audio(Session& session, size_t frames) {
    auto& capture = *session.satellite;
    const uint8_t channel = session.format.channels == 1 ? 0 : HA_ASSIST_STEREO_CHANNEL;
    const size_t samples = capture.decimator.process(session.pcm, frames, session.format.channels, channel,
                                                     capture.mono);
    for (size_t done = 0; done < samples;) {
        uint8_t* block = session.audio_queue.reserve();
        if (!block) return false;
        size_t count = samples - done;
        if (count > frames_per_read - capture.block_frames) count = frames_per_read - capture.block_frames;
        pack_mono(block + capture.block_frames * 2, capture.mono + done, count, 1, 0);
        capture.block_frames += count;
        done += count;
        if (capture.block_frames == frames_per_read) {
            session.audio_queue.commit(static_cast<uint16_t>(frames_per_read));
            capture.block_frames = 0;
        }
    }
    return true;
}
#endif

void capture_worker(void* context) {
    auto& session = *static_cast<Session*>(context);
    bool running = false;
    while (!session.capture_stop.load(std::memory_order_acquire) && capture_current(session)) {
        const auto command = session.capture_command.exchange(CaptureCommand::None, std::memory_order_acquire);
        if (command != CaptureCommand::None) {
            bool ok = false;
            if (command == CaptureCommand::Reserve) {
                ok = audio_input_start_capture() && audio_input_pause_capture();
            } else {
                ok = audio_input_start_capture();
                if (ok) {
                    session.capture_started = millis();
                    session.last_read_at = session.capture_started;
                    running = true;
                }
            }
            session.capture_command_ok = ok;
            session.capture_command_done.store(true, std::memory_order_release);
            continue;
        }
        if (!running) {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (millis() - session.capture_started >= capture_timeout) {
            session.capture_failure.store(CaptureFailure::Timeout, std::memory_order_release);
            break;
        }
        uint8_t* output = session.audio_queue.reserve();
        if (!output) {
            session.capture_failure.store(CaptureFailure::QueueFull, std::memory_order_release);
            break;
        }
        const uint32_t started = millis();
        const uint32_t gap = started - session.last_read_at;
        session.last_read_at = started;
        if (gap > session.max_read_gap_ms) session.max_read_gap_ms = gap;
        const auto read = audio_input_read_frames(session.pcm, frames_per_read, 40);
        const uint32_t elapsed = millis() - started;
        if (elapsed > session.max_read_ms) session.max_read_ms = elapsed;
        if (read.status == AudioInputReadStatus::Timeout) ++session.read_timeouts;
        if (read.frames > frames_per_read || read.status == AudioInputReadStatus::Error ||
            read.status == AudioInputReadStatus::Overrun) {
            session.capture_failure.store(read.status == AudioInputReadStatus::Overrun ?
                CaptureFailure::Overrun : CaptureFailure::Driver, std::memory_order_release);
            break;
        } else if (read.frames) {
#if HAS_HA_ASSIST_SATELLITE
            if (session.satellite) {
                if (!queue_satellite_audio(session, read.frames)) {
                    session.capture_failure.store(CaptureFailure::QueueFull, std::memory_order_release);
                    break;
                }
                continue;
            }
#endif
            pack_mono(output, session.pcm, read.frames, session.format.channels, HA_ASSIST_STEREO_CHANNEL);
            session.audio_queue.commit(static_cast<uint16_t>(read.frames));
        }
    }
    if (audio_input_capture_owned() && !audio_input_stop_capture())
        session.capture_failure.store(CaptureFailure::Stop, std::memory_order_release);
    session.capture_stopped = millis();
}

bool capture_command(Session& session, CaptureCommand command) {
    session.capture_command_done.store(false, std::memory_order_relaxed);
    session.capture_command.store(command, std::memory_order_release);
    while (!session.capture_command_done.load(std::memory_order_acquire)) {
        if (session.capture_job.done.load(std::memory_order_acquire)) return false;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return session.capture_command_ok;
}

void capture_error(Session& session) {
    switch (session.capture_failure.load(std::memory_order_acquire)) {
    case CaptureFailure::None: return;
    case CaptureFailure::Overrun:
        LOGW(TAG, "Microphone capture read failed: status=overrun");
        session.run.error = "Microphone capture failed.";
        return;
    case CaptureFailure::Driver:
        LOGW(TAG, "Microphone capture read failed: status=driver-error");
        session.run.error = "Microphone capture failed.";
        return;
    case CaptureFailure::QueueFull:
        session.run.error = "Microphone audio buffer filled. Check the Home Assistant connection.";
        return;
    case CaptureFailure::Timeout:
        session.run.error = "Listening timed out. Check speech detection in Home Assistant.";
        return;
    case CaptureFailure::Stop:
        session.run.error = "Microphone could not stop. Restart the device.";
        return;
    }
}

// Starts this session's capture worker and reserves the microphone without capturing.
bool reserve_mic(Session& session) {
    auto& run = session.run;
#if HAS_WAKE_WORD
    // A widget or button start can beat the detector's release of the microphone.
    wake_word_release_microphone(500);
#endif
    session.capture_job.run = capture_worker;
    session.capture_job.context = &session;
    if (!audio_input_submit_worker_job(&session.capture_job)) {
        run.error = audio_input_available() ? "Microphone busy or unavailable. Stop other capture and try again." :
            "Microphone unavailable.";
        return false;
    }
    session.mic_owned = true;
    if (!capture_command(session, CaptureCommand::Reserve)) {
        if (checkpoint(session))
            run.error = "Microphone busy or unavailable. Stop other capture and try again.";
        return false;
    }
    return true;
}

void release_mic(Session& session) {
    if (!session.mic_owned) return;
    session.capture_stop.store(true, std::memory_order_release);
    while (!session.capture_job.done.load(std::memory_order_acquire))
        vTaskDelay(pdMS_TO_TICKS(5));
    session.mic_owned = false;
    capture_error(session);
    if (session.capture_started) {
        LOGI(TAG, "Capture: rate=%u Hz channels=%u duration=%u ms frames_sent=%u timeouts=%u",
             (unsigned)session.format.sample_rate, (unsigned)session.format.channels,
             (unsigned)(session.capture_stopped - session.capture_started), (unsigned)session.frames_sent,
             (unsigned)session.read_timeouts);
        LOGI(TAG, "Capture timing: read_gap_max=%u ms read_max=%u ms socket_max=%u ms send_max=%u ms",
             (unsigned)session.max_read_gap_ms, (unsigned)session.max_read_ms,
             (unsigned)session.max_socket_ms, (unsigned)session.max_send_ms);
    }
}

#if HAS_AUDIO
bool audio_phase(uint32_t id, Phase phase) {
    Lock lock;
    return state->snapshot.session == id && state->snapshot.phase == phase;
}

bool preparing_audio(uint32_t id) { return audio_phase(id, Phase::Preparing); }
bool thinking_audio(uint32_t id) { return audio_phase(id, Phase::Thinking); }

bool cue_done = false;
void listening_cue_finished(uint32_t id) {
    Lock lock;
    if (state->snapshot.session == id && state->snapshot.phase == Phase::Preparing) cue_done = true;
}

// Keeps the active transport responsive while the worker waits.
using Service = void (*)(void* context);

bool wait_prepare(Session& session, Service service, void* context, bool (*waiting)(), uint32_t timeout) {
    const uint32_t started = millis();
    while (waiting() && millis() - started < timeout) {
        if (!checkpoint(session)) return false;
        service(context);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return checkpoint(session);
}

bool prepare_audio(Session& session, Service service, void* context) {
    const auto id = session.run.view.session;
#if HAS_SOUND_PLAYER
    const bool playing_music = audio_music_playing_or_interrupted();
#else
    constexpr bool playing_music = false;
#endif
    const bool listen_cue = session.run.view.options.listen_volume && audio_get_volume();
    if (!playing_music && !listen_cue) return true;
#if HAS_SOUND_PLAYER
    if (playing_music) {
        if (!audio_pause_music(preparing_audio, id)) {
            session.run.error = "Could not pause Music. Pause it before using HA Assist.";
            return false;
        }
        if (!wait_prepare(session, service, context, audio_music_playing_or_interrupted, 1800)) return false;
        if (audio_music_playing_or_interrupted()) {
            session.run.error = "Music is still playing. Pause it before using HA Assist.";
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(140)); // Let queued PCM clear even with listening cues disabled.
    }
#endif
    if (!checkpoint(session)) return false;
    if (listen_cue) {
        {
            Lock lock;
            cue_done = false;
        }
        if (audio_submit_tone("880:70 120", session.run.view.options.listen_volume, false,
                              preparing_audio, id, false, listening_cue_finished, AudioVolumeMode::RelativeToMaster)) {
            auto waiting = [] {
                Lock lock;
                return !cue_done;
            };
            if (!wait_prepare(session, service, context, waiting, 1600)) return false;
            if (waiting()) LOGW(TAG, "Listening cue did not finish in time");
        } else LOGW(TAG, "Listening cue was not queued");
    }
    return checkpoint(session) && !session.run.end_audio;
}

void update_thinking_cue(Session& session) {
    if (session.run.view.phase != Phase::Thinking || !session.run.view.options.thinking_volume ||
        session.run.ended || !audio_get_volume() || audio_is_playing()) return;
    const uint32_t now = millis();
    if (session.last_thinking_cue && now - session.last_thinking_cue < 1600) return;
    session.last_thinking_cue = now;
    if (!audio_submit_tone("520:50", session.run.view.options.thinking_volume, false,
                           thinking_audio, session.run.view.session, false, nullptr, AudioVolumeMode::RelativeToMaster))
        LOGW(TAG, "Thinking cue was not queued");
}
#endif

#if HAS_AUDIO && HAS_SOUND_PLAYER
// HTTPClient can wait indefinitely for a close-delimited body or a slow peer.
class ReplyClient : public WiFiClient {
public:
    explicit ReplyClient(Session& session) : session_(session) {}
    uint8_t connected() override { return checkpoint(session_) && WiFiClient::connected(); }
    int available() override { return checkpoint(session_) ? WiFiClient::available() : 0; }
    int read() override { return checkpoint(session_) ? WiFiClient::read() : -1; }
    int read(uint8_t* data, size_t size) override {
        return checkpoint(session_) ? WiFiClient::read(data, size) : -1;
    }
private:
    Session& session_;
};

class ReplySink : public Stream {
public:
    ReplySink(Session& session, uint8_t* buffer, size_t capacity)
        : session_(session), buffer_(buffer), capacity_(capacity) {}
    size_t used = 0;
    bool overflow = false;
    size_t write(uint8_t value) override { return write(&value, 1); }
    size_t write(const uint8_t* data, size_t size) override {
        if (!checkpoint(session_)) return 0;
        if (size > capacity_ - used) { overflow = true; return 0; }
        memcpy(buffer_ + used, data, size);
        used += size;
        return size;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}
private:
    Session& session_;
    uint8_t* buffer_;
    size_t capacity_;
};

bool reply_audio(uint32_t id) { return audio_phase(id, Phase::Answering); }

struct Playback {
    uint32_t started_at = 0;
    bool started = false;
    bool finished = false;
    bool complete = false;
};
Playback playback;

void playback_event(uint32_t id, AudioMp3Event event) {
    const uint32_t now = millis();
    Lock lock;
    if (state->snapshot.session != id || state->snapshot.phase != Phase::Answering) return;
    if (event == AudioMp3Event::Started) {
        playback.started = true;
        playback.started_at = now;
    } else {
        playback.finished = true;
        playback.complete = event == AudioMp3Event::Complete;
    }
}

// Network receive buffers live in internal RAM; draining them quickly while the
// LVGL task animates keeps the TCP receive window from filling.
class DownloadPriority {
public:
    DownloadPriority() : previous_(uxTaskPriorityGet(nullptr)) {
        if (previous_ <= LVGL_TASK_PRIORITY) vTaskPrioritySet(nullptr, LVGL_TASK_PRIORITY + 1);
    }
    ~DownloadPriority() { vTaskPrioritySet(nullptr, previous_); }
private:
    const UBaseType_t previous_;
};

const char* download_reply(Session& session, uint8_t*& buffer, size_t& size) {
    auto& run = session.run;
    const char* path = tts_path(run.tts_url);
    if (!path) return "Home Assistant returned a missing or unsafe speech URL.";
    if (run.tts_mime[0] && !mp3_mime(run.tts_mime)) return "Speech reply is not MP3.";

    DownloadPriority priority;
    ReplyClient client(session);
    HTTPClient http;
    http.setConnectTimeout(2500);
    http.setTimeout(1500);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http.setReuse(false);
    // Explicit host + path avoids logging the token-bearing URL in HTTPClient::beginInternal.
    if (!http.begin(client, session.settings.host, session.settings.port, path, false))
        return "Could not open the speech download.";
    const char* keys[] = {"Content-Type", "Content-Encoding"};
    http.collectHeaders(keys, 2);
    const int result = http.GET();
    if (!checkpoint(session)) return nullptr;
    if (result != HTTP_CODE_OK) return "Home Assistant speech download failed.";
    if (!mp3_mime(http.header("Content-Type").c_str())) return "Speech reply is not MP3.";
    const String encoding = http.header("Content-Encoding");
    if (encoding.length() && !encoding.equalsIgnoreCase("identity"))
        return "Unsupported speech download encoding.";
    const int expected = http.getSize();
    if (expected > static_cast<int>(tts_limit)) return "Speech reply exceeds 1 MiB.";
    if (expected == 0) return "Speech reply is empty.";
    const size_t capacity = expected > 0 ? static_cast<size_t>(expected) : tts_limit;
    buffer = static_cast<uint8_t*>(heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buffer) return "Not enough memory for the speech reply.";
    ReplySink sink(session, buffer, capacity);
    const int received = http.writeToStream(&sink);
    http.end();
    if (!checkpoint(session)) return nullptr;
    if (sink.overflow) return "Speech reply exceeds its download limit.";
    if (received <= 0 || static_cast<size_t>(received) != sink.used || (expected > 0 && received != expected))
        return "Speech download ended early.";
    Mp3Metadata metadata;
    const size_t prefix = sink.used < 64 * 1024 ? sink.used : 64 * 1024;
    if (!mp3_metadata_parse(buffer, prefix, sink.used, &metadata)) return "Invalid MP3 speech reply.";
    size = sink.used;
    return nullptr;
}

// Publishes playback start; returns true once playback has finished.
bool poll_playback(Session& session) {
    auto& run = session.run;
    Playback notice;
    {
        Lock lock;
        notice = playback;
    }
    if (notice.started && !run.view.playing) {
        run.view.awaiting_speech = false;
        run.view.playing = true;
        run.view.playback_started_at = notice.started_at;
        ++run.view.revision;
        publish(session);
        log_memory("playback started");
    }
    if (notice.finished && !notice.complete) run.speech_warning = "Speech playback failed or was interrupted.";
    return notice.finished;
}

void speak_reply(Session& session) {
    auto& run = session.run;
    if (!run.view.response[0] || !run.speak || run.speech_warning || !checkpoint(session)) return;
    if (!run.tts_finished) {
        run.speech_warning = "Home Assistant did not finish speech synthesis.";
        return;
    }
    run.view.phase = Phase::Answering;
    ++run.view.revision;
    publish(session);
    uint8_t* buffer = nullptr;
    size_t size = 0;
    log_memory("download start");
    run.speech_warning = download_reply(session, buffer, size);
    log_memory("download end");
    if (run.speech_warning || !size || !checkpoint(session)) {
        if (buffer) heap_caps_free(buffer);
        return;
    }
    {
        Lock lock;
        playback = {};
    }
    if (!audio_submit_mp3_buffer(buffer, size, run.view.options.reply_volume,
                                 reply_audio, run.view.session, playback_event)) {
        run.speech_warning = "Could not queue the speech reply.";
        return;
    }
    while (checkpoint(session) && !poll_playback(session)) vTaskDelay(pdMS_TO_TICKS(20));
}
#endif

void socket_service(void* context) { static_cast<AssistSocket*>(context)->loop(); }

void pipeline(DirectSession& session) {
    auto& run = session.run;
    if (session.settings.error) { run.error = session.settings.error; return; }
    if (WiFi.status() != WL_CONNECTED) { run.error = "Connect to Wi-Fi to use HA Assist."; return; }
    if (!checkpoint(session)) return;
    session.format = audio_input_format();
    if (!session.format.sample_rate || session.format.bits_per_sample != 16 ||
        (session.format.channels != 1 && session.format.channels != 2)) {
        run.error = "Microphone unavailable.";
        return;
    }
    AssistSocket socket(session);
    if (!socket.open()) {
        if (!run.error) run.error = "Could not connect to Home Assistant. Check its URL and Wi-Fi.";
        return;
    }
    bool started = false;
    while (checkpoint(session) && !run.finished(millis())) {
        const uint32_t socket_started = millis();
        socket.loop();
        const uint32_t socket_ms = millis() - socket_started;
        if (session.mic_owned && session.capture_started && socket_ms > session.max_socket_ms)
            session.max_socket_ms = socket_ms;
        if (!checkpoint(session) || run.speech_warning) break;
        if (session.mic_owned && session.capture_job.done.load(std::memory_order_acquire)) {
            if (session.capture_failure.load(std::memory_order_acquire) == CaptureFailure::None)
                run.error = "Microphone capture stopped unexpectedly.";
            break;
        }
        if (session.mic_owned && run.end_audio) {
            release_mic(session);
            if (!run.error && !run.ended && !socket.sendBIN(&run.handler, 1))
                run.error = "Could not end the Home Assistant audio stream.";
        }
        if (run.handler && !run.end_audio && !started) {
            started = true;
            if (!reserve_mic(session)) break;
#if HAS_AUDIO
            if (!prepare_audio(session, socket_service, &socket)) {
                if (run.end_audio && checkpoint(session)) continue;
                break;
            }
#endif
            if (!capture_command(session, CaptureCommand::Resume)) {
                if (checkpoint(session)) run.error = "Microphone could not resume.";
                break;
            }
            run.view.phase = Phase::Listening;
            ++run.view.revision;
            publish(session);
            log_memory("listening");
        }
        if (session.mic_owned && !run.error) {
            const uint16_t frames = session.audio_queue.pop(session.packet + 1);
            if (frames) {
                session.packet[0] = run.handler;
                const uint32_t send_started = millis();
                const bool sent = socket.sendBIN(session.packet, 1 + frames * 2);
                const uint32_t send_ms = millis() - send_started;
                if (send_ms > session.max_send_ms) session.max_send_ms = send_ms;
                if (sent) session.frames_sent += frames;
                else
                    run.error = "Could not send microphone audio to Home Assistant.";
            } else vTaskDelay(pdMS_TO_TICKS(1));
        } else {
#if HAS_AUDIO
            update_thinking_cue(session);
#endif
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    release_mic(session);
    if (!run.error && !session.abandoned && !run.intent_finished)
        run.error = "Home Assistant ended the run without a conversation result.";
}

#if HAS_HA_ASSIST_SATELLITE
constexpr uint32_t satellite_accept_timeout = 5000;
constexpr size_t satellite_stream_size = 64 * 1024;

void satellite_service(void* context) {
    auto& session = *static_cast<SatelliteSession*>(context);
    if (!ha_satellite_run_copy(session.progress)) return;
    auto& run = session.run;
    const auto revision = run.view.revision;
    const auto phase = run.view.phase;
    merge_satellite(run, session.progress);
    if (run.view.revision != revision) publish(session);
    if (run.view.phase != phase)
        log_memory(run.view.phase == Phase::Thinking ? "thinking" : "answering");
}

void satellite_pipeline(SatelliteSession& session) {
    auto& run = session.run;
    if (session.settings.error) { run.error = session.settings.error; return; }
    if (WiFi.status() != WL_CONNECTED) { run.error = "Connect to Wi-Fi to use HA Assist."; return; }
    if (!checkpoint(session)) return;
    session.format = audio_input_format();
    if (session.format.bits_per_sample != 16 || (session.format.channels != 1 && session.format.channels != 2) ||
        !session.capture.decimator.init(session.format.sample_rate)) {
        run.error = "Microphone unavailable.";
        return;
    }
    session.satellite = &session.capture;
    if (const char* error = ha_satellite_run_begin(session.conversation[0] ? session.conversation : nullptr,
                                                   run.speak)) {
        run.error = error;
        return;
    }
    session.begun = true;
    if (!reserve_mic(session) || !prepare_audio(session, satellite_service, &session)) return;
    // HA clears its audio queue when it accepts the run, so audio waits for acceptance.
    const uint32_t requested = millis();
    while (checkpoint(session) && !run.acknowledged) {
        satellite_service(&session);
        if (run.acknowledged || run.error) break;
        if (millis() - requested >= satellite_accept_timeout) {
            run.error = "Home Assistant did not accept the satellite run.";
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!run.acknowledged || !checkpoint(session)) return;
    if (!capture_command(session, CaptureCommand::Resume)) {
        if (checkpoint(session)) run.error = "Microphone could not resume.";
        return;
    }
    if (run.view.phase == Phase::Preparing) {
        run.view.phase = Phase::Listening;
        ++run.view.revision;
        publish(session);
    }
    log_memory("listening");
    while (checkpoint(session) && !run.finished(millis())) {
        satellite_service(&session);
        if (!checkpoint(session) || run.speech_warning) break;
        if (session.mic_owned && session.capture_job.done.load(std::memory_order_acquire)) {
            if (session.capture_failure.load(std::memory_order_acquire) == CaptureFailure::None)
                run.error = "Microphone capture stopped unexpectedly.";
            break;
        }
        if (session.mic_owned && run.end_audio) {
            release_mic(session);
            if (!run.error && !run.ended && !ha_satellite_end_audio())
                run.error = "Could not end the Home Assistant audio stream.";
        }
        // Stream the reply while HA finishes the run; early TTS URLs arrive before intent-end.
        if (!session.mic_owned && run.speak && session.progress.reply_url()) break;
        if (session.mic_owned && !run.error) {
            const uint16_t frames = session.audio_queue.pop(session.packet);
            if (frames) {
                const uint32_t send_started = millis();
                const bool sent = ha_satellite_send_audio(session.packet, frames * 2);
                const uint32_t send_ms = millis() - send_started;
                if (send_ms > session.max_send_ms) session.max_send_ms = send_ms;
                if (sent) session.frames_sent += frames;
                else run.error = "Could not send microphone audio to Home Assistant.";
            } else vTaskDelay(pdMS_TO_TICKS(1));
        } else {
            update_thinking_cue(session);
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    release_mic(session);
}

// Network-to-audio backpressure: waits for ring space while keeping HA events current.
class SatelliteReplySink : public Stream {
public:
    SatelliteReplySink(SatelliteSession& session, AudioByteStream& stream) : session_(session), stream_(stream) {}
    bool closed = false;
    size_t write(uint8_t value) override { return write(&value, 1); }
    size_t write(const uint8_t* data, size_t size) override {
        size_t written = 0;
        while (written < size && checkpoint(session_)) {
            const size_t count = stream_.write(data + written, size - written);
            written += count;
            if (count) continue;
            if (stream_.consumer_closed()) {
                closed = true;
                break;
            }
            pump();
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        pump();
        return written;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}

private:
    void pump() {
        satellite_service(&session_);
        poll_playback(session_);
        if (session_.run.view.playing) ha_satellite_set_playing(true);
    }
    SatelliteSession& session_;
    AudioByteStream& stream_;
};

const char* stream_reply(SatelliteSession& session, AudioByteStream& stream, const char* path) {
    DownloadPriority priority;
    ReplyClient client(session);
    HTTPClient http;
    http.setConnectTimeout(2500);
    http.setTimeout(1500);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http.setReuse(false);
    if (!http.begin(client, session.settings.host, session.settings.port, path, false))
        return "Could not open the speech download.";
    const char* keys[] = {"Content-Type", "Content-Encoding"};
    http.collectHeaders(keys, 2);
    const int result = http.GET();
    if (!checkpoint(session)) return nullptr;
    if (result != HTTP_CODE_OK) return "Home Assistant speech download failed.";
    if (!mp3_mime(http.header("Content-Type").c_str())) return "Speech reply is not MP3.";
    const String encoding = http.header("Content-Encoding");
    if (encoding.length() && !encoding.equalsIgnoreCase("identity")) return "Unsupported speech download encoding.";
    SatelliteReplySink sink(session, stream);
    const int received = http.writeToStream(&sink);
    http.end();
    if (!checkpoint(session) || sink.closed) return nullptr; // Playback reports its own outcome.
    return received > 0 ? nullptr : "Speech download ended early.";
}

void speak_satellite_reply(SatelliteSession& session) {
    auto& run = session.run;
    if (!run.speak || run.speech_warning || !checkpoint(session)) return;
    const char* url = session.progress.reply_url();
    if (!url) {
        if (run.view.response[0])
            run.speech_warning = run.tts_finished ? "Home Assistant returned no speech URL." :
                "Home Assistant did not finish speech synthesis.";
        return;
    }
    char path[sizeof(session.progress.tts_url)];
    const char* media = satellite_media_path(url, session.settings.host, session.settings.port);
    if (!media) {
        LOGW(TAG, "Rejected a speech URL outside the configured Home Assistant HTTP origin");
        run.speech_warning = "Speech URL is not on the configured Home Assistant URL. Check HA network settings.";
        return;
    }
    strlcpy(path, media, sizeof(path));
    if (run.view.phase != Phase::Answering) {
        run.view.phase = Phase::Answering;
        ++run.view.revision;
        publish(session);
    }
    AudioByteStream* stream = AudioByteStream::create(satellite_stream_size);
    if (!stream) {
        run.speech_warning = "Not enough memory for the speech reply.";
        return;
    }
    {
        Lock lock;
        playback = {};
    }
    if (!audio_submit_mp3_stream(stream, run.view.options.reply_volume, reply_audio, run.view.session,
                                 playback_event)) {
        stream->release();
        run.speech_warning = "Could not queue the speech reply.";
        return;
    }
    log_memory("stream start");
    const char* warning = stream_reply(session, *stream, path);
    if (warning) stream->abort();
    else stream->finish();
    stream->release();
    log_memory("stream end");
    while (checkpoint(session)) {
        satellite_service(&session);
        if (poll_playback(session)) break;
        if (run.view.playing) ha_satellite_set_playing(true);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (warning && !run.speech_warning) run.speech_warning = warning;
    ha_satellite_set_playing(false);
}

void finish_satellite(SatelliteSession& session) {
    auto& run = session.run;
    while (!run.error && !session.abandoned && !run.ended && checkpoint(session)) {
        satellite_service(&session);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!run.error && !session.abandoned && !run.intent_finished)
        run.error = "Home Assistant ended the run without a conversation result.";
    if (!session.begun) return;
    const bool abort = session.abandoned || !run.ended;
    if (!abort) ha_satellite_announce_finished(!run.error && !run.speech_warning);
    ha_satellite_run_end(abort);
}

void satellite_session(SatelliteSession& session) {
    satellite_pipeline(session);
    // Early pipeline exits can leave capture running; it must stop before the session is freed.
    release_mic(session);
    if (!session.run.error && !session.abandoned) speak_satellite_reply(session);
    finish_satellite(session);
}
#endif

void finish(Session& session) {
    auto& run = session.run;
    const uint32_t now = millis();
    if (ota_activity_is_busy() || ota_activity_epoch() != session.epoch) session.abandoned = true;
    if (!session.abandoned && run.error) LOGW(TAG, "%s", run.error);
    if (!session.abandoned && run.speech_warning) LOGW(TAG, "%s", run.speech_warning);
    log_memory("finished");
    Lock lock;
    if (session_current_locked(session)) {
        if (session.abandoned) set_phase_locked(Phase::Idle, "", now);
        else {
            if (run.intent_finished && !run.error) {
#if HAS_HA_ASSIST_SATELLITE
                if (session.satellite) state->satellite_context.remember(run.conversation_id, now);
                else
#endif
                state->context.remember(run.conversation_id, now);
            }
            run.view.phase = run.error ? Phase::Error : run.view.response[0] ? Phase::Complete : Phase::Idle;
            run.view.completed_at = now;
            run.view.awaiting_speech = run.view.playing = false;
            ++run.view.revision;
            if (const char* message = run.error ? run.error : run.speech_warning)
                strlcpy(run.view.message, message, sizeof(run.view.message));
            state->snapshot = run.view;
        }
    }
    occupied = false;
}

#if HAS_HA_ASSIST_SATELLITE
bool satellite_mode() { return ha_satellite_selected(); }
#else
constexpr bool satellite_mode() { return false; }
#endif

Session* create_session() {
#if HAS_HA_ASSIST_SATELLITE
    if (satellite_mode()) {
        void* memory = heap_caps_malloc(sizeof(SatelliteSession), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        return memory ? new (memory) SatelliteSession : nullptr;
    }
#endif
    void* memory = heap_caps_malloc(sizeof(DirectSession), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return memory ? new (memory) DirectSession : nullptr;
}

void destroy_session(Session* session) {
#if HAS_HA_ASSIST_SATELLITE
    if (satellite_mode()) static_cast<SatelliteSession*>(session)->~SatelliteSession();
    else
#endif
    static_cast<DirectSession*>(session)->~DirectSession();
    heap_caps_free(session);
}

void worker(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        {
            Lock lock;
            if (!pending) continue;
        }
        Session* session = create_session();
        if (!session) {
            LOGE(TAG, "Could not allocate Assist session");
            const uint32_t now = millis();
            Lock lock;
            if (pending) set_phase_locked(Phase::Error, "Not enough memory for HA Assist.", now);
            pending = occupied = false;
            continue;
        }
        bool admitted = false;
        const uint32_t now = millis();
        {
            Lock lock;
            if (pending) {
                pending = false;
                admitted = true;
                session->run.view = state->snapshot;
#if HAS_AUDIO && HAS_SOUND_PLAYER
                session->run.speak = state->snapshot.options.reply_volume > 0;
#endif
                session->settings = state->settings;
                session->epoch = queued_epoch;
                session->queued_at = queued_at;
#if HAS_HA_ASSIST_SATELLITE
                // HA selects the Satellite pipeline, so Direct pipeline IDs do not scope its context.
                Context& context = satellite_mode() ? state->satellite_context : state->context;
                const char* scope = satellite_mode() ? "" : session->run.view.options.pipeline_id;
#else
                Context& context = state->context;
                const char* scope = session->run.view.options.pipeline_id;
#endif
                if (const char* prior = context.recent(now, scope)) strcpy(session->conversation, prior);
            }
        }
        if (admitted) {
            LOGI(TAG, "Session started");
            log_memory("session start");
#if HAS_HA_ASSIST_SATELLITE
            if (satellite_mode()) {
                satellite_session(*static_cast<SatelliteSession*>(session));
            } else
#endif
            {
                pipeline(*static_cast<DirectSession*>(session));
#if HAS_AUDIO && HAS_SOUND_PLAYER
                if (!session->run.error && !session->abandoned) speak_reply(*session);
#endif
            }
            if (!session->run.error && !session->abandoned) checkpoint(*session);
            finish(*session);
        }
        destroy_session(session);
    }
}
} // namespace

void ha_assist_configure(const char* url, const char* token) {
    if (!ready.load(std::memory_order_acquire)) return;
    Settings next;
#if HAS_HA_ASSIST_SATELLITE
    // Satellite mode uses the URL only for media replies; HA authenticates over the native API.
    const bool need_token = !ha_satellite_selected();
    if (!need_token) next.error = "Set the Home Assistant URL first.";
#else
    constexpr bool need_token = true;
#endif
    if (url && url[0] && (!need_token || (token && token[0]))) {
        next.error = strncmp(url, "http://", 7)
            ? "HA Assist requires local HTTP. HTTPS is not downgraded."
            : ha_parse_http_origin(url, next.host, next.port);
        if (!next.error && need_token) strlcpy(next.token, token, sizeof(next.token));
    }
    const uint32_t now = millis();
    Lock lock;
    auto& settings = state->settings;
    if (settings.error == next.error && !strcmp(settings.host, next.host) &&
        !strcmp(settings.token, next.token) && settings.port == next.port) return;
    next.revision = settings.revision + 1;
    settings = next;
    state->context = {};
#if HAS_HA_ASSIST_SATELLITE
    state->satellite_context = {};
#endif
    if (pending) pending = occupied = false;
    set_phase_locked(Phase::Idle, "", now);
}

void ha_assist_init(const char* url, const char* token) {
    if (ready.load(std::memory_order_acquire)) return;
    mutex = xSemaphoreCreateMutexStatic(&mutex_storage);
    void* memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mutex || !memory) {
        LOGE(TAG, "Initialization failed");
        heap_caps_free(memory);
        return;
    }
    state = new (memory) State;
    ready.store(true, std::memory_order_release);
    ha_assist_configure(url, token);
}

bool ha_assist_start(HaAssistOptions options) {
    if (options.listen_volume > HA_ASSIST_MAX_VOLUME || options.thinking_volume > HA_ASSIST_MAX_VOLUME ||
        options.reply_volume > HA_ASSIST_MAX_VOLUME) {
        LOGW(TAG, "Assist volumes must be 0 to %u", static_cast<unsigned>(HA_ASSIST_MAX_VOLUME));
        return false;
    }
    if (!ready.load(std::memory_order_acquire)) return false;
    const uint32_t epoch = ota_activity_epoch();
    const bool busy = ota_activity_is_busy();
    const uint32_t now = millis();
    Lock lock;
    auto& snapshot = state->snapshot;
    if (occupied) {
        if (!ha_assist_active(snapshot.phase))
            set_phase_locked(Phase::Error, "Previous session is still stopping. Try again.", now);
        return false;
    }
    if (!++next_session) ++next_session;
    snapshot.session = next_session;
    snapshot.options = options;
    if (busy) {
        set_phase_locked(Phase::Error, "Device busy. Try again after the update or restart.", now);
        return false;
    }
    queued_at = now;
    queued_epoch = epoch;
    pending = occupied = true;
    set_phase_locked(Phase::Preparing, "", now);
    return true;
}

void ha_assist_cancel() {
    if (!ready.load(std::memory_order_acquire)) return;
    const uint32_t now = millis();
    Lock lock;
    if (!ha_assist_active(state->snapshot.phase)) return;
    if (pending) pending = occupied = false;
    set_phase_locked(Phase::Idle, "", now);
}

bool ha_assist_is_active() {
    if (!ready.load(std::memory_order_acquire)) return false;
    Lock lock;
    return ha_assist_active(state->snapshot.phase);
}

bool ha_assist_uses_ha_pipeline() { return satellite_mode(); }

bool ha_assist_toggle(HaAssistOptions options) {
    if (!ha_assist_is_active()) return ha_assist_start(options);
    ha_assist_cancel();
    return true;
}

void ha_assist_display_refresh() {
    if (!ready.load(std::memory_order_acquire)) return;
    const uint32_t now = millis();
    Lock lock;
    const auto& shared = state->snapshot;
    if ((shared.phase == Phase::Complete || shared.phase == Phase::Error) &&
        now - shared.completed_at >= HA_ASSIST_RESULT_RETENTION_MS)
        set_phase_locked(Phase::Idle, "", now);
    // Every published change bumps the revision, so unchanged frames skip the copy.
    auto& display = state->display;
    if (display.session != shared.session || display.revision != shared.revision) display = shared;
}

const HaAssistSnapshot& ha_assist_display_state() {
    return ready.load(std::memory_order_acquire) ? state->display : idle_snapshot;
}

void ha_assist_service_loop() {
    if (!ready.load(std::memory_order_acquire)) return;
    {
        Lock lock;
        if (!pending) return;
    }
    if (!task && !rtos_create_task_psram_stack(worker, "ha_assist", 8192, nullptr, 1, &task, &task_storage)) {
        LOGE(TAG, "Could not start Assist worker");
        const uint32_t now = millis();
        Lock lock;
        if (pending) set_phase_locked(Phase::Error, "Could not start HA Assist.", now);
        pending = occupied = false;
        return;
    }
    xTaskNotifyGive(task);
}
#endif
