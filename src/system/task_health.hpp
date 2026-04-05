#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace prf::system {

/**
 * Identifiers of watchdog-relevant runtime tasks.
 *
 * The set is intentionally small and scenario-oriented. It models the tasks
 * whose liveness is required for the current PacketRF control and datapath
 * profile. Scenario code marks which of them are required at runtime.
 */
enum class TaskHealthTaskId : uint8_t {
    System = 0,
    Network = 1,
    Coap = 2,
    Radio1 = 3,
    Radio2 = 4,
    Pppos = 5,
    Control = 6,
    Count,
};

/**
 * Narrow sink used by task runners to publish liveness heartbeats.
 *
 * The interface is intentionally transport- and scheduler-agnostic so it can
 * be used from FreeRTOS tasks as well as host-testable coordination code.
 */
class ITaskHeartbeatSink {
public:
    virtual ~ITaskHeartbeatSink() = default;

    /// Publishes one liveness heartbeat for the selected task at `now_ms`.
    virtual void publish_heartbeat(TaskHealthTaskId task_id, uint64_t now_ms) = 0;
};

/// Per-task view returned by `TaskHealthMonitor::snapshot()`.
struct TaskHealthEntrySnapshot final {
    bool required = false;
    bool observed = false;
    bool healthy = false;
    uint64_t age_ms = 0u;
    uint64_t last_heartbeat_ms = 0u;
};

/// Aggregate watchdog gating state for all registered tasks.
struct TaskHealthSnapshot final {
    static constexpr size_t kTaskCount = static_cast<size_t>(TaskHealthTaskId::Count);

    bool all_required_healthy = true;
    uint32_t timeout_ms = 0u;
    bool has_first_unhealthy_task = false;
    TaskHealthTaskId first_unhealthy_task = TaskHealthTaskId::System;
    std::array<TaskHealthEntrySnapshot, kTaskCount> tasks{};
};

/**
 * Tracks per-task heartbeat freshness and watchdog gating eligibility.
 *
 * The monitor stores only the minimum state required by the system watchdog
 * policy: whether a task is required, whether any heartbeat was observed, when
 * the task most recently entered required mode, and when the last heartbeat was
 * published. The policy uses one timeout for both startup grace and ongoing
 * freshness:
 *
 * 1. when a task becomes required, it receives one startup grace window that
 *    begins at `set_required(..., true, now_ms)`,
 * 2. once the first heartbeat is observed, liveness is driven by heartbeat age,
 * 3. optional tasks never block watchdog feeding.
 */
class TaskHealthMonitor final : public ITaskHeartbeatSink {
public:
    explicit TaskHealthMonitor(uint32_t timeout_ms);

    /**
     * Marks whether a task participates in watchdog gating for the scenario.
     *
     * When a task transitions into required mode, `now_ms` defines the start of
     * its startup grace window. Until that window expires, the task is reported
     * as healthy even before the first heartbeat arrives.
     */
    void set_required(TaskHealthTaskId task_id, bool required, uint64_t now_ms);

    /// Publishes one task heartbeat sample.
    void publish_heartbeat(TaskHealthTaskId task_id, uint64_t now_ms) override;

    /// Captures current health state of all known tasks.
    TaskHealthSnapshot snapshot(uint64_t now_ms) const;

    /// Returns watchdog timeout used for heartbeat freshness evaluation.
    uint32_t timeout_ms() const;

    /// Returns human-readable stable task name used in logs and status output.
    static const char* task_name(TaskHealthTaskId task_id);

    /// Encodes the first unhealthy task into a compact watchdog marker value.
    static uint32_t encode_watchdog_marker(TaskHealthTaskId task_id);

    /// Decodes a watchdog marker written by `encode_watchdog_marker()`.
    static bool decode_watchdog_marker(uint32_t marker, TaskHealthTaskId* out_task_id);

private:
    static constexpr size_t kTaskCount = static_cast<size_t>(TaskHealthTaskId::Count);

    static size_t to_index(TaskHealthTaskId task_id);

    std::atomic<uint32_t> timeout_ms_{0u};
    std::array<std::atomic_bool, kTaskCount> required_{};
    std::array<std::atomic_bool, kTaskCount> observed_{};
    std::array<std::atomic<uint64_t>, kTaskCount> required_since_ms_{};
    std::array<std::atomic<uint64_t>, kTaskCount> last_heartbeat_ms_{};
};

}  // namespace prf::system
