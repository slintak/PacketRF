#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "FreeRTOS.h"
#include "task.h"
#include "hal/gpio_irq.hpp"
#include "hal/time.hpp"
#include "npr/stats/npr_stats.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/phy/radio_rx_capture.hpp"
#include "npr/phy/radio_profile_registry.hpp"
#include "npr/phy/si4463_device.hpp"
#include "npr/common/slot_tx_types.hpp"
#include "npr/phy/tdm_slot_executor.hpp"
#include "npr/phy/tdm_slot_timing_controller.hpp"

namespace npr::rf {

/// Requested slot-alarm operation from MAC/runtime.
enum class PhySlotAlarmAction : uint8_t {
    None = 0u,
    Arm,
    Clear,
};

/// Slot opportunity status returned by PHY after alarm consumption.
struct PhySlotTxOpportunity final {
    bool due = false;
    bool drop_due_to_late = false;
    bool top_flag = true;
    uint64_t slot_alarm_us = 0u;
    uint64_t slot_target_us = 0u;
};

/// One received packet captured by PHY for MAC processing.
struct PhyRxPacket final {
    std::array<uint8_t, 384u> bytes{};
    size_t size = 0u;
    uint64_t packet_time_us = 0u;
    bool local_rssi_valid = false;
    uint8_t local_rssi = 0u;
};

/// PHY execution backend: SI4463 RX/TX + precise slot alarm execution.
///
/// Core idea:
/// - Runtime/MAC decide *what* to send and *when*; this class executes it
///   against real hardware timing constraints.
/// - Slotted TX burst is treated as one radio TX session:
///   first frame uses full preamble, follow-up frames can use shorter preamble.
/// - RX capture combines IRQ-edge hints with worker-context FIFO processing.
/// - This layer stays policy-free: no TDMA allocation decisions live here.
class PhyTdmExecutor final {
public:
    /// Initializes PHY backend and binds profile/diagnostics/codec/HAL dependencies.
    /// Role is propagated down to radio driver so RX/TX frequency split can be
    /// mapped correctly from `center_frequency_mhz` + `freq_shift_mhz`.
    bool init(
        const RadioProfile& profile,
        NprDiagnostics& diagnostics,
        NprFrameCodec& codec,
        bool role_is_master,
        bool radio_rx_only,
        uint8_t network_id,
        uint8_t tx_power_raw,
        float center_frequency_mhz,
        float freq_shift_mhz,
        const Si4463Hal& radio_hal
    );

    /// Executes one backend step (init, RX capture, periodic diagnostics, waits).
    void worker_iteration();

    /// `true` when radio is initialized and healthy for RX/TX.
    bool radio_ready() const { return radio_ready_; }
    /// `true` when slot alarm is currently armed.
    bool slot_alarm_armed() const { return slot_executor_.alarm_armed(); }

    /// Applies MAC/runtime alarm action to internal slot executor.
    void apply_slot_alarm_plan(PhySlotAlarmAction action, uint64_t alarm_time_us, uint64_t slot_target_us);
    /// Consumes due slot event (if any) as TX opportunity for runtime.
    bool consume_slot_tx_opportunity(uint64_t now_us, PhySlotTxOpportunity* out);
    /// Finalizes any active slotted TX burst and restores RX state.
    /// Must be called exactly once after slot burst handling is finished.
    void finalize_slotted_tx_burst();

    /// Sends one slotted frame (slot-edge timing accounted).
    bool transmit_slotted_frame(const uint8_t* frame, size_t frame_size, uint64_t now_us);
    /// Sends one unslotted frame (connect/wake path).
    bool transmit_unslotted_frame(const uint8_t* frame, size_t frame_size, uint64_t now_us);

    /// Pops one captured RX packet from internal queue.
    bool pop_received_packet(PhyRxPacket* out);
    /// Applies master timing-advance feedback to slot timing controller.
    void apply_master_ta_feedback(int16_t timing_advance_us, uint64_t now_us);

    /// Effective advance needed before slot start to prepare/send TX.
    uint64_t tx_prep_advance_us() const;
    /// Maximum sync age where slotted TX is still allowed.
    uint64_t sync_tx_stale_limit_us() const;
    /// Estimates frame TX duration for selected frame kind.
    /// `first_in_slot=true` includes first-frame preamble overhead.
    uint32_t estimate_frame_tx_duration_us(SlotTxFrameKind kind, bool first_in_slot) const;
    /// Estimates frame TX duration from concrete encoded frame size.
    /// `first_in_slot=true` includes first-frame preamble overhead.
    uint32_t estimate_frame_tx_duration_us_for_size(size_t frame_size, bool first_in_slot) const;

private:
    static void on_captured_packet(
        void* user_data,
        const uint8_t* packet,
        size_t packet_size,
        uint64_t packet_time_us,
        bool rssi_valid,
        uint8_t rssi
    );

    bool init_radio(uint64_t now_us);
    void service_rx(uint64_t now_us);
    void periodic(uint64_t now_us);
    bool transmit_frame_common(const uint8_t* frame, size_t frame_size, bool slotted, uint64_t now_us);
    void update_slot_timing_after_tx(uint64_t tx_call_us, const Si4463TxTelemetry& telemetry);
    void push_rx_packet(const uint8_t* packet, size_t packet_size, uint64_t packet_time_us, bool local_rssi_valid, uint8_t local_rssi);
    void configure_nirq_irq(bool enable);
    void on_nirq_gpio_irq_from_isr(uint32_t gpio, uint32_t events);
    static void nirq_gpio_irq_callback(uint32_t gpio, uint32_t events, void* user_ctx);

private:
    static constexpr size_t kRxQueueDepth = 8u;

    const RadioProfile* profile_ = nullptr;
    NprDiagnostics* diagnostics_ = nullptr;
    NprFrameCodec* codec_ = nullptr;
    Si4463Device radio_{};
    Si4463Hal radio_hal_{};
    RadioRxCapture rx_capture_{};
    bool radio_hal_bound_ = false;
    bool initialized_ = false;
    bool radio_ready_ = false;
    bool radio_rx_only_ = false;
    // Cached role used for SI4463 RX/TX split mapping.
    bool role_is_master_ = false;
    uint8_t network_id_ = 0u;
    uint8_t tx_power_raw_ = 0u;
    float center_frequency_mhz_ = 437.0f;
    float freq_shift_mhz_ = 0.0f;
    uint64_t last_init_attempt_us_ = 0;
    uint64_t last_diag_period_idx_ = 0;
    bool diag_period_seen_ = false;
    TdmSlotExecutor slot_executor_{};
    uint64_t active_slot_alarm_us_ = 0;
    uint64_t active_slot_target_us_ = 0;
    bool slotted_tx_session_active_ = false;
    bool slotted_tx_sent_first_frame_ = false;
    TdmSlotTimingController timing_controller_{};

    std::array<PhyRxPacket, kRxQueueDepth> rx_queue_{};
    size_t rx_head_ = 0u;
    size_t rx_tail_ = 0u;
    size_t rx_count_ = 0u;
    uint32_t rx_queue_drop_count_ = 0u;
    uint64_t last_rx_queue_drop_log_us_ = 0u;
    prf::hal::GpioIrqBinding nirq_irq_binding_{};
    TaskHandle_t worker_task_ = nullptr;
};

}  // namespace npr::rf
