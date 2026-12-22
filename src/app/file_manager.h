#pragma once

#include <stddef.h>
#include <stdint.h>
#include <atomic>

constexpr size_t FILE_MANAGER_PAGE_SIZE = 100;
constexpr size_t FILE_MANAGER_PATH_MAX_BYTES = 191;
constexpr size_t FILE_MANAGER_CURSOR_MAX_BYTES = 640;
constexpr uint32_t FILE_MANAGER_UPLOAD_INACTIVITY_MS = 60000;
constexpr uint32_t FILE_MANAGER_WORKER_DEADLINE_MS = 120000;

enum class FileManagerSort : uint8_t {
    Name,
    Modified,
};

enum class FileManagerNameMode : uint8_t {
    Filename,
    AssetId,
};

struct FileManagerOperations {
    bool upload;
    bool download;
    bool delete_file;
    bool browse_folders;
    bool create_folder;
    bool delete_folder;
    bool play;
};

struct FileManagerProvider {
    const char* id;
    const char* root;
    FileManagerOperations operations;
    FileManagerSort default_sort;
    bool default_descending;
    FileManagerNameMode name_mode;
    const char* name_pattern;
    size_t max_name_bytes;
    const char* required_extension;
    const char* const* accepted_extensions;
    size_t accepted_extension_count;
    bool max_upload_bytes_known;
    size_t max_upload_bytes;
    uint16_t runtime_catalog_limit;
    const char* runtime_catalog_label;
    const char* warning;
};

struct FileManagerEntry {
    char path[FILE_MANAGER_PATH_MAX_BYTES + 1];
    uint8_t name_offset;
    bool directory;
    bool has_size;
    uint64_t size_bytes;
    bool has_modified;
    int64_t modified_at;

    const char* name() const { return path + name_offset; }
};

struct FileManagerPage {
    FileManagerEntry* entries;
    size_t count;
    uint64_t total_entries;
    uint64_t total_files;
    bool has_more;
    uint32_t skipped_entries;
    char next_cursor[FILE_MANAGER_CURSOR_MAX_BYTES];
};

enum class FileManagerResult : uint8_t {
    Ok,
    InvalidPath,
    InvalidCursor,
    NotFound,
    Unavailable,
    Busy,
    Cancelled,
    AllocationFailure,
    IoError,
    Unsupported,
    Conflict,
    TraversalLimit,
    InvalidContent,
    TooLarge,
    CommittedWarning,
};

enum class FileManagerStorageMutation : uint8_t {
    CreateDirectory,
    DeleteFile,
    DeleteDirectory,
};

struct FileManagerUpload;

const FileManagerProvider* file_manager_provider_find(const char* id);
bool file_manager_directory_is_allowed(const FileManagerProvider& provider, const char* path);
bool file_manager_file_is_allowed(const FileManagerProvider& provider, const char* path);
void file_manager_effective_operations(const FileManagerProvider& provider, const char* path,
                                       FileManagerOperations* operations);
FileManagerResult file_manager_list_page(const FileManagerProvider& provider, const char* path,
                                         FileManagerSort sort, bool descending, const char* cursor,
                                         FileManagerPage* page,
                                         const std::atomic<bool>* cancelled = nullptr);
void file_manager_page_release(FileManagerPage* page);
FileManagerResult file_manager_storage_mutate(FileManagerStorageMutation operation, const char* path,
                                             const std::atomic<bool>* cancelled = nullptr,
                                             const char* provider_id = "storage");
FileManagerResult file_manager_upload_begin(const char* path, size_t total, FileManagerUpload** upload,
                                            const char* provider_id = "storage");
FileManagerResult file_manager_upload_write(FileManagerUpload* upload, const uint8_t* data,
                                                   size_t length, size_t offset, size_t total);
FileManagerResult file_manager_upload_finish(FileManagerUpload* upload,
                                                    const std::atomic<bool>* cancelled);
FileManagerResult file_manager_upload_abort(FileManagerUpload* upload);
