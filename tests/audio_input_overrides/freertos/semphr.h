#pragma once
#include "FreeRTOS.h"
#include <mutex>
#include <new>

using SemaphoreHandle_t = std::mutex*;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new (std::nothrow) std::mutex; }
inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* storage) { return &storage->mutex; }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t timeout) {
    if (!mutex) return pdFALSE;
    if (!timeout) return mutex->try_lock() ? pdTRUE : pdFALSE;
    mutex->lock();
    return pdTRUE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex) {
    if (!mutex) return pdFALSE;
    mutex->unlock();
    return pdTRUE;
}
inline void vSemaphoreDelete(SemaphoreHandle_t mutex) { delete mutex; }
