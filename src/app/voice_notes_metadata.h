#pragma once

#include "fs_indexed_store.h"

FsIndexedStoreReadResult voice_notes_metadata_read_metadata(const char* path, JsonObject metadata);
bool voice_notes_metadata_read_artifacts(const char* wav_path, JsonObject metadata);
