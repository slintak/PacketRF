#pragma once

#include <atomic>
#include <cstdint>

#include "FreeRTOS.h"
#include "hal/time.hpp"
#include "task.h"

namespace npr::rf {

/**
 * Owns one-shot hardware alarm scheduling and ISR-to-worker handoff for precise slot TX wakeups.
 */
class TdmSlotExecutor final {
public:
    /**
     * Registers worker task to be notified from alarm ISR when slot alarm fires.
     */
    void set_worker_task(TaskHandle_t worker_task);

    /**
     * Returns true when a slot alarm is currently armed in HAL timer backend.
     */
    bool alarm_armed() const;

    /**
     * Arms one-shot alarm at `alarm_time_us` linked to target slot start `tx_start_us`.
     */
    void arm(uint64_t alarm_time_us, uint64_t tx_start_us);

    /**
     * Cancels any armed alarm and clears pending scheduling metadata.
     */
    void clear();

    /**
     * Consumes pending due event and returns associated timestamps once per fired alarm.
     */
    bool consume_due(uint64_t* out_alarm_time_us, uint64_t* out_slot_start_us);

private:
    static int64_t alarm_callback(prf::hal::time::AlarmId id, void* user_data);

private:
    prf::hal::time::AlarmId tx_alarm_id_ = 0;
    uint64_t scheduled_tx_us_ = 0;
    uint64_t scheduled_slot_tx_us_ = 0;
    std::atomic_bool tx_slot_due_{false};
    TaskHandle_t worker_task_ = nullptr;
};

}  // namespace npr::rf
