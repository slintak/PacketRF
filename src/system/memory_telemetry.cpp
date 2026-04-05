#include "system/memory_telemetry.hpp"

#include <cstddef>
#include <cstdint>

#include "FreeRTOS.h"
#include "net/lwip/runtime.hpp"

extern "C" void* _sbrk(int incr);
extern "C" char end;
extern "C" char __StackLimit;

namespace prf::system {

bool capture_memory_telemetry(MemoryTelemetry* const out) {
    if (out == nullptr) {
        return false;
    }
    *out = {};

    const size_t rtos_free = xPortGetFreeHeapSize();
    out->rtos_total_bytes = static_cast<uint64_t>(configTOTAL_HEAP_SIZE);
    out->rtos_free_bytes = static_cast<uint64_t>(rtos_free);
    out->rtos_used_bytes = out->rtos_total_bytes - out->rtos_free_bytes;
    out->rtos_min_free_bytes = static_cast<uint64_t>(xPortGetMinimumEverFreeHeapSize());

    const auto* const heap_start = reinterpret_cast<const uint8_t*>(&end);
    const auto* const heap_limit = reinterpret_cast<const uint8_t*>(&__StackLimit);
    const auto* const heap_brk = reinterpret_cast<const uint8_t*>(_sbrk(0));
    const uintptr_t start = reinterpret_cast<uintptr_t>(heap_start);
    const uintptr_t limit = reinterpret_cast<uintptr_t>(heap_limit);
    const uintptr_t brk = reinterpret_cast<uintptr_t>(heap_brk);
    if (limit > start && brk >= start) {
        out->newlib_available = true;
        out->newlib_total_bytes = static_cast<uint64_t>(limit - start);
        out->newlib_used_bytes = static_cast<uint64_t>(brk - start);
        out->newlib_free_bytes = static_cast<uint64_t>(limit > brk ? (limit - brk) : 0u);
    }

    prf::net::LwipHeapStats lwip{};
    if (prf::net::LwipRuntime::instance().memory_stats(&lwip) && lwip.available) {
        out->lwip_available = true;
        out->lwip_total_bytes = static_cast<uint64_t>(lwip.total_bytes);
        out->lwip_used_bytes = static_cast<uint64_t>(lwip.used_bytes);
        out->lwip_free_bytes = static_cast<uint64_t>(lwip.free_bytes);
        out->lwip_peak_used_bytes = static_cast<uint64_t>(lwip.peak_used_bytes);
        out->lwip_alloc_error_count = static_cast<uint64_t>(lwip.alloc_error_count);
    }
    return true;
}

}  // namespace prf::system

