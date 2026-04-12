#include "npr/phy/tdm_slot_executor.hpp"

#include "logger/logger.hpp"

namespace npr::rf {

void TdmSlotExecutor::set_worker_task(const TaskHandle_t worker_task) {
    worker_task_ = worker_task;
}

bool TdmSlotExecutor::alarm_armed() const {
    return tx_alarm_id_ > 0;
}

void TdmSlotExecutor::arm(const uint64_t alarm_time_us, const uint64_t tx_start_us) {
    // Avoid reprogramming the same alarm repeatedly every periodic tick.
    if (scheduled_tx_us_ == alarm_time_us && scheduled_slot_tx_us_ == tx_start_us && tx_alarm_id_ > 0) {
        return;
    }
    clear();
    tx_alarm_id_ = prf::hal::time::add_alarm_at_us(alarm_time_us, &TdmSlotExecutor::alarm_callback, this, true);
    if (tx_alarm_id_ <= 0) {
        PRF_LOG_WARNING("npr phy: failed to arm tx alarm");
        scheduled_tx_us_ = 0;
        scheduled_slot_tx_us_ = 0;
        return;
    }
    scheduled_tx_us_ = alarm_time_us;
    scheduled_slot_tx_us_ = tx_start_us;
#if PRF_LOG_DEBUG_ENABLED
    const uint64_t now_us = prf::hal::time::now_us();
    const uint64_t alarm_delta_us = (alarm_time_us > now_us) ? (alarm_time_us - now_us) : 0ull;
    const uint64_t slot_delta_us = (tx_start_us > now_us) ? (tx_start_us - now_us) : 0ull;
    const uint64_t prep_advance_us = (tx_start_us > alarm_time_us) ? (tx_start_us - alarm_time_us) : 0ull;
    PRF_LOG_DEBUG(
        "npr phy: tx slot armed in %llu us (slot in %llu us, prep=%llu us)",
        static_cast<unsigned long long>(alarm_delta_us),
        static_cast<unsigned long long>(slot_delta_us),
        static_cast<unsigned long long>(prep_advance_us)
    );
#endif
}

void TdmSlotExecutor::clear() {
    if (tx_alarm_id_ > 0) {
        (void)prf::hal::time::cancel_alarm(tx_alarm_id_);
    }
    tx_alarm_id_ = 0;
    scheduled_tx_us_ = 0;
    scheduled_slot_tx_us_ = 0;
}

bool TdmSlotExecutor::consume_due(uint64_t* const out_alarm_time_us, uint64_t* const out_slot_start_us) {
    if (!tx_slot_due_.exchange(false)) {
        return false;
    }
    if (out_alarm_time_us != nullptr) {
        *out_alarm_time_us = scheduled_tx_us_;
    }
    if (out_slot_start_us != nullptr) {
        *out_slot_start_us = scheduled_slot_tx_us_;
    }
    clear();
    return true;
}

int64_t TdmSlotExecutor::alarm_callback(prf::hal::time::AlarmId /*id*/, void* const user_data) {
    auto* self = static_cast<TdmSlotExecutor*>(user_data);
    if (self == nullptr) {
        return 0;
    }
    self->tx_slot_due_.store(true);
    if (self->worker_task_ != nullptr) {
        BaseType_t higher_prio_task_woken = pdFALSE;
        vTaskNotifyGiveFromISR(self->worker_task_, &higher_prio_task_woken);
        portYIELD_FROM_ISR(higher_prio_task_woken);
    }
    return 0;
}

}  // namespace npr::rf
