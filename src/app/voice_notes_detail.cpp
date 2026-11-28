#include "voice_notes_detail.h"

#if HAS_VOICE_NOTES
#include "voice_notes.h"
#include "voice_notes_file.h"
#include "log_manager.h"
#include "ota_activity.h"
#include "rtos_task_utils.h"
#include <ctype.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <new>

namespace {
std::atomic<bool> busy{false};
std::atomic<std::shared_ptr<VoiceNotesDetail>*> pending{nullptr};
TaskHandle_t worker_handle = nullptr;
RtosTaskInternalAlloc worker_allocation = {};

bool checkpoint(const VoiceNotesDetail& detail) {
    VoiceNoteSnapshot recorder = {};
    voice_notes_snapshot(&recorder);
    return !detail.cancelled.load(std::memory_order_acquire) &&
        !detail.timed_out() &&
        !recorder.session_active && !ota_activity_is_busy();
}

class DetailReader {
public:
    DetailReader(File& file, VoiceNotesDetail& detail) : file_(file), detail_(detail) {}
    int read() {
        if (position_ == used_) {
            if (!checkpoint(detail_)) return -1;
            used_ = file_.read(buffer_, sizeof(buffer_));
            position_ = 0;
            if (!used_) return -1;
            vTaskDelay(1);
        }
        return buffer_[position_++];
    }
    size_t readBytes(char* output, size_t count) {
        size_t used = 0;
        while (used < count) {
            const int byte = read();
            if (byte < 0) break;
            output[used++] = static_cast<char>(byte);
        }
        return used;
    }
private:
    File& file_;
    VoiceNotesDetail& detail_;
    uint8_t buffer_[512];
    size_t position_ = 0;
    size_t used_ = 0;
};

bool valid_string(JsonVariantConst value, bool nonblank) {
    if (!value.is<const char*>()) return false;
    const JsonString text = value.as<JsonString>();
    if (!text.c_str() || strlen(text.c_str()) != text.size()) return false;
    if (!nonblank) return true;
    for (size_t i = 0; i < text.size(); ++i)
        if (!isspace(static_cast<unsigned char>(text.c_str()[i]))) return true;
    return false;
}

bool read_artifact(VoiceNotesDetail& detail, VoiceNoteArtifact artifact) {
    if (!checkpoint(detail)) return false;
    const bool transcript = artifact == VoiceNoteArtifact::Transcript;
    const char* field = transcript ? "transcript" : "enrichment";
    detail.document[field] = nullptr;
    File file;
    const VoiceNoteFileStatus status = voice_notes_open_artifact(detail.id, artifact, &file);
    if (!checkpoint(detail)) {
        file.close();
        return false;
    }
    if (status == VoiceNoteFileStatus::NotFound) return true;
    if (status != VoiceNoteFileStatus::Ready) {
        if (transcript) return false;
        detail.document["enrichment_error"] = "Saved title and summary are unavailable";
        return true;
    }
    JsonDocument saved(&detail.allocator);
    DetailReader reader(file, detail);
    const DeserializationError error = deserializeJson(saved, reader);
    file.close();
    if (!checkpoint(detail) || error == DeserializationError::NoMemory || saved.overflowed())
        return false;
    JsonObjectConst value = saved[field].as<JsonObjectConst>();
    const bool valid = !error && !value.isNull() && value["model"].is<const char*>() &&
        value["created_at"].is<uint32_t>() &&
        (transcript ? value["text"].is<const char*>() :
         valid_string(value["title"], true) && valid_string(value["summary"], false));
    if (!valid) {
        if (!transcript) {
            detail.document["enrichment_error"] = "Saved title and summary are invalid";
            return true;
        }
        detail.status = 500;
        detail.error = "Saved transcript is invalid";
        return false;
    }
    return detail.document[field].set(value) && !detail.document.overflowed();
}

void load_detail(VoiceNotesDetail& detail) {
    if (!checkpoint(detail)) return;
    File recording;
    const VoiceNoteFileStatus status = voice_notes_open(detail.id, &recording);
    if (status != VoiceNoteFileStatus::Ready) {
        if (status == VoiceNoteFileStatus::NotFound) {
            detail.status = 404;
            detail.error = "Note not found";
        } else if (status == VoiceNoteFileStatus::Busy) {
            detail.status = 409;
            detail.error = "Note is busy";
        }
        return;
    }
    detail.document["enrichment_error"] = "";
    const bool loaded = checkpoint(detail) &&
        voice_notes_read_metadata(detail.id, detail.document["note"].to<JsonObject>()) &&
        read_artifact(detail, VoiceNoteArtifact::Transcript) &&
        read_artifact(detail, VoiceNoteArtifact::Enrichment) && !detail.document.overflowed();
    voice_notes_close(&recording, detail.id);
    if (loaded && checkpoint(detail)) {
        detail.status = 200;
        detail.error = nullptr;
    }
}

void worker(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        std::unique_ptr<std::shared_ptr<VoiceNotesDetail>> owner(
            pending.exchange(nullptr, std::memory_order_acquire));
        if (!owner) continue;
        VoiceNotesDetail& detail = **owner;
        load_detail(detail);
        if (detail.status != 200)
            LOGW("VoiceNotes", "Detail load failed: %s", detail.error);
        detail.complete.store(true, std::memory_order_release);
    }
}
}

VoiceNotesDetail::VoiceNotesDetail(const char* note_id)
    : allocator(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
      document(&allocator), started_ms(esp_timer_get_time() / 1000) {
    strlcpy(id, note_id, sizeof(id));
}

VoiceNotesDetail::~VoiceNotesDetail() {
    busy.store(false, std::memory_order_release);
}

bool VoiceNotesDetail::timed_out() const {
    return uint32_t(esp_timer_get_time() / 1000 - started_ms) >= VOICE_NOTES_DETAIL_TIMEOUT_MS;
}

std::shared_ptr<VoiceNotesDetail> voice_notes_detail_request(const char* id) {
    if (!voice_notes_id_valid(id) || !voice_notes_catalog_ready() ||
        busy.exchange(true, std::memory_order_acq_rel)) return nullptr;
    std::shared_ptr<VoiceNotesDetail> detail(new (std::nothrow) VoiceNotesDetail(id));
    if (!detail) {
        busy.store(false, std::memory_order_release);
        LOGE("VoiceNotes", "Cannot allocate note detail job");
        return nullptr;
    }
    auto* owner = new (std::nothrow) std::shared_ptr<VoiceNotesDetail>(detail);
    if (!owner) {
        LOGE("VoiceNotes", "Cannot allocate note detail ownership");
        return nullptr;
    }
    if (!worker_handle && !rtos_create_task_internal_stack(
            worker, "VoiceDetail", 6144, nullptr, 1, &worker_handle, &worker_allocation)) {
        delete owner;
        LOGE("VoiceNotes", "Cannot create note detail worker");
        return nullptr;
    }
    pending.store(owner, std::memory_order_release);
    xTaskNotifyGive(worker_handle);
    return detail;
}
#endif
