#include "file_manager.h"

#include "board_config.h"

#if HAS_FILESYSTEM
#if HAS_SOUND_PLAYER
#include "audio.h"
#include "music_catalog.h"
#include "sound_store.h"
#endif
#if HAS_IMAGE_LIBRARY
#include "image_binding.h"
#include "image_library.h"
#include "image_decoder.h"
#include "image_library_runtime.h"
#endif
#if HAS_TTF_FONTS
#include "font_store.h"
#endif
#include <Arduino.h>
#include "ota_activity.h"
#include "storage.h"
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <new>
#include <time.h>
#endif

#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace {

#if HAS_FILESYSTEM && HAS_SOUND_PLAYER
const char* const kMusicExtensions[] = {".mp3"};
const char* const kSoundExtensions[] = {".mp3"};
#endif
#if HAS_FILESYSTEM && HAS_IMAGE_LIBRARY
const char* const kImageExtensions[] = {".jpg", ".jpeg", ".png"};
#endif
#if HAS_FILESYSTEM && HAS_TTF_FONTS
const char* const kFontExtensions[] = {".ttf"};
#endif
#if HAS_FILESYSTEM && HAS_CAMERA
const char* const kSnapshotExtensions[] = {".jpg"};
#endif

#if HAS_FILESYSTEM
const FileManagerProvider kProviders[] = {
#if HAS_SOUND_PLAYER
    {
        "music", "/media", {true, true, true, true, false, false, false},
        FileManagerSort::Name, false, FileManagerNameMode::Filename,
        "Any supported filename; path separators and dot segments are not allowed",
        FILE_MANAGER_PATH_MAX_BYTES - sizeof("/media/") + 1,
        nullptr, kMusicExtensions, sizeof(kMusicExtensions) / sizeof(kMusicExtensions[0]),
        false, 0, MUSIC_TRACK_LIMIT, "tracks", nullptr,
    },
#endif
#if HAS_IMAGE_LIBRARY
    {
        "images", IMAGE_LIBRARY_ROOT, {true, true, true, true, false, false, false},
        FileManagerSort::Name, false, FileManagerNameMode::Filename,
        "Letters, digits, spaces, dots, underscores, and hyphens",
        FILE_MANAGER_PATH_MAX_BYTES - sizeof(IMAGE_LIBRARY_ROOT "/") + 1,
        nullptr, kImageExtensions, sizeof(kImageExtensions) / sizeof(kImageExtensions[0]),
        true, IMAGE_LIBRARY_UPLOAD_LIMIT_BYTES, IMAGE_LIBRARY_ENTRY_LIMIT, "images", nullptr,
    },
#endif
#if HAS_TTF_FONTS
    {
        "fonts", "/fonts", {true, true, true, false, false, false, false},
        FileManagerSort::Name, false, FileManagerNameMode::AssetId,
        "^[a-z0-9_-]{1,31}$",
        FONT_NAME_MAX_LEN - 1, ".ttf", kFontExtensions,
        sizeof(kFontExtensions) / sizeof(kFontExtensions[0]),
        false, 0, 0, nullptr, nullptr,
    },
#endif
#if HAS_SOUND_PLAYER
    {
        "sounds", "/sounds", {true, true, true, false, false, false, true},
        FileManagerSort::Name, false, FileManagerNameMode::AssetId,
        "^[a-zA-Z0-9_-]{1,31}$",
        SOUND_NAME_MAX_LEN - 1, ".mp3", kSoundExtensions,
        sizeof(kSoundExtensions) / sizeof(kSoundExtensions[0]),
        true, SOUND_MAX_FILE_SIZE, 0, nullptr, nullptr,
    },
#endif
#if HAS_CAMERA
    {
        "snapshots", "/camera", {false, true, true, true, false, true, false},
        FileManagerSort::Name, true, FileManagerNameMode::Filename,
        "Existing camera snapshot names only", FILE_MANAGER_PATH_MAX_BYTES,
        nullptr, kSnapshotExtensions,
        sizeof(kSnapshotExtensions) / sizeof(kSnapshotExtensions[0]), false, 0, 0, nullptr, nullptr,
    },
#endif
#if HAS_STORAGE_BROWSER
    {
        "storage", "/", {true, true, true, true, true, true, false},
        FileManagerSort::Name, false, FileManagerNameMode::Filename,
        "Any filename except path separators, dot segments, and control bytes",
        FILE_MANAGER_PATH_MAX_BYTES - 1, nullptr, nullptr, 0, false, 0, 0, nullptr,
        "Raw Storage is unmanaged. Changes can break configuration, assets, or indexed records; reboot may be needed.",
    },
#endif
    {},
};
constexpr size_t kProviderCount = sizeof(kProviders) / sizeof(kProviders[0]) - 1;
#endif

} // namespace

const FileManagerProvider* file_manager_provider_find(const char* id) {
#if HAS_FILESYSTEM
    if (!id) return nullptr;
    for (size_t index = 0; index < kProviderCount; ++index) {
        const FileManagerProvider* provider = &kProviders[index];
        if (strcmp(provider->id, id) == 0) return provider;
    }
#else
    (void)id;
#endif
    return nullptr;
}

#if HAS_FILESYSTEM
namespace {

struct CursorKey {
    char provider[16];
    char directory[FILE_MANAGER_PATH_MAX_BYTES + 1];
    char name[FILE_MANAGER_PATH_MAX_BYTES + 1];
    char path[FILE_MANAGER_PATH_MAX_BYTES + 1];
    FileManagerSort sort;
    bool descending;
    bool directory_entry;
    bool has_modified;
    int64_t modified_at;
};

bool canonical_path(const char* path) {
    if (!path) return false;
    const size_t length = strlen(path);
    if (length == 0 || length > FILE_MANAGER_PATH_MAX_BYTES || path[0] != '/') return false;
    if (length == 1) return true;
    if (path[length - 1] == '/') return false;

    const char* component = path + 1;
    for (const char* cursor = component;; ++cursor) {
        const unsigned char value = static_cast<unsigned char>(*cursor);
        if (value == '\\' || (value != '\0' && (value < 0x20 || value == 0x7f))) return false;
        if (value == '/' || value == '\0') {
            const size_t component_length = static_cast<size_t>(cursor - component);
            if (component_length == 0 ||
                (component_length == 1 && component[0] == '.') ||
                (component_length == 2 && component[0] == '.' && component[1] == '.')) return false;
            if (value == '\0') return true;
            component = cursor + 1;
        }
    }
}

bool canonical_name_component(const char* name) {
    if (!name || !name[0] || strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
        strlen(name) > FILE_MANAGER_PATH_MAX_BYTES) return false;
    for (const unsigned char* cursor = reinterpret_cast<const unsigned char*>(name); *cursor; ++cursor) {
        if (*cursor == '/' || *cursor == '\\' || *cursor < 0x20 || *cursor == 0x7f) return false;
    }
    return true;
}

bool path_within_root(const FileManagerProvider& provider, const char* path) {
    if (strcmp(provider.root, "/") == 0) return path[0] == '/';
    const size_t root_length = strlen(provider.root);
    return strncmp(provider.root, path, root_length) == 0 &&
        (path[root_length] == '\0' || path[root_length] == '/');
}

bool path_component_is_date(const char* value, size_t length) {
    if (length != 8) return false;
    for (size_t index = 0; index < length; ++index) {
        if (value[index] < '0' || value[index] > '9') return false;
    }
    return true;
}

const char* basename_of(const char* path) {
    const char* separator = strrchr(path, '/');
    return separator ? separator + 1 : path;
}

#if HAS_TTF_FONTS
FileManagerResult font_result(FontStoreResult result) {
    switch (result) {
        case FontStoreResult::Ok: return FileManagerResult::Ok;
        case FontStoreResult::Invalid: return FileManagerResult::InvalidContent;
        case FontStoreResult::NotFound: return FileManagerResult::NotFound;
        case FontStoreResult::Duplicate: return FileManagerResult::Conflict;
        case FontStoreResult::Busy: return FileManagerResult::Busy;
        case FontStoreResult::Unavailable: return FileManagerResult::Unavailable;
        case FontStoreResult::IoError: return FileManagerResult::IoError;
    }
    return FileManagerResult::IoError;
}
#endif

bool has_extension(const char* name, const char* extension, bool case_insensitive) {
    const size_t name_length = strlen(name);
    const size_t extension_length = strlen(extension);
    if (name_length <= extension_length) return false;
    const char* suffix = name + name_length - extension_length;
    return case_insensitive ? strcasecmp(suffix, extension) == 0
                            : strcmp(suffix, extension) == 0;
}

bool accepted_extension(const FileManagerProvider& provider, const char* name) {
    for (size_t index = 0; index < provider.accepted_extension_count; ++index) {
        const bool insensitive = strcmp(provider.id, "images") == 0 ||
                                 strcmp(provider.id, "music") == 0 ||
                                 strcmp(provider.id, "snapshots") == 0;
        if (has_extension(name, provider.accepted_extensions[index], insensitive)) return true;
    }
    return false;
}

bool id_file_is_valid(const FileManagerProvider& provider, const char* name, char* id, size_t id_size) {
    if (!provider.required_extension || !has_extension(name, provider.required_extension, false)) return false;
    const size_t name_length = strlen(name);
    const size_t extension_length = strlen(provider.required_extension);
    const size_t id_length = name_length - extension_length;
    if (id_length == 0 || id_length >= id_size || id_length > provider.max_name_bytes) return false;
    memcpy(id, name, id_length);
    id[id_length] = '\0';
    if (strcmp(provider.id, "fonts") == 0) {
#if HAS_TTF_FONTS
        return font_store_validate_name(id);
#else
        return false;
#endif
    }
    if (strcmp(provider.id, "sounds") == 0) {
#if HAS_SOUND_PLAYER
        return sound_store_validate_name(id);
#else
        return false;
#endif
    }
    return false;
}

bool add_entry_path(const char* directory, const char* name, char* path, size_t capacity) {
    const char* base = basename_of(name);
    const int written = strcmp(directory, "/") == 0
        ? snprintf(path, capacity, "/%s", base)
        : snprintf(path, capacity, "%s/%s", directory, base);
    return written > 0 && static_cast<size_t>(written) < capacity;
}

int ascii_fold_compare(const char* left, const char* right) {
    while (*left && *right) {
        unsigned char a = static_cast<unsigned char>(*left++);
        unsigned char b = static_cast<unsigned char>(*right++);
        if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b + ('a' - 'A'));
        if (a != b) return a < b ? -1 : 1;
    }
    if (*left) return 1;
    if (*right) return -1;
    return 0;
}

int entry_compare(const FileManagerEntry& left, const FileManagerEntry& right,
                  FileManagerSort sort, bool descending) {
    if (left.directory != right.directory) return left.directory ? -1 : 1;
    if (sort == FileManagerSort::Modified) {
        if (left.has_modified != right.has_modified) return left.has_modified ? -1 : 1;
        if (left.has_modified && left.modified_at != right.modified_at) {
            const bool before = descending ? left.modified_at > right.modified_at
                                          : left.modified_at < right.modified_at;
            return before ? -1 : 1;
        }
    }
    const int name_order = ascii_fold_compare(left.name(), right.name());
    if (name_order != 0) {
        if (sort == FileManagerSort::Name && descending) return -name_order;
        return name_order;
    }
    return strcmp(left.path, right.path);
}

bool entry_after_cursor(const FileManagerEntry& entry, const CursorKey& cursor) {
    FileManagerEntry key = {};
    memcpy(key.path, cursor.path, strlen(cursor.path) + 1);
    key.name_offset = static_cast<uint8_t>(strlen(cursor.path) - strlen(cursor.name));
    key.directory = cursor.directory_entry;
    key.has_modified = cursor.has_modified;
    key.modified_at = cursor.modified_at;
    return entry_compare(entry, key, cursor.sort, cursor.descending) > 0;
}

void write_u16(uint8_t*& out, uint16_t value) {
    *out++ = static_cast<uint8_t>(value);
    *out++ = static_cast<uint8_t>(value >> 8);
}

void write_u64(uint8_t*& out, uint64_t value) {
    for (uint8_t index = 0; index < 8; ++index) *out++ = static_cast<uint8_t>(value >> (index * 8));
}

uint16_t read_u16(const uint8_t*& input) {
    const uint16_t value = static_cast<uint16_t>(input[0]) |
        static_cast<uint16_t>(input[1]) << 8;
    input += 2;
    return value;
}

uint64_t read_u64(const uint8_t*& input) {
    uint64_t value = 0;
    for (uint8_t index = 0; index < 8; ++index) value |= static_cast<uint64_t>(*input++) << (index * 8);
    return value;
}

constexpr char kBase64UrlAlphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

bool encode_cursor(const FileManagerProvider& provider, const char* directory, FileManagerSort sort,
                   bool descending, const FileManagerEntry& entry, char* output, size_t output_size) {
    const size_t provider_length = strlen(provider.id);
    const size_t directory_length = strlen(directory);
    const size_t name_length = strlen(entry.name());
    uint8_t raw[5 + 8 + 1 + 2 + 2 + 16 + FILE_MANAGER_PATH_MAX_BYTES * 2];
    uint8_t* cursor = raw;
    *cursor++ = 1;
    *cursor++ = static_cast<uint8_t>(sort);
    *cursor++ = descending ? 1 : 0;
    *cursor++ = entry.directory ? 1 : 0;
    *cursor++ = entry.has_modified ? 1 : 0;
    write_u64(cursor, static_cast<uint64_t>(entry.modified_at));
    *cursor++ = static_cast<uint8_t>(provider_length);
    write_u16(cursor, static_cast<uint16_t>(directory_length));
    write_u16(cursor, static_cast<uint16_t>(name_length));
    memcpy(cursor, provider.id, provider_length);
    cursor += provider_length;
    memcpy(cursor, directory, directory_length);
    cursor += directory_length;
    memcpy(cursor, entry.name(), name_length);
    cursor += name_length;

    size_t output_index = 0;
    uint32_t accumulator = 0;
    uint8_t bits = 0;
    for (const uint8_t* input = raw; input < cursor; ++input) {
        accumulator = (accumulator << 8) | *input;
        bits = static_cast<uint8_t>(bits + 8);
        while (bits >= 6) {
            bits = static_cast<uint8_t>(bits - 6);
            if (output_index + 1 >= output_size) return false;
            output[output_index++] = kBase64UrlAlphabet[(accumulator >> bits) & 0x3f];
        }
    }
    if (bits) {
        if (output_index + 1 >= output_size) return false;
        output[output_index++] = kBase64UrlAlphabet[(accumulator << (6 - bits)) & 0x3f];
    }
    output[output_index] = '\0';
    return true;
}

int base64url_value(char value) {
    if (value >= 'A' && value <= 'Z') return value - 'A';
    if (value >= 'a' && value <= 'z') return value - 'a' + 26;
    if (value >= '0' && value <= '9') return value - '0' + 52;
    if (value == '-') return 62;
    if (value == '_') return 63;
    return -1;
}

bool decode_cursor(const char* encoded, const FileManagerProvider& provider, const char* directory,
                   FileManagerSort sort, bool descending, CursorKey* result) {
    if (!encoded || !*encoded || strlen(encoded) >= FILE_MANAGER_CURSOR_MAX_BYTES || !result) return false;
    uint8_t raw[5 + 8 + 1 + 2 + 2 + 16 + FILE_MANAGER_PATH_MAX_BYTES * 2];
    size_t raw_length = 0;
    uint32_t accumulator = 0;
    uint8_t bits = 0;
    for (const char* input = encoded; *input; ++input) {
        const int value = base64url_value(*input);
        if (value < 0 || raw_length >= sizeof(raw)) return false;
        accumulator = (accumulator << 6) | static_cast<uint32_t>(value);
        bits = static_cast<uint8_t>(bits + 6);
        if (bits >= 8) {
            bits = static_cast<uint8_t>(bits - 8);
            raw[raw_length++] = static_cast<uint8_t>(accumulator >> bits);
        }
    }
    if (bits >= 6 || (bits && (accumulator & ((1U << bits) - 1U)) != 0) || raw_length < 20) return false;

    memset(result, 0, sizeof(*result));
    result->sort = sort;
    result->descending = descending;
    const uint8_t* cursor = raw;
    if (*cursor++ != 1 || *cursor++ != static_cast<uint8_t>(sort) ||
        *cursor++ != static_cast<uint8_t>(descending) || *cursor > 1) return false;
    result->directory_entry = *cursor++ != 0;
    if (*cursor > 1) return false;
    result->has_modified = *cursor++ != 0;
    result->modified_at = static_cast<int64_t>(read_u64(cursor));
    const size_t provider_length = *cursor++;
    const size_t directory_length = read_u16(cursor);
    const size_t name_length = read_u16(cursor);
    const size_t remaining = raw_length - static_cast<size_t>(cursor - raw);
    if (provider_length == 0 || provider_length >= sizeof(result->provider) ||
        directory_length == 0 || directory_length > FILE_MANAGER_PATH_MAX_BYTES ||
        name_length == 0 || name_length > FILE_MANAGER_PATH_MAX_BYTES ||
        provider_length + directory_length + name_length != remaining) return false;
    if (memchr(cursor, '\0', provider_length + directory_length + name_length) != nullptr) return false;

    memcpy(result->provider, cursor, provider_length);
    cursor += provider_length;
    memcpy(result->directory, cursor, directory_length);
    cursor += directory_length;
    memcpy(result->name, cursor, name_length);
    if (!canonical_name_component(result->name)) return false;
    if (!add_entry_path(result->directory, result->name, result->path, sizeof(result->path))) return false;
    return strcmp(result->provider, provider.id) == 0 &&
        strcmp(result->directory, directory) == 0 &&
        canonical_path(result->path) && path_within_root(provider, result->path);
}

bool is_temporary_name(const char* name) {
    const size_t length = strlen(name);
    return strncmp(name, ".upload-", 8) == 0 ||
        (length >= 4 && strcmp(name + length - 4, ".tmp") == 0);
}

bool entry_is_eligible(const FileManagerProvider& provider, const char* path, const char* name,
                       bool directory, uint32_t* skipped) {
    if (strcmp(provider.id, "storage") == 0) return true;
    if (is_temporary_name(name)) return false;
    if (directory) {
        if (!provider.operations.browse_folders) return false;
        if (!file_manager_directory_is_allowed(provider, path)) {
            if (*skipped != UINT32_MAX) ++*skipped;
            return false;
        }
        return strcmp(path, provider.root) != 0;
    }
    if (!accepted_extension(provider, name)) return false;
    if (!file_manager_file_is_allowed(provider, path)) {
        if (*skipped != UINT32_MAX) ++*skipped;
        return false;
    }
    return true;
}

FileManagerEntry* allocate_page_entries() {
    const uint32_t capabilities = psramFound()
        ? MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    return static_cast<FileManagerEntry*>(heap_caps_malloc(
        sizeof(FileManagerEntry) * (FILE_MANAGER_PAGE_SIZE + 1), capabilities));
}

} // namespace

bool file_manager_directory_is_allowed(const FileManagerProvider& provider, const char* path) {
    if (!canonical_path(path) || !path_within_root(provider, path)) return false;
    if (strcmp(path, provider.root) == 0) return true;
    if (!provider.operations.browse_folders) return false;
    if (strcmp(provider.id, "images") == 0) {
#if HAS_IMAGE_LIBRARY
        return ImageLibraryCatalog::is_directory_path(path);
#else
        return false;
#endif
    }
    if (strcmp(provider.id, "snapshots") == 0) {
        const char* relative = path + strlen(provider.root) + 1;
        return strchr(relative, '/') == nullptr && path_component_is_date(relative, strlen(relative));
    }
    return true;
}

bool file_manager_file_is_allowed(const FileManagerProvider& provider, const char* path) {
    if (!canonical_path(path) || !path_within_root(provider, path) || strcmp(path, provider.root) == 0)
        return false;
    const char* name = basename_of(path);
    if (strcmp(provider.id, "storage") == 0) return true;
    if (strcmp(provider.id, "music") == 0) {
#if HAS_SOUND_PLAYER
        return MusicCatalog::is_canonical_path(path);
#else
        return false;
#endif
    }
    if (strcmp(provider.id, "images") == 0) {
#if HAS_IMAGE_LIBRARY
        return ImageLibraryCatalog::is_image_path(path);
#else
        return false;
#endif
    }
    if (strcmp(provider.id, "fonts") == 0 || strcmp(provider.id, "sounds") == 0) {
        if (strchr(path + strlen(provider.root) + 1, '/')) return false;
        char asset_id[32];
        return id_file_is_valid(provider, name, asset_id, sizeof(asset_id));
    }
    if (strcmp(provider.id, "snapshots") == 0) {
        const char* relative = path + strlen(provider.root) + 1;
        const char* separator = strchr(relative, '/');
        if (!separator) return strcmp(relative, "latest.jpg") == 0;
        if (strchr(separator + 1, '/') || !path_component_is_date(relative, static_cast<size_t>(separator - relative)))
            return false;
        const char* filename = separator + 1;
        const size_t length = strlen(filename);
        if (length != 10 || strcmp(filename + 6, ".jpg") != 0) return false;
        for (size_t index = 0; index < 6; ++index) {
            if (filename[index] < '0' || filename[index] > '9') return false;
        }
        return true;
    }
    return false;
}

void file_manager_effective_operations(const FileManagerProvider& provider, const char* path,
                                       FileManagerOperations* operations) {
    if (!operations) return;
    *operations = provider.operations;
    if (!file_manager_directory_is_allowed(provider, path)) {
        *operations = {};
        return;
    }
    if (strcmp(provider.id, "storage") != 0 && strcmp(path, provider.root) != 0)
        operations->upload = false;
}

FileManagerResult file_manager_list_page(const FileManagerProvider& provider, const char* path,
                                         FileManagerSort sort, bool descending, const char* cursor,
                                         FileManagerPage* page,
                                         const std::atomic<bool>* cancelled) {
    if (!page) return FileManagerResult::Unavailable;
    *page = {};
    if (cancelled && cancelled->load(std::memory_order_acquire)) return FileManagerResult::Cancelled;
    if (!file_manager_directory_is_allowed(provider, path)) return FileManagerResult::InvalidPath;
    if (sort != FileManagerSort::Name && sort != FileManagerSort::Modified) return FileManagerResult::InvalidPath;

    CursorKey cursor_key = {};
    const bool has_cursor = cursor && cursor[0];
    if (has_cursor && !decode_cursor(cursor, provider, path, sort, descending, &cursor_key))
        return FileManagerResult::InvalidCursor;

    FileManagerEntry* entries = allocate_page_entries();
    if (!entries) return FileManagerResult::AllocationFailure;

    if (ota_activity_is_active()) {
        heap_caps_free(entries);
        return FileManagerResult::Busy;
    }
    if (!storage_mount()) {
        heap_caps_free(entries);
        return FileManagerResult::Unavailable;
    }
    if (!Storage.exists(path)) {
        if (strcmp(path, provider.root) == 0 && strcmp(provider.root, "/") != 0) {
            page->entries = entries;
            return FileManagerResult::Ok;
        }
        heap_caps_free(entries);
        return FileManagerResult::NotFound;
    }
    File directory = Storage.open(path, "r");
    if (!directory) {
        heap_caps_free(entries);
        return FileManagerResult::IoError;
    }
    if (!directory.isDirectory()) {
        directory.close();
        heap_caps_free(entries);
        return FileManagerResult::NotFound;
    }

    const uint32_t started = millis();
    size_t count = 0;
    uint64_t total_entries = 0;
    uint64_t total_files = 0;
    uint32_t skipped = 0;
    uint16_t since_yield = 0;
    for (File child = directory.openNextFile(); child; child = directory.openNextFile()) {
        if (++since_yield >= 16) {
            since_yield = 0;
            if (cancelled && cancelled->load(std::memory_order_acquire)) {
                child.close();
                directory.close();
                heap_caps_free(entries);
                return FileManagerResult::Cancelled;
            }
            if (ota_activity_is_active() || uint32_t(millis() - started) >= FILE_MANAGER_WORKER_DEADLINE_MS) {
                child.close();
                directory.close();
                heap_caps_free(entries);
                return FileManagerResult::Busy;
            }
#if defined(taskYIELD)
            taskYIELD();
#endif
        }
        const char* name = basename_of(child.name());
        char child_path[FILE_MANAGER_PATH_MAX_BYTES + 1] = {};
        const bool child_path_valid = add_entry_path(path, name, child_path, sizeof(child_path)) &&
            canonical_path(child_path);
        const bool is_directory = child.isDirectory();
        if (!child_path_valid) {
            if (strcmp(provider.id, "storage") == 0 ||
                (is_directory && provider.operations.browse_folders) ||
                (!is_directory && accepted_extension(provider, name))) {
                if (skipped != UINT32_MAX) ++skipped;
            }
            child.close();
            continue;
        }
        if (entry_is_eligible(provider, child_path, name, is_directory, &skipped)) {
            ++total_entries;
            if (!is_directory) ++total_files;
            FileManagerEntry item = {};
            strlcpy(item.path, child_path, sizeof(item.path));
            item.name_offset = static_cast<uint8_t>(strlen(child_path) - strlen(name));
            item.directory = is_directory;
            item.has_size = !is_directory;
            item.size_bytes = is_directory ? 0 : child.size();
            const time_t modified = child.getLastWrite();
            item.has_modified = modified > 0;
            item.modified_at = item.has_modified ? static_cast<int64_t>(modified) : 0;
            if (!has_cursor || entry_after_cursor(item, cursor_key)) {
                size_t position = 0;
                while (position < count && entry_compare(entries[position], item, sort, descending) <= 0)
                    ++position;
                if (position <= FILE_MANAGER_PAGE_SIZE) {
                    if (count < FILE_MANAGER_PAGE_SIZE + 1) ++count;
                    for (size_t move = count - 1; move > position; --move) entries[move] = entries[move - 1];
                    entries[position] = item;
                }
            }
        }
        child.close();
    }
    directory.close();
    if (cancelled && cancelled->load(std::memory_order_acquire)) {
        heap_caps_free(entries);
        return FileManagerResult::Cancelled;
    }
    page->entries = entries;
    page->count = count > FILE_MANAGER_PAGE_SIZE ? FILE_MANAGER_PAGE_SIZE : count;
    page->total_entries = total_entries;
    page->total_files = total_files;
    page->has_more = count > FILE_MANAGER_PAGE_SIZE;
    page->skipped_entries = skipped;
    if (page->has_more && !encode_cursor(provider, path, sort, descending,
                                         entries[FILE_MANAGER_PAGE_SIZE - 1],
                                         page->next_cursor, sizeof(page->next_cursor))) {
        file_manager_page_release(page);
        return FileManagerResult::AllocationFailure;
    }
    return FileManagerResult::Ok;
}

void file_manager_page_release(FileManagerPage* page) {
    if (!page) return;
    if (page->entries) heap_caps_free(page->entries);
    *page = {};
}

struct FileManagerUpload {
    File file;
    char destination[FILE_MANAGER_PATH_MAX_BYTES + 1]{};
    char temporary[FILE_MANAGER_PATH_MAX_BYTES + 32]{};
    size_t total = 0;
    size_t received = 0;
    bool admitted = false;
    bool temporary_created = false;
    bool music = false;
    bool sound = false;
    bool font_owned = false;
    bool music_domain_admitted = false;
    uint8_t sound_header[4]{};
    size_t sound_header_length = 0;
#if HAS_TTF_FONTS
    FontUpload font;
#endif
#if HAS_IMAGE_LIBRARY
    bool image = false;
    ImageLibraryUploadContent content;
#endif
};

namespace {
std::atomic<uint32_t> s_upload_sequence{0};

FileManagerResult release_upload(FileManagerUpload* upload, bool remove_temporary,
                                 bool music_catalog_changed = false) {
    if (!upload) return FileManagerResult::Ok;
#if HAS_TTF_FONTS
    if (upload->font_owned) font_store_abort(upload->font);
#endif
    if (upload->file) upload->file.close();
    const bool removed = !remove_temporary || !upload->temporary_created ||
        Storage.remove(upload->temporary);
#if HAS_SOUND_PLAYER
    if (upload->music_domain_admitted)
        audio_music_storage_mutation_end(music_catalog_changed);
#else
    (void)music_catalog_changed;
#endif
    if (upload->admitted) {
#if HAS_IMAGE_LIBRARY
        if (upload->image) image_library_mutation_end();
        else
#endif
            storage_mutation_finish();
    }
    upload->~FileManagerUpload();
    heap_caps_free(upload);
    return removed ? FileManagerResult::Ok : FileManagerResult::IoError;
}
} // namespace

FileManagerResult file_manager_upload_begin(const char* path, size_t total, FileManagerUpload** output,
                                            const char* provider_id) {
    if (!output) return FileManagerResult::InvalidPath;
    *output = nullptr;
    const FileManagerProvider* provider = file_manager_provider_find(provider_id);
    if (!provider) return FileManagerResult::Unavailable;
    if (!file_manager_file_is_allowed(*provider, path)) return FileManagerResult::InvalidPath;
    const bool is_storage = strcmp(provider->id, "storage") == 0;
    const bool is_image = strcmp(provider->id, "images") == 0;
    const bool is_music = strcmp(provider->id, "music") == 0;
    const bool is_sound = strcmp(provider->id, "sounds") == 0;
    const bool is_font = strcmp(provider->id, "fonts") == 0;
    if (!is_storage && !is_image && !is_music && !is_sound && !is_font)
        return FileManagerResult::Unsupported;
    FileManagerOperations operations{};
    char upload_parent[FILE_MANAGER_PATH_MAX_BYTES + 1];
    strlcpy(upload_parent, path, sizeof(upload_parent));
    char* upload_slash = strrchr(upload_parent, '/');
    if (upload_slash == upload_parent) upload_parent[1] = '\0';
    else *upload_slash = '\0';
    file_manager_effective_operations(*provider, upload_parent, &operations);
    if (!operations.upload) return FileManagerResult::Unsupported;
    if (provider->max_upload_bytes_known && total > provider->max_upload_bytes)
        return FileManagerResult::TooLarge;
#if HAS_IMAGE_LIBRARY
    if (is_image && (!total || !image_library_upload_name_is_safe(path)))
        return FileManagerResult::InvalidContent;
#endif
#if HAS_SOUND_PLAYER
    if ((is_music || is_sound) && !total) return FileManagerResult::InvalidContent;
    if (is_sound && total > SOUND_MAX_FILE_SIZE) return FileManagerResult::TooLarge;
#endif
#if HAS_TTF_FONTS
    if (is_font && !total) return FileManagerResult::InvalidContent;
    if (is_font && !font_store_available()) return FileManagerResult::Unavailable;
#endif

    const uint32_t caps = psramFound() ? MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
                                       : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    void* memory = heap_caps_malloc(sizeof(FileManagerUpload), caps);
    if (!memory) return FileManagerResult::AllocationFailure;
    auto* upload = new (memory) FileManagerUpload{};

#if HAS_TTF_FONTS
    if (is_font) {
        const char* id = basename_of(path);
        const size_t name_length = strlen(id) - strlen(provider->required_extension);
        char asset_id[FONT_NAME_MAX_LEN];
        if (name_length >= sizeof(asset_id)) {
            upload->~FileManagerUpload();
            heap_caps_free(upload);
            return FileManagerResult::InvalidPath;
        }
        memcpy(asset_id, id, name_length);
        asset_id[name_length] = '\0';
        const FileManagerResult result = font_result(font_store_begin(upload->font, asset_id));
        if (result != FileManagerResult::Ok) {
            upload->~FileManagerUpload();
            heap_caps_free(upload);
            return result;
        }
        upload->font_owned = true;
        upload->total = total;
        strlcpy(upload->destination, path, sizeof(upload->destination));
        *output = upload;
        return FileManagerResult::Ok;
    }
#else
    if (is_font) {
        upload->~FileManagerUpload();
        heap_caps_free(upload);
        return FileManagerResult::Unavailable;
    }
#endif

    if (ota_activity_is_active()) {
        release_upload(upload, false);
        return FileManagerResult::Busy;
    }
    if (!storage_mount()) {
        release_upload(upload, false);
        return FileManagerResult::Unavailable;
    }
#if HAS_IMAGE_LIBRARY
    upload->image = is_image;
    upload->admitted = is_image ? image_library_mutation_begin() : storage_mutation_begin();
#else
    upload->admitted = storage_mutation_begin();
#endif
    if (!upload->admitted) {
        release_upload(upload, false);
        return FileManagerResult::Busy;
    }
#if HAS_SOUND_PLAYER
    if (is_music) {
        if (!audio_music_storage_mutation_begin()) {
            release_upload(upload, false);
            return FileManagerResult::Busy;
        }
        upload->music = true;
        upload->music_domain_admitted = true;
        uint8_t catalog_count = 0;
        if (!audio_get_music_catalog_count(&catalog_count) && Storage.exists(provider->root)) {
            release_upload(upload, false);
            return FileManagerResult::Unavailable;
        }
    }
#endif
    if (Storage.exists(path)) {
        release_upload(upload, false);
        return FileManagerResult::Conflict;
    }
#if HAS_SOUND_PLAYER
    upload->sound = is_sound;
#endif
#if HAS_IMAGE_LIBRARY
    if (is_image && !Storage.exists(provider->root) && !Storage.mkdir(provider->root)) {
        release_upload(upload, false);
        return FileManagerResult::IoError;
    }
#endif
    if ((is_music || is_sound) && !Storage.exists(provider->root) && !Storage.mkdir(provider->root)) {
        release_upload(upload, false);
        return FileManagerResult::IoError;
    }
    char parent[FILE_MANAGER_PATH_MAX_BYTES + 1];
    strlcpy(parent, path, sizeof(parent));
    char* slash = strrchr(parent, '/');
    if (slash == parent) parent[1] = '\0';
    else *slash = '\0';
    File directory = Storage.open(parent, "r");
    if (!directory || !directory.isDirectory()) {
        release_upload(upload, false);
        return FileManagerResult::NotFound;
    }
    directory.close();
    const uint32_t sequence = s_upload_sequence.fetch_add(1, std::memory_order_relaxed);
    const int written = snprintf(upload->temporary, sizeof(upload->temporary), "%s%s.upload-%08lx.tmp",
                                 parent, strcmp(parent, "/") == 0 ? "" : "/",
                                 static_cast<unsigned long>(sequence));
    if (written < 0 || static_cast<size_t>(written) >= sizeof(upload->temporary)) {
        release_upload(upload, false);
        return FileManagerResult::InvalidPath;
    }
    if (Storage.exists(upload->temporary)) {
        release_upload(upload, false);
        return FileManagerResult::Conflict;
    }
    upload->file = Storage.open(upload->temporary, "w");
    if (!upload->file) {
        release_upload(upload, false);
        return FileManagerResult::IoError;
    }
    upload->temporary_created = true;
    strlcpy(upload->destination, path, sizeof(upload->destination));
    upload->total = total;
    *output = upload;
    return FileManagerResult::Ok;
}

FileManagerResult file_manager_upload_write(FileManagerUpload* upload, const uint8_t* data,
                                                   size_t length, size_t offset, size_t total) {
    FileManagerResult result = FileManagerResult::Ok;
    if (!upload || total != upload->total || offset != upload->received ||
        offset > total || length > total - offset || (length && !data))
        result = FileManagerResult::InvalidPath;
    else if (ota_activity_is_active()) result = FileManagerResult::Busy;
    else {
#if HAS_TTF_FONTS
        if (upload->font_owned) {
            result = font_result(font_store_write(upload->font, data, length));
        } else
#endif
        if (length && upload->file.write(data, length) != length) {
            result = FileManagerResult::IoError;
        }
    }
    if (result != FileManagerResult::Ok) {
#if HAS_IMAGE_LIBRARY
        if (upload && upload->image) image_binding_set_error("upload", "Image upload failed");
#endif
        return result;
    }
#if HAS_SOUND_PLAYER
    if (upload->sound && upload->sound_header_length < sizeof(upload->sound_header)) {
        const size_t remaining = sizeof(upload->sound_header) - upload->sound_header_length;
        const size_t copy = length < remaining ? length : remaining;
        if (copy) {
            memcpy(upload->sound_header + upload->sound_header_length, data, copy);
            upload->sound_header_length += copy;
        }
    }
#endif
#if HAS_IMAGE_LIBRARY
    if (upload->image) image_library_upload_track(upload->content, data, length);
#endif
    upload->received += length;
    return FileManagerResult::Ok;
}

FileManagerResult file_manager_upload_finish(FileManagerUpload* upload,
                                                    const std::atomic<bool>* cancelled) {
    if (!upload) return FileManagerResult::InvalidPath;
#if HAS_TTF_FONTS
    if (upload->font_owned) {
        FileManagerResult result;
        if (cancelled && cancelled->load(std::memory_order_acquire)) {
            font_store_abort(upload->font);
            result = FileManagerResult::Cancelled;
        } else if (ota_activity_is_active()) {
            font_store_abort(upload->font);
            result = FileManagerResult::Busy;
        } else {
            const uint32_t deadline = millis() + FILE_MANAGER_WORKER_DEADLINE_MS;
            const FontStoreResult font_status =
                font_store_finish(upload->font, upload->total, cancelled, deadline);
            if (font_status == FontStoreResult::Ok)
                result = FileManagerResult::Ok;
            else if (cancelled && cancelled->load(std::memory_order_acquire))
                result = FileManagerResult::Cancelled;
            else if (ota_activity_is_active() ||
                     static_cast<int32_t>(deadline - millis()) <= 0)
                result = FileManagerResult::Busy;
            else
                result = font_result(font_status);
        }
        upload->font_owned = false;
        upload->~FileManagerUpload();
        heap_caps_free(upload);
        return result;
    }
#endif
    FileManagerResult result = FileManagerResult::Ok;
    const uint32_t started = millis();
    upload->file.close();
    if (cancelled && cancelled->load(std::memory_order_acquire))
        result = FileManagerResult::Cancelled;
    else if (ota_activity_is_active() || uint32_t(millis() - started) >= FILE_MANAGER_WORKER_DEADLINE_MS)
        result = FileManagerResult::Busy;
    else if (upload->received != upload->total)
        result = FileManagerResult::IoError;
#if HAS_SOUND_PLAYER
    else if (upload->sound &&
             !(upload->sound_header_length >= 4 &&
               ((upload->sound_header[0] == 'I' && upload->sound_header[1] == 'D' &&
                 upload->sound_header[2] == '3') ||
                (upload->sound_header[0] == 0xff && (upload->sound_header[1] & 0xe0) == 0xe0))))
        result = FileManagerResult::InvalidContent;
#endif
#if HAS_IMAGE_LIBRARY
    else if (upload->image && !image_library_upload_is_complete(upload->content, IMAGE_LIBRARY_MAX_PNG_PIXELS))
        result = FileManagerResult::InvalidContent;
#endif
    else if (!storage_mutation_try_begin_publication())
        result = FileManagerResult::Busy;
    else {
        if (cancelled && cancelled->load(std::memory_order_acquire))
            result = FileManagerResult::Cancelled;
        else if (Storage.exists(upload->destination))
            result = FileManagerResult::Conflict;
        else if (!Storage.rename(upload->temporary, upload->destination))
            result = FileManagerResult::IoError;
        else
            upload->temporary_created = false;
        storage_mutation_finish_publication();
    }
#if HAS_IMAGE_LIBRARY
    if (result == FileManagerResult::Ok && upload->image && !image_library_runtime_reload())
        result = FileManagerResult::CommittedWarning;
    if (upload->image && result != FileManagerResult::Ok &&
        result != FileManagerResult::CommittedWarning && result != FileManagerResult::Cancelled) {
        image_binding_set_error("upload", result == FileManagerResult::InvalidContent
            ? "Image file is invalid, incomplete, or exceeds the PNG pixel limit"
            : "Unable to publish image file");
    }
#endif
#if HAS_SOUND_PLAYER
    bool music_refresh_failed = false;
    if (upload->music_domain_admitted) {
        if (result == FileManagerResult::Ok) {
            const bool refreshed = audio_music_refresh_catalog(5000);
            music_refresh_failed = !refreshed;
            if (!refreshed) result = FileManagerResult::CommittedWarning;
        }
    }
#endif
    if (release_upload(upload, result != FileManagerResult::Ok,
#if HAS_SOUND_PLAYER
                       music_refresh_failed
#else
                       false
#endif
                       ) != FileManagerResult::Ok)
        return FileManagerResult::IoError;
    return result;
}

FileManagerResult file_manager_upload_abort(FileManagerUpload* upload) {
    return release_upload(upload, true);
}

FileManagerResult file_manager_storage_mutate(FileManagerStorageMutation operation, const char* path,
                                              const std::atomic<bool>* cancelled, const char* provider_id) {
    const FileManagerProvider* provider = file_manager_provider_find(provider_id);
    if (!provider) return FileManagerResult::Unavailable;
    if (operation != FileManagerStorageMutation::CreateDirectory &&
        operation != FileManagerStorageMutation::DeleteFile &&
        operation != FileManagerStorageMutation::DeleteDirectory) return FileManagerResult::Unsupported;
#if HAS_IMAGE_LIBRARY
    if (strcmp(provider->id, "images") == 0) {
        if (operation != FileManagerStorageMutation::DeleteFile) return FileManagerResult::Unsupported;
        if (!file_manager_file_is_allowed(*provider, path)) return FileManagerResult::InvalidPath;
        if (cancelled && cancelled->load(std::memory_order_acquire)) return FileManagerResult::Cancelled;
        if (!image_library_mutation_begin()) return FileManagerResult::Busy;
        File target = Storage.open(path, "r");
        const bool exists = target && !target.isDirectory();
        if (target) target.close();
        FileManagerResult result = !exists ? FileManagerResult::NotFound
            : Storage.remove(path) ? FileManagerResult::Ok : FileManagerResult::IoError;
        if (result == FileManagerResult::Ok && !image_library_runtime_reload())
            result = FileManagerResult::CommittedWarning;
        image_library_mutation_end();
        return result;
    }
#endif

#if HAS_TTF_FONTS
    if (strcmp(provider->id, "fonts") == 0) {
        if (operation != FileManagerStorageMutation::DeleteFile)
            return FileManagerResult::Unsupported;
        if (!file_manager_file_is_allowed(*provider, path)) return FileManagerResult::InvalidPath;
        if (cancelled && cancelled->load(std::memory_order_acquire)) return FileManagerResult::Cancelled;
        const char* name = basename_of(path);
        const size_t extension_length = strlen(provider->required_extension);
        char asset_id[FONT_NAME_MAX_LEN];
        const size_t name_length = strlen(name) - extension_length;
        if (name_length >= sizeof(asset_id)) return FileManagerResult::InvalidPath;
        memcpy(asset_id, name, name_length);
        asset_id[name_length] = '\0';
        return font_result(font_store_delete(asset_id));
    }
#endif

#if HAS_SOUND_PLAYER
    const bool is_music = strcmp(provider->id, "music") == 0;
    if (is_music || strcmp(provider->id, "sounds") == 0) {
        if (operation != FileManagerStorageMutation::DeleteFile)
            return FileManagerResult::Unsupported;
        if (!file_manager_file_is_allowed(*provider, path)) return FileManagerResult::InvalidPath;
        if (cancelled && cancelled->load(std::memory_order_acquire)) return FileManagerResult::Cancelled;
        if (ota_activity_is_active()) return FileManagerResult::Busy;
        if (!storage_mount()) return FileManagerResult::Unavailable;
        const StorageMutationGuard guard;
        if (!guard) return FileManagerResult::Busy;
        if (is_music && !audio_music_storage_mutation_begin()) return FileManagerResult::Busy;
        File target = Storage.open(path, "r");
        const bool exists = target && !target.isDirectory();
        if (target) target.close();
        FileManagerResult result = !exists ? FileManagerResult::NotFound
            : cancelled && cancelled->load(std::memory_order_acquire) ? FileManagerResult::Cancelled
            : Storage.remove(path) ? FileManagerResult::Ok : FileManagerResult::IoError;
        const bool refresh_failed = is_music && result == FileManagerResult::Ok &&
            !audio_music_refresh_catalog(5000);
        if (is_music) audio_music_storage_mutation_end(refresh_failed);
        return refresh_failed ? FileManagerResult::CommittedWarning : result;
    }
#endif

    const bool is_storage = strcmp(provider->id, "storage") == 0;
    const bool is_snapshots = strcmp(provider->id, "snapshots") == 0;
    if (!is_storage && !is_snapshots) return FileManagerResult::Unsupported;
    if ((is_storage && operation != FileManagerStorageMutation::CreateDirectory &&
         operation != FileManagerStorageMutation::DeleteFile &&
         operation != FileManagerStorageMutation::DeleteDirectory) ||
        (is_snapshots && operation == FileManagerStorageMutation::CreateDirectory))
        return FileManagerResult::Unsupported;
    if (!path || strcmp(path, "/") == 0 ||
        (is_snapshots && strcmp(path, provider->root) == 0)) return FileManagerResult::InvalidPath;
    const bool is_file = operation == FileManagerStorageMutation::DeleteFile;
    if (is_file ? !file_manager_file_is_allowed(*provider, path)
                : !file_manager_directory_is_allowed(*provider, path)) return FileManagerResult::InvalidPath;
    if (cancelled && cancelled->load(std::memory_order_acquire)) return FileManagerResult::Cancelled;
    if (ota_activity_is_active()) return FileManagerResult::Busy;
    if (!storage_mount()) return FileManagerResult::Unavailable;
    const StorageMutationGuard guard;
    if (!guard) return FileManagerResult::Busy;

    if (operation == FileManagerStorageMutation::CreateDirectory) {
        if (!is_storage) return FileManagerResult::Unsupported;
        if (Storage.exists(path)) return FileManagerResult::Conflict;
        char parent[FILE_MANAGER_PATH_MAX_BYTES + 1];
        strlcpy(parent, path, sizeof(parent));
        char* slash = strrchr(parent, '/');
        if (slash == parent) parent[1] = '\0';
        else *slash = '\0';
        File directory = Storage.open(parent, "r");
        if (!directory || !directory.isDirectory()) return FileManagerResult::NotFound;
        directory.close();
        return Storage.mkdir(path) ? FileManagerResult::Ok : FileManagerResult::IoError;
    }

    File target = Storage.open(path, "r");
    if (!target) return FileManagerResult::NotFound;
    const bool is_directory = target.isDirectory();
    target.close();
    if (is_file == is_directory) return FileManagerResult::InvalidPath;
    if (is_file) return Storage.remove(path) ? FileManagerResult::Ok : FileManagerResult::IoError;
    if (operation != FileManagerStorageMutation::DeleteDirectory) return FileManagerResult::Unsupported;

    constexpr size_t kMaxOpenDirectories = 16;
    struct DirectoryFrame { File directory; };
    const uint32_t caps = psramFound() ? MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
                                       : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    void* memory = heap_caps_malloc(sizeof(DirectoryFrame) * kMaxOpenDirectories, caps);
    if (!memory) return FileManagerResult::AllocationFailure;
    auto* frames = static_cast<DirectoryFrame*>(memory);
    for (size_t index = 0; index < kMaxOpenDirectories; ++index) new (&frames[index]) DirectoryFrame{};
    char current[FILE_MANAGER_PATH_MAX_BYTES + 1];
    strlcpy(current, path, sizeof(current));
    size_t depth = 1;
    frames[0].directory = Storage.open(current, "r");
    FileManagerResult result = frames[0].directory && frames[0].directory.isDirectory()
        ? FileManagerResult::Ok : FileManagerResult::IoError;
    const uint32_t started = millis();
    while (result == FileManagerResult::Ok && depth) {
        if (cancelled && cancelled->load(std::memory_order_acquire)) {
            result = FileManagerResult::Cancelled;
            break;
        }
        if (ota_activity_is_active() || uint32_t(millis() - started) >= FILE_MANAGER_WORKER_DEADLINE_MS) {
            result = FileManagerResult::Busy;
            break;
        }
        File child = frames[depth - 1].directory.openNextFile();
        if (!child) {
            frames[depth - 1].directory.close();
            if (!Storage.rmdir(current)) {
                result = FileManagerResult::IoError;
                break;
            }
            --depth;
            if (depth) *strrchr(current, '/') = '\0';
        } else {
            char child_path[FILE_MANAGER_PATH_MAX_BYTES + 1];
            const char* name = basename_of(child.name());
            const bool valid = canonical_name_component(name) &&
                add_entry_path(current, name, child_path, sizeof(child_path));
            const bool child_directory = child.isDirectory();
            child.close();
            if (!valid) {
                result = FileManagerResult::InvalidPath;
            } else if (child_directory) {
                if (depth == kMaxOpenDirectories) {
                    result = FileManagerResult::TraversalLimit;
                } else {
                    frames[depth].directory = Storage.open(child_path, "r");
                    if (!frames[depth].directory || !frames[depth].directory.isDirectory()) {
                        result = FileManagerResult::IoError;
                    } else {
                        strlcpy(current, child_path, sizeof(current));
                        ++depth;
                    }
                }
            } else if (!Storage.remove(child_path)) {
                result = FileManagerResult::IoError;
            }
        }
#if defined(taskYIELD)
        taskYIELD();
#endif
    }
    for (size_t index = 0; index < kMaxOpenDirectories; ++index) frames[index].~DirectoryFrame();
    heap_caps_free(memory);
    return result;
}
#else
bool file_manager_directory_is_allowed(const FileManagerProvider&, const char*) { return false; }
bool file_manager_file_is_allowed(const FileManagerProvider&, const char*) { return false; }
void file_manager_effective_operations(const FileManagerProvider& provider, const char*,
                                       FileManagerOperations* operations) {
    if (operations) *operations = provider.operations;
}
FileManagerResult file_manager_list_page(const FileManagerProvider&, const char*, FileManagerSort,
                                         bool, const char*, FileManagerPage* page,
                                         const std::atomic<bool>*) {
    if (page) *page = {};
    return FileManagerResult::Unavailable;
}
void file_manager_page_release(FileManagerPage* page) { if (page) *page = {}; }
FileManagerResult file_manager_storage_mutate(FileManagerStorageMutation, const char*,
                                              const std::atomic<bool>*, const char*) {
    return FileManagerResult::Unavailable;
}
FileManagerResult file_manager_upload_begin(const char*, size_t, FileManagerUpload**, const char*) {
    return FileManagerResult::Unavailable;
}
FileManagerResult file_manager_upload_write(FileManagerUpload*, const uint8_t*, size_t, size_t, size_t) {
    return FileManagerResult::Unavailable;
}
FileManagerResult file_manager_upload_finish(FileManagerUpload*, const std::atomic<bool>*) {
    return FileManagerResult::Unavailable;
}
FileManagerResult file_manager_upload_abort(FileManagerUpload*) { return FileManagerResult::Unavailable; }
#endif
