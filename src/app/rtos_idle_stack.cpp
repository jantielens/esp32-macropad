#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <esp_heap_caps.h>
#include <cassert>

#if configSUPPORT_STATIC_ALLOCATION
// The SDK is precompiled, so build.sh redirects its idle allocator at link time.
extern "C" void __wrap_vApplicationGetIdleTaskMemory(
        StaticTask_t** tcb, StackType_t** stack, uint32_t* stackSize) {
    constexpr uint32_t kIdleStackBytes =
        configMINIMAL_STACK_SIZE > 4096 ? configMINIMAL_STACK_SIZE : 4096;
    constexpr uint32_t kCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

    // Match the SDK's allocation order for a downward-growing stack.
    auto* idleStack = static_cast<StackType_t*>(heap_caps_malloc(kIdleStackBytes, kCaps));
    auto* idleTcb = static_cast<StaticTask_t*>(heap_caps_malloc(sizeof(StaticTask_t), kCaps));
    assert(idleStack != nullptr);
    assert(idleTcb != nullptr);

    *tcb = idleTcb;
    *stack = idleStack;
    *stackSize = kIdleStackBytes;
}
#endif
