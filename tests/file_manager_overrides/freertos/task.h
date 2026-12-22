#pragma once

#include "../../freertos/task.h"

enum eTaskState { eRunning, eReady, eBlocked, eSuspended, eDeleted };

struct FileManagerFakeTask {
    eTaskState state = eReady;
};

struct FileManagerTaskSuspended {};
inline FileManagerFakeTask* file_manager_current_fake_task = nullptr;

inline eTaskState eTaskGetState(TaskHandle_t task) {
    return static_cast<FileManagerFakeTask*>(task)->state;
}
inline void vTaskSuspend(TaskHandle_t task) {
    auto* fake_task = task ? static_cast<FileManagerFakeTask*>(task) : file_manager_current_fake_task;
    fake_task->state = eSuspended;
    throw FileManagerTaskSuspended{};
}
inline void vTaskDelete(TaskHandle_t task) {
    static_cast<FileManagerFakeTask*>(task)->state = eDeleted;
}
