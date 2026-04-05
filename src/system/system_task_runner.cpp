#include "system/system_task_runner.hpp"

#include "FreeRTOS.h"
#include "hal/gpio_pin.hpp"
#include "hal/platform.hpp"
#include "hal/time.hpp"
#include "hal/watchdog.hpp"
#include "logger/logger.hpp"
#include "system/memory_telemetry.hpp"
#if NET_ENABLE_PPPOS
#include "net/ppp/pppos.hpp"
#endif

namespace {

constexpr uint32_t kLedPins[] = {
    PRF_LED_TX_PIN,
    PRF_LED_RX_PIN,
    PRF_LED_CON_PIN,
    PRF_LED_STAT_PIN,
};

constexpr TickType_t kSystemTickIntervalTicks = pdMS_TO_TICKS(250);
constexpr uint32_t kStatusPeriodSeconds = 5;
constexpr uint8_t kLedPatternConnecting = 0x0Fu;
constexpr uint8_t kLedPatternNetReady = 0xFEu;

[[noreturn]] void panic_critical_init_failure() {
    taskDISABLE_INTERRUPTS();
    prf::hal::platform::halt_forever();
}

}  // namespace

namespace prf::system {

SystemTaskRunner::SystemTaskRunner(
    TaskHandle_t* const self_handle_slot,
    TaskHandle_t* const network_handle_slot,
    TaskHandle_t* const control_handle_slot,
    TaskHandle_t* const coap_handle_slot,
    TaskHandle_t* const radio1_handle_slot,
    TaskHandle_t* const radio2_handle_slot,
    TaskHandle_t* const pppos_handle_slot,
    std::atomic<uint8_t>& radio1_stage,
    RuntimeSystemService& system_status_service,
    IConnectivityStateSource& connectivity_state,
    TaskHealthMonitor& task_health_monitor
)
    : self_handle_slot_(self_handle_slot),
      network_handle_slot_(network_handle_slot),
      control_handle_slot_(control_handle_slot),
      coap_handle_slot_(coap_handle_slot),
      radio1_handle_slot_(radio1_handle_slot),
      radio2_handle_slot_(radio2_handle_slot),
      pppos_handle_slot_(pppos_handle_slot),
      radio1_stage_(radio1_stage),
      system_status_service_(system_status_service),
      connectivity_state_(connectivity_state),
      task_health_monitor_(task_health_monitor) {}

bool SystemTaskRunner::prepare() {
    init_leds();
    return true;
}

void SystemTaskRunner::set_deferred_init_hook(const DeferredInitHook hook, void* const user_ctx) {
    deferred_init_hook_ = hook;
    deferred_init_user_ctx_ = user_ctx;
    deferred_init_attempted_ = false;
}

void SystemTaskRunner::set_periodic_hook(const PeriodicHook hook, void* const user_ctx) {
    periodic_hook_ = hook;
    periodic_hook_user_ctx_ = user_ctx;
}

void SystemTaskRunner::set_status_led_policy_enabled(const bool enabled) { status_led_policy_enabled_ = enabled; }

[[noreturn]] void SystemTaskRunner::run() {
    PRF_LOG_INFO("system task started (core=%d)", static_cast<int>(portGET_CORE_ID()));
    const uint32_t led_pin = status_led_pin();
    uint32_t app_quarter_ticks = 0;
    uint32_t seconds = 0;
    TickType_t wake_tick = xTaskGetTickCount();

    for (;;) {
        const uint64_t now_ms = prf::hal::time::now_ms();
        task_health_monitor_.publish_heartbeat(TaskHealthTaskId::System, now_ms);
        if (!deferred_init_attempted_ && deferred_init_hook_ != nullptr) {
            deferred_init_attempted_ = true;
            if (!deferred_init_hook_(deferred_init_user_ctx_)) {
                PRF_LOG_ERROR("system: deferred init hook failed");
                panic_critical_init_failure();
            }
        }
        if (periodic_hook_ != nullptr) {
            periodic_hook_(periodic_hook_user_ctx_, now_ms);
        }

        if (status_led_policy_enabled_) {
            const bool net_ready = connectivity_state_.link_connected() && connectivity_state_.network_ready();
            const uint32_t led_slot_index = static_cast<uint32_t>(xTaskGetTickCount() / kSystemTickIntervalTicks);
            const bool led_on = pattern_level(
                net_ready ? kLedPatternNetReady : kLedPatternConnecting,
                led_slot_index
            );
            set_status_led(led_pin, led_on);
        }
        maybe_reboot_now();
        maybe_feed_watchdog(now_ms);

        ++app_quarter_ticks;
        if ((app_quarter_ticks % 4u) == 0u) {
            ++seconds;
            if ((seconds % kStatusPeriodSeconds) == 0u) {
                log_runtime_diagnostics();
            }
        }
        vTaskDelayUntil(&wake_tick, kSystemTickIntervalTicks);
    }
}

void SystemTaskRunner::maybe_feed_watchdog(const uint64_t now_ms) {
    const TaskHealthSnapshot snapshot = task_health_monitor_.snapshot(now_ms);
    if (snapshot.all_required_healthy) {
        if (watchdog_blocked_) {
            PRF_LOG_INFO("watchdog: resumed after %s recovered", TaskHealthMonitor::task_name(blocked_task_));
            prf::hal::watchdog::clear_diagnostic_marker();
            watchdog_blocked_ = false;
        }
        prf::hal::watchdog::update();
        return;
    }

    const TaskHealthTaskId unhealthy_task =
        snapshot.has_first_unhealthy_task ? snapshot.first_unhealthy_task : TaskHealthTaskId::System;
    if (!watchdog_blocked_ || blocked_task_ != unhealthy_task) {
        blocked_task_ = unhealthy_task;
        watchdog_blocked_ = true;
        prf::hal::watchdog::set_diagnostic_marker(TaskHealthMonitor::encode_watchdog_marker(unhealthy_task));
        PRF_LOG_ERROR(
            "watchdog: blocked by stale task heartbeat task=%s timeout_ms=%lu",
            TaskHealthMonitor::task_name(unhealthy_task),
            static_cast<unsigned long>(snapshot.timeout_ms)
        );
    }
}

bool SystemTaskRunner::is_valid_gpio_pin(const uint32_t pin) {
    return prf::hal::GpioPin(pin).valid();
}

uint32_t SystemTaskRunner::first_valid_led_pin() {
    for (const uint32_t pin : kLedPins) {
        if (is_valid_gpio_pin(pin)) {
            return pin;
        }
    }
    return PRF_PIN_UNUSED;
}

uint32_t SystemTaskRunner::status_led_pin() {
    if (is_valid_gpio_pin(PRF_LED_STAT_PIN)) {
        return PRF_LED_STAT_PIN;
    }
    return first_valid_led_pin();
}

void SystemTaskRunner::init_leds() {
    for (const uint32_t pin : kLedPins) {
        if (!is_valid_gpio_pin(pin)) {
            continue;
        }
        (void)prf::hal::GpioPin(pin).configure_output(false);
    }
}

bool SystemTaskRunner::pattern_level(const uint8_t pattern_mask, const uint32_t slot_index) {
    const uint32_t bit = 7u - (slot_index & 0x07u);
    return ((pattern_mask >> bit) & 0x01u) != 0u;
}

void SystemTaskRunner::set_status_led(const uint32_t led_pin, const bool on) {
    if (!is_valid_gpio_pin(led_pin)) {
        return;
    }
    prf::hal::GpioPin(led_pin).write(on);
}

const char* SystemTaskRunner::task_state_name(const eTaskState state) {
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

const char* SystemTaskRunner::task_state_or_na(const TaskHandle_t handle) {
    if (handle == nullptr) {
        return "n/a";
    }
    return task_state_name(eTaskGetState(handle));
}

unsigned long SystemTaskRunner::task_stack_free_words(const TaskHandle_t handle) {
    if (handle == nullptr) {
        return 0ul;
    }
    return static_cast<unsigned long>(uxTaskGetStackHighWaterMark(handle));
}

const char* SystemTaskRunner::radio1_stage_name(const RadioStage stage) {
    switch (stage) {
        case RadioStage::Boot:
            return "boot";
        case RadioStage::InitLoop:
            return "init";
        case RadioStage::InitRetryWait:
            return "retry";
        case RadioStage::WorkerRunning:
            return "running";
        case RadioStage::WorkerReturned:
            return "returned";
        default:
            return "unknown";
    }
}

void SystemTaskRunner::maybe_reboot_now() const {
    const uint64_t now_ms = prf::hal::time::now_ms();
    if (!system_status_service_.reboot_due(now_ms)) {
        return;
    }
    PRF_LOG_WARNING("system: rebooting now (requested by control interface)");
    prf::hal::watchdog::reboot_now();
}

void SystemTaskRunner::log_runtime_diagnostics() const {
#if PRF_LOG_INFO_ENABLED
    MemoryTelemetry memory{};
    if (capture_memory_telemetry(&memory)) {
        PRF_LOG_INFO(
            "mem: rtos free=%luB used=%luB total=%luB min=%luB | newlib avail=%d free=%luB used=%luB total=%luB | lwip avail=%d free=%luB used=%luB total=%luB peak=%luB err=%lu",
            static_cast<unsigned long>(memory.rtos_free_bytes),
            static_cast<unsigned long>(memory.rtos_used_bytes),
            static_cast<unsigned long>(memory.rtos_total_bytes),
            static_cast<unsigned long>(memory.rtos_min_free_bytes),
            memory.newlib_available ? 1 : 0,
            static_cast<unsigned long>(memory.newlib_free_bytes),
            static_cast<unsigned long>(memory.newlib_used_bytes),
            static_cast<unsigned long>(memory.newlib_total_bytes),
            memory.lwip_available ? 1 : 0,
            static_cast<unsigned long>(memory.lwip_free_bytes),
            static_cast<unsigned long>(memory.lwip_used_bytes),
            static_cast<unsigned long>(memory.lwip_total_bytes),
            static_cast<unsigned long>(memory.lwip_peak_used_bytes),
            static_cast<unsigned long>(memory.lwip_alloc_error_count)
        );
    }
#if NET_ENABLE_PPPOS
    prf::net::PpposService::instance().log_status();
#endif
    PRF_LOG_INFO(
        "rtos tasks: sys=%s net=%s control=%s coap=%s radio1=%s radio2=%s pppos=%s radio1_stage=%s",
        task_state_or_na(self_handle_slot_ != nullptr ? *self_handle_slot_ : nullptr),
        task_state_or_na(network_handle_slot_ != nullptr ? *network_handle_slot_ : nullptr),
        task_state_or_na(control_handle_slot_ != nullptr ? *control_handle_slot_ : nullptr),
        task_state_or_na(coap_handle_slot_ != nullptr ? *coap_handle_slot_ : nullptr),
        task_state_or_na(radio1_handle_slot_ != nullptr ? *radio1_handle_slot_ : nullptr),
        task_state_or_na(radio2_handle_slot_ != nullptr ? *radio2_handle_slot_ : nullptr),
        task_state_or_na(pppos_handle_slot_ != nullptr ? *pppos_handle_slot_ : nullptr),
        radio1_stage_name(static_cast<RadioStage>(radio1_stage_.load(std::memory_order_relaxed)))
    );

    PRF_LOG_INFO("rtos stack_free_words: sys=%lu net=%lu control=%lu coap=%lu radio1=%lu radio2=%lu pppos=%lu)",
        task_stack_free_words(self_handle_slot_ != nullptr ? *self_handle_slot_ : nullptr),
        task_stack_free_words(network_handle_slot_ != nullptr ? *network_handle_slot_ : nullptr),
        task_stack_free_words(control_handle_slot_ != nullptr ? *control_handle_slot_ : nullptr),
        task_stack_free_words(coap_handle_slot_ != nullptr ? *coap_handle_slot_ : nullptr),
        task_stack_free_words(radio1_handle_slot_ != nullptr ? *radio1_handle_slot_ : nullptr),
        task_stack_free_words(radio2_handle_slot_ != nullptr ? *radio2_handle_slot_ : nullptr),
        task_stack_free_words(pppos_handle_slot_ != nullptr ? *pppos_handle_slot_ : nullptr)
    );
#endif
}

}  // namespace prf::system
