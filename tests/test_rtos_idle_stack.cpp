#include <gtest/gtest.h>
#include <freertos/FreeRTOS.h>
#include <esp_heap_caps.h>

#include <cstdlib>
#include <limits>
#include <vector>

extern "C" void vApplicationGetIdleTaskMemory(
    StaticTask_t** tcb, StackType_t** stack, uint32_t* stackSize);

namespace {
struct Allocation {
    void* pointer;
    size_t size;
    uint32_t caps;
};

std::vector<Allocation> allocations;
size_t failAt = std::numeric_limits<size_t>::max();

class IdleStackTest : public testing::Test {
    void TearDown() override {
        for (const auto& allocation : allocations) std::free(allocation.pointer);
        allocations.clear();
        failAt = std::numeric_limits<size_t>::max();
    }
};

TEST_F(IdleStackTest, AllocatesIndependentInternalBuffersForBothCores) {
    StaticTask_t* tcbs[2] = {};
    StackType_t* stacks[2] = {};
    uint32_t sizes[2] = {};
    constexpr uint32_t expectedSize =
        configMINIMAL_STACK_SIZE > 4096 ? configMINIMAL_STACK_SIZE : 4096;

    for (unsigned core = 0; core < 2; ++core) {
        vApplicationGetIdleTaskMemory(&tcbs[core], &stacks[core], &sizes[core]);
        ASSERT_NE(tcbs[core], nullptr);
        ASSERT_NE(stacks[core], nullptr);
        EXPECT_EQ(sizes[core], expectedSize);
    }
    EXPECT_NE(tcbs[0], tcbs[1]);
    EXPECT_NE(stacks[0], stacks[1]);
    ASSERT_EQ(allocations.size(), 4U);
    for (unsigned core = 0; core < 2; ++core) {
        const auto& stack = allocations[core * 2];
        const auto& tcb = allocations[core * 2 + 1];
        EXPECT_EQ(stack.pointer, stacks[core]);
        EXPECT_EQ(stack.size, expectedSize);
        EXPECT_EQ(tcb.pointer, tcbs[core]);
        EXPECT_EQ(tcb.size, sizeof(StaticTask_t));
    }
    for (const auto& allocation : allocations) {
        EXPECT_EQ(allocation.caps, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
}

TEST_F(IdleStackTest, DoesNotReturnInvalidBuffersOnAllocationFailure) {
    for (size_t index = 0; index < 2; ++index) {
        failAt = index;
        EXPECT_DEATH({
            StaticTask_t* tcb = nullptr;
            StackType_t* stack = nullptr;
            uint32_t size = 0;
            vApplicationGetIdleTaskMemory(&tcb, &stack, &size);
        }, "");
    }
}
}

void* heap_caps_malloc(size_t size, uint32_t caps) {
    void* pointer = allocations.size() == failAt ? nullptr : std::malloc(size);
    allocations.push_back({pointer, size, caps});
    return pointer;
}
