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
#include <initializer_list>
#include <new>
#if HAS_AUDIO && HAS_SOUND_PLAYER
#include "audio_byte_stream.h"
#include <HTTPClient.h>
#endif
#if HAS_WAKE_WORD
#include "wake_word.h"
#endif
#if HAS_HA_ASSIST_SATELLITE
#include "audio_decimator.h"
#include "ha_media_player.h"
#include "ha_satellite.h"
#include "ha_satellite_proto.h"
#endif

namespace {
using namespace ha_assist_pipeline;
using Phase = HaAssistPhase;
constexpr const char* TAG = "HA Assist";
constexpr size_t message_limit = 15 * 1024;
constexpr size_t frames_per_read = HaAssistAudioQueue::frames_per_block;
static_assert(WEBSOCKETS_MAX_DATA_SIZE == message_limit, "Review Assist frame budget");
// Keeps the active transport responsive while the worker waits.
using Service = void (*)(void* context);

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
    uint8_t packet[1 + frames_per_read * 2]; // PCM starts at packet + 1; Direct sends its handler ID first.
#if HAS_HA_ASSIST_SATELLITE
    struct SatelliteCapture* satellite = nullptr; // Set only for native API sessions.
    uint32_t announcement_id = 0;
#endif
};

// Direct websocket buffers, allocated only for Direct mode sessions.
struct DirectSession : Session {
    char message[message_limit + 1];
    HaLiveMessage frame{message, message_limit};
    BoundedPsramJsonAllocator json{64 * 1024};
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
    ha_satellite_proto::Announcement announcement;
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
    ha_satellite_proto::Announcement pending_announcement;
    uint32_t pending_announcement_id = 0;
    bool microphone_release_failed = false;
#endif
};
constexpr HaAssistSnapshot idle_snapshot{};
std::atomic<bool> ready{false};
State* state = nullptr; // Published by ha_assist_init() before ready; never freed.
bool pending = false;
bool occupied = false;
bool running = false;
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
    if (phase == Phase::Idle) snapshot.source = HaAssistSource::None;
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
#if HAS_HA_ASSIST_SATELLITE
    if (!session.abandoned && session.announcement_id &&
        !ha_satellite_announcement_current(session.announcement_id)) session.abandoned = true;
#endif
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
#if HAS_HA_ASSIST_SATELLITE
    const bool stop_failed = session.capture_failure.load(std::memory_order_acquire) == CaptureFailure::Stop;
    if (stop_failed)
        LOGE(TAG, "Microphone could not stop");
    {
        Lock lock;
        state->microphone_release_failed = stop_failed;
    }
#endif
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
#if HAS_HA_ASSIST_SATELLITE
        if (run.view.source == HaAssistSource::Announcement) ha_satellite_set_playing(true);
#endif
        log_memory("playback started");
    }
    if (notice.finished && !notice.complete) run.speech_warning = "Speech playback failed or was interrupted.";
    return notice.finished;
}

constexpr size_t reply_stream_size = 64 * 1024;

// Writes the reply body into playback; a full ring waits while `service` keeps the connection current.
class ReplySink : public Stream {
public:
    ReplySink(Session& session, AudioByteStream& stream, Service service, void* context)
        : session_(session), stream_(stream), service_(service), context_(context) {}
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
        poll_playback(session_);
        if (service_) service_(context_);
    }
    Session& session_;
    AudioByteStream& stream_;
    Service service_;
    void* context_;
};

const char* download_reply(Session& session, AudioByteStream& stream, const char* path, Service service,
                           void* context) {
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
    bool satellite_announcement = false;
#if HAS_HA_ASSIST_SATELLITE
    satellite_announcement = session.announcement_id != 0;
#endif
    if (!mp3_http_mime(http.header("Content-Type").c_str(), path, satellite_announcement))
        return "Speech reply is not MP3.";
    const String encoding = http.header("Content-Encoding");
    if (encoding.length() && !encoding.equalsIgnoreCase("identity")) return "Unsupported speech download encoding.";
    const int expected = http.getSize();
    if (expected == 0) return "Speech reply is empty.";
    ReplySink sink(session, stream, service, context);
    const int received = http.writeToStream(&sink);
    http.end();
    if (!checkpoint(session) || sink.closed) return nullptr; // Playback reports its own outcome.
    if (received <= 0 || (expected > 0 && received != expected)) return "Speech download ended early.";
    return nullptr;
}

// Plays a reply from the configured HA origin while it downloads. `service` may be null.
void play_reply(Session& session, const char* path, Service service, void* context) {
    auto& run = session.run;
    if (run.view.phase != Phase::Answering) {
        run.view.phase = Phase::Answering;
        ++run.view.revision;
        publish(session);
    }
    AudioByteStream* stream = AudioByteStream::create(reply_stream_size);
    if (!stream) {
        run.speech_warning = "Not enough memory for the speech reply.";
        return;
    }
    {
        Lock lock;
        playback = {};
    }
    if (!audio_submit_mp3_stream(stream, run.view.options.reply_volume, reply_audio, run.view.session,
                                 playback_event, false,
                                 run.view.source == HaAssistSource::Announcement)) {
        stream->release();
        run.speech_warning = "Could not queue the speech reply.";
        return;
    }
    log_memory("download start");
    const char* warning = download_reply(session, *stream, path, service, context);
    if (warning) stream->abort();
    else stream->finish();
    stream->release();
    log_memory("download end");
    while (checkpoint(session) && !poll_playback(session)) {
        if (service) service(context);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    // A failed download aborts playback; its reason is more useful than the resulting playback failure.
    if (warning) run.speech_warning = warning;
#if HAS_HA_ASSIST_SATELLITE
    if (run.view.source == HaAssistSource::Announcement) ha_satellite_set_playing(false);
#endif
    if (run.view.playing) {
        run.view.playing = false;
        ++run.view.revision;
        publish(session);
    }
}

void speak_reply(Session& session) {
    auto& run = session.run;
    if (!run.view.response[0] || !run.speak || run.speech_warning || !checkpoint(session)) return;
    if (!run.tts_finished) {
        run.speech_warning = "Home Assistant did not finish speech synthesis.";
        return;
    }
    const char* path = tts_path(run.tts_url);
    if (!path) run.speech_warning = "Home Assistant returned a missing or unsafe speech URL.";
    else if (run.tts_mime[0] && !mp3_mime(run.tts_mime)) run.speech_warning = "Speech reply is not MP3.";
    else play_reply(session, path, nullptr, nullptr);
}
#endif

// Connection-specific steps of the shared capture loop.
struct CaptureLink {
    Service service;                                         // Advances the connection and run events.
    bool (*send)(void* context, uint8_t* packet, uint16_t frames); // PCM starts at packet + 1.
    bool (*end)(void* context);
    bool (*done)(void* context);                             // Optional early exit; may be null.
    void* context;
};

// Resumes capture and shows Listening; false when the microphone could not resume.
bool start_listening(Session& session) {
    auto& run = session.run;
    if (!capture_command(session, CaptureCommand::Resume)) {
        if (checkpoint(session)) run.error = "Microphone could not resume.";
        return false;
    }
    if (run.view.phase == Phase::Preparing) {
        run.view.phase = Phase::Listening;
        ++run.view.revision;
        publish(session);
    }
    log_memory("listening");
    return true;
}

// Sends captured audio and services the connection until the run finishes; always releases the microphone.
void stream_capture(Session& session, const CaptureLink& link) {
    auto& run = session.run;
    while (checkpoint(session) && !run.finished(millis())) {
        const uint32_t service_started = millis();
        link.service(link.context);
        const uint32_t service_ms = millis() - service_started;
        if (session.mic_owned && session.capture_started && service_ms > session.max_socket_ms)
            session.max_socket_ms = service_ms;
        if (!checkpoint(session) || run.speech_warning) break;
        if (session.mic_owned && session.capture_job.done.load(std::memory_order_acquire)) {
            if (session.capture_failure.load(std::memory_order_acquire) == CaptureFailure::None)
                run.error = "Microphone capture stopped unexpectedly.";
            break;
        }
        if (session.mic_owned && run.end_audio) {
            release_mic(session);
            if (!run.error && !run.ended && !link.end(link.context))
                run.error = "Could not end the Home Assistant audio stream.";
        }
        if (link.done && link.done(link.context)) break;
        if (session.mic_owned && !run.error) {
            const uint16_t frames = session.audio_queue.pop(session.packet + 1);
            if (frames) {
                const uint32_t send_started = millis();
                const bool sent = link.send(link.context, session.packet, frames);
                const uint32_t send_ms = millis() - send_started;
                if (send_ms > session.max_send_ms) session.max_send_ms = send_ms;
                if (sent) session.frames_sent += frames;
                else run.error = "Could not send microphone audio to Home Assistant.";
            } else vTaskDelay(pdMS_TO_TICKS(1));
        } else {
#if HAS_AUDIO
            update_thinking_cue(session);
#endif
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    release_mic(session);
}

struct DirectLink {
    AssistSocket& socket;
    const Run& run;
};

void socket_service(void* context) { static_cast<AssistSocket*>(context)->loop(); }
void direct_service(void* context) { static_cast<DirectLink*>(context)->socket.loop(); }

bool direct_send(void* context, uint8_t* packet, uint16_t frames) {
    auto& link = *static_cast<DirectLink*>(context);
    packet[0] = link.run.handler;
    return link.socket.sendBIN(packet, 1 + frames * 2);
}

bool direct_end(void* context) {
    auto& link = *static_cast<DirectLink*>(context);
    uint8_t handler = link.run.handler;
    return link.socket.sendBIN(&handler, 1);
}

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
    // HA assigns the audio handler when its run starts; the microphone waits for it.
    while (checkpoint(session) && !run.finished(millis()) && !run.speech_warning && !run.handler && !run.end_audio) {
        socket.loop();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    bool stream = true;
    if (run.handler && !run.end_audio && checkpoint(session) && !run.speech_warning) {
        stream = reserve_mic(session);
        bool cued = stream;
#if HAS_AUDIO
        cued = cued && prepare_audio(session, socket_service, &socket);
#endif
        if (cued) stream = start_listening(session);
        // HA can end the audio during the cue; the loop still finishes the run.
        else if (stream) stream = run.end_audio && checkpoint(session);
    }
    DirectLink direct{socket, run};
    if (stream) stream_capture(session, {direct_service, direct_send, direct_end, nullptr, &direct});
    release_mic(session);
    if (!run.error && !session.abandoned && !run.intent_finished)
        run.error = "Home Assistant ended the run without a conversation result.";
}

#if HAS_HA_ASSIST_SATELLITE
constexpr uint32_t satellite_accept_timeout = 5000;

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

bool satellite_send(void*, uint8_t* packet, uint16_t frames) { return ha_satellite_send_audio(packet + 1, frames * 2); }
bool satellite_end(void*) { return ha_satellite_end_audio(); }

// Stream the reply while HA finishes the run; early TTS URLs arrive before intent-end.
bool satellite_reply_ready(void* context) {
    auto& session = *static_cast<SatelliteSession*>(context);
    return !session.mic_owned && session.run.speak && session.progress.reply_url();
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
    if ((!session.mic_owned && !reserve_mic(session)) || !prepare_audio(session, satellite_service, &session)) return;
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
    if (!run.acknowledged || !checkpoint(session) || !start_listening(session)) return;
    stream_capture(session, {satellite_service, satellite_send, satellite_end, satellite_reply_ready, &session});
}

void satellite_reply_service(void* context) {
    auto& session = *static_cast<SatelliteSession*>(context);
    satellite_service(&session);
    if (session.run.view.playing) ha_satellite_set_playing(true);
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
    play_reply(session, path, satellite_reply_service, &session);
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

void announcement_session(SatelliteSession& session) {
    auto& run = session.run;
    const auto& request = session.announcement;
    if (session.settings.error) run.error = session.settings.error;
    else if (checkpoint(session)) {
        for (const char* url : {request.preannounce_media_id, request.media_id}) {
            if (!url[0] || !checkpoint(session) || run.speech_warning) continue;
            const char* path = satellite_media_path(url, session.settings.host, session.settings.port);
            if (!path) {
                run.speech_warning = "Announcement URL is not on the configured Home Assistant URL.";
                break;
            }
            play_reply(session, path, nullptr, nullptr);
        }
    }
    const bool played = checkpoint(session) && !run.error && !run.speech_warning;
    if (!played && !run.error && run.speech_warning) run.error = run.speech_warning;
    if (!played || !request.start_conversation) {
        ha_satellite_complete_announcement(session.announcement_id, played);
        session.announcement_id = 0;
        return;
    }
    session.queued_at = millis();
    if (!reserve_mic(session) || !checkpoint(session)) {
        release_mic(session);
        ha_satellite_complete_announcement(session.announcement_id, false);
        session.announcement_id = 0;
        return;
    }
    if (!ha_satellite_complete_announcement(session.announcement_id, true)) {
        if (checkpoint(session)) run.error = "Could not report announcement completion to Home Assistant.";
        session.announcement_id = 0;
        release_mic(session);
        return;
    }
    session.announcement_id = 0;
    session.conversation[0] = '\0';
    run.view.phase = Phase::Preparing;
    run.view.source = HaAssistSource::Conversation;
    run.view.response[0] = '\0';
    run.view.playing = false;
    run.view.options.listen_volume = 0;
    ++run.view.revision;
    publish(session);
    run.speak = true;
    satellite_session(session);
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
            if (run.view.phase == Phase::Idle) run.view.source = HaAssistSource::None;
            run.view.completed_at = now;
            run.view.awaiting_speech = run.view.playing = false;
            ++run.view.revision;
            if (const char* message = run.error ? run.error : run.speech_warning)
                strlcpy(run.view.message, message, sizeof(run.view.message));
            state->snapshot = run.view;
        }
    }
    running = false;
    occupied = pending;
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
            uint32_t failed_announcement = 0;
            {
                Lock lock;
                if (pending) set_phase_locked(Phase::Error, "Not enough memory for HA Assist.", now);
#if HAS_HA_ASSIST_SATELLITE
                failed_announcement = state->pending_announcement_id;
                state->pending_announcement_id = 0;
#endif
                pending = occupied = false;
            }
#if HAS_HA_ASSIST_SATELLITE
            if (failed_announcement) ha_satellite_complete_announcement(failed_announcement, false);
#else
            (void)failed_announcement;
#endif
            continue;
        }
        bool admitted = false;
        const uint32_t now = millis();
        {
            Lock lock;
            if (pending) {
                pending = false;
                admitted = true;
                running = true;
                session->run.view = state->snapshot;
#if HAS_AUDIO && HAS_SOUND_PLAYER
                session->run.speak = state->snapshot.options.reply_volume > 0;
#endif
                session->settings = state->settings;
                session->epoch = queued_epoch;
                session->queued_at = queued_at;
#if HAS_HA_ASSIST_SATELLITE
                if (satellite_mode()) {
                    auto& satellite = *static_cast<SatelliteSession*>(session);
                    satellite.announcement_id = state->pending_announcement_id;
                    if (satellite.announcement_id) satellite.announcement = state->pending_announcement;
                    if (satellite.announcement_id && state->microphone_release_failed)
                        session->run.error = "Microphone could not stop. Restart the device.";
                    state->pending_announcement_id = 0;
                }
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
                auto& satellite = *static_cast<SatelliteSession*>(session);
                if (satellite.announcement_id && session->run.error) {
                    ha_satellite_complete_announcement(satellite.announcement_id, false);
                    satellite.announcement_id = 0;
                } else if (satellite.announcement_id) announcement_session(satellite);
                else satellite_session(satellite);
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
    uint32_t cancelled_announcement = 0;
    {
        Lock lock;
        auto& settings = state->settings;
        if (settings.error == next.error && !strcmp(settings.host, next.host) &&
            !strcmp(settings.token, next.token) && settings.port == next.port) return;
        next.revision = settings.revision + 1;
        settings = next;
        state->context = {};
#if HAS_HA_ASSIST_SATELLITE
        state->satellite_context = {};
        if (pending) {
            cancelled_announcement = state->pending_announcement_id;
            state->pending_announcement_id = 0;
        }
#endif
        if (pending) { pending = false; occupied = running; }
        set_phase_locked(Phase::Idle, "", now);
    }
#if HAS_HA_ASSIST_SATELLITE
    ha_media_player_stop();
    if (cancelled_announcement) ha_satellite_complete_announcement(cancelled_announcement, false);
#else
    (void)cancelled_announcement;
#endif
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
#if HAS_HA_ASSIST_SATELLITE
    const char* satellite_error = nullptr;
    if (satellite_mode()) {
        satellite_error = WiFi.status() == WL_CONNECTED ? ha_satellite_unavailable_reason() :
            "Connect to Wi-Fi to use HA Assist.";
        if (!satellite_error && !audio_input_available()) satellite_error = "Microphone unavailable.";
    }
#endif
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
    snapshot.source = HaAssistSource::Conversation;
    if (busy) {
        set_phase_locked(Phase::Error, "Device busy. Try again after the update or restart.", now);
        return false;
    }
#if HAS_HA_ASSIST_SATELLITE
    if (satellite_mode() && (satellite_error || state->settings.error)) {
        const char* error = state->settings.error ? state->settings.error : satellite_error;
        set_phase_locked(Phase::Error, error, now);
        LOGW(TAG, "%s", error);
        return false;
    }
#endif
    queued_at = now;
    queued_epoch = epoch;
    pending = occupied = true;
    set_phase_locked(Phase::Preparing, "", now);
#if HAS_HA_ASSIST_SATELLITE
    ha_media_player_stop();
#endif
    return true;
}

#if HAS_HA_ASSIST_SATELLITE
bool ha_assist_media_origin(char* host, size_t capacity, uint16_t& port, uint32_t& revision) {
    if (!host || !capacity || !ready.load(std::memory_order_acquire)) return false;
    Lock lock;
    const Settings& settings = state->settings;
    if (settings.error || strlen(settings.host) >= capacity) return false;
    strcpy(host, settings.host);
    port = settings.port;
    revision = settings.revision;
    return true;
}

bool ha_assist_media_origin_current(uint32_t revision) {
    if (!ready.load(std::memory_order_acquire)) return false;
    Lock lock;
    return !state->settings.error && state->settings.revision == revision;
}

bool ha_assist_preempt_for_media(uint32_t generation) {
    if (!ready.load(std::memory_order_acquire)) return false;
    const uint32_t now = millis();
    bool wait_for_worker = false;
    {
        Lock lock;
        if (ha_media_player_generation() != generation) return false;
        if (ha_assist_active(state->snapshot.phase)) {
            if (state->snapshot.source != HaAssistSource::Conversation) return false;
            if (pending) {
                pending = false;
                occupied = running;
            }
            set_phase_locked(Phase::Idle, "", now);
        }
        wait_for_worker = running;
    }
    while (wait_for_worker) {
        if (ha_media_player_generation() != generation || ota_activity_is_busy() ||
            WiFi.status() != WL_CONNECTED) return false;
        {
            Lock lock;
            if (!running) return !state->microphone_release_failed;
        }
        if (millis() - now >= 5000) {
            LOGW(TAG, "Timed out waiting for Assist to release the microphone");
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    Lock lock;
    return !state->microphone_release_failed && ha_media_player_generation() == generation;
}

bool ha_assist_announce(const ha_satellite_proto::Announcement& request, uint32_t request_id) {
    if (!request_id || !ready.load(std::memory_order_acquire) || !satellite_mode() ||
        ota_activity_is_busy() || WiFi.status() != WL_CONNECTED) return false;
    const uint32_t epoch = ota_activity_epoch();
    const uint32_t now = millis();
    Lock lock;
    if (state->settings.error ||
        (request.text[0] && !request.media_id[0]) ||
        (request.media_id[0] && !satellite_media_path(request.media_id, state->settings.host, state->settings.port)) ||
        (request.preannounce_media_id[0] &&
         !satellite_media_path(request.preannounce_media_id, state->settings.host, state->settings.port)) ||
        (!request.media_id[0] && !request.preannounce_media_id[0] && !request.start_conversation))
        return false;
    state->pending_announcement = request;
    state->pending_announcement_id = request_id;
    if (!++next_session) ++next_session;
    state->snapshot.session = next_session;
    state->snapshot.options = {};
    queued_at = now;
    queued_epoch = epoch;
    pending = occupied = true;
    set_phase_locked(Phase::Preparing, "", now);
    state->snapshot.source = HaAssistSource::Announcement;
    strlcpy(state->snapshot.response, request.text, sizeof(state->snapshot.response));
    ha_media_player_stop();
    return true;
}
#endif

void ha_assist_cancel() {
    if (!ready.load(std::memory_order_acquire)) return;
    const uint32_t now = millis();
    uint32_t cancelled_announcement = 0;
    {
        Lock lock;
        if (!ha_assist_active(state->snapshot.phase)) return;
        if (pending) {
            pending = false;
            occupied = running;
#if HAS_HA_ASSIST_SATELLITE
            cancelled_announcement = state->pending_announcement_id;
            state->pending_announcement_id = 0;
#endif
        }
        set_phase_locked(Phase::Idle, "", now);
    }
#if HAS_HA_ASSIST_SATELLITE
    if (cancelled_announcement) ha_satellite_complete_announcement(cancelled_announcement, false);
#else
    (void)cancelled_announcement;
#endif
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
        uint32_t failed_announcement = 0;
        {
            Lock lock;
            if (pending) set_phase_locked(Phase::Error, "Could not start HA Assist.", now);
#if HAS_HA_ASSIST_SATELLITE
            failed_announcement = state->pending_announcement_id;
            state->pending_announcement_id = 0;
#endif
            pending = occupied = false;
        }
#if HAS_HA_ASSIST_SATELLITE
        if (failed_announcement) ha_satellite_complete_announcement(failed_announcement, false);
#else
        (void)failed_announcement;
#endif
        return;
    }
    xTaskNotifyGive(task);
}
#endif
