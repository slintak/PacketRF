#include "npr/phy/phy_tdm_executor.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

#include "hal/time.hpp"
#include "logger/logger.hpp"

namespace {

constexpr uint64_t kUsPerSec = 1'000'000ull;
constexpr uint64_t kDiagPeriodUs = 5ull * kUsPerSec;
constexpr uint64_t kRadioInitRetryUs = 2ull * kUsPerSec;
constexpr uint32_t kTaskIdlePollMs = 2;
constexpr uint32_t kTxTimeoutUs = 30'000;
constexpr uint32_t kTopLateDisableUs = 1'500;
constexpr uint32_t kSlotLateDropUs = 4'000;
constexpr uint32_t kSyncTxStalenessSlackUs = 2'000;
constexpr uint32_t kEstimatedIpv4FrameBytes = 345;
constexpr uint32_t kEstimatedSignalingFrameBytes = 120;
constexpr uint32_t kEstimatedNullFrameBytes = 110;

template <size_t N>
size_t ring_next(const size_t idx) {
    static_assert(N > 0u);
    return (idx + 1u) % N;
}

#if PRF_LOG_INFO_ENABLED
uint32_t gpio_pin_number_or_unused(const prf::hal::GpioPin* const pin) {
    if (pin == nullptr || !pin->valid()) {
        return prf::hal::GpioPin::kInvalidPin;
    }
    return pin->number();
}
#endif

}  // namespace

namespace npr::rf {

bool PhyTdmExecutor::init(
    const RadioProfile& profile,
    NprDiagnostics& diagnostics,
    NprFrameCodec& codec,
    const bool role_is_master,
    const bool radio_rx_only,
    const uint8_t network_id,
    const uint8_t tx_power_raw,
    const float center_frequency_mhz,
    const float freq_shift_mhz,
    const Si4463Hal& radio_hal
) {
    profile_ = &profile;
    diagnostics_ = &diagnostics;
    codec_ = &codec;
    role_is_master_ = role_is_master;
    radio_rx_only_ = radio_rx_only;
    network_id_ = static_cast<uint8_t>(network_id & 0x0Fu);
    tx_power_raw_ = static_cast<uint8_t>(tx_power_raw & 0x7Fu);
    center_frequency_mhz_ = center_frequency_mhz;
    freq_shift_mhz_ = freq_shift_mhz;
    radio_hal_ = radio_hal;
    radio_hal_bound_ = true;
    codec_->set_diagnostics(diagnostics_);
    timing_controller_.reset();

    PRF_LOG_INFO("npr phy: mode=%s", radio_rx_only_ ? "rx-only" : "tx+rx");
    PRF_LOG_INFO(
        "npr phy: timing tx_rx_margin=%luus tx_prep_total_init=%luus rx_sync_to_top=%luus desired_start_lead=%ldus",
        static_cast<unsigned long>(profile.tx_rx_margin_us),
        static_cast<unsigned long>(tx_prep_advance_us()),
        static_cast<unsigned long>(profile.rx_sync_to_top_us),
        static_cast<long>(timing_controller_.desired_start_cmd_lead_us())
    );

    initialized_ = true;
    return true;
}

bool PhyTdmExecutor::init_radio(const uint64_t now_us) {
    if (!initialized_ || profile_ == nullptr || diagnostics_ == nullptr || codec_ == nullptr || !radio_hal_bound_) {
        return false;
    }
    if (radio_ready_) {
        return true;
    }
    if (last_init_attempt_us_ != 0u && (now_us - last_init_attempt_us_) < kRadioInitRetryUs) {
        return false;
    }
    last_init_attempt_us_ = now_us;

    if (
        radio_hal_.spi_bus == nullptr ||
        !radio_hal_.spi_bus->ready() ||
        radio_hal_.cs_pin == nullptr ||
        !radio_hal_.cs_pin->valid()
    ) {
        PRF_LOG_WARNING("npr phy: radio HAL bindings are not valid");
        return false;
    }

    Si4463Config cfg{};
    cfg.role_is_master = role_is_master_;
    cfg.network_id = network_id_;
    cfg.tx_power = tx_power_raw_;
    cfg.center_frequency_mhz = center_frequency_mhz_;
    cfg.freq_shift_mhz = freq_shift_mhz_;
    cfg.rx_channel = 0;
    cfg.tx_channel = 0;
    cfg.max_field2_size = 345;
    cfg.tx_fifo_threshold = 90;
    cfg.rx_fifo_threshold = 90;

    PRF_LOG_INFO(
        "npr phy: init radio io spi=%s cs=%u irq=%u gpio0=%u gpio1=%u sdn=%u",
        radio_hal_.spi_bus->label(),
        static_cast<unsigned>(gpio_pin_number_or_unused(radio_hal_.cs_pin)),
        static_cast<unsigned>(gpio_pin_number_or_unused(radio_hal_.nirq_pin)),
        static_cast<unsigned>(gpio_pin_number_or_unused(radio_hal_.gpio0_pin)),
        static_cast<unsigned>(gpio_pin_number_or_unused(radio_hal_.gpio1_pin)),
        static_cast<unsigned>(gpio_pin_number_or_unused(radio_hal_.sdn_pin))
    );

    radio_ready_ = radio_.init(radio_hal_, *profile_, cfg);
    if (!radio_ready_) {
        PRF_LOG_WARNING("npr phy: si4463 init failed, retrying");
        return false;
    }

    const bool irq_pin_present = (radio_hal_.nirq_pin != nullptr && radio_hal_.nirq_pin->valid());
    rx_capture_.reset(now_us, irq_pin_present);
    configure_nirq_irq(irq_pin_present);
    slot_executor_.clear();
    active_slot_alarm_us_ = 0;
    active_slot_target_us_ = 0;
    slotted_tx_session_active_ = false;
    slotted_tx_sent_first_frame_ = false;
    rx_head_ = rx_tail_ = rx_count_ = 0u;
    timing_controller_.reset();
    diag_period_seen_ = false;
    last_diag_period_idx_ = 0;
    PRF_LOG_INFO("npr phy: radio ready");
    return true;
}

void PhyTdmExecutor::apply_slot_alarm_plan(
    const PhySlotAlarmAction action,
    const uint64_t alarm_time_us,
    const uint64_t slot_target_us
) {
    if (!radio_ready_) {
        return;
    }
    switch (action) {
        case PhySlotAlarmAction::Arm:
            slot_executor_.arm(alarm_time_us, slot_target_us);
            break;
        case PhySlotAlarmAction::Clear:
            slot_executor_.clear();
            break;
        case PhySlotAlarmAction::None:
            break;
    }
}

bool PhyTdmExecutor::consume_slot_tx_opportunity(const uint64_t now_us, PhySlotTxOpportunity* const out) {
    if (out == nullptr) {
        return false;
    }
    *out = {};
    if (!radio_ready_) {
        return false;
    }
    uint64_t alarm_us = 0u;
    uint64_t slot_target_us = 0u;
    if (!slot_executor_.consume_due(&alarm_us, &slot_target_us)) {
        return false;
    }

    out->due = true;
    out->slot_alarm_us = alarm_us;
    out->slot_target_us = slot_target_us;
    out->top_flag = true;

    if (slot_target_us != 0u && now_us > slot_target_us) {
        const uint64_t late_us = now_us - slot_target_us;
        if (late_us > static_cast<uint64_t>(kSlotLateDropUs)) {
            out->drop_due_to_late = true;
            PRF_LOG_WARNING(
                "npr phy: slot tx skipped (late by %lluus)",
                static_cast<unsigned long long>(late_us)
            );
            return true;
        }
        if (late_us > static_cast<uint64_t>(kTopLateDisableUs)) {
            out->top_flag = false;
        }
    }

    active_slot_alarm_us_ = alarm_us;
    active_slot_target_us_ = slot_target_us;
    slotted_tx_sent_first_frame_ = false;
    return true;
}

void PhyTdmExecutor::finalize_slotted_tx_burst() {
    if (slotted_tx_session_active_) {
        radio_.end_tx_session();
        slotted_tx_session_active_ = false;
    }
    slotted_tx_sent_first_frame_ = false;
    active_slot_alarm_us_ = 0u;
    active_slot_target_us_ = 0u;
}

bool PhyTdmExecutor::transmit_frame_common(
    const uint8_t* const frame,
    const size_t frame_size,
    const bool slotted,
    const uint64_t now_us
) {
    if (!radio_ready_ || profile_ == nullptr || frame == nullptr || frame_size == 0u) {
        return false;
    }
    Si4463TxTelemetry telemetry{};
    bool sent = false;
    const bool first_frame_in_slot = slotted && !slotted_tx_sent_first_frame_;
    if (slotted) {
        if (!slotted_tx_session_active_) {
            if (!radio_.begin_tx_session(profile_->max_preamble_bytes)) {
                return false;
            }
            slotted_tx_session_active_ = true;
        } else if (!slotted_tx_sent_first_frame_) {
            if (!radio_.set_tx_session_preamble(profile_->max_preamble_bytes)) {
                return false;
            }
        } else if (!radio_.set_tx_session_preamble(profile_->min_preamble_bytes)) {
            return false;
        }
        sent = radio_.transmit_packet_in_session(frame, frame_size, kTxTimeoutUs, &telemetry);
    } else {
        sent = radio_.transmit_packet(frame, frame_size, profile_->max_preamble_bytes, kTxTimeoutUs, &telemetry);
    }
    if (slotted) {
        if (sent) {
            slotted_tx_sent_first_frame_ = true;
        }
        // Slot-edge timing correction is meaningful only for the first TX in slot.
        // Follow-up burst frames are intentionally delayed inside the same slot window.
        if (first_frame_in_slot && sent) {
            update_slot_timing_after_tx(now_us, telemetry);
        }
    }
    return sent;
}

bool PhyTdmExecutor::transmit_slotted_frame(const uint8_t* const frame, const size_t frame_size, const uint64_t now_us) {
    return transmit_frame_common(frame, frame_size, true, now_us);
}

bool PhyTdmExecutor::transmit_unslotted_frame(const uint8_t* const frame, const size_t frame_size, const uint64_t now_us) {
    return transmit_frame_common(frame, frame_size, false, now_us);
}

uint32_t PhyTdmExecutor::estimate_frame_tx_duration_us(const SlotTxFrameKind kind, const bool first_in_slot) const {
    if (profile_ == nullptr || profile_->approx_byte_duration_us == 0u) {
        return 0u;
    }

    uint32_t frame_bytes = kEstimatedNullFrameBytes;
    switch (kind) {
        case SlotTxFrameKind::Ipv4:
            frame_bytes = kEstimatedIpv4FrameBytes;
            break;
        case SlotTxFrameKind::ConnectReq:
        case SlotTxFrameKind::Disconnect:
        case SlotTxFrameKind::Who:
            frame_bytes = kEstimatedSignalingFrameBytes;
            break;
        case SlotTxFrameKind::NullFrame:
            frame_bytes = kEstimatedNullFrameBytes;
            break;
        case SlotTxFrameKind::None:
            return 0u;
    }

    const uint64_t tx_us =
        (static_cast<uint64_t>(frame_bytes) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
        static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
        (first_in_slot ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull);
    return static_cast<uint32_t>(std::min<uint64_t>(tx_us, 0xFFFFFFFFull));
}

uint32_t PhyTdmExecutor::estimate_frame_tx_duration_us_for_size(const size_t frame_size, const bool first_in_slot) const {
    if (profile_ == nullptr || profile_->approx_byte_duration_us == 0u || frame_size == 0u) {
        return 0u;
    }
    const uint64_t tx_us =
        (static_cast<uint64_t>(frame_size) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
        static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
        (first_in_slot ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull);
    return static_cast<uint32_t>(std::min<uint64_t>(tx_us, 0xFFFFFFFFull));
}

void PhyTdmExecutor::update_slot_timing_after_tx(const uint64_t tx_call_us, const Si4463TxTelemetry& telemetry) {
    if (profile_ == nullptr || active_slot_target_us_ == 0 || active_slot_alarm_us_ == 0 || telemetry.start_tx_cmd_us == 0) {
        return;
    }
    timing_controller_.on_tx_timing(tx_call_us, active_slot_alarm_us_, active_slot_target_us_, telemetry.start_tx_cmd_us);
}

void PhyTdmExecutor::apply_master_ta_feedback(const int16_t timing_advance_us, const uint64_t now_us) {
    timing_controller_.on_master_ta_feedback(timing_advance_us, now_us);
}

uint64_t PhyTdmExecutor::tx_prep_advance_us() const {
    if (profile_ == nullptr) {
        return 0u;
    }
    return static_cast<uint64_t>(profile_->tx_rx_margin_us + timing_controller_.tx_prep_extra_us());
}

uint64_t PhyTdmExecutor::sync_tx_stale_limit_us() const {
    if (profile_ == nullptr) {
        return 0u;
    }
    return static_cast<uint64_t>(profile_->tdma_frame_duration_us) + static_cast<uint64_t>(kSyncTxStalenessSlackUs);
}

void PhyTdmExecutor::push_rx_packet(
    const uint8_t* const packet,
    const size_t packet_size,
    const uint64_t packet_time_us,
    const bool local_rssi_valid,
    const uint8_t local_rssi
) {
    if (packet == nullptr || packet_size == 0u || packet_size > rx_queue_[0].bytes.size()) {
        return;
    }
    if (rx_count_ >= rx_queue_.size()) {
        ++rx_queue_drop_count_;
        if (
            last_rx_queue_drop_log_us_ == 0u ||
            (packet_time_us > last_rx_queue_drop_log_us_ &&
             (packet_time_us - last_rx_queue_drop_log_us_) >= 1'000'000ull)
        ) {
            last_rx_queue_drop_log_us_ = packet_time_us;
            PRF_LOG_WARNING(
                "npr phy: rx queue overflow drops=%lu depth=%lu",
                static_cast<unsigned long>(rx_queue_drop_count_),
                static_cast<unsigned long>(rx_queue_.size())
            );
        }
        return;
    }
    auto& item = rx_queue_[rx_tail_];
    item.size = packet_size;
    item.packet_time_us = packet_time_us;
    item.local_rssi_valid = local_rssi_valid;
    item.local_rssi = local_rssi;
    std::memcpy(item.bytes.data(), packet, packet_size);
    rx_tail_ = ring_next<kRxQueueDepth>(rx_tail_);
    ++rx_count_;
}

bool PhyTdmExecutor::pop_received_packet(PhyRxPacket* const out) {
    if (out == nullptr || rx_count_ == 0u) {
        return false;
    }
    *out = rx_queue_[rx_head_];
    rx_head_ = ring_next<kRxQueueDepth>(rx_head_);
    --rx_count_;
    return true;
}

void PhyTdmExecutor::service_rx(const uint64_t now_us) {
    if (!radio_ready_ || diagnostics_ == nullptr) {
        return;
    }
    if (!radio_.healthy()) {
        configure_nirq_irq(false);
        radio_ready_ = false;
        PRF_LOG_WARNING("npr phy: radio became unhealthy, reinit scheduled");
        return;
    }
    const auto status = rx_capture_.capture(
        radio_,
        *profile_,
        *diagnostics_,
        now_us,
        &PhyTdmExecutor::on_captured_packet,
        this
    );
    if (status == RadioRxCapture::CaptureStatus::RadioError) {
        configure_nirq_irq(false);
        radio_ready_ = false;
        PRF_LOG_WARNING("npr phy: interrupt read failed, reinit scheduled");
    }
}

void PhyTdmExecutor::on_captured_packet(
    void* const user_data,
    const uint8_t* const packet,
    const size_t packet_size,
    const uint64_t packet_time_us,
    const bool rssi_valid,
    const uint8_t rssi
) {
    auto* self = static_cast<PhyTdmExecutor*>(user_data);
    if (self == nullptr) {
        return;
    }
    self->push_rx_packet(packet, packet_size, packet_time_us, rssi_valid, rssi);
}

void PhyTdmExecutor::periodic(const uint64_t now_us) {
    if (!radio_ready_ || diagnostics_ == nullptr) {
        return;
    }
    const uint64_t diag_period_idx = now_us / kDiagPeriodUs;
    if (!diag_period_seen_) {
        diag_period_seen_ = true;
        last_diag_period_idx_ = diag_period_idx;
    } else if (diag_period_idx != last_diag_period_idx_) {
        last_diag_period_idx_ = diag_period_idx;
        diagnostics_->log_snapshot();
    }
}

void PhyTdmExecutor::worker_iteration() {
    worker_task_ = xTaskGetCurrentTaskHandle();
    slot_executor_.set_worker_task(worker_task_);
    const uint64_t now_us = prf::hal::time::now_us();
    if (!radio_ready_) {
        (void)init_radio(now_us);
        vTaskDelay(pdMS_TO_TICKS(100));
        return;
    }
    service_rx(now_us);
    periodic(prf::hal::time::now_us());
    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kTaskIdlePollMs));
}

void PhyTdmExecutor::configure_nirq_irq(const bool enable) {
    if (radio_hal_.nirq_pin == nullptr || !radio_hal_.nirq_pin->valid()) {
        return;
    }
    if (enable) {
        if (nirq_irq_binding_.enabled() && nirq_irq_binding_.pin_number() == radio_hal_.nirq_pin->number()) {
            return;
        }
        (void)nirq_irq_binding_.enable(
            *radio_hal_.nirq_pin,
            static_cast<uint32_t>(prf::hal::GpioIrqBinding::Event::EdgeFall),
            &PhyTdmExecutor::nirq_gpio_irq_callback,
            this
        );
        return;
    }
    nirq_irq_binding_.disable();
}

void PhyTdmExecutor::nirq_gpio_irq_callback(const uint32_t gpio, const uint32_t events, void* const user_ctx) {
    auto* const owner = static_cast<PhyTdmExecutor*>(user_ctx);
    if (owner == nullptr) {
        return;
    }
    owner->on_nirq_gpio_irq_from_isr(gpio, events);
}

void PhyTdmExecutor::on_nirq_gpio_irq_from_isr(const uint32_t gpio, const uint32_t events) {
    if (!nirq_irq_binding_.enabled() || nirq_irq_binding_.pin_number() == prf::hal::GpioPin::kInvalidPin) {
        return;
    }
    if (
        gpio != nirq_irq_binding_.pin_number() ||
        (events & static_cast<uint32_t>(prf::hal::GpioIrqBinding::Event::EdgeFall)) == 0u
    ) {
        return;
    }
    rx_capture_.notify_irq_edge(static_cast<uint32_t>(prf::hal::time::now_us() & 0xFFFFFFFFu));
    if (worker_task_ == nullptr) {
        return;
    }
    BaseType_t higher_prio_task_woken = pdFALSE;
    vTaskNotifyGiveFromISR(worker_task_, &higher_prio_task_woken);
    portYIELD_FROM_ISR(higher_prio_task_woken);
}

}  // namespace npr::rf
