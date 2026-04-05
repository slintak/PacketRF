#include "system/task_health.hpp"

#include <limits>

namespace {

constexpr uint32_t kWatchdogMarkerPrefix = 0x54484C00u;  // "THL\0"

}  // namespace

namespace prf::system {

TaskHealthMonitor::TaskHealthMonitor(const uint32_t timeout_ms) : timeout_ms_(timeout_ms) {
    for (size_t i = 0; i < kTaskCount; ++i) {
        required_[i].store(false, std::memory_order_relaxed);
        observed_[i].store(false, std::memory_order_relaxed);
        required_since_ms_[i].store(0u, std::memory_order_relaxed);
        last_heartbeat_ms_[i].store(0u, std::memory_order_relaxed);
    }
}

void TaskHealthMonitor::set_required(const TaskHealthTaskId task_id, const bool required, const uint64_t now_ms) {
    const size_t index = to_index(task_id);
    const bool was_required = required_[index].load(std::memory_order_acquire);
    required_[index].store(required, std::memory_order_release);
    if (!required) {
        observed_[index].store(false, std::memory_order_release);
        required_since_ms_[index].store(0u, std::memory_order_release);
        last_heartbeat_ms_[index].store(0u, std::memory_order_release);
        return;
    }
    if (!was_required) {
        observed_[index].store(false, std::memory_order_release);
        required_since_ms_[index].store(now_ms, std::memory_order_release);
        last_heartbeat_ms_[index].store(0u, std::memory_order_release);
    }
}

void TaskHealthMonitor::publish_heartbeat(const TaskHealthTaskId task_id, const uint64_t now_ms) {
    const size_t index = to_index(task_id);
    last_heartbeat_ms_[index].store(now_ms, std::memory_order_release);
    observed_[index].store(true, std::memory_order_release);
}

TaskHealthSnapshot TaskHealthMonitor::snapshot(const uint64_t now_ms) const {
    TaskHealthSnapshot snapshot{};
    snapshot.all_required_healthy = true;
    snapshot.timeout_ms = timeout_ms();

    for (size_t i = 0; i < kTaskCount; ++i) {
        TaskHealthEntrySnapshot entry{};
        entry.required = required_[i].load(std::memory_order_acquire);
        entry.observed = observed_[i].load(std::memory_order_acquire);
        const uint64_t required_since_ms = required_since_ms_[i].load(std::memory_order_acquire);
        entry.last_heartbeat_ms = last_heartbeat_ms_[i].load(std::memory_order_acquire);
        const uint64_t freshness_anchor_ms = entry.observed ? entry.last_heartbeat_ms : required_since_ms;
        entry.age_ms = (!entry.required || now_ms < freshness_anchor_ms)
                           ? 0u
                           : (now_ms - freshness_anchor_ms);
        entry.healthy = !entry.required || entry.age_ms <= snapshot.timeout_ms;
        snapshot.tasks[i] = entry;

        if (entry.healthy || snapshot.has_first_unhealthy_task) {
            continue;
        }
        snapshot.all_required_healthy = false;
        snapshot.has_first_unhealthy_task = true;
        snapshot.first_unhealthy_task = static_cast<TaskHealthTaskId>(i);
    }

    return snapshot;
}

uint32_t TaskHealthMonitor::timeout_ms() const {
    return timeout_ms_.load(std::memory_order_acquire);
}

const char* TaskHealthMonitor::task_name(const TaskHealthTaskId task_id) {
    switch (task_id) {
        case TaskHealthTaskId::System:
            return "system";
        case TaskHealthTaskId::Network:
            return "network";
        case TaskHealthTaskId::Coap:
            return "coap";
        case TaskHealthTaskId::Radio1:
            return "radio1";
        case TaskHealthTaskId::Radio2:
            return "radio2";
        case TaskHealthTaskId::Pppos:
            return "pppos";
        case TaskHealthTaskId::Control:
            return "control";
        case TaskHealthTaskId::Count:
        default:
            return "unknown";
    }
}

uint32_t TaskHealthMonitor::encode_watchdog_marker(const TaskHealthTaskId task_id) {
    return kWatchdogMarkerPrefix | (static_cast<uint32_t>(to_index(task_id)) + 1u);
}

bool TaskHealthMonitor::decode_watchdog_marker(const uint32_t marker, TaskHealthTaskId* const out_task_id) {
    if ((marker & 0xFFFFFF00u) != kWatchdogMarkerPrefix) {
        return false;
    }
    const uint32_t encoded_id = marker & 0xFFu;
    if (encoded_id == 0u || encoded_id > kTaskCount) {
        return false;
    }
    if (out_task_id != nullptr) {
        *out_task_id = static_cast<TaskHealthTaskId>(encoded_id - 1u);
    }
    return true;
}

size_t TaskHealthMonitor::to_index(const TaskHealthTaskId task_id) {
    const size_t index = static_cast<size_t>(task_id);
    return (index < kTaskCount) ? index : 0u;
}

}  // namespace prf::system
