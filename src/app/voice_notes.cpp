#include "board_config.h"

#if HAS_VOICE_NOTES

#include "voice_notes.h"
#include "voice_notes_file.h"
#include "action_continuation.h"
#include "audio_input.h"
#include "fs_indexed_store.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"
#include "storage.h"
#include "time_service.h"
#include "voice_wav.h"
#include "voice_notes_metadata.h"
#include "bounded_psram_json_allocator.h"

#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <atomic>
#include <ctype.h>
#include <string.h>
#include <time.h>

namespace {
constexpr char TAG[] = "VoiceNotes";
constexpr char kDirectory[] = "/storage/voice-notes";
constexpr uint32_t kFramesPerRead = 1024;
constexpr uint32_t kQueueSlots = 16;
constexpr uint32_t kReadTimeoutMs = 100;
constexpr uint64_t kStallTimeoutUs = 2000000;
constexpr uint64_t kCapacityCheckUs = 1000000;
constexpr uint64_t kBaseReserve = 65536;
constexpr size_t kPathSize = 96;
const char* const kIndexFields[] = {"size_bytes", "duration_ms", "sample_rate", "channels",
                                  "has_transcript", "has_enrichment", "title", "enrichment_error"};
const FsIndexedStoreRootField kRootFields[] = {
    {"artifact_schema", FsIndexedStoreRootField::TYPE_UINT32, {.default_uint32 = 0}},
};
FsIndexedStore g_store(kDirectory, kIndexFields, 8, kRootFields, 1, ".wav",
                       voice_notes_metadata_read_metadata);
std::atomic<uint32_t> g_catalog_revision{0};
std::atomic<bool> g_catalog_ready{false};
std::atomic<bool> g_runtime_ready{false};
SemaphoreHandle_t g_catalog_mutex = nullptr;
TaskHandle_t g_worker = nullptr;
TaskHandle_t g_capture_worker = nullptr;
RtosTaskInternalAlloc g_worker_allocation = {};
RtosTaskPsramAlloc g_capture_allocation = {};
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
VoiceNoteSnapshot g_snapshot = {};
VoiceNoteCommand g_command = VoiceNoteCommand::Start;
uint32_t g_token = 0;
uint64_t g_command_queued_us = 0;
bool g_command_pending = false;
bool g_command_busy = false;
bool g_type_after_transcription = false;
char g_typing_note_id[17] = {};
bool g_terminating = false;
bool g_cancel_requested = false;
bool g_cleanup_blocked = false;
bool g_initialized = false;
char g_reader_ids[4][32] = {};

struct Session {
    File file;
    AudioInputFormat format = {};
    char id[32] = {};
    char temporary[kPathSize] = {};
    char completed[kPathSize] = {};
    int16_t* samples = nullptr;
    int16_t* queue = nullptr;
    uint32_t data_bytes = 0;
    uint64_t next_capacity_check_us = 0;
    uint64_t max_write_us = 0;
    uint64_t max_capacity_us = 0;
    uint64_t free_at_check = 0;
    uint32_t bytes_at_check = 0;
    uint64_t reserve = 0;
    bool owns_input = false;
};

enum class CaptureCommand : uint8_t { None, Start, Pause, Stop };
struct CaptureState {
    Session* session = nullptr;
    CaptureCommand command = CaptureCommand::None;
    bool done = false;
    bool result = false;
    bool running = false;
    bool owned = false;
    bool queue_overrun = false;
    AudioInputReadStatus error = AudioInputReadStatus::Ok;
    uint32_t head = 0;
    uint32_t count = 0;
    size_t frames[kQueueSlots] = {};
    uint64_t last_data_us = 0;
};
CaptureState g_capture = {};

bool cancelled() {
    portENTER_CRITICAL(&g_mux);
    const bool value = g_cancel_requested;
    portEXIT_CRITICAL(&g_mux);
    return value;
}

void capture_worker(void*) {
    for (;;) {
        portENTER_CRITICAL(&g_mux);
        const CaptureCommand command = g_capture.command;
        Session* session = g_capture.session;
        const bool running = g_capture.running;
        const uint32_t count = g_capture.count;
        const uint32_t tail = (g_capture.head + count) % kQueueSlots;
        portEXIT_CRITICAL(&g_mux);

        if (command != CaptureCommand::None) {
            bool result = false;
            if (command == CaptureCommand::Start) {
                result = audio_input_start_capture();
            } else if (command == CaptureCommand::Pause) {
                result = audio_input_pause_capture();
                if (result) result = audio_input_capture_status() == AudioInputReadStatus::Ok;
            } else {
                result = !audio_input_capture_owned() || audio_input_stop_capture();
            }
            const bool owned = audio_input_capture_owned();
            portENTER_CRITICAL(&g_mux);
            g_capture.running = command == CaptureCommand::Start && result;
            g_capture.owned = owned;
            if (command == CaptureCommand::Start && result)
                g_capture.last_data_us = (uint64_t)esp_timer_get_time();
            g_capture.result = result;
            g_capture.done = true;
            g_capture.command = CaptureCommand::None;
            portEXIT_CRITICAL(&g_mux);
            xTaskNotifyGive(g_worker);
            continue;
        }
        if (!running || !session) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (count == kQueueSlots) {
            portENTER_CRITICAL(&g_mux);
            const bool full = g_capture.count == kQueueSlots &&
                              g_capture.command == CaptureCommand::None;
            if (full) {
                g_capture.error = AudioInputReadStatus::Overrun;
                g_capture.queue_overrun = true;
                g_capture.running = false;
            }
            portEXIT_CRITICAL(&g_mux);
            if (full) xTaskNotifyGive(g_worker);
            continue;
        }
        const size_t stride = kFramesPerRead * session->format.channels;
        const AudioInputReadResult read = audio_input_read_frames(
            session->queue + tail * stride, kFramesPerRead, kReadTimeoutMs);
        const uint64_t now = (uint64_t)esp_timer_get_time();
        portENTER_CRITICAL(&g_mux);
        if (read.status == AudioInputReadStatus::Error || read.status == AudioInputReadStatus::Overrun) {
            g_capture.error = read.status;
            g_capture.running = false;
        } else if (read.frames) {
            g_capture.frames[tail] = read.frames;
            ++g_capture.count;
            g_capture.last_data_us = now;
        } else if (now - g_capture.last_data_us >= kStallTimeoutUs) {
            g_capture.error = AudioInputReadStatus::Timeout;
            g_capture.running = false;
        }
        portEXIT_CRITICAL(&g_mux);
        xTaskNotifyGive(g_worker);
    }
}

bool capture_command(Session& session, CaptureCommand command) {
    portENTER_CRITICAL(&g_mux);
    g_capture.session = &session;
    g_capture.done = false;
    g_capture.command = command;
    portEXIT_CRITICAL(&g_mux);
    xTaskNotifyGive(g_capture_worker);
    for (;;) {
        portENTER_CRITICAL(&g_mux);
        const bool done = g_capture.done;
        const bool result = g_capture.result;
        portEXIT_CRITICAL(&g_mux);
        if (done) return result;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void set_error(const char* error, bool terminal) {
    LOGE(TAG, "%s", error);
    portENTER_CRITICAL(&g_mux);
    strlcpy(g_snapshot.error, error, sizeof(g_snapshot.error));
    if (terminal) g_snapshot.state = VoiceNoteState::Error;
    portEXIT_CRITICAL(&g_mux);
}

void set_state(VoiceNoteState state) {
    portENTER_CRITICAL(&g_mux);
    g_snapshot.state = state;
    portEXIT_CRITICAL(&g_mux);
}

bool complete(uint32_t token, bool success, bool finishing = false) {
    portENTER_CRITICAL(&g_mux);
    const bool allowed = success && !g_cancel_requested;
    const bool completed = !token || action_continuation_complete(token, allowed);
    if (token) {
        g_command_busy = false;
        if (allowed && completed) g_snapshot.error[0] = '\0';
    }
    if (finishing) {
        g_snapshot.session_active = g_cleanup_blocked;
        if (!g_cleanup_blocked) g_snapshot.scenario[0] = '\0';
        g_cancel_requested = false;
        g_terminating = false;
    }
    portEXIT_CRITICAL(&g_mux);
    if (token && !completed) LOGE(TAG, "Action continuation expired");
    return !token || (completed && (!success || allowed));
}

bool refresh_capacity(Session& session) {
    const uint64_t total = Storage.totalBytes();
    const uint64_t used = Storage.usedBytes();
    if (!total || used > total) return false;
    session.free_at_check = total - used;
    session.bytes_at_check = session.data_bytes;
    session.next_capacity_check_us = (uint64_t)esp_timer_get_time() + kCapacityCheckUs;
    return true;
}

uint64_t available_after_growth(const Session& session) {
    const uint64_t growth = session.data_bytes - session.bytes_at_check;
    return growth < session.free_at_check ? session.free_at_check - growth : 0;
}

bool remove_temporary(const Session& session) {
    if (!session.temporary[0] || !Storage.exists(session.temporary)) return true;
    if (Storage.remove(session.temporary)) return true;
    LOGE(TAG, "Cannot remove unfinished recording");
    return false;
}

bool cleanup(Session& session) {
    bool input_stopped = true;
    if (session.owns_input) {
        input_stopped = capture_command(session, CaptureCommand::Stop);
        if (input_stopped) session.owns_input = false;
    }
    if (session.file) session.file.close();
    const bool removed = remove_temporary(session);
    if (session.samples) {
        heap_caps_free(session.samples);
        session.samples = nullptr;
    }
    if (session.queue && input_stopped) {
        heap_caps_free(session.queue);
        session.queue = nullptr;
    }
    portENTER_CRITICAL(&g_mux);
    if (input_stopped) g_capture = {};
    g_cleanup_blocked = !input_stopped;
    portEXIT_CRITICAL(&g_mux);
    return input_stopped && removed;
}

bool create_session(Session& session) {
    session = Session{};
    session.format = audio_input_format();
    if (!session.format.sample_rate || !session.format.channels ||
        session.format.channels > 2 || session.format.bits_per_sample != 16) {
        set_error("Unsupported microphone format", true);
        return false;
    }
    session.samples = static_cast<int16_t*>(heap_caps_malloc(
        kFramesPerRead * session.format.channels * sizeof(int16_t),
        MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    if (!session.samples) {
        set_error("Microphone buffer allocation failed", true);
        return false;
    }
    const size_t queue_bytes = kQueueSlots * kFramesPerRead * session.format.channels * sizeof(int16_t);
    session.queue = static_cast<int16_t*>(heap_caps_malloc(queue_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!session.queue) {
        LOGW(TAG, "PSRAM unavailable; allocating recording queue in internal RAM");
        session.queue = static_cast<int16_t*>(heap_caps_malloc(queue_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    if (!session.queue) {
        set_error("Recording queue allocation failed", true);
        return false;
    }
    const String catalog = g_store.list();
    if (catalog.isEmpty()) {
        set_error("Note catalog unavailable", true);
        return false;
    }
    session.reserve = kBaseReserve + 2 * catalog.length();
    if (!refresh_capacity(session) || available_after_growth(session) <= session.reserve) {
        set_error("Insufficient recording storage", true);
        return false;
    }
    bool unique = false;
    for (unsigned attempt = 0; attempt < 16; ++attempt) {
        snprintf(session.id, sizeof(session.id), "%08lx%08lx",
                 static_cast<unsigned long>(esp_random()),
                 static_cast<unsigned long>(esp_random()));
        snprintf(session.temporary, sizeof(session.temporary), "%s/%s.wav.tmp", kDirectory, session.id);
        snprintf(session.completed, sizeof(session.completed), "%s/%s.wav", kDirectory, session.id);
        if (!Storage.exists(session.temporary) && !Storage.exists(session.completed) &&
            !g_store.exists(session.id)) {
            unique = true;
            break;
        }
    }
    if (!unique) {
        session.temporary[0] = '\0';
        set_error("Cannot allocate a unique note ID", true);
        return false;
    }
    {
        const StorageMutationGuard guard(StorageMutationMode::Background);
        if (!guard) {
            set_error("Recording storage is busy", true);
            return false;
        }
        session.file = Storage.open(session.temporary, "w+");
        if (!session.file) {
            set_error("Cannot create recording file", true);
            return false;
        }
    }
    uint8_t header[VOICE_WAV_HEADER_BYTES];
    voice_wav_build_header(header, 0, session.format.sample_rate, session.format.channels, 16);
    if (session.file.write(header, sizeof(header)) != sizeof(header)) {
        set_error("Cannot write WAV header", true);
        return false;
    }
    if (cancelled()) return false;
    const bool started = capture_command(session, CaptureCommand::Start);
    portENTER_CRITICAL(&g_mux);
    session.owns_input = g_capture.owned;
    portEXIT_CRITICAL(&g_mux);
    if (!started) {
        set_error("Microphone capture could not start", true);
        return false;
    }
    return true;
}

bool stop_sampling(Session& session, bool release) {
    if (!session.owns_input) return true;
    const bool stopped = capture_command(session, release ? CaptureCommand::Stop : CaptureCommand::Pause);
    if (!stopped) {
        set_error("Microphone stop failed", true);
        return false;
    }
    if (release) session.owns_input = false;
    return true;
}

enum class QueueResult : uint8_t { Empty, Written, Limit, Error };

uint64_t duration_ms(const Session& session) {
    return session.format.sample_rate && session.format.channels
        ? uint64_t(session.data_bytes / (session.format.channels * sizeof(int16_t))) * 1000 /
          session.format.sample_rate : 0;
}

struct SaveTiming {
    uint64_t requested_us;

    explicit SaveTiming(uint64_t requested)
        : requested_us(requested ? requested : (uint64_t)esp_timer_get_time()) {}

    void report(const Session& session, bool published, bool cleaned) {
        const uint64_t now = (uint64_t)esp_timer_get_time();
        if (published) {
            LOGI(TAG, "Recording saved note=%s duration_ms=%llu bytes=%lu elapsed_ms=%llu cleanup=%s",
                 session.id, (unsigned long long)duration_ms(session), (unsigned long)session.data_bytes,
                 (unsigned long long)((now - requested_us) / 1000), cleaned ? "ok" : "failed");
        } else {
            LOGW(TAG, "Recording not published note=%s bytes=%lu elapsed_ms=%llu cleanup=%s",
                 session.id, (unsigned long)session.data_bytes,
                 (unsigned long long)((now - requested_us) / 1000), cleaned ? "ok" : "failed");
        }
    }
};

QueueResult write_queued(Session& session) {
    portENTER_CRITICAL(&g_mux);
    const AudioInputReadStatus error = g_capture.error;
    const bool queue_overrun = g_capture.queue_overrun;
    const uint32_t count = g_capture.count;
    const uint32_t head = g_capture.head;
    const size_t frames = count ? g_capture.frames[head] : 0;
    portEXIT_CRITICAL(&g_mux);
    if (error != AudioInputReadStatus::Ok) {
        set_error(queue_overrun ? "Recording buffer overrun" :
                  error == AudioInputReadStatus::Timeout ? "Microphone capture stalled" :
                  "Microphone capture failed or overran", true);
        return QueueResult::Error;
    }
    if (!count) return QueueResult::Empty;
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint32_t block = session.format.channels * sizeof(int16_t);
    const uint32_t bytes = frames * block;
    if (now >= session.next_capacity_check_us) {
        const uint64_t started = (uint64_t)esp_timer_get_time();
        const bool available = refresh_capacity(session);
        const uint64_t elapsed = (uint64_t)esp_timer_get_time() - started;
        if (elapsed > session.max_capacity_us) session.max_capacity_us = elapsed;
        if (!available) {
            set_error("Cannot check recording storage", true);
            return QueueResult::Error;
        }
    }
    if (available_after_growth(session) <= session.reserve + bytes ||
        session.data_bytes > (UINT32_MAX - 36U) - bytes) return QueueResult::Limit;
    memcpy(session.samples, session.queue + head * kFramesPerRead * session.format.channels, bytes);
    portENTER_CRITICAL(&g_mux);
    g_capture.head = (head + 1) % kQueueSlots;
    --g_capture.count;
    portEXIT_CRITICAL(&g_mux);
    const uint64_t started = (uint64_t)esp_timer_get_time();
    const size_t written = session.file.write(reinterpret_cast<const uint8_t*>(session.samples), bytes);
    const uint64_t elapsed = (uint64_t)esp_timer_get_time() - started;
    if (elapsed > session.max_write_us) session.max_write_us = elapsed;
    if (written != bytes) {
        set_error("Recording write failed", true);
        return QueueResult::Error;
    }
    session.data_bytes += bytes;
    portENTER_CRITICAL(&g_mux);
    g_snapshot.duration_ms = (uint64_t)(session.data_bytes / block) * 1000 / session.format.sample_rate;
    portEXIT_CRITICAL(&g_mux);
    return QueueResult::Written;
}

QueueResult drain_queue(Session& session) {
    for (;;) {
        if (cancelled()) return QueueResult::Error;
        const QueueResult result = write_queued(session);
        if (result == QueueResult::Empty || result == QueueResult::Error) return result;
        if (result == QueueResult::Limit) {
            LOGW(TAG, "Recording limit reached note=%s; saving captured audio", session.id);
            portENTER_CRITICAL(&g_mux);
            g_capture.count = 0;
            portEXIT_CRITICAL(&g_mux);
            return result;
        }
    }
}

bool publish(Session& session, bool type_after_transcription = false) {
    LOGI(TAG, "Save started note=%s bytes=%lu", session.id, (unsigned long)session.data_bytes);
    const bool stopped = stop_sampling(session, false);
    if (!stopped) return false;
    const QueueResult drained = drain_queue(session);
    if (drained == QueueResult::Error) return false;
    if (!session.data_bytes) {
        set_error("No audio captured", true);
        return false;
    }
    if (cancelled()) return false;
    uint8_t header[VOICE_WAV_HEADER_BYTES];
    voice_wav_build_header(header, session.data_bytes, session.format.sample_rate,
                           session.format.channels, 16);
    const bool header_written = session.file.seek(0) &&
                                session.file.write(header, sizeof(header)) == sizeof(header);
    if (!header_written) {
        set_error("Cannot finalize WAV header", true);
        return false;
    }
    session.file.flush();
    session.file.close();
    StaticJsonDocument<512> metadata;
    JsonObject object = metadata.to<JsonObject>();
    const FsIndexedStoreReadResult validation = voice_notes_metadata_read_metadata(session.temporary, object);
    if (validation != FsIndexedStoreReadResult::Valid) {
        set_error("Cannot validate finalized WAV", true);
        return false;
    }
    if (cancelled()) return false;
    if (xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) {
        set_error("Note catalog unavailable", true);
        return false;
    }
    const StorageMutationGuard publication_guard(StorageMutationMode::Background);
    if (!publication_guard) {
        xSemaphoreGive(g_catalog_mutex);
        set_error("Cannot publish recording", true);
        return false;
    }
    bool renamed = false;
    bool registered = false;
    bool success = false;
    if (!cancelled() && !Storage.exists(session.completed))
        renamed = Storage.rename(session.temporary, session.completed);
    if (renamed && !cancelled()) {
        const uint32_t created = time_service_ready() ? static_cast<uint32_t>(time(nullptr)) : 0;
        registered = g_store.register_pre_written(session.id, created, object);
    }
    if (registered) {
        portENTER_CRITICAL(&g_mux);
        if (!g_cancel_requested) {
            strlcpy(g_snapshot.last_clip, session.id, sizeof(g_snapshot.last_clip));
            if (type_after_transcription)
                strlcpy(g_typing_note_id, session.id, sizeof(g_typing_note_id));
            success = true;
        }
        portEXIT_CRITICAL(&g_mux);
    }
    if (!success && renamed) {
        const bool removed = registered ? g_store.remove(session.id) : Storage.remove(session.completed);
        if (!removed) LOGE(TAG, "Cannot remove unpublished note");
    }
    if (renamed) g_catalog_revision.fetch_add(1, std::memory_order_release);
    if (!success && !cancelled()) g_catalog_ready.store(false, std::memory_order_release);
    xSemaphoreGive(g_catalog_mutex);
    if (!success && !cancelled()) set_error("Cannot publish recording", true);
    return success;
}

bool finish_session(Session& session, uint32_t token, bool succeeded, bool discarded) {
    portENTER_CRITICAL(&g_mux);
    g_terminating = true;
    const uint32_t queued_token = g_command_pending ? g_token : 0;
    g_command_pending = false;
    g_token = 0;
    portEXIT_CRITICAL(&g_mux);
    const bool cleaned = cleanup(session);
    if (!cleaned) set_error("Recording cleanup failed", true);
    portENTER_CRITICAL(&g_mux);
    const bool interrupted = g_cancel_requested;
    if (cleaned && (succeeded || discarded)) {
        g_snapshot.state = VoiceNoteState::Idle;
        g_snapshot.error[0] = '\0';
    }
    portEXIT_CRITICAL(&g_mux);
    complete(token, succeeded && cleaned && !interrupted, !queued_token);
    if (queued_token) complete(queued_token, false, true);
    if (discarded && !succeeded && session.id[0])
        LOGI(TAG, "Recording cancelled note=%s cleanup=%s", session.id, cleaned ? "ok" : "failed");
    return cleaned;
}

bool catalog_checkpoint() {
    vTaskDelay(pdMS_TO_TICKS(1));
    return !ota_activity_is_busy();
}

bool prepare_catalog() {
    if (!g_store.begin(catalog_checkpoint)) return false;
    uint32_t schema = 0;
    if (!g_store.get_root_uint32("artifact_schema", schema)) return false;
    bool complete = true;
    {
        BasicJsonDocument<PsramJsonAllocator> manifest(4096);
        if (!g_store.copy_manifest(manifest, true)) return false;
        for (JsonObjectConst entry : manifest["entries"].as<JsonArrayConst>()) {
            if (!entry["has_transcript"].is<bool>() || !entry["has_enrichment"].is<bool>() ||
                !entry.containsKey("title") || !entry["enrichment_error"].is<const char*>()) {
                complete = false;
                break;
            }
        }
    }
    if (schema != 1 || !complete) {
        LOGI(TAG, "Reconciling note artifact index");
        if (!g_store.refresh_metadata(catalog_checkpoint) ||
            !g_store.set_root_uint32("artifact_schema", 1)) return false;
    }
    File directory = Storage.open(kDirectory);
    if (!directory || !directory.isDirectory()) return false;
    for (File entry = directory.openNextFile(); entry; entry = directory.openNextFile()) {
        const String name = entry.name();
        entry.close();
        if (!catalog_checkpoint()) { directory.close(); return false; }
        if (name.endsWith(".wav.tmp")) {
            const StorageMutationGuard guard;
            const String path = String(kDirectory) + "/" + name;
            if (!guard || !Storage.remove(path.c_str())) {
                LOGE(TAG, "Cannot remove stale %s", path.c_str());
                directory.close();
                return false;
            }
        }
    }
    directory.close();
    return true;
}

void worker(void*) {
    Session session;
    for (;;) {
        VoiceNoteSnapshot recorder = {};
        voice_notes_snapshot(&recorder);
        if (!g_catalog_ready.load(std::memory_order_acquire) && !recorder.session_active) {
            if (!g_runtime_ready.load(std::memory_order_acquire) || ota_activity_is_busy()) {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
                continue;
            }
            xSemaphoreTake(g_catalog_mutex, portMAX_DELAY);
            const bool ready = prepare_catalog();
            if (ready) {
                g_catalog_revision.fetch_add(1, std::memory_order_release);
                g_catalog_ready.store(true, std::memory_order_release);
            }
            xSemaphoreGive(g_catalog_mutex);
            if (!ready) {
                LOGE(TAG, "Note catalog preparation failed; retrying");
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
                continue;
            }
            LOGI(TAG, "Note catalog ready");
        }
        portENTER_CRITICAL(&g_mux);
        const bool cancel = g_cancel_requested;
        const bool pending = g_command_pending;
        const VoiceNoteCommand command = g_command;
        const uint32_t token = g_token;
        const uint64_t queued_us = g_command_queued_us;
        const bool type_after_transcription = g_type_after_transcription;
        if (pending) {
            g_command_pending = false;
            g_token = 0;
        }
        const VoiceNoteState state = g_snapshot.state;
        const bool cleanup_blocked = g_cleanup_blocked;
        portEXIT_CRITICAL(&g_mux);

        if (cancel) {
            set_state(VoiceNoteState::Discarding);
            finish_session(session, token, false, true);
            continue;
        }
        if (pending) {
            if (command == VoiceNoteCommand::Start) {
                if (cleanup_blocked && !cleanup(session)) {
                    set_error("Recording cleanup failed", true);
                    finish_session(session, token, false, cancelled());
                } else if (cancelled() || !create_session(session) || cancelled()) {
                    finish_session(session, token, false, cancelled());
                } else {
                    set_state(VoiceNoteState::Recording);
                    if (!complete(token, true)) {
                        const bool interrupted = cancelled();
                        if (!interrupted) set_error("Start action expired", true);
                        finish_session(session, 0, false, interrupted);
                    } else {
                        LOGI(TAG, "Recording started note=%s rate=%lu channels=%u", session.id,
                             (unsigned long)session.format.sample_rate, unsigned(session.format.channels));
                    }
                }
            } else if (command == VoiceNoteCommand::Pause) {
                if (!stop_sampling(session, false)) finish_session(session, token, false, false);
                else {
                    const QueueResult drained = drain_queue(session);
                    if (drained == QueueResult::Error) finish_session(session, token, false, cancelled());
                    else if (cancelled()) finish_session(session, token, false, true);
                    else if (drained == QueueResult::Limit) {
                        set_state(VoiceNoteState::Saving);
                        SaveTiming timing(0);
                        const bool saved = publish(session);
                        const bool cleaned = finish_session(session, token, saved, cancelled());
                        timing.report(session, saved, cleaned);
                    } else {
                        set_state(VoiceNoteState::Paused);
                        if (!complete(token, true)) {
                            if (cancelled()) finish_session(session, 0, false, true);
                            else set_error("Pause action expired", false);
                        } else {
                            LOGI(TAG, "Recording paused note=%s duration_ms=%llu",
                                 session.id, (unsigned long long)duration_ms(session));
                        }
                    }
                }
            } else if (command == VoiceNoteCommand::Resume) {
                if (!capture_command(session, CaptureCommand::Start)) {
                    set_error("Microphone resume failed", true);
                    finish_session(session, token, false, false);
                } else if (cancelled()) {
                    finish_session(session, token, false, true);
                } else {
                    set_state(VoiceNoteState::Recording);
                    if (!complete(token, true)) {
                        if (cancelled()) finish_session(session, 0, false, true);
                        else set_error("Resume action expired", false);
                    } else {
                        LOGI(TAG, "Recording resumed note=%s duration_ms=%llu",
                             session.id, (unsigned long long)duration_ms(session));
                    }
                }
            } else if (command == VoiceNoteCommand::Save) {
                SaveTiming timing(queued_us);
                const bool saved = publish(session, type_after_transcription);
                const bool cleaned = finish_session(session, token, saved, cancelled());
                timing.report(session, saved, cleaned);
            } else {
                if (finish_session(session, token, true, true))
                    LOGI(TAG, "Recording discarded note=%s", session.id);
            }
            continue;
        }
        if (state != VoiceNoteState::Recording) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        const QueueResult result = write_queued(session);
        if (result == QueueResult::Empty) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        } else if (result == QueueResult::Limit) {
            set_state(VoiceNoteState::Saving);
            LOGW(TAG, "Recording limit reached note=%s; saving captured audio", session.id);
            SaveTiming timing(0);
            const bool saved = publish(session);
            const bool cleaned = finish_session(session, 0, saved, cancelled());
            timing.report(session, saved, cleaned);
        } else if (result == QueueResult::Error) {
            LOGE(TAG, "Capture failed note=%s max_write_ms=%llu capacity_ms=%llu", session.id,
                 (unsigned long long)(session.max_write_us / 1000),
                 (unsigned long long)(session.max_capacity_us / 1000));
            finish_session(session, 0, false, false);
        }
    }
}
}

bool voice_notes_init() {
    if (g_initialized) return true;
    if (!storage_mount() || (!Storage.exists("/storage") && !Storage.mkdir("/storage"))) {
        set_error("Recording storage initialization failed", true);
        return false;
    }
    g_catalog_mutex = xSemaphoreCreateMutex();
    if (!g_catalog_mutex) {
        set_error("Note catalog mutex allocation failed", true);
        return false;
    }
    bool capture_created = rtos_create_task_psram_stack(
        capture_worker, "VoiceCapture", 4096, nullptr, 3, &g_capture_worker, &g_capture_allocation);
    const bool capture_stack_in_psram = capture_created;
    if (!capture_created) {
        LOGW(TAG, "PSRAM unavailable; allocating capture task in internal RAM");
        capture_created = rtos_create_task_internal_stack(
            capture_worker, "VoiceCapture", 4096, nullptr, 3, &g_capture_worker, &g_capture_allocation);
    }
    if (!capture_created) {
        vSemaphoreDelete(g_catalog_mutex);
        g_catalog_mutex = nullptr;
        set_error("Capture task creation failed", true);
        return false;
    }
    LOGI(TAG, "Capture task stack=%s", capture_stack_in_psram ? "PSRAM" : "internal");
    if (!rtos_create_task_internal_stack(worker, "VoiceNotes", 8192, nullptr, 2,
                                         &g_worker, &g_worker_allocation)) {
        vTaskDelete(g_capture_worker);
        heap_caps_free(g_capture_allocation.stack);
        heap_caps_free(g_capture_allocation.tcb);
        g_capture_worker = nullptr;
        vSemaphoreDelete(g_catalog_mutex);
        g_catalog_mutex = nullptr;
        set_error("Recorder task creation failed", true);
        return false;
    }
    g_initialized = true;
    return true;
}

void voice_notes_start_runtime() {
    g_runtime_ready.store(true, std::memory_order_release);
    if (g_worker) xTaskNotifyGive(g_worker);
}

bool voice_notes_catalog_ready() {
    return g_catalog_ready.load(std::memory_order_acquire);
}

bool voice_notes_command(VoiceNoteCommand command, uint32_t token, bool type_after_transcription) {
    if (!g_initialized || !token) return false;
    VoiceNoteSnapshot recorder = {};
    voice_notes_snapshot(&recorder);
    if (!voice_notes_catalog_ready() && !recorder.session_active) {
        set_error("Note catalog preparing or unavailable", false);
        return false;
    }
    const uint64_t queued_us = (command == VoiceNoteCommand::Save || command == VoiceNoteCommand::Toggle)
        ? (uint64_t)esp_timer_get_time() : 0;
    portENTER_CRITICAL(&g_mux);
    const VoiceNoteState state = g_snapshot.state;
    if (command == VoiceNoteCommand::Toggle)
        command = (state == VoiceNoteState::Recording || state == VoiceNoteState::Paused)
            ? VoiceNoteCommand::Save : VoiceNoteCommand::Start;
    const bool valid = !g_command_busy && !g_terminating && !g_cancel_requested &&
        ((command == VoiceNoteCommand::Start && (!g_snapshot.session_active || g_cleanup_blocked) &&
          (state == VoiceNoteState::Idle || state == VoiceNoteState::Error)) ||
         (!g_cleanup_blocked &&
          ((command == VoiceNoteCommand::Pause && state == VoiceNoteState::Recording) ||
           (command == VoiceNoteCommand::Resume && state == VoiceNoteState::Paused) ||
           ((command == VoiceNoteCommand::Save || command == VoiceNoteCommand::Discard) &&
            (state == VoiceNoteState::Recording || state == VoiceNoteState::Paused)))));
    if (!valid || ota_activity_is_busy()) {
        strlcpy(g_snapshot.error, "Recorder command unavailable", sizeof(g_snapshot.error));
        portEXIT_CRITICAL(&g_mux);
        return false;
    }
    if (command == VoiceNoteCommand::Start) {
        g_snapshot.state = VoiceNoteState::Starting;
        g_snapshot.duration_ms = 0;
        g_snapshot.error[0] = '\0';
        strlcpy(g_snapshot.scenario, "general", sizeof(g_snapshot.scenario));
        g_snapshot.session_active = true;
        ++g_snapshot.recording_generation;
    } else {
        g_snapshot.error[0] = '\0';
        if (command == VoiceNoteCommand::Save) g_snapshot.state = VoiceNoteState::Saving;
        if (command == VoiceNoteCommand::Discard) g_snapshot.state = VoiceNoteState::Discarding;
    }
    g_command = command;
    g_type_after_transcription = command == VoiceNoteCommand::Save && type_after_transcription;
    g_command_queued_us = queued_us;
    g_token = token;
    g_command_pending = true;
    g_command_busy = true;
    portEXIT_CRITICAL(&g_mux);
    xTaskNotifyGive(g_worker);
    return true;
}

bool voice_notes_take_typing_request(const char* id) {
    if (!id || !id[0]) return false;
    portENTER_CRITICAL(&g_mux);
    const bool requested = strcmp(g_typing_note_id, id) == 0;
    if (requested) g_typing_note_id[0] = '\0';
    portEXIT_CRITICAL(&g_mux);
    return requested;
}

void voice_notes_snapshot(VoiceNoteSnapshot* out) {
    if (!out) return;
    portENTER_CRITICAL(&g_mux);
    *out = g_snapshot;
    portEXIT_CRITICAL(&g_mux);
}

const char* voice_notes_state_name(VoiceNoteState state) {
    switch (state) {
        case VoiceNoteState::Idle: return "idle";
        case VoiceNoteState::Starting: return "starting";
        case VoiceNoteState::Recording: return "recording";
        case VoiceNoteState::Paused: return "paused";
        case VoiceNoteState::Saving: return "saving";
        case VoiceNoteState::Discarding: return "discarding";
        case VoiceNoteState::Error: return "error";
    }
    return "error";
}

VoiceNoteCancelStatus voice_notes_cancel() {
    if (!g_initialized) return VoiceNoteCancelStatus::Ready;
    portENTER_CRITICAL(&g_mux);
    if (!g_snapshot.session_active) {
        portEXIT_CRITICAL(&g_mux);
        return VoiceNoteCancelStatus::Ready;
    }
    g_cancel_requested = true;
    portEXIT_CRITICAL(&g_mux);
    xTaskNotifyGive(g_worker);
    return VoiceNoteCancelStatus::Pending;
}

static const char* artifact_suffix(VoiceNoteArtifact artifact) {
    return artifact == VoiceNoteArtifact::Transcript ? ".json" : ".enrichment.json";
}

static bool artifact_path_if_present(const char* id, VoiceNoteArtifact artifact, char* path, size_t size) {
    snprintf(path, size, "%s/%s%s", kDirectory, id, artifact_suffix(artifact));
    if (Storage.exists(path)) return true;
    snprintf(path, size, "%s/%s%s.bak", kDirectory, id, artifact_suffix(artifact));
    return Storage.exists(path);
}

bool voice_notes_list(JsonDocument& output) {
    if (!voice_notes_catalog_ready() || xSemaphoreTake(g_catalog_mutex, 0) != pdTRUE) return false;
    const bool valid = voice_notes_catalog_ready() && g_store.copy_manifest(output, true);
    if (!valid) {
        output.clear();
        LOGE(TAG, "Cannot build note catalog");
    } else {
        output.remove("artifact_schema");
    }
    xSemaphoreGive(g_catalog_mutex);
    return valid;
}

uint32_t voice_notes_catalog_revision() {
    return g_catalog_revision.load(std::memory_order_acquire);
}

VoiceNoteRecentResult voice_notes_select_recent(JsonDocument& output, size_t limit) {
    VoiceNoteSnapshot before = {};
    voice_notes_snapshot(&before);
    if (before.session_active) return VoiceNoteRecentResult::Deferred;
    if (!voice_notes_catalog_ready() || xSemaphoreTake(g_catalog_mutex, 0) != pdTRUE)
        return VoiceNoteRecentResult::Deferred;
    VoiceNoteSnapshot current = {};
    voice_notes_snapshot(&current);
    const bool interrupted = current.session_active ||
        current.recording_generation != before.recording_generation;
    const bool copied = !interrupted && g_store.copy_recent(output, limit, true);
    xSemaphoreGive(g_catalog_mutex);
    if (interrupted) return VoiceNoteRecentResult::Deferred;
    if (!copied) {
        LOGE(TAG, "Cannot select recent notes");
        return VoiceNoteRecentResult::Error;
    }
    return VoiceNoteRecentResult::Ready;
}

VoiceNoteRecentResult voice_notes_enrich_recent(JsonObject entry) {
    VoiceNoteSnapshot before = {};
    voice_notes_snapshot(&before);
    if (before.session_active) return VoiceNoteRecentResult::Deferred;
    if (entry.isNull())
        return VoiceNoteRecentResult::Error;
    if (!voice_notes_catalog_ready() || xSemaphoreTake(g_catalog_mutex, 0) != pdTRUE)
        return VoiceNoteRecentResult::Deferred;
    VoiceNoteSnapshot current = {};
    voice_notes_snapshot(&current);
    const bool interrupted = current.session_active ||
        current.recording_generation != before.recording_generation;
    const char* id = entry["id"];
    char note_id[17] = {};
    if (id) strlcpy(note_id, id, sizeof(note_id));
    const bool valid = !interrupted && id && g_store.copy_entry(note_id, entry, true);
    xSemaphoreGive(g_catalog_mutex);
    if (interrupted) return VoiceNoteRecentResult::Deferred;
    if (!valid) {
        LOGE(TAG, "Cannot read recent note metadata");
        return VoiceNoteRecentResult::Error;
    }
    return VoiceNoteRecentResult::Ready;
}

bool voice_notes_read_metadata(const char* id, JsonObject output) {
    if (!voice_notes_catalog_ready() || xSemaphoreTake(g_catalog_mutex, 0) != pdTRUE) return false;
    const bool copied = g_store.copy_entry(id, output, true);
    xSemaphoreGive(g_catalog_mutex);
    if (!copied) LOGE(TAG, "Cannot read note metadata");
    return copied;
}
bool voice_notes_exists(const char* id) {
    if (!voice_notes_catalog_ready() || !id || xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) return false;
    const bool result = g_store.exists(id);
    xSemaphoreGive(g_catalog_mutex);
    return result;
}
VoiceNoteCandidate voice_notes_next_candidate(const VoiceNoteCursor& after, VoiceNoteCursor* next,
                                              bool transcription, bool enrichment) {
    if (!next || !g_initialized) return VoiceNoteCandidate::Error;
    if (!voice_notes_catalog_ready()) return VoiceNoteCandidate::Interrupted;
    VoiceNoteSnapshot recorder = {};
    voice_notes_snapshot(&recorder);
    const uint32_t epoch = ota_activity_epoch();
    const auto interrupted = [&]() {
        VoiceNoteSnapshot current = {};
        voice_notes_snapshot(&current);
        return current.session_active || current.recording_generation != recorder.recording_generation ||
               ota_activity_is_busy() || ota_activity_epoch() != epoch;
    };
    if (interrupted()) return VoiceNoteCandidate::Interrupted;
    if (xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE)
        return VoiceNoteCandidate::Error;
    if (interrupted()) {
        xSemaphoreGive(g_catalog_mutex);
        return VoiceNoteCandidate::Interrupted;
    }
    BoundedPsramJsonAllocator allocator(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    JsonDocument manifest(&allocator);
    const bool copied = g_store.copy_manifest(manifest, true);
    JsonArrayConst entries = manifest["entries"].as<JsonArrayConst>();
    bool found = false;
    VoiceNoteCursor best = {};
    if (copied && !entries.isNull()) {
        for (JsonObjectConst entry : entries) {
            if (interrupted()) {
                xSemaphoreGive(g_catalog_mutex);
                return VoiceNoteCandidate::Interrupted;
            }
            const char* id = entry["id"];
            if (!id || strlen(id) != 16) {
                xSemaphoreGive(g_catalog_mutex);
                LOGE(TAG, "Invalid note catalog entry");
                return VoiceNoteCandidate::Error;
            }
            const uint32_t created = entry["created_at"] | 0U;
            if (created < after.created_at ||
                (created == after.created_at && strcmp(id, after.id) <= 0)) continue;
            if (found && (created > best.created_at ||
                (created == best.created_at && strcmp(id, best.id) >= 0))) continue;
            const bool has_transcript = entry["has_transcript"] | false;
            if (!has_transcript) {
                if (!transcription) continue;
            } else {
                if (!enrichment) continue;
                if (entry["has_enrichment"] | false) continue;
            }
            best.created_at = created;
            strlcpy(best.id, id, sizeof(best.id));
            found = true;
        }
    }
    xSemaphoreGive(g_catalog_mutex);
    if (interrupted()) return VoiceNoteCandidate::Interrupted;
    if (!copied || entries.isNull() || manifest.overflowed()) {
        LOGE(TAG, "Cannot select note from catalog");
        return VoiceNoteCandidate::Error;
    }
    if (!found) return VoiceNoteCandidate::None;
    *next = best;
    return VoiceNoteCandidate::Found;
}
VoiceNoteFileStatus voice_notes_open(const char* id, File* file) {
    if (!voice_notes_catalog_ready() || !id || !file ||
        xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) return VoiceNoteFileStatus::Error;
    VoiceNoteFileStatus result = VoiceNoteFileStatus::NotFound;
    if (g_store.exists(id)) {
        char* slot = nullptr;
        for (auto& reader_id : g_reader_ids) {
            if (!reader_id[0]) { slot = reader_id; break; }
        }
        if (!slot) result = VoiceNoteFileStatus::Busy;
        else {
            *file = Storage.open(g_store.data_path(id).c_str(), "r");
            if (*file) {
                strlcpy(slot, id, sizeof(g_reader_ids[0]));
                result = VoiceNoteFileStatus::Ready;
            } else result = VoiceNoteFileStatus::Error;
        }
    }
    xSemaphoreGive(g_catalog_mutex);
    return result;
}

void voice_notes_close(File* file, const char* id) {
    if (!file || !id || xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) {
        LOGE(TAG, "Cannot release note reader");
        return;
    }
    file->close();
    for (auto& reader_id : g_reader_ids) {
        if (strcmp(reader_id, id) == 0) { reader_id[0] = '\0'; break; }
    }
    xSemaphoreGive(g_catalog_mutex);
}

bool voice_notes_has_artifact(const char* id, VoiceNoteArtifact artifact) {
    if (!voice_notes_catalog_ready() || !id || xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) return false;
    BasicJsonDocument<PsramJsonAllocator> entry(1024);
    const bool result = g_store.copy_entry(id, entry.to<JsonObject>(), true) &&
        entry[artifact == VoiceNoteArtifact::Transcript ? "has_transcript" : "has_enrichment"].as<bool>();
    xSemaphoreGive(g_catalog_mutex);
    return result;
}

VoiceNoteFileStatus voice_notes_open_artifact(const char* id, VoiceNoteArtifact artifact, File* file) {
    if (!voice_notes_catalog_ready() || !id || !file ||
        xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) return VoiceNoteFileStatus::Error;
    VoiceNoteFileStatus result = VoiceNoteFileStatus::NotFound;
    if (g_store.exists(id)) {
        char path[kPathSize];
        if (artifact_path_if_present(id, artifact, path, sizeof(path))) {
            *file = Storage.open(path, "r");
            result = *file ? VoiceNoteFileStatus::Ready : VoiceNoteFileStatus::Error;
        }
    }
    xSemaphoreGive(g_catalog_mutex);
    return result;
}

bool voice_notes_write_artifact(const char* id, VoiceNoteArtifact artifact,
                                const uint8_t* json, size_t length) {
    if (!voice_notes_catalog_ready() || !id || !json || !length ||
        xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE) return false;
    bool leased = false;
    for (const auto& reader_id : g_reader_ids) leased |= strcmp(reader_id, id) == 0;
    const bool exists = leased && g_store.exists(id);
    const StorageMutationGuard guard;
    if (!exists || !guard) {
        xSemaphoreGive(g_catalog_mutex);
        return false;
    }
    // Persist invalidation before touching artifacts so a reboot repairs the index.
    bool indexed = g_store.set_root_uint32("artifact_schema", 0);
    if (!indexed) {
        g_catalog_ready.store(false, std::memory_order_release);
        xSemaphoreGive(g_catalog_mutex);
        xTaskNotifyGive(g_worker);
        LOGE(TAG, "Cannot invalidate artifact index for %s", id);
        return false;
    }
    char path[kPathSize], backup[kPathSize];
    snprintf(path, sizeof(path), "%s/%s%s", kDirectory, id, artifact_suffix(artifact));
    snprintf(backup, sizeof(backup), "%s/%s%s.bak", kDirectory, id, artifact_suffix(artifact));
    bool restored = true;
    if (!Storage.exists(path) && Storage.exists(backup) && !Storage.rename(backup, path)) {
        restored = false;
        LOGE(TAG, "Cannot restore note artifact backup for %s", id);
    }
    const bool written = restored && storage_write_atomic(path, json, length);
    BasicJsonDocument<PsramJsonAllocator> metadata(2048);
    const String wav_path = g_store.data_path(id);
    indexed = voice_notes_metadata_read_artifacts(wav_path.c_str(), metadata.to<JsonObject>()) &&
        !metadata.overflowed() && g_store.patch_entry(id, metadata.as<JsonObject>()) &&
        g_store.set_root_uint32("artifact_schema", 1);
    g_catalog_ready.store(indexed, std::memory_order_release);
    g_catalog_revision.fetch_add(1, std::memory_order_release);
    xSemaphoreGive(g_catalog_mutex);
    if (!indexed) {
        LOGE(TAG, "Cannot update artifact index for %s", id);
        xTaskNotifyGive(g_worker);
    }
    if (!written) {
        LOGE(TAG, "Cannot save note artifact for %s", id);
        return false;
    }
    return indexed;
}

VoiceNoteFileStatus voice_notes_remove(const char* id) {
    if (!voice_notes_catalog_ready() || !id || xSemaphoreTake(g_catalog_mutex, portMAX_DELAY) != pdTRUE)
        return VoiceNoteFileStatus::Error;
    VoiceNoteFileStatus result = VoiceNoteFileStatus::NotFound;
    if (g_store.exists(id)) {
        bool busy = false;
        for (const auto& reader_id : g_reader_ids) busy |= strcmp(reader_id, id) == 0;
        if (busy) result = VoiceNoteFileStatus::Busy;
        else {
            const StorageMutationGuard guard;
            bool removed = bool(guard) && g_store.set_root_uint32("artifact_schema", 0);
            char path[kPathSize];
            for (const char* suffix : {".json", ".json.bak", ".json.tmp",
                                       ".enrichment.json", ".enrichment.json.bak", ".enrichment.json.tmp"}) {
                if (!removed) break;
                snprintf(path, sizeof(path), "%s/%s%s", kDirectory, id, suffix);
                if (Storage.exists(path) && !Storage.remove(path)) {
                    LOGE(TAG, "Cannot remove note artifact for %s", id);
                    removed = false;
                    break;
                }
            }
            if (removed) removed = g_store.remove(id);
            if (removed) removed = g_store.set_root_uint32("artifact_schema", 1);
            if (!removed && guard) {
                g_catalog_ready.store(false, std::memory_order_release);
                xTaskNotifyGive(g_worker);
            }
            if (guard) g_catalog_revision.fetch_add(1, std::memory_order_release);
            result = removed ? VoiceNoteFileStatus::Ready : VoiceNoteFileStatus::Error;
        }
    }
    xSemaphoreGive(g_catalog_mutex);
    return result;
}
String voice_notes_path(const char* id) { return g_store.data_path(id); }

#endif // HAS_VOICE_NOTES
