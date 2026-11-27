#pragma once

#include "psram_json_allocator.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// Maximum PATCH body size accepted (metadata fields only).
// Shared between fs_indexed_store.cpp and web_portal_fs_store.cpp.
#define FS_STORE_PATCH_MAX_BYTES 1024
#define FS_STORE_RECENT_MAX_ENTRIES 20

// FsIndexedStore — manifest-indexed collection on the selected Storage backend.
//
// Maintains a _index.json manifest alongside data files so that list
// operations read a single file rather than iterating every document.
//
// Thread-safe: all public methods are mutex-protected and may be called from
// the web server task and the application task concurrently.
//
// Usage:
//   static const char* kFields[] = {"created_at", "duration_ms"};
//   static FsIndexedStore store("/storage/sessions", kFields, 2);
//
//   // After LittleFS.begin():
//   store.begin();
//
//   // Add a document (firmware writes data; portal never POSTs raw documents):
//   DynamicJsonDocument meta(256);
//   meta["created_at"] = (uint32_t)time(nullptr);
//   meta["duration_ms"] = 1234;
//   store.add("sess_1714900000", full_json_string, meta.as<JsonObject>());
//
//   // List (fast — returns cached manifest JSON):
//   String manifest = store.list();
//
//   // Check existence (manifest-only, no file I/O):
//   if (store.exists("sess_1714900000")) { ... }
//
//   // Get the filesystem path for streaming via AsyncFileResponse:
//   String path = store.data_path("sess_1714900000");
//
//   // Delete:
//   store.remove("sess_1714900000");
//
//   // Update metadata in both manifest and data file:
//   DynamicJsonDocument patch(128);
//   patch["notes"] = "Updated";
//   store.patch_meta("sess_1714900000", patch.as<JsonObject>());
//   // Or from a raw JSON string (web handler convenience):
//   store.patch_meta("sess_1714900000", "{\"notes\":\"Updated\"}");

// Descriptor for a root-level manifest field that lives alongside the entries array.
//
// Root fields are feature-defined and persist through load/rebuild/sort cycles.
// Currently only TYPE_UINT32 is supported; extend the union and the switch statements
// in fs_indexed_store.cpp when additional types are needed.
//
// Usage:
//   static const FsIndexedStoreRootField kRootFields[] = {
//       {"next_id", FsIndexedStoreRootField::TYPE_UINT32, {.default_uint32 = 1}},
//   };
struct FsIndexedStoreRootField {
    const char* name;             // field name in the manifest root, e.g. "next_id"
    enum Type : uint8_t {
        TYPE_UINT32 = 0,
    } type;
    union {
        uint32_t default_uint32;  // valid when type == TYPE_UINT32
    };
};

enum class FsIndexedStoreReadResult {
    Valid,
    Invalid,
    IoError,
};

using FsIndexedStoreMetadataReader = FsIndexedStoreReadResult (*)(const char* path, JsonObject metadata);

class FsIndexedStore {
public:
    // base_path:        LittleFS directory, e.g. "/storage/sessions" (no trailing slash).
    // index_fields:     Array of field names to extract from data documents into the
    //                   manifest entry. Must remain valid for the lifetime of this object
    //                   (use static string literals). "created_at" is always included
    //                   in every manifest entry regardless of this list.
    // num_index_fields: Number of entries in index_fields.
    // root_fields:      Optional array of root-level manifest fields (feature-defined).
    //                   These fields are stored at the manifest root alongside "entries".
    //                   Defaults are injected when the manifest is rebuilt or when a
    //                   field is absent from an existing manifest (backward compatibility).
    //                   Must remain valid for the lifetime of this object.
    // num_root_fields:  Number of entries in root_fields.
    FsIndexedStore(const char* base_path,
                   const char* const* index_fields,
                   size_t num_index_fields,
                   const FsIndexedStoreRootField* root_fields = nullptr,
                   size_t num_root_fields = 0,
                   const char* payload_extension = ".json",
                   FsIndexedStoreMetadataReader metadata_reader = nullptr);
    ~FsIndexedStore() = default;

    // Call after Storage is mounted. Creates the base directory if missing.
    // Binary stores load their catalog here; JSON stores load it on first use.
    bool begin(bool (*checkpoint)() = nullptr);

    // Write a new document to disk and append its entry to the manifest.
    // id           — unique document identifier (caller-managed, e.g. timestamp string).
    // json_content — full JSON body to write as the data file.
    // index_meta   — metadata fields to store in the manifest entry. Only fields
    //                matching index_fields[] are copied. "created_at" is auto-generated
    //                from the system clock if the caller does not provide it.
    bool add(const char* id, const String& json_content, const JsonObject& index_meta);

    // Return the full JSON content of a single document, or "" if not found.
    String get(const char* id);

    // Return true if an entry with the given id exists in the manifest.
    // Manifest-only lookup — no file I/O.
    bool exists(const char* id);

    // Delete the data file and remove the entry from the manifest.
    // Returns false if the entry was not found or persistence failed.
    bool remove(const char* id);

    // Update metadata fields in both the manifest entry and the data file.
    // Only commits manifest changes after the data file write succeeds (rollback on failure).
    bool patch_meta(const char* id, const JsonObject& fields);

    // Convenience overload for web handlers that have a raw JSON string.
    bool patch_meta(const char* id, const String& json_patch);

    // Update fields in the manifest entry without touching the data file.
    // Use for metadata that lives only in the manifest (i.e. not duplicated in
    // the data file).  Returns false if the entry was not found or the
    // manifest write failed.
    bool patch_entry(const char* id, const JsonObject& fields);

    // Return the manifest JSON as a string (fast — serves from RAM cache), or
    // an empty string on load or rebuild failure.
    // Triggers a rebuild if the manifest has not yet been loaded.
    String list();

    // Copy cached index data into a caller-owned document without String copies.
    // cached_only forbids lazy filesystem loading/recovery in latency-sensitive callers.
    bool copy_manifest(JsonDocument& output, bool cached_only = false);
    bool copy_entry(const char* id, JsonObject output, bool cached_only = false);
    // Copies at most limit entries into an array, ordered by created_at and ID
    // descending. Selection scratch is allocated strictly in PSRAM.
    bool copy_recent(JsonDocument& output, size_t limit, bool cached_only = false);

    // Refresh configured binary metadata in one manifest write, preserving IDs,
    // timestamps and unrelated fields. Call only from an I/O-capable worker.
    bool refresh_metadata(bool (*checkpoint)() = nullptr);

    // Return the number of entries, or -1 on load or rebuild failure.
    int count();

    // Return the LittleFS filesystem path for a data file given its id.
    // Useful for AsyncFileResponse streaming in web handlers.
    String data_path(const char* id) const;

    // Read a root-level manifest field (mutex-protected, copies value on exit).
    // Returns false if the field is absent or has the wrong type.
    bool get_root_uint32(const char* name, uint32_t& out);

    // Write a root-level manifest field and flush the manifest to disk.
    // Returns false on manifest write failure; in-memory state is invalidated
    // on failure so the next access reloads from disk.
    bool set_root_uint32(const char* name, uint32_t value);

    // Atomically reserve and return the next auto-increment ID.
    // Reads the root field `field_name` (must be TYPE_UINT32), increments it
    // in the in-memory manifest, and persists to disk.  Returns 0 on failure.
    // Thread-safe — callers do not need external synchronization.
    // The `prefix` is prepended to form the full string id written into buf:
    //   e.g. prefix="sess_" → buf="sess_42"
    // buf must be at least 32 bytes.
    uint32_t allocate_id(const char* field_name, const char* prefix, char* buf, size_t buf_size);

    // Register an already-written data file in the manifest without touching its content.
    // Use when the caller writes the data file directly (e.g. via streaming serialization)
    // and only needs the manifest entry to be created.
    // created_at must be provided by the caller; it is NOT auto-generated.
    // Call begin() before writing a new binary payload so a missing index
    // rebuild cannot register that payload before this call.
    // Non-JSON stores allow created_at=0 to represent an unavailable clock.
    // Returns false if validation or the manifest write fails.
    bool register_pre_written(const char* id, uint32_t created_at, const JsonObject& index_meta);

    // Delete all data files and reset the manifest to an empty state.
    // Preserves root fields (e.g. next_id is reset to default).
    // Returns false if the manifest write failed.
    bool clear_all();

private:
    bool _ensure_loaded(bool (*checkpoint)() = nullptr);
    bool _rebuild_manifest(bool (*checkpoint)() = nullptr);
    bool _write_manifest();
    bool _atomic_write(const char* path, const String& content);
    bool _atomic_write_from_doc(const char* path, JsonDocument& doc);
    bool _sort_entries();
    void _inject_missing_root_fields();  // injects defaults for root fields absent from manifest
    void _data_path(const char* id, char* out, size_t out_len) const;
    void _manifest_path(char* out, size_t out_len) const;
    void _invalidate();

    const char*        _base_path;
    const char* const* _index_fields;
    size_t             _num_index_fields;
    const FsIndexedStoreRootField* _root_fields;
    size_t             _num_root_fields;
    const char*        _payload_extension;
    FsIndexedStoreMetadataReader _metadata_reader;
    SemaphoreHandle_t  _mutex;

    // In-memory state — protected by _mutex.
    // Stored as the concrete PSRAM-backed type so that delete is well-defined
    // (JsonDocument has no virtual destructor). Sized from manifest file on load,
    // or MANIFEST_REBUILD_CAPACITY on rebuild.
    BasicJsonDocument<PsramJsonAllocator>* _manifest_doc;
    String        _manifest_cache;
    bool          _loaded;
    bool          _needs_rebuild;
};
