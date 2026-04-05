#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "FreeRTOS.h"
#include "task.h"
#include "config/pico_littlefs_backend.hpp"
#include "control/control_services.hpp"
#include "system/task_health.hpp"

namespace prf::system {

struct RuntimeTaskBinding final {
    const char* name = nullptr;
    TaskHandle_t* handle_slot = nullptr;
};

/// Runtime-oriented provider for `/system/*` telemetry and `/system/reboot`.
///
/// This class centralizes system telemetry collection (heap, task state/stack)
/// and deferred reboot scheduling policy. Runtime wiring only supplies task
/// handles, config backend, and reboot state atomics.
class RuntimeSystemService final
    : public prf::control::ISystemStatusSource
    , public prf::control::ISystemRebootController {
public:
    RuntimeSystemService(std::span<const RuntimeTaskBinding> tasks, uint32_t reboot_delay_ms);

    void set_config_backend(std::shared_ptr<prf::config::PicoLittleFsConfigBackend> config_backend);
    void set_reboot_state(std::atomic_bool* pending, std::atomic<uint64_t>* due_ms);
    void set_crypto_state(bool device_keys_ready, bool key_service_enabled);
    void set_schema_identity(uint64_t schema_id, uint64_t schema_profile);
    void set_task_health_monitor(const TaskHealthMonitor* task_health_monitor);

    size_t system_view_field_count(prf::control::SystemView view) const override;
    bool append_system_view(prf::control::SystemView view, prf::control::ResponseWriter* out) const override;
    bool request_reboot() override;

    /// Returns true when reboot was requested and deadline is reached.
    bool reboot_due(const uint64_t now_ms) const;

private:
    size_t status_field_count() const;
    size_t tasks_field_count() const;
    size_t memory_field_count() const;
    bool append_status_summary(prf::control::ResponseWriter* out) const;
    bool append_memory_view(prf::control::ResponseWriter* out) const;
    bool append_tasks_view(prf::control::ResponseWriter* out) const;
    static const char* task_state_name(eTaskState state);
    static const char* task_state_or_na(TaskHandle_t handle);
    static uint64_t task_stack_free_words(TaskHandle_t handle);
    static bool append_wire_u64(prf::control::ResponseWriter* out, const char* key, uint64_t value);
    static bool append_wire_bool(prf::control::ResponseWriter* out, const char* key, bool value);
    static bool append_wire_string(prf::control::ResponseWriter* out, const char* key, const char* value);

    std::span<const RuntimeTaskBinding> tasks_{};
    std::shared_ptr<prf::config::PicoLittleFsConfigBackend> config_backend_{};
    std::atomic_bool* reboot_pending_ = nullptr;
    std::atomic<uint64_t>* reboot_due_ms_ = nullptr;
    uint32_t reboot_delay_ms_ = 0u;
    bool crypto_device_keys_ready_ = false;
    bool crypto_key_service_enabled_ = false;
    uint64_t schema_id_ = 0u;
    uint64_t schema_profile_ = 0u;
    const TaskHealthMonitor* task_health_monitor_ = nullptr;
};

}  // namespace prf::system
