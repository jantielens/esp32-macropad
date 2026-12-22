#include "board_config.h"
#include "file_manager_worker.h"

#if HAS_FILESYSTEM

#include "rtos_task_utils.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <atomic>
#include <string.h>

namespace {

constexpr uint32_t kWorkerStackBytes = 8192;

enum class WorkerJob { List, StorageMutation, Upload };

struct WorkerState {
    std::atomic<bool> active{false};
    std::atomic<bool> complete{false};
    std::atomic<bool> released{false};
    std::atomic<bool> task_ready{false};
    std::atomic<TaskHandle_t> task{nullptr};
    RtosTaskInternalAlloc allocation{};
    const FileManagerProvider* provider = nullptr;
    char path[FILE_MANAGER_PATH_MAX_BYTES + 1]{};
    char cursor[FILE_MANAGER_CURSOR_MAX_BYTES]{};
    FileManagerSort sort = FileManagerSort::Name;
    bool descending = false;
    WorkerJob job = WorkerJob::List;
    FileManagerStorageMutation mutation = FileManagerStorageMutation::CreateDirectory;
    FileManagerUpload* upload = nullptr;
    FileManagerResult result = FileManagerResult::Busy;
    FileManagerPage page{};
};

WorkerState s_worker;

void worker_task(void*) {
    if (s_worker.job == WorkerJob::List) {
        s_worker.result = file_manager_list_page(*s_worker.provider, s_worker.path, s_worker.sort,
                                                  s_worker.descending,
                                                  s_worker.cursor[0] ? s_worker.cursor : nullptr,
                                                  &s_worker.page, &s_worker.released);
    } else if (s_worker.job == WorkerJob::StorageMutation) {
        s_worker.result = file_manager_storage_mutate(s_worker.mutation, s_worker.path, &s_worker.released,
                                                       s_worker.provider->id);
    } else {
        s_worker.result = file_manager_upload_finish(s_worker.upload, &s_worker.released);
    }
    s_worker.complete.store(true, std::memory_order_release);
    for (;;) vTaskSuspend(nullptr);
}

void reset_worker() {
    file_manager_page_release(&s_worker.page);
    s_worker.provider = nullptr;
    s_worker.upload = nullptr;
    s_worker.path[0] = '\0';
    s_worker.cursor[0] = '\0';
    s_worker.complete.store(false, std::memory_order_relaxed);
    s_worker.released.store(false, std::memory_order_relaxed);
    s_worker.task_ready.store(false, std::memory_order_relaxed);
    s_worker.task.store(nullptr, std::memory_order_relaxed);
    s_worker.allocation = {};
    s_worker.result = FileManagerResult::Busy;
    s_worker.active.store(false, std::memory_order_release);
}

FileManagerResult launch_worker(bool preserve_reservation = false) {
    TaskHandle_t task = nullptr;
    RtosTaskInternalAlloc allocation{};
    if (!rtos_create_task_internal_stack(worker_task, "file_manager", kWorkerStackBytes,
                                         nullptr, 2, &task, &allocation)) {
        if (!preserve_reservation) reset_worker();
        return FileManagerResult::AllocationFailure;
    }
    s_worker.allocation = allocation;
    s_worker.task.store(task, std::memory_order_release);
    s_worker.task_ready.store(true, std::memory_order_release);
    return FileManagerResult::Ok;
}

} // namespace

FileManagerResult file_manager_worker_list_start(const FileManagerProvider& provider, const char* path,
                                                 FileManagerSort sort, bool descending,
                                                 const char* cursor) {
    if (!file_manager_directory_is_allowed(provider, path)) return FileManagerResult::InvalidPath;
    if (cursor && strlen(cursor) >= sizeof(s_worker.cursor)) return FileManagerResult::InvalidCursor;
    bool expected = false;
    if (!s_worker.active.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return FileManagerResult::Busy;
    s_worker.complete.store(false, std::memory_order_relaxed);
    s_worker.released.store(false, std::memory_order_relaxed);
    s_worker.task_ready.store(false, std::memory_order_relaxed);
    s_worker.provider = &provider;
    s_worker.job = WorkerJob::List;
    s_worker.sort = sort;
    s_worker.descending = descending;
    s_worker.result = FileManagerResult::Busy;
    s_worker.page = {};
    if (strlcpy(s_worker.path, path, sizeof(s_worker.path)) >= sizeof(s_worker.path) ||
        (cursor && strlcpy(s_worker.cursor, cursor, sizeof(s_worker.cursor)) >= sizeof(s_worker.cursor))) {
        reset_worker();
        return cursor ? FileManagerResult::InvalidCursor : FileManagerResult::InvalidPath;
    }

    return launch_worker();
}

FileManagerResult file_manager_worker_storage_mutation_start(FileManagerStorageMutation operation,
                                                             const char* path, const char* provider_id) {
    const FileManagerProvider* provider = file_manager_provider_find(provider_id);
    if (!provider) return FileManagerResult::Unavailable;
    if (!path || strcmp(path, "/") == 0 ||
        !(operation == FileManagerStorageMutation::DeleteFile
          ? file_manager_file_is_allowed(*provider, path)
          : file_manager_directory_is_allowed(*provider, path))) return FileManagerResult::InvalidPath;
    bool expected = false;
    if (!s_worker.active.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return FileManagerResult::Busy;
    s_worker.complete.store(false, std::memory_order_relaxed);
    s_worker.released.store(false, std::memory_order_relaxed);
    s_worker.task_ready.store(false, std::memory_order_relaxed);
    s_worker.job = WorkerJob::StorageMutation;
    s_worker.provider = provider;
    s_worker.mutation = operation;
    s_worker.result = FileManagerResult::Busy;
    s_worker.page = {};
    strlcpy(s_worker.path, path, sizeof(s_worker.path));
    return launch_worker();
}

FileManagerResult file_manager_worker_upload_reserve() {
    bool expected = false;
    if (!s_worker.active.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return FileManagerResult::Busy;
    s_worker.complete.store(false, std::memory_order_relaxed);
    s_worker.released.store(false, std::memory_order_relaxed);
    s_worker.task_ready.store(false, std::memory_order_relaxed);
    s_worker.job = WorkerJob::Upload;
    s_worker.result = FileManagerResult::Busy;
    s_worker.page = {};
    return FileManagerResult::Ok;
}

FileManagerResult file_manager_worker_upload_finish_start(FileManagerUpload* upload) {
    if (!upload || !s_worker.active.load(std::memory_order_acquire) ||
        s_worker.job != WorkerJob::Upload || s_worker.task_ready.load(std::memory_order_acquire))
        return FileManagerResult::InvalidPath;
    s_worker.upload = upload;
    return launch_worker(true);
}

bool file_manager_worker_complete() {
    return s_worker.complete.load(std::memory_order_acquire);
}

FileManagerResult file_manager_worker_result() {
    return file_manager_worker_complete() ? s_worker.result : FileManagerResult::Busy;
}

const FileManagerPage* file_manager_worker_page() {
    return file_manager_worker_complete() && s_worker.job == WorkerJob::List &&
        s_worker.result == FileManagerResult::Ok
        ? &s_worker.page : nullptr;
}

void file_manager_worker_release() {
    s_worker.released.store(true, std::memory_order_release);
}

void file_manager_poll() {
    if (!s_worker.active.load(std::memory_order_acquire)) return;
    if (s_worker.released.load(std::memory_order_acquire) &&
        !s_worker.task_ready.load(std::memory_order_acquire)) {
        reset_worker();
        return;
    }
    if (!s_worker.task_ready.load(std::memory_order_acquire)) return;
    TaskHandle_t task = s_worker.task.load(std::memory_order_acquire);
    if (!task) return;
    if (s_worker.complete.load(std::memory_order_acquire) &&
        eTaskGetState(task) == eSuspended) {
        // The worker never resumes; suspended means it is no longer executing
        // on either core. Its externally owned stack is reclaimed after deletion.
        vTaskDelete(task);
        heap_caps_free(s_worker.allocation.tcb);
        heap_caps_free(s_worker.allocation.stack);
        s_worker.task.store(nullptr, std::memory_order_release);
        s_worker.task_ready.store(false, std::memory_order_release);
        if (s_worker.released.load(std::memory_order_acquire)) reset_worker();
        return;
    }
}

#else

FileManagerResult file_manager_worker_list_start(const FileManagerProvider&, const char*, FileManagerSort,
                                                 bool, const char*) {
    return FileManagerResult::Unavailable;
}
FileManagerResult file_manager_worker_storage_mutation_start(FileManagerStorageMutation, const char*, const char*) {
    return FileManagerResult::Unavailable;
}
FileManagerResult file_manager_worker_upload_reserve() { return FileManagerResult::Unavailable; }
FileManagerResult file_manager_worker_upload_finish_start(FileManagerUpload*) { return FileManagerResult::Unavailable; }
bool file_manager_worker_complete() { return false; }
FileManagerResult file_manager_worker_result() { return FileManagerResult::Unavailable; }
const FileManagerPage* file_manager_worker_page() { return nullptr; }
void file_manager_worker_release() {}
void file_manager_poll() {}

#endif
