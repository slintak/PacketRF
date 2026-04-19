#pragma once

#include <cstdint>

#include "FreeRTOS.h"
#include "task.h"

namespace app::runtime {

struct TaskDescriptor final {
    const char* name = nullptr;
    configSTACK_DEPTH_TYPE stack_words = 0;
    UBaseType_t priority = 0;
    TaskFunction_t entrypoint = nullptr;
    void* arg = nullptr;
    TaskHandle_t* out_handle = nullptr;
    int8_t core_affinity = -1;
};

#if defined(configUSE_CORE_AFFINITY) && (configUSE_CORE_AFFINITY == 1) && (configNUMBER_OF_CORES > 1)
inline constexpr int8_t kPreferredCore0 = 0;
inline constexpr int8_t kPreferredCore1 = 1;
#else
inline constexpr int8_t kPreferredCore0 = -1;
inline constexpr int8_t kPreferredCore1 = -1;
#endif

namespace detail {

template <typename Runner>
void task_entry(void* const arg) {
    static_cast<Runner*>(arg)->run();
}

}  // namespace detail

template <typename Runner>
TaskDescriptor make_task_descriptor(
    const char* const name,
    Runner& runner,
    const configSTACK_DEPTH_TYPE stack_words,
    const UBaseType_t priority,
    TaskHandle_t* const out_handle,
    const int8_t core_affinity
) {
    TaskDescriptor task{};
    task.name = name;
    task.stack_words = stack_words;
    task.priority = priority;
    task.entrypoint = &detail::task_entry<Runner>;
    task.arg = &runner;
    task.out_handle = out_handle;
    task.core_affinity = core_affinity;
    return task;
}

}  // namespace app::runtime
