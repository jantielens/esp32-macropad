#pragma once
#include "../../freertos/semphr.h"

inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* storage) {
    storage->signaled = true;
    return storage;
}
