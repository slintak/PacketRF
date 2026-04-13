#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/callsign_codec.hpp"
#include "npr/common/radio_profile.hpp"
#include "npr/common/slot_tx_types.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/frames/frame_decoder.hpp"
#include "npr/frames/signaling_frame.hpp"
#include "npr/frames/tdma_allocation_frame.hpp"
#include "npr/ipv4/ipv4_reassembly.hpp"
#include "npr/ipv4/ipv4_segmenter.hpp"
#include "npr/mac/mac_engine.hpp"
#include "npr/protocol.hpp"
#include "npr/stats/npr_stats.hpp"
#include "npr/stats/signaling_client_cache.hpp"
#include "net/pool/pool_manager.hpp"

namespace npr::rf {

/// First PacketRF NPR master MAC implementation.
///
/// Scope of this initial master engine is intentionally limited:
/// - accept and answer CONNECT_REQ,
/// - keep shared WHO/neighbor observability,
/// - emit periodic downlink TDMA allocation frames,
/// - bridge basic IPv4 traffic in both directions.
///
/// It does not yet implement:
/// - lease persistence,
/// - richer master-side policy beyond the current baseline behavior.
///
/// The class keeps these boundaries explicit so the first master slice stays
/// readable and testable while still fitting the role-neutral `IMacEngine`
/// contract used by `NprRuntime`.
class MasterMacEngine final : public IMacEngine {
public:
    bool init(const MacInitParams& params) override;
    void reset(uint64_t now_us) override;
    bool process_received_packet(
        const uint8_t* packet,
        size_t packet_size,
        uint64_t packet_time_us,
        bool local_rssi_valid,
        uint8_t local_rssi,
        MacRxProcessResult* out
    ) override;
    void tick(const MacTickInput& input, MacTickPlan* out_plan) override;
    bool plan_unslotted_tx(uint64_t now_us, MacUnslottedAction action, MacUnslottedTxPlan* out) override;
    void on_unslotted_tx_result(MacUnslottedAction action, bool sent, uint64_t now_us) override;
    uint32_t slot_budget_us() const override;
    bool should_continue_slot_burst(uint32_t sent_in_slot, uint64_t now_us, const SlotTxTimeBudget& slot_budget) const override;
    bool plan_slot_burst_tx(const MacSlotBurstPlanInput& in, MacSlotBurstPlanResult* out) override;
    MacSlotBurstPlanAction on_slot_burst_plan_result(const MacSlotBurstPlanResult& plan) override;
    bool on_slot_burst_tx_result(const MacSlotBurstTxFeedback& feedback) override;
    void on_tx_success(SlotTxFrameKind kind, uint64_t now_us) override;
    void on_tx_failure() override;
    bool enqueue_ipv4_uplink_packet(const uint8_t* packet, size_t packet_size) override;
    bool peek_ipv4_downlink_packet(uint8_t* out, size_t out_capacity, size_t* out_size) const override;
    bool consume_ipv4_downlink_packet() override;
    bool network_config_snapshot(NprNetworkConfig* out) const override;
    size_t who_cache_snapshot(SignalingWhoEntry* out_entries, size_t max_entries) const override;
    /// Master reports connected while actively running downlink scheduling/tx.
    /// In idle RX-only sleep (no clients, timeout elapsed) it reports disconnected.
    bool connected() const override { return initialized_ && !sleeping_; }
    uint8_t client_id() const override { return npr::protocol::kBroadcastClientId; }
    uint64_t sync_age_us(uint64_t now_us) const override;
    uint64_t allocation_age_us(uint64_t now_us) const override;
    void log_signaling_stats_periodic(uint64_t now_us) override;

private:
    static constexpr size_t kMaxClients = static_cast<size_t>(npr::protocol::kMaxConnectedClientId) + 1u;
    static constexpr size_t kPendingSignalsCapacity = 8u;
    static constexpr size_t kDownlinkQueueDepth = 16u;
    static constexpr size_t kMaxIpv4DatagramBytes = protocol::segmenter::kIpv4MtuBytes;
    static constexpr size_t kMaxPoolNameLen = 24u;

    struct ClientEntry final {
        bool active = false;
        uint8_t client_id = 0u;
        std::array<uint8_t, kCallsignFieldBytes> callsign_field{};
        uint32_t ip_start = 0u;
        uint32_t ip_size = 0u;
        uint8_t advertised_uplink_demand = 0u;
        uint8_t allocated_slot_count = 0u;
        uint32_t allocated_offset_us = 0u;
        uint8_t allocated_multiframe_period_code = 0u;
        uint8_t allocated_multiframe_period_id = 0u;
        uint8_t uplink_usage_frames = 32u;
        bool fast_path = true;
        bool updated_this_frame = false;
        bool timing_advance_valid = false;
        int16_t timing_advance_us = 0;
        uint64_t last_seen_us = 0u;
    };

    struct PendingSignal final {
        enum class Kind : uint8_t {
            ConnectAck = 0u,
            ConnectNack,
            DisconnectAck,
        };

        Kind kind = Kind::ConnectAck;
        uint8_t assigned_client_id = 0u;
        uint8_t nack_reason = 0u;
        std::array<uint8_t, kCallsignFieldBytes> client_callsign_field{};
        uint32_t ip_start = 0u;
        uint32_t ip_size = 0u;
        /// Keep signaling replies queued for the next slotted burst even if an
        /// immediate unslotted reply already went out. This
        /// flag prevents repeated unslotted retransmission while preserving one
        /// downlink-burst backup copy.
        bool unslotted_sent = false;
    };

    struct HostIpv4Datagram final {
        uint16_t size = 0u;
        std::array<uint8_t, kMaxIpv4DatagramBytes> bytes{};
    };

    struct RadioIpv4Datagram final {
        uint8_t client_id = 0u;
        uint16_t size = 0u;
        std::array<uint8_t, kMaxIpv4DatagramBytes> bytes{};
    };

    struct AllocationPlan final {
        uint8_t master_slot_count = 1u;
        uint8_t active_client_count = 0u;
        uint32_t discovery_offset_us = 0u;
        std::array<uint8_t, kMaxClients> client_slot_counts{};
        std::array<frames::TdmaAllocationEntry, kMaxClients + 1u> entries{};
        size_t entry_count = 0u;
    };

    bool handle_signaling_frame(const frames::DecodedFrame& frame, uint64_t now_us);
    bool handle_connect_request(
        const frames::ConnectRequestPayload& request,
        uint8_t source_client_id,
        uint8_t uplink_demand,
        int16_t ta_feedback,
        uint64_t now_us
    );
    bool handle_disconnect_request(const uint8_t* callsign_field, uint8_t requested_client_id, uint64_t now_us);
    void handle_who_payload(uint8_t source_client_id, const frames::WhoPayload& who, uint64_t now_us);
    bool handle_ipv4_frame(const frames::DecodedFrame& frame, uint64_t now_us);
    void update_client_who_entry(const ClientEntry& client, uint64_t now_us);
    void note_client_uplink_activity(uint8_t client_id, uint8_t demand, uint64_t now_us);
    bool measure_uplink_ta_sample_us(const frames::DecodedFrame& frame, size_t packet_size, uint64_t packet_time_us, int16_t* out_sample_us) const;
    void apply_client_timing_advance_sample(uint8_t client_id, int16_t sample_us, uint64_t now_us);
    void expire_stale_clients(uint64_t now_us);
    uint8_t current_active_client_count() const;
    bool has_pending_tx_work() const;
    void enter_idle_sleep(uint64_t now_us);
    void wake_from_idle_sleep(uint64_t now_us, const char* reason);

    int find_client_by_callsign(const uint8_t callsign_field[kCallsignFieldBytes]) const;
    int find_free_client_slot() const;
    /// Finds first free contiguous IP block in static in-memory fallback allocator.
    uint32_t find_free_ip_range(uint32_t requested_ip_size) const;
    /// Builds deterministic pool identity key from NPR callsign field for stable lease reuse.
    bool make_pool_client_identity_for_callsign(
        const std::array<uint8_t, kCallsignFieldBytes>& callsign_field,
        prf::net::pool::PoolClientIdentity* out_client
    ) const;
    /// Reserves one master address in configured pool and verifies it matches configured master IP.
    bool reserve_master_pool_ip();
    /// Acquires or reuses committed pool allocation for one NPR client identity.
    bool acquire_pool_allocation_for_client(
        const std::array<uint8_t, kCallsignFieldBytes>& callsign_field,
        uint16_t requested_ip_size,
        uint32_t* out_ip_start,
        uint32_t* out_ip_size
    );
    /// Releases committed pool allocation for one NPR client identity.
    void release_pool_allocation_for_client(const std::array<uint8_t, kCallsignFieldBytes>& callsign_field);
    void update_master_who_entry(uint64_t now_us);

    bool enqueue_pending_signal(const PendingSignal& signal);
    bool replace_pending_signal_if_same_target(const PendingSignal& signal);
    bool dequeue_pending_signal(PendingSignal* out_signal);
    bool peek_pending_signal(PendingSignal* out_signal) const;
    bool enqueue_radio_downlink_packet(uint8_t client_id, const uint8_t* packet, size_t packet_size);
    bool start_next_downlink_session_if_idle();
    uint8_t current_downlink_segment_demand() const;
    uint8_t current_active_fast_client_count() const;
    bool compute_allocation_plan(AllocationPlan* out) const;
    void advance_allocation_state_after_tx();
    uint32_t compute_master_slot_budget_us(uint8_t master_slot_count) const;

    bool build_connect_ack_frame(const PendingSignal& signal, bool top_flag, uint8_t frame_counter, MacSlotBurstPlanResult* out) const;
    bool build_connect_nack_frame(const PendingSignal& signal, bool top_flag, uint8_t frame_counter, MacSlotBurstPlanResult* out) const;
    bool build_disconnect_ack_frame(const PendingSignal& signal, bool top_flag, uint8_t frame_counter, MacSlotBurstPlanResult* out) const;
    bool build_master_who_frame(bool top_flag, uint8_t frame_counter, MacSlotBurstPlanResult* out) const;
    bool build_downlink_ipv4_frame(bool top_flag, uint8_t frame_counter, MacSlotBurstPlanResult* out);
    bool build_allocation_frame(bool top_flag, uint8_t frame_counter, MacSlotBurstPlanResult* out);

private:
    const RadioProfile* profile_ = nullptr;
    NprDiagnostics* diagnostics_ = nullptr;
    NprFrameCodec* codec_ = nullptr;
    frames::FrameDecoder frame_decoder_{};
    SignalingClientCache signaling_client_cache_{};
    std::array<Ipv4Reassembly, protocol::kMaxNetworkNodes> ipv4_reassembly_;
    std::array<ClientEntry, kMaxClients> clients_{};
    std::array<PendingSignal, kPendingSignalsCapacity> pending_signals_{};
    size_t pending_signals_head_ = 0u;
    size_t pending_signals_tail_ = 0u;
    size_t pending_signals_count_ = 0u;
    std::array<HostIpv4Datagram, kDownlinkQueueDepth> host_downlink_queue_{};
    size_t host_downlink_head_ = 0u;
    size_t host_downlink_tail_ = 0u;
    size_t host_downlink_count_ = 0u;
    std::array<RadioIpv4Datagram, kDownlinkQueueDepth> radio_downlink_queue_{};
    size_t radio_downlink_head_ = 0u;
    size_t radio_downlink_tail_ = 0u;
    size_t radio_downlink_count_ = 0u;
    Ipv4Segmenter downlink_segmenter_{};
    uint8_t downlink_segment_client_id_ = 0u;
    std::array<uint8_t, 2u> callsign_prefix_{};
    std::array<char, kCallsignSuffixMaxLen + 1u> callsign_suffix_{};
    std::array<uint8_t, kCallsignFieldBytes> master_callsign_field_{};
    uint32_t min_requested_ip_size_ = 0u;
    uint32_t master_ip_ = 0u;
    uint32_t master_subnet_mask_ = 0u;
    uint32_t master_gateway_ = 0u;
    bool master_gateway_active_ = false;
    uint32_t master_dns_ = 0u;
    bool master_dns_active_ = false;
    uint32_t pool_start_ = 0u;
    uint32_t pool_end_ = 0u;
    prf::net::pool::Ipv4PoolManager* pool_manager_ = nullptr;
    std::array<char, kMaxPoolNameLen + 1u> master_pool_name_{};
    bool initialized_ = false;
    uint64_t reset_time_us_ = 0u;
    uint64_t last_allocation_tx_us_ = 0u;
    uint64_t last_diag_log_us_ = 0u;
    uint64_t next_slot_target_us_ = 0u;
    uint8_t next_frame_counter_ = 0u;
    uint8_t active_frame_counter_ = 0u;
    uint64_t last_allocation_slot_target_us_ = 0u;
    uint64_t who_cadence_us_ = 0u;
    uint64_t next_who_due_us_ = 0u;
    bool who_tx_pending_ = false;
    bool who_unslotted_sent_ = false;
    uint8_t active_master_slot_count_ = 1u;
    uint32_t active_discovery_offset_us_ = 0u;
    uint64_t client_timeout_us_ = 0u;
    bool sleeping_ = false;
    uint64_t last_client_activity_us_ = 0u;
    uint64_t idle_sleep_timeout_us_ = 30ull * 1'000'000ull;
};

}  // namespace npr::rf
