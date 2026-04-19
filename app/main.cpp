#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "FreeRTOS.h"
#include "app_runtime.hpp"
#include "hal/platform.hpp"
#include "hal/watchdog.hpp"
#include "logger/logger.hpp"
#include "task.h"

namespace {

constexpr uint32_t kWatchdogTimeoutMs = 4000;
constexpr size_t kMaxRuntimeTasks = app::runtime::profile::kMaxRuntimeTasks;

[[noreturn]] void panic_halt() {
    taskDISABLE_INTERRUPTS();
    prf::hal::platform::halt_forever();
}

bool spawn_tasks(const std::span<const app::runtime::TaskDescriptor> tasks) {
    if (tasks.size() > kMaxRuntimeTasks) {
        PRF_LOG_ERROR(
            "boot: runtime task count %lu exceeds max supported %lu",
            static_cast<unsigned long>(tasks.size()),
            static_cast<unsigned long>(kMaxRuntimeTasks)
        );
        return false;
    }

    std::array<TaskHandle_t, kMaxRuntimeTasks> handles{};
    handles.fill(nullptr);

    for (size_t i = 0; i < tasks.size(); ++i) {
        const app::runtime::TaskDescriptor& task = tasks[i];
        TaskHandle_t handle = nullptr;
        const BaseType_t rc = xTaskCreate(
            task.entrypoint,
            task.name,
            task.stack_words,
            task.arg,
            task.priority,
            &handle
        );
        if (rc != pdPASS || handle == nullptr) {
            PRF_LOG_ERROR("boot: failed to create task '%s'", task.name != nullptr ? task.name : "unnamed");
            return false;
        }
        handles[i] = handle;
        if (task.out_handle != nullptr) {
            *task.out_handle = handle;
        }
    }

#if defined(configUSE_CORE_AFFINITY) && (configUSE_CORE_AFFINITY == 1) && (configNUMBER_OF_CORES > 1)
    for (size_t i = 0; i < tasks.size(); ++i) {
        const app::runtime::TaskDescriptor& task = tasks[i];
        if (handles[i] == nullptr || task.core_affinity < 0) {
            continue;
        }
        const UBaseType_t mask = static_cast<UBaseType_t>(1u << static_cast<unsigned>(task.core_affinity));
        vTaskCoreAffinitySet(handles[i], mask);
    }
#endif
    return true;
}

void run_selected_scenario() {
    prf::hal::platform::init_stdio();
    app::runtime::AppRuntime& runtime = app::runtime::AppRuntime::instance();
    PRF_LOG_INFO("boot: stdio ready, profile='%s'", runtime.profile_name());

    if (!runtime.prepare()) {
        PRF_LOG_ERROR("boot: runtime prepare failed");
        panic_halt();
    }

    prf::hal::watchdog::enable(kWatchdogTimeoutMs, true);
    if (!spawn_tasks(runtime.tasks())) {
        panic_halt();
    }

    vTaskStartScheduler();
    panic_halt();
}

}  // namespace

int main() {
    run_selected_scenario();
}
