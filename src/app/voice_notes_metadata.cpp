#include "board_config.h"

#if HAS_VOICE_NOTES

#include "voice_notes_metadata.h"
#include "storage.h"
#include "voice_wav.h"
#include "bounded_psram_json_allocator.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

bool voice_notes_metadata_read_artifacts(const char* wav_path, JsonObject metadata) {
    const size_t length = strlen(wav_path);
    if (length >= 8 && strcmp(wav_path + length - 8, ".wav.tmp") == 0) {
        metadata["has_transcript"] = false;
        metadata["has_enrichment"] = false;
        metadata["title"] = nullptr;
        metadata["enrichment_error"] = "";
        return true;
    }
    if (length < 4 || strcmp(wav_path + length - 4, ".wav") != 0) return false;
    char path[256];
    bool present[2] = {};
    for (unsigned i = 0; i < 2; ++i) {
        const char* suffix = i ? ".enrichment.json" : ".json";
        const int count = snprintf(path, sizeof(path), "%.*s%s", int(length - 4), wav_path, suffix);
        if (count < 0 || size_t(count) + 4 >= sizeof(path)) return false;
        present[i] = Storage.exists(path);
        if (!present[i]) {
            memcpy(path + count, ".bak", 5);
            present[i] = Storage.exists(path);
        }
    }
    metadata["has_transcript"] = present[0];
    metadata["has_enrichment"] = present[1];
    metadata["title"] = nullptr;
    metadata["enrichment_error"] = "";
    if (!present[1]) return true;
    File file = Storage.open(path, "r");
    if (!file) return false;
    BoundedPsramJsonAllocator allocator(32 * 1024);
    JsonDocument filter(&allocator), saved(&allocator);
    filter["enrichment"]["title"] = true;
    if (filter.overflowed()) { file.close(); return false; }
    const DeserializationError error = deserializeJson(saved, file, DeserializationOption::Filter(filter));
    file.close();
    if (error == DeserializationError::NoMemory || saved.overflowed()) return false;
    const JsonString title = saved["enrichment"]["title"].as<JsonString>();
    bool nonblank = false;
    if (title.c_str() && strlen(title.c_str()) == title.size()) {
        for (size_t i = 0; i < title.size(); ++i) {
            if (!isspace(static_cast<unsigned char>(title.c_str()[i]))) { nonblank = true; break; }
        }
    }
    if (error || !nonblank) metadata["enrichment_error"] = "Saved title and summary are invalid";
    else metadata["title"] = JsonString(title.c_str(), title.size(), JsonString::Copied);
    return true;
}

FsIndexedStoreReadResult voice_notes_metadata_read_metadata(const char* path, JsonObject metadata) {
    File file = Storage.open(path, "r");
    if (!file) return FsIndexedStoreReadResult::IoError;

    const uint64_t file_size = file.size();
    if (file_size < VOICE_WAV_HEADER_BYTES) {
        file.close();
        return FsIndexedStoreReadResult::Invalid;
    }

    uint8_t header[VOICE_WAV_HEADER_BYTES];
    const size_t read = file.read(header, sizeof(header));
    file.close();
    if (read != sizeof(header)) return FsIndexedStoreReadResult::IoError;

    VoiceWavInfo info = {};
    if (!voice_wav_read_header(header, sizeof(header), file_size, &info)) {
        return FsIndexedStoreReadResult::Invalid;
    }

    metadata["size_bytes"] = file_size;
    metadata["sample_rate"] = info.sample_rate;
    metadata["channels"] = info.channels;
    metadata["duration_ms"] = ((uint64_t)info.data_bytes / info.block_align) * 1000 / info.sample_rate;
    return voice_notes_metadata_read_artifacts(path, metadata)
        ? FsIndexedStoreReadResult::Valid : FsIndexedStoreReadResult::IoError;
}

#endif // HAS_VOICE_NOTES
