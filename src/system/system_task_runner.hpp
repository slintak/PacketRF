#pragma once

#include <atomic>
#include <cstdint>

#include "FreeRTOS.h"
#include "task.h"

#include "system/runtime_system_service.hpp"
#include "system/task_health.hpp"

namespace prf::system {

/// Provides runtime connectivity state consumed by system task LED policy.
class IConnectivityStateSource {
public:
    virtual ~IConnectivityStateSource() = default;

    /// Returns true when radio/link layer is connected.
    virtual bool link_connected() const = 0;
    /// Returns true when network stack reports usable IPv4 readiness.
    virtual bool network_ready() const = 0;
};

/// System maintenance task runner.
///
/// This task owns watchdog feeding, status LED blink policy, periodic runtime
/// diagnostics logging, and deferred reboot execution requested through control
/// API.
class SystemTaskRunner final {
public:
    using DeferredInitHook = bool (*)(void* user_ctx);
    using PeriodicHook = void (*)(void* user_ctx, uint64_t now_ms);

    enum class RadioStage : uint8_t {
        Boot = 0,
        InitLoop = 1,
        InitRetryWait = 2,
        WorkerRunning = 3,
        WorkerReturned = 4,
    };

    SystemTaskRunner(
        TaskHandle_t* self_handle_slot,
        TaskHandle_t* network_handle_slot,
        TaskHandle_t* control_handle_slot,
        TaskHandle_t* coap_handle_slot,
        TaskHandle_t* radio1_handle_slot,
        TaskHandle_t* radio2_handle_slot,
        TaskHandle_t* pppos_handle_slot,
        std::atomic<uint8_t>& radio1_stage,
        RuntimeSystemService& system_status_service,
        IConnectivityStateSource& connectivity_state,
        TaskHealthMonitor& task_health_monitor
    );

    /// One-time GPIO initialization for LED outputs.
    bool prepare();
    /// Sets optional deferred initialization hook executed from system task loop.
    void set_deferred_init_hook(DeferredInitHook hook, void* user_ctx);
    /// Sets optional periodic hook executed from the system task loop.
    void set_periodic_hook(PeriodicHook hook, void* user_ctx);
    /// Enables or disables the status LED blink policy controlled by connectivity state.
    void set_status_led_policy_enabled(bool enabled);

    /// Runs system maintenance loop forever.
    [[noreturn]] void run();

private:
    static bool is_valid_gpio_pin(uint32_t pin);
    static uint32_t first_valid_led_pin();
    static uint32_t status_led_pin();
    static void init_leds();
    static bool pattern_level(uint8_t pattern_mask, uint32_t slot_index);
    static void set_status_led(uint32_t led_pin, bool on);
    static const char* task_state_name(eTaskState state);
    static const char* task_state_or_na(TaskHandle_t handle);
    static unsigned long task_stack_free_words(TaskHandle_t handle);
    static const char* radio1_stage_name(RadioStage stage);

    void maybe_reboot_now() const;
    void maybe_feed_watchdog(uint64_t now_ms);
    void log_runtime_diagnostics() const;

    TaskHandle_t* self_handle_slot_ = nullptr;
    TaskHandle_t* network_handle_slot_ = nullptr;
    TaskHandle_t* control_handle_slot_ = nullptr;
    TaskHandle_t* coap_handle_slot_ = nullptr;
    TaskHandle_t* radio1_handle_slot_ = nullptr;
    TaskHandle_t* radio2_handle_slot_ = nullptr;
    TaskHandle_t* pppos_handle_slot_ = nullptr;
    std::atomic<uint8_t>& radio1_stage_;
    RuntimeSystemService& system_status_service_;
    IConnectivityStateSource& connectivity_state_;
    TaskHealthMonitor& task_health_monitor_;
    DeferredInitHook deferred_init_hook_ = nullptr;
    void* deferred_init_user_ctx_ = nullptr;
    bool deferred_init_attempted_ = false;
    PeriodicHook periodic_hook_ = nullptr;
    void* periodic_hook_user_ctx_ = nullptr;
    bool status_led_policy_enabled_ = true;
    bool watchdog_blocked_ = false;
    TaskHealthTaskId blocked_task_ = TaskHealthTaskId::System;
};

}  // namespace prf::system
