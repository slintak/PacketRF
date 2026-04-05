#pragma once

#include <cstdint>

namespace prf::system {

/// Aggregated RAM telemetry used by runtime logs and `/system/mem`.
///
/// This snapshot intentionally focuses on the three active allocators in the
/// firmware:
/// - FreeRTOS heap (`pvPortMalloc`),
/// - newlib heap (`malloc/new` via `_sbrk`),
/// - lwIP internal heap (`lwip_stats.mem`).
struct MemoryTelemetry final {
    uint64_t rtos_total_bytes = 0u;
    uint64_t rtos_used_bytes = 0u;
    uint64_t rtos_free_bytes = 0u;
    uint64_t rtos_min_free_bytes = 0u;

    bool newlib_available = false;
    uint64_t newlib_total_bytes = 0u;
    uint64_t newlib_used_bytes = 0u;
    uint64_t newlib_free_bytes = 0u;

    bool lwip_available = false;
    uint64_t lwip_total_bytes = 0u;
    uint64_t lwip_used_bytes = 0u;
    uint64_t lwip_free_bytes = 0u;
    uint64_t lwip_peak_used_bytes = 0u;
    uint64_t lwip_alloc_error_count = 0u;
};

/// Captures a consistent memory snapshot across FreeRTOS, newlib and lwIP.
bool capture_memory_telemetry(MemoryTelemetry* out);

}  // namespace prf::system

