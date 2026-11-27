#pragma once

#include "board_config.h"

#if HAS_VOICE_NOTES
#include "bounded_psram_json_allocator.h"
#include <ArduinoJson.h>
#include <atomic>
#include <memory>

struct VoiceNotesDetail {
    explicit VoiceNotesDetail(const char* note_id);
    ~VoiceNotesDetail();
    bool timed_out() const;

    BoundedPsramJsonAllocator allocator;
    JsonDocument document;
    std::atomic<bool> complete{false};
    std::atomic<bool> cancelled{false};
    char id[17];
    const uint32_t started_ms;
    int status = 503;
    const char* error = "Note details temporarily unavailable";
};

constexpr uint32_t VOICE_NOTES_DETAIL_TIMEOUT_MS = 30000;

// Single in-flight detail, including response ownership; never waits for storage.
std::shared_ptr<VoiceNotesDetail> voice_notes_detail_request(const char* id);
#endif
