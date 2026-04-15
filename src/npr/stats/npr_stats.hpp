#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "npr/common/frame_codec.hpp"

namespace npr::rf {

/// Flat snapshot of NPR runtime counters and timing ages.
/// Field names intentionally mirror increment/setter method names.
struct NprDiagnosticsSnapshot final {
    uint32_t tx_frames;
    uint32_t rx_frames;
    uint32_t fec_drop_count;
    uint32_t parity_drop_tdma;
    uint32_t parity_drop_client_id;
    uint32_t filter_drop_address;
    uint32_t signaling_rx_who;
    uint32_t signaling_rx_connect_req;
    uint32_t signaling_rx_connect_ack;
    uint32_t signaling_rx_connect_nack;
    uint32_t signaling_rx_disconnect_req;
    uint32_t signaling_rx_disconnect_ack;
    uint32_t signaling_rx_end;
    uint32_t allocation_frame_count;
    uint32_t slot_tx_success;
    uint32_t slot_tx_failure;
    uint32_t tx_connect_req_count;
    uint32_t tx_ipv4_segment_count;
    uint32_t tx_who_count;
    uint32_t tx_null_count;
    uint32_t rx_ipv4_segment_count;
    std::array<uint32_t, 8> rx_ipv4_segment_index_count;
    uint32_t rx_ipv4_last_segment_count;
    uint32_t reassembly_accept_segment_count;
    uint32_t reassembly_complete_count;
    uint32_t reassembly_drop_gap_count;
    uint32_t reassembly_drop_gap_empty_ctx_count;
    uint32_t reassembly_drop_gap_active_ctx_count;
    uint32_t reassembly_drop_timeout_count;
    uint32_t reassembly_drop_overflow_count;
    uint32_t reassembly_drop_malformed_count;
    uint32_t reassembly_drop_output_small_count;
    uint32_t irq_event_count;
    uint32_t irq_serviced_count;
    uint32_t irq_empty_count;
    uint64_t sync_age_us;
    uint64_t allocation_age_us;
};

/// Thread-safe diagnostics counter store shared by runtime/MAC/PHY.
/// All increment/set operations are atomic and can be called from different tasks/contexts.
class NprDiagnostics final : public IFrameCodecDiagnostics {
public:
    /// Atomic counter increment helpers; each method maps to one named snapshot field.
    void increment_tx_frames(uint32_t delta = 1) override;
    void increment_rx_frames(uint32_t delta = 1) override;
    void increment_fec_drop(uint32_t delta = 1) override;
    void increment_parity_drop_tdma(uint32_t delta = 1) override;
    void increment_parity_drop_client_id(uint32_t delta = 1) override;
    void increment_filter_drop_address(uint32_t delta = 1);
    void increment_signaling_who(uint32_t delta = 1);
    void increment_signaling_connect_req(uint32_t delta = 1);
    void increment_signaling_connect_ack(uint32_t delta = 1);
    void increment_signaling_connect_nack(uint32_t delta = 1);
    void increment_signaling_disconnect_req(uint32_t delta = 1);
    void increment_signaling_disconnect_ack(uint32_t delta = 1);
    void increment_signaling_end(uint32_t delta = 1);
    void increment_allocation_frame(uint32_t delta = 1);
    void increment_slot_tx_success(uint32_t delta = 1);
    void increment_slot_tx_failure(uint32_t delta = 1);
    void increment_tx_connect_req(uint32_t delta = 1);
    void increment_tx_ipv4_segment(uint32_t delta = 1);
    void increment_tx_who(uint32_t delta = 1);
    void increment_tx_null(uint32_t delta = 1);
    void increment_rx_ipv4_segment(uint32_t delta = 1);
    void increment_rx_ipv4_segment_index(uint8_t segment_index, uint32_t delta = 1);
    void increment_rx_ipv4_last_segment(uint32_t delta = 1);
    void increment_reassembly_accept_segment(uint32_t delta = 1);
    void increment_reassembly_complete(uint32_t delta = 1);
    void increment_reassembly_drop_gap(uint32_t delta = 1);
    void increment_reassembly_drop_gap_empty_ctx(uint32_t delta = 1);
    void increment_reassembly_drop_gap_active_ctx(uint32_t delta = 1);
    void increment_reassembly_drop_timeout(uint32_t delta = 1);
    void increment_reassembly_drop_overflow(uint32_t delta = 1);
    void increment_reassembly_drop_malformed(uint32_t delta = 1);
    void increment_reassembly_drop_output_small(uint32_t delta = 1);
    void increment_irq_event(uint32_t delta = 1);
    void increment_irq_serviced(uint32_t delta = 1);
    void increment_irq_empty(uint32_t delta = 1);
    void set_sync_age_us(uint64_t age_us);
    void set_allocation_age_us(uint64_t age_us);

    /// Returns atomic point-in-time snapshot copy.
    NprDiagnosticsSnapshot snapshot() const;
    /// Logs snapshot delta against previous log call.
    void log_snapshot() const;

private:
    std::atomic_uint32_t tx_frames_{0};
    std::atomic_uint32_t rx_frames_{0};
    std::atomic_uint32_t fec_drop_count_{0};
    std::atomic_uint32_t parity_drop_tdma_{0};
    std::atomic_uint32_t parity_drop_client_id_{0};
    std::atomic_uint32_t filter_drop_address_{0};
    std::atomic_uint32_t signaling_rx_who_{0};
    std::atomic_uint32_t signaling_rx_connect_req_{0};
    std::atomic_uint32_t signaling_rx_connect_ack_{0};
    std::atomic_uint32_t signaling_rx_connect_nack_{0};
    std::atomic_uint32_t signaling_rx_disconnect_req_{0};
    std::atomic_uint32_t signaling_rx_disconnect_ack_{0};
    std::atomic_uint32_t signaling_rx_end_{0};
    std::atomic_uint32_t allocation_frame_count_{0};
    std::atomic_uint32_t slot_tx_success_{0};
    std::atomic_uint32_t slot_tx_failure_{0};
    std::atomic_uint32_t tx_connect_req_count_{0};
    std::atomic_uint32_t tx_ipv4_segment_count_{0};
    std::atomic_uint32_t tx_who_count_{0};
    std::atomic_uint32_t tx_null_count_{0};
    std::atomic_uint32_t rx_ipv4_segment_count_{0};
    std::array<std::atomic_uint32_t, 8> rx_ipv4_segment_index_count_{};
    std::atomic_uint32_t rx_ipv4_last_segment_count_{0};
    std::atomic_uint32_t reassembly_accept_segment_count_{0};
    std::atomic_uint32_t reassembly_complete_count_{0};
    std::atomic_uint32_t reassembly_drop_gap_count_{0};
    std::atomic_uint32_t reassembly_drop_gap_empty_ctx_count_{0};
    std::atomic_uint32_t reassembly_drop_gap_active_ctx_count_{0};
    std::atomic_uint32_t reassembly_drop_timeout_count_{0};
    std::atomic_uint32_t reassembly_drop_overflow_count_{0};
    std::atomic_uint32_t reassembly_drop_malformed_count_{0};
    std::atomic_uint32_t reassembly_drop_output_small_count_{0};
    std::atomic_uint32_t irq_event_count_{0};
    std::atomic_uint32_t irq_serviced_count_{0};
    std::atomic_uint32_t irq_empty_count_{0};
    std::atomic_uint64_t sync_age_us_{0};
    std::atomic_uint64_t allocation_age_us_{0};
    mutable bool has_last_logged_snapshot_ = false;
    mutable NprDiagnosticsSnapshot last_logged_snapshot_{};
};

}  // namespace npr::rf
