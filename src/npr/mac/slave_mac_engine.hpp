#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/stats/npr_stats.hpp"
#include "npr/frames/frame_decoder.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/ipv4/ipv4_reassembly.hpp"
#include "npr/ipv4/ipv4_segmenter.hpp"
#include "npr/mac/mac_engine.hpp"
#include "npr/network_config.hpp"
#include "npr/common/radio_profile.hpp"
#include "npr/stats/signaling_client_cache.hpp"
#include "npr/common/slot_tx_types.hpp"
#include "npr/mac/slave_connection_fsm.hpp"
#include "npr/mac/uplink_frame_planner.hpp"
#include "npr/mac/tdma_sync_state.hpp"

namespace npr::rf {

using SlaveMacRxProcessResult = MacRxProcessResult;
using SlaveMacSlotPlanInput = MacSlotPlanInput;
using SlaveMacSlotPlanStatus = MacSlotPlanStatus;
using SlaveMacSlotPlanResult = MacSlotPlanResult;
using SlaveMacSlotBurstPlanInput = MacSlotBurstPlanInput;
using SlaveMacSlotBurstPlanStatus = MacSlotBurstPlanStatus;
using SlaveMacSlotBurstPlanResult = MacSlotBurstPlanResult;
using SlaveMacSlotBurstTxFeedback = MacSlotBurstTxFeedback;
using SlaveMacSlotBurstPlanAction = MacSlotBurstPlanAction;
using SlaveMacSlotAlarmAction = MacSlotAlarmAction;
using SlaveMacUnslottedConnectAction = MacUnslottedAction;
using SlaveMacTickInput = MacTickInput;
using SlaveMacTickPlan = MacTickPlan;
using SlaveMacUnslottedConnectTxPlan = MacUnslottedTxPlan;

/// Main slave-side NPR MAC engine.
/// Owns NPR protocol state machines, TX frame planning policy, and IPv4
/// segmentation/reassembly queues.
///
/// Core idea:
/// - Runtime remains orchestration-only and asks this engine for decisions.
/// - This engine converts current radio/network state into deterministic
///   TX plans and consumes TX feedback to update policy.
/// - Uplink demand advertised to master is intentionally smoothed
///   (fast attack + slow decay) to keep slot allocation stable for bursty
///   traffic patterns (for example MQTT or sporadic ICMP bursts).
///
/// Runtime drives it in loop order:
/// process RX -> tick policy -> ask for TX plans -> feed TX results back.
class SlaveMacEngine final : public IMacEngine {
public:
    /// Initializes engine with profile, codecs, identity and policy parameters.
    /// @return `true` on success.
    bool init(
        const RadioProfile& profile,
        NprDiagnostics& diagnostics,
        NprFrameCodec& codec,
        const uint8_t callsign_prefix[2],
        const char* callsign_suffix,
        uint32_t requested_ip_size,
        uint32_t min_requested_ip_size,
        uint64_t who_cadence_us,
        uint64_t reassembly_timeout_us,
        uint64_t unslotted_wake_interval_us,
        uint8_t unslotted_wake_burst_count
    );
    /// Initializes engine from role-neutral runtime context.
    bool init(const MacInitParams& params) override;

    /// Resets dynamic MAC state while keeping static configuration.
    void reset(uint64_t now_us) override;

    /// Processes one PHY RX packet and updates MAC state.
    /// @param packet Raw on-air packet bytes.
    /// @param packet_size Packet size in bytes.
    /// @param packet_time_us Packet timestamp from PHY capture.
    /// @param local_rssi_valid Whether local RSSI sample is valid.
    /// @param local_rssi Local RSSI sample.
    /// @param out Optional derived effects for runtime/PHY feedback.
    /// @return `true` when packet was syntactically processed.
    bool process_received_packet(
        const uint8_t* packet,
        size_t packet_size,
        uint64_t packet_time_us,
        bool local_rssi_valid,
        uint8_t local_rssi,
        SlaveMacRxProcessResult* out
    ) override;

    /// Runs periodic maintenance (timeouts, keepalives, WHO cadence).
    void periodic(uint64_t now_us, uint32_t* out_reassembly_timeout_drops);
    /// Computes one-step MAC execution plan for runtime.
    void tick(const SlaveMacTickInput& input, SlaveMacTickPlan* out_plan) override;
    /// Emits periodic signaling/neighbor stats logs.
    void log_signaling_stats_periodic(uint64_t now_us) override;
    /// Feeds result of unslotted connect/wake transmission back to MAC state.
    void on_unslotted_connect_tx_result(SlaveMacUnslottedConnectAction action, bool sent, uint64_t now_us);
    /// Role-neutral runtime-facing alias for unslotted TX feedback.
    void on_unslotted_tx_result(MacUnslottedAction action, bool sent, uint64_t now_us) override {
        on_unslotted_connect_tx_result(action, sent, now_us);
    }

    /// Returns current connection state.
    bool connected() const override { return connection_fsm_.connected(); }
    /// Returns currently assigned local client id.
    uint8_t client_id() const override { return connection_fsm_.client_id(); }
    /// Returns whether CONNECT_REQ should be sent now.
    bool should_send_connect_req(uint64_t now_us) const { return connection_fsm_.should_send_connect_req(now_us); }
    /// Returns whether explicit disconnect request should be sent now.
    bool should_send_disconnect_req(uint64_t now_us) const { return connection_fsm_.should_send_disconnect_req(now_us); }
    /// Returns whether this node should transmit in allocated slots at current time.
    bool should_transmit_in_allocated_slot(uint64_t now_us) const;
    /// Returns whether WHO frame is currently pending.
    bool who_pending() const { return connection_fsm_.connected() && who_tx_pending_; }

    /// Delegated TDMA sync validity from `TdmaSyncState`.
    bool sync_valid(uint64_t now_us) const { return tdma_sync_state_.sync_valid(now_us); }
    /// Delegated allocation validity from `TdmaSyncState`.
    bool allocation_valid(uint64_t now_us) const { return tdma_sync_state_.allocation_valid(now_us); }
    /// Delegated sync age from `TdmaSyncState`.
    uint64_t sync_age_us(uint64_t now_us) const override { return tdma_sync_state_.sync_age_us(now_us); }
    /// Delegated allocation age from `TdmaSyncState`.
    uint64_t allocation_age_us(uint64_t now_us) const override { return tdma_sync_state_.allocation_age_us(now_us); }
    /// Computes next slot start according to current sync/allocation state.
    bool next_slot_start_us(uint64_t now_us, uint64_t* out_slot_start_us) const {
        return tdma_sync_state_.next_slot_start_us(now_us, out_slot_start_us);
    }
    /// Returns currently available slot budget in microseconds.
    uint32_t slot_budget_us() const override { return tdma_sync_state_.slot_budget_us(); }

    /// Builds CONNECT_REQ frame directly (helper for unslotted paths).
    bool plan_unslotted_connect_request(
        uint8_t uplink_buffer_state,
        bool top_flag,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );
    /// Builds DISCONNECT_REQ frame directly (helper for explicit disconnect path).
    bool plan_unslotted_disconnect_request(
        uint8_t uplink_buffer_state,
        bool top_flag,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );
    /// Builds full unslotted connect/wake transmit plan for runtime.
    bool plan_unslotted_connect_frame(
        uint64_t now_us,
        SlaveMacUnslottedConnectAction action,
        SlaveMacUnslottedConnectTxPlan* out
    );
    /// Role-neutral runtime-facing alias for unslotted frame planning.
    bool plan_unslotted_tx(uint64_t now_us, MacUnslottedAction action, MacUnslottedTxPlan* out) override {
        return plan_unslotted_connect_frame(now_us, action, out);
    }
    /// Plans one frame for one allocated slot.
    bool plan_slot_frame(const SlaveMacSlotPlanInput& in, SlaveMacSlotPlanResult* out);
    /// Plans one frame for ongoing slot burst utilization.
    /// Uses current MAC policy (signaling vs IPv4 vs NULL) and slot budget hints.
    bool plan_slot_burst_frame(const SlaveMacSlotBurstPlanInput& in, SlaveMacSlotBurstPlanResult* out);
    /// Role-neutral runtime-facing alias for slotted burst planning.
    bool plan_slot_burst_tx(const MacSlotBurstPlanInput& in, MacSlotBurstPlanResult* out) override {
        return plan_slot_burst_frame(in, out);
    }
    /// Classifies one burst plan output into runtime action and applies MAC failure accounting.
    SlaveMacSlotBurstPlanAction on_slot_burst_plan_result(const SlaveMacSlotBurstPlanResult& plan) override;
    /// Returns `true` when MAC policy allows planning another frame in current slot burst.
    /// Applies only policy gates (max frames per burst, absolute slot budget end).
    bool should_continue_slot_burst(uint32_t sent_in_slot, uint64_t now_us, const SlotTxTimeBudget& slot_budget) const override;
    /// Applies PHY TX result to MAC state and returns `true` when burst should continue.
    /// This centralizes TX success/failure accounting and slot-overrun stop policy.
    bool on_slot_burst_tx_result(const SlaveMacSlotBurstTxFeedback& feedback) override;
    /// Enqueues host IPv4 packet for uplink segmentation.
    bool enqueue_ipv4_uplink_packet(const uint8_t* packet, size_t packet_size) override;
    /// Copies the current front downlink IPv4 packet without consuming it.
    bool peek_ipv4_downlink_packet(uint8_t* out, size_t out_capacity, size_t* out_size) const override;
    /// Releases one downlink IPv4 packet after successful runtime handoff.
    bool consume_ipv4_downlink_packet() override;
    /// Starts explicit disconnect handshake from connected state.
    void request_disconnect(uint64_t now_us);
    /// Returns estimated pending frame count to advertise in TDMA low-5 demand.
    uint8_t queued_ipv4_pending_frames() const;
    /// Number of packets currently queued for downlink handoff to host.
    size_t downlink_queue_size() const { return downlink_count_; }

    /// Notifies MAC about successful frame TX.
    void on_tx_success(SlotTxFrameKind kind, uint64_t now_us) override;
    /// Notifies MAC about failed frame TX attempt.
    void on_tx_failure() override;

    /// Copies current network config snapshot.
    bool network_config_snapshot(NprNetworkConfig* out) const override;
    /// Copies active WHO cache entries for external observability consumers.
    size_t who_cache_snapshot(SignalingWhoEntry* out_entries, size_t max_entries) const override;

private:
    /// Parses and applies TDMA allocation frame payload.
    void handle_tdma_allocation_frame(const uint8_t* decoded, size_t decoded_size, uint64_t now_us);
    /// Computes unsmoothed uplink demand sample (`TDMA low-5`) for current moment.
    ///
    /// Sample is derived from MAC state that can require uplink airtime:
    /// - pending CONNECT/WAKE signaling,
    /// - pending periodic WHO signaling,
    /// - queued IPv4 segments.
    ///
    /// This value is a direct input to demand smoothing; it is not rate-limited.
    uint8_t instantaneous_uplink_buffer_state(uint64_t now_us) const;
    /// Updates smoothed uplink demand advertisement (`TDMA low-5`).
    ///
    /// Uses fast-attack / slow-decay behavior:
    /// - if instantaneous demand rises, advertised demand jumps immediately,
    /// - if demand falls, decay follows first-order step:
    ///   `decay_q8 = max(1, (diff_q8 * elapsed_us) / kUplinkDemandDecayTauUs)`.
    ///
    /// Internal state uses Q8 fixed-point (`uplink_demand_ema_q8_`) and is
    /// finally clamped/rounded back to NPR low-5 domain.
    void update_advertised_uplink_buffer_state(uint64_t now_us);
    /// Returns current smoothed uplink demand advertisement (`TDMA low-5`).
    ///
    /// This is the value exported into CONNECT_REQ / slotted signaling frames
    /// and used by master scheduler for dynamic slot allocation.
    uint8_t advertised_uplink_buffer_state(uint64_t now_us);
    /// Parses and applies signaling frame semantics.
    void handle_signaling_frame(
        const frames::SignalingFrame& frame,
        uint64_t now_us,
        uint8_t source_client_id,
        bool is_downlink,
        SlaveMacRxProcessResult* out
    );
    /// Handles IPv4 segment frame and performs reassembly.
    void handle_ipv4_frame(
        const uint8_t* decoded,
        size_t decoded_size,
        bool is_downlink,
        uint8_t source_client_id,
        uint64_t now_us,
        SlaveMacRxProcessResult* out
    );

private:
    static constexpr size_t kMaxIpv4DatagramBytes = protocol::segmenter::kIpv4MtuBytes;
    static constexpr size_t kUplinkQueueDepth = 8u;
    static constexpr size_t kDownlinkQueueDepth = 16u;
    static constexpr uint32_t kMaxFramesPerSlotBurst = 16u;
    /// Time constant for uplink-demand decay (microseconds).
    /// Higher value keeps advertised demand elevated longer after traffic stops.
    static constexpr uint64_t kUplinkDemandDecayTauUs = 10'000'000ull;
    struct Ipv4Datagram final {
        uint16_t size = 0u;
        std::array<uint8_t, kMaxIpv4DatagramBytes> bytes{};
    };

    const RadioProfile* profile_ = nullptr;
    NprDiagnostics* diagnostics_ = nullptr;
    NprFrameCodec* codec_ = nullptr;
    frames::FrameDecoder frame_decoder_{};
    SlaveConnectionFsm connection_fsm_{};
    TdmaSyncState tdma_sync_state_{};
    SignalingClientCache signaling_client_cache_{};
    UplinkFramePlanner uplink_frame_planner_{};
    NprNetworkConfig network_config_{};
    std::array<Ipv4Reassembly, protocol::kMaxNetworkNodes> ipv4_reassembly_;
    Ipv4Segmenter tx_segmenter_{};
    uint16_t ipv4_pending_segment_count_ = 0u;
    std::array<Ipv4Datagram, kUplinkQueueDepth> uplink_queue_{};
    size_t uplink_head_ = 0u;
    size_t uplink_tail_ = 0u;
    size_t uplink_count_ = 0u;
    std::array<Ipv4Datagram, kDownlinkQueueDepth> downlink_queue_{};
    size_t downlink_head_ = 0u;
    size_t downlink_tail_ = 0u;
    size_t downlink_count_ = 0u;
    uint64_t who_cadence_us_ = 0u;
    uint64_t client_timeout_us_ = 0u;
    bool who_tx_pending_ = false;
    uint64_t next_who_due_us_ = 0u;
    uint64_t unslotted_wake_interval_us_ = 0u;
    uint8_t unslotted_wake_burst_count_ = 0u;
    uint64_t last_unslotted_connect_tx_us_ = 0u;
    uint64_t next_wake_probe_us_ = 0u;
    uint8_t wake_probe_budget_ = 0u;
    bool downlink_rssi_valid_ = false;
    uint8_t downlink_rssi_ = 0u;
    /// Last timestamp used to integrate uplink demand smoothing step.
    uint64_t uplink_demand_last_update_us_ = 0u;
    /// Smoothed uplink demand in Q8 fixed-point form.
    uint32_t uplink_demand_ema_q8_ = 0u;
    /// Current advertised uplink demand after smoothing and clamping (`TDMA low-5`).
    uint8_t advertised_uplink_buffer_state_ = 0u;
    uint32_t requested_ip_size_ = 0u;
    uint32_t min_requested_ip_size_ = 0u;
    uint8_t callsign_prefix_[2]{};
    char callsign_suffix_[16]{};
};

}  // namespace npr::rf
