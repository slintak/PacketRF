#include "system/runtime_system_service.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>

#include "hal/time.hpp"
#include "hal/device_identity.hpp"
#include "hal/watchdog.hpp"
#include "logger/logger.hpp"
#include "system/memory_telemetry.hpp"

namespace prf::system {

namespace {

struct MemoryU64Field final {
    const char* key = nullptr;
    uint64_t MemoryTelemetry::*member = nullptr;
};

struct MemoryBoolField final {
    const char* key = nullptr;
    bool MemoryTelemetry::*member = nullptr;
};

constexpr std::array<MemoryU64Field, 12u> kMemoryU64Fields{{
    {"rtos_heap_total_bytes", &MemoryTelemetry::rtos_total_bytes},
    {"rtos_heap_used_bytes", &MemoryTelemetry::rtos_used_bytes},
    {"rtos_heap_free_bytes", &MemoryTelemetry::rtos_free_bytes},
    {"rtos_heap_min_free_bytes", &MemoryTelemetry::rtos_min_free_bytes},
    {"newlib_heap_total_bytes", &MemoryTelemetry::newlib_total_bytes},
    {"newlib_heap_used_bytes", &MemoryTelemetry::newlib_used_bytes},
    {"newlib_heap_free_bytes", &MemoryTelemetry::newlib_free_bytes},
    {"lwip_heap_total_bytes", &MemoryTelemetry::lwip_total_bytes},
    {"lwip_heap_used_bytes", &MemoryTelemetry::lwip_used_bytes},
    {"lwip_heap_free_bytes", &MemoryTelemetry::lwip_free_bytes},
    {"lwip_heap_peak_used_bytes", &MemoryTelemetry::lwip_peak_used_bytes},
    {"lwip_heap_alloc_error_count", &MemoryTelemetry::lwip_alloc_error_count},
}};

constexpr std::array<MemoryBoolField, 2u> kMemoryBoolFields{{
    {"newlib_heap_available", &MemoryTelemetry::newlib_available},
    {"lwip_heap_available", &MemoryTelemetry::lwip_available},
}};

constexpr size_t kMemoryFieldCount = kMemoryU64Fields.size() + kMemoryBoolFields.size();

void append_task_status(
    prf::control::ResponseWriter* const out,
    const char* const task_name,
    const char* const task_state,
    const uint64_t stack_free_words
) {
    if (out == nullptr || task_name == nullptr || task_state == nullptr) {
        return;
    }
    std::array<char, 64> key{};
    const int state_written = std::snprintf(key.data(), key.size(), "%s.state", task_name);
    if (state_written <= 0 || static_cast<size_t>(state_written) >= key.size() ||
        !out->wire_add_key_text(key.data()) ||
        !out->wire_add_text(task_state)) {
        return;
    }
    const int stack_written = std::snprintf(key.data(), key.size(), "%s.stack_free_words", task_name);
    if (stack_written <= 0 || static_cast<size_t>(stack_written) >= key.size() ||
        !out->wire_add_key_text(key.data()) ||
        !out->wire_add_u64(stack_free_words)) {
        return;
    }
}

}  // namespace

RuntimeSystemService::RuntimeSystemService(const std::span<const RuntimeTaskBinding> tasks, const uint32_t reboot_delay_ms)
    : tasks_(tasks), reboot_delay_ms_(reboot_delay_ms) {}

void RuntimeSystemService::set_config_backend(std::shared_ptr<prf::config::PicoLittleFsConfigBackend> config_backend) {
    config_backend_ = std::move(config_backend);
}

void RuntimeSystemService::set_reboot_state(std::atomic_bool* const pending, std::atomic<uint64_t>* const due_ms) {
    reboot_pending_ = pending;
    reboot_due_ms_ = due_ms;
}

void RuntimeSystemService::set_crypto_state(const bool device_keys_ready, const bool key_service_enabled) {
    crypto_device_keys_ready_ = device_keys_ready;
    crypto_key_service_enabled_ = key_service_enabled;
}

void RuntimeSystemService::set_schema_identity(const uint64_t schema_id, const uint64_t schema_profile) {
    schema_id_ = schema_id;
    schema_profile_ = schema_profile;
}

void RuntimeSystemService::set_task_health_monitor(const TaskHealthMonitor* const task_health_monitor) {
    task_health_monitor_ = task_health_monitor;
}

size_t RuntimeSystemService::system_view_field_count(const prf::control::SystemView view) const {
    switch (view) {
        case prf::control::SystemView::Status:
            return status_field_count();
        case prf::control::SystemView::Tasks:
            return tasks_field_count();
        case prf::control::SystemView::Memory:
            return memory_field_count();
        default:
            return 0u;
    }
}

bool RuntimeSystemService::append_system_view(
    prf::control::SystemView view,
    prf::control::ResponseWriter* const out
) const {
    switch (view) {
        case prf::control::SystemView::Status:
            return append_status_summary(out);
        case prf::control::SystemView::Tasks:
            return append_tasks_view(out);
        case prf::control::SystemView::Memory:
            return append_memory_view(out);
        default:
            return false;
    }
}

size_t RuntimeSystemService::status_field_count() const {
    size_t count = 7u;
    if (prf::hal::watchdog::caused_reboot()) {
        TaskHealthTaskId decoded_task = TaskHealthTaskId::System;
        if (TaskHealthMonitor::decode_watchdog_marker(prf::hal::watchdog::diagnostic_marker(), &decoded_task)) {
            ++count;
        }
    }
    if (task_health_monitor_ != nullptr) {
        count += 2u;
        const TaskHealthSnapshot snapshot = task_health_monitor_->snapshot(prf::hal::time::now_ms());
        if (snapshot.has_first_unhealthy_task) {
            ++count;
        }
    }
    return count;
}

bool RuntimeSystemService::append_status_summary(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }

    const uint64_t uptime_ms = prf::hal::time::now_ms();
    if (!append_wire_u64(out, "uptime_ms", uptime_ms) ||
        !append_wire_u64(out, "schema_id", schema_id_) ||
        !append_wire_u64(out, "schema_profile", schema_profile_) ||
        !append_wire_bool(out, "watchdog_caused_reboot", prf::hal::watchdog::caused_reboot()) ||
        !append_wire_bool(out, "crypto_device_keys_ready", crypto_device_keys_ready_) ||
        !append_wire_bool(out, "crypto_key_service_enabled", crypto_key_service_enabled_)) {
        return false;
    }
    std::array<char, 17> serial_number{};
    if (!prf::hal::device::read_serial_number(&serial_number) ||
        !append_wire_string(out, "serial_number", serial_number.data())) {
        return false;
    }

    const uint32_t watchdog_marker = prf::hal::watchdog::diagnostic_marker();
    TaskHealthTaskId last_unhealthy_task = TaskHealthTaskId::System;
    if (prf::hal::watchdog::caused_reboot() &&
        TaskHealthMonitor::decode_watchdog_marker(watchdog_marker, &last_unhealthy_task)) {
        if (!append_wire_string(out, "watchdog_last_unhealthy_task", TaskHealthMonitor::task_name(last_unhealthy_task))) {
            return false;
        }
    }

    if (task_health_monitor_ != nullptr) {
        const TaskHealthSnapshot snapshot = task_health_monitor_->snapshot(uptime_ms);
        if (!append_wire_bool(out, "task_health_all_ok", snapshot.all_required_healthy) ||
            !append_wire_u64(out, "task_health_timeout_ms", snapshot.timeout_ms)) {
            return false;
        }
        if (snapshot.has_first_unhealthy_task) {
            if (!append_wire_string(
                out,
                "task_health_first_unhealthy_task",
                TaskHealthMonitor::task_name(snapshot.first_unhealthy_task)
            )) {
                return false;
            }
        }
    }

    return !out->overflowed();
}

size_t RuntimeSystemService::memory_field_count() const {
    return kMemoryFieldCount;
}

bool RuntimeSystemService::append_memory_view(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }

    MemoryTelemetry memory{};
    if (!capture_memory_telemetry(&memory)) {
        return false;
    }

    for (const auto& field : kMemoryBoolFields) {
        if (!append_wire_bool(out, field.key, memory.*(field.member))) {
            return false;
        }
    }
    for (const auto& field : kMemoryU64Fields) {
        if (!append_wire_u64(out, field.key, memory.*(field.member))) {
            return false;
        }
    }

    return !out->overflowed();
}

size_t RuntimeSystemService::tasks_field_count() const {
    size_t count = 1u + (2u * tasks_.size());
    if (task_health_monitor_ != nullptr) {
        count += 2u;
        const TaskHealthSnapshot snapshot = task_health_monitor_->snapshot(prf::hal::time::now_ms());
        if (snapshot.has_first_unhealthy_task) {
            ++count;
        }
        count += 4u * snapshot.tasks.size();
    }
    return count;
}

bool RuntimeSystemService::append_tasks_view(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    if (!append_wire_u64(out, "task_count", static_cast<uint64_t>(tasks_.size()))) {
        return false;
    }
    for (size_t i = 0u; i < tasks_.size(); ++i) {
        const RuntimeTaskBinding& task = tasks_[i];
        TaskHandle_t handle = nullptr;
        if (task.handle_slot != nullptr) {
            handle = *task.handle_slot;
        }
        append_task_status(
            out,
            (task.name != nullptr && task.name[0] != '\0') ? task.name : "unknown",
            task_state_or_na(handle),
            task_stack_free_words(handle)
        );
        if (out->overflowed()) {
            return false;
        }
    }
    if (task_health_monitor_ != nullptr) {
        const TaskHealthSnapshot snapshot = task_health_monitor_->snapshot(prf::hal::time::now_ms());
        if (!append_wire_bool(out, "task_health_all_ok", snapshot.all_required_healthy) ||
            !append_wire_u64(out, "task_health_timeout_ms", snapshot.timeout_ms)) {
            return false;
        }
        if (snapshot.has_first_unhealthy_task &&
            !append_wire_string(out, "task_health_first_unhealthy_task", TaskHealthMonitor::task_name(snapshot.first_unhealthy_task))) {
            return false;
        }
        for (size_t i = 0; i < snapshot.tasks.size(); ++i) {
            const auto task_id = static_cast<TaskHealthTaskId>(i);
            const TaskHealthEntrySnapshot& entry = snapshot.tasks[i];
            std::array<char, 64> key{};
            const char* const task_name = TaskHealthMonitor::task_name(task_id);
            if (std::snprintf(key.data(), key.size(), "%s.required", task_name) <= 0 ||
                !append_wire_bool(out, key.data(), entry.required) ||
                std::snprintf(key.data(), key.size(), "%s.observed", task_name) <= 0 ||
                !append_wire_bool(out, key.data(), entry.observed) ||
                std::snprintf(key.data(), key.size(), "%s.healthy", task_name) <= 0 ||
                !append_wire_bool(out, key.data(), entry.healthy) ||
                std::snprintf(key.data(), key.size(), "%s.age_ms", task_name) <= 0 ||
                !append_wire_u64(out, key.data(), entry.age_ms)) {
                return false;
            }
        }
    }
    return !out->overflowed();
}

bool RuntimeSystemService::request_reboot() {
    if (reboot_pending_ == nullptr || reboot_due_ms_ == nullptr) {
        return false;
    }

    const uint64_t now_ms = prf::hal::time::now_ms();
    reboot_due_ms_->store(now_ms + reboot_delay_ms_, std::memory_order_release);
    reboot_pending_->store(true, std::memory_order_release);
    PRF_LOG_WARNING(
        "system: reboot scheduled in %lu ms by control request",
        static_cast<unsigned long>(reboot_delay_ms_)
    );
    return true;
}

bool RuntimeSystemService::reboot_due(const uint64_t now_ms) const {
    if (reboot_pending_ == nullptr || reboot_due_ms_ == nullptr) {
        return false;
    }
    if (!reboot_pending_->load(std::memory_order_acquire)) {
        return false;
    }
    return now_ms >= reboot_due_ms_->load(std::memory_order_acquire);
}

const char* RuntimeSystemService::task_state_name(const eTaskState state) {
    switch (state) {
        case eRunning:
            return "run";
        case eReady:
            return "ready";
        case eBlocked:
            return "block";
        case eSuspended:
            return "susp";
        case eDeleted:
            return "del";
        case eInvalid:
        default:
            return "invalid";
    }
}

const char* RuntimeSystemService::task_state_or_na(const TaskHandle_t handle) {
    if (handle == nullptr) {
        return "n/a";
    }
    return task_state_name(eTaskGetState(handle));
}

uint64_t RuntimeSystemService::task_stack_free_words(const TaskHandle_t handle) {
    if (handle == nullptr) {
        return 0u;
    }
    return static_cast<uint64_t>(uxTaskGetStackHighWaterMark(handle));
}

bool RuntimeSystemService::append_wire_u64(
    prf::control::ResponseWriter* const out,
    const char* const key,
    const uint64_t value
) {
    return out != nullptr && key != nullptr && out->wire_add_key_text(key) && out->wire_add_u64(value);
}

bool RuntimeSystemService::append_wire_bool(
    prf::control::ResponseWriter* const out,
    const char* const key,
    const bool value
) {
    return out != nullptr && key != nullptr && out->wire_add_key_text(key) && out->wire_add_bool(value);
}

bool RuntimeSystemService::append_wire_string(
    prf::control::ResponseWriter* const out,
    const char* const key,
    const char* const value
) {
    return out != nullptr && key != nullptr && value != nullptr && out->wire_add_key_text(key) && out->wire_add_text(value);
}

}  // namespace prf::system
