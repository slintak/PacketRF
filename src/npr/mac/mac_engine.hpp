#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/common/radio_profile.hpp"
#include "npr/common/slot_tx_types.hpp"
#include "npr/common/frame_codec.hpp"
#include "npr/network_config.hpp"
#include "npr/stats/npr_stats.hpp"
#include "npr/stats/signaling_client_cache.hpp"

namespace prf::net::pool {
class Ipv4PoolManager;
}

namespace npr::rf {

/// Result of processing one RX packet in MAC engine.
///
/// Runtime uses this to apply side effects that must stay outside role-specific
/// MAC logic, for example PHY timing feedback.
struct MacRxProcessResult final {
    /// `true` when WHO feedback contained master timing-advance sample.
    bool have_master_ta_feedback = false;
    /// Timing-advance feedback in microseconds.
    int16_t master_ta_feedback_us = 0;
    /// `true` when packet processing changed effective network configuration.
    bool network_config_changed = false;
};

/// Input contract for planning one frame in one TDMA slot.
struct MacSlotPlanInput final {
    bool top_flag = false;
    uint64_t now_us = 0u;
    SlotTxTimeBudget slot_budget{};
    uint32_t slot_tx_safety_us = 0u;
    uint32_t estimated_ipv4_tx_us = 0u;
    uint32_t estimated_signaling_tx_us = 0u;
    uint32_t estimated_null_tx_us = 0u;
    bool allow_ipv4 = true;
};

/// Status of one slot-level planning attempt.
enum class MacSlotPlanStatus : uint8_t {
    NoFrame = 0u,
    FrameReady,
    BuildFailed,
};

/// Encoded output of one slot-level planning attempt.
struct MacSlotPlanResult final {
    MacSlotPlanStatus status = MacSlotPlanStatus::NoFrame;
    SlotTxFrameKind kind = SlotTxFrameKind::None;
    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
};

/// Input contract for planning subsequent frames within one slot burst.
struct MacSlotBurstPlanInput final {
    bool slot_top_flag = false;
    uint32_t sent_in_slot = 0u;
    uint64_t now_us = 0u;
    SlotTxTimeBudget slot_budget{};
    uint32_t slot_tx_safety_us = 0u;
    uint32_t estimated_ipv4_tx_us = 0u;
    uint32_t estimated_signaling_tx_us = 0u;
    uint32_t estimated_null_tx_us = 0u;
    bool allow_ipv4 = true;
};

/// Status of one burst-step planning attempt.
enum class MacSlotBurstPlanStatus : uint8_t {
    NoFrame = 0u,
    FrameReady,
    BuildFailed,
};

/// Encoded output for one slot-burst planning step.
struct MacSlotBurstPlanResult final {
    MacSlotBurstPlanStatus status = MacSlotBurstPlanStatus::NoFrame;
    SlotTxFrameKind kind = SlotTxFrameKind::None;
    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
    uint32_t estimated_tx_us = 0u;
    bool continue_burst_after_success = false;
};

/// Feedback from one slotted TX attempt in an ongoing slot burst.
struct MacSlotBurstTxFeedback final {
    SlotTxFrameKind kind = SlotTxFrameKind::None;
    bool tx_success = false;
    uint64_t tx_start_us = 0u;
    uint64_t tx_done_us = 0u;
    SlotTxTimeBudget slot_budget{};
    uint32_t estimated_tx_us = 0u;
    bool continue_burst_after_success = false;
};

/// MAC decision after evaluating one burst-planning step output.
enum class MacSlotBurstPlanAction : uint8_t {
    /// No frame should be transmitted in this slot anymore.
    Stop = 0u,
    /// Planner produced valid frame bytes and runtime should transmit them.
    Transmit,
};

/// Action requested by MAC for slot alarm state.
enum class MacSlotAlarmAction : uint8_t {
    None = 0u,
    Arm,
    Clear,
};

/// Unslotted action requested by MAC while not fully slotted/connected.
enum class MacUnslottedAction : uint8_t {
    None = 0u,
    ConnectReq,
    DisconnectReq,
    WakeProbe,
    SignalingReply,
    WhoBroadcast,
};

/// Inputs needed for periodic MAC tick planning.
struct MacTickInput final {
    uint64_t now_us = 0u;
    bool radio_rx_only = false;
    bool slot_alarm_armed = false;
    uint64_t tx_prep_advance_us = 0u;
    uint64_t sync_tx_stale_limit_us = 0u;
};

/// Actions produced by one MAC tick.
struct MacTickPlan final {
    constexpr MacTickPlan()
        : reassembly_timeout_drops(0u)
        , slot_alarm_action(MacSlotAlarmAction::None)
        , slot_alarm_time_us(0u)
        , slot_target_time_us(0u)
        , unslotted_action(MacUnslottedAction::None) {}

    uint32_t reassembly_timeout_drops;
    MacSlotAlarmAction slot_alarm_action;
    uint64_t slot_alarm_time_us;
    uint64_t slot_target_time_us;
    /// Unslotted signaling action requested by the current MAC role.
    ///
    /// The same field is used by both the role-neutral runtime and the current
    /// slave/master implementations. Keeping a single canonical field avoids
    /// duplicate state and keeps generated API documentation simple.
    MacUnslottedAction unslotted_action;
};

/// Encoded unslotted role-specific signaling frame plan.
struct MacUnslottedTxPlan final {
    MacUnslottedAction action = MacUnslottedAction::None;
    SlotTxFrameKind kind = SlotTxFrameKind::None;
    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
};

/// Common initialization parameters for NPR MAC engines.
///
/// This keeps `NprRuntime` role-neutral. Runtime prepares identity, profile,
/// diagnostics, and timing policy once and passes them to whichever MAC role is
/// selected by configuration.
struct MacInitParams final {
    const RadioProfile* profile = nullptr;
    NprDiagnostics* diagnostics = nullptr;
    NprFrameCodec* codec = nullptr;
    std::array<uint8_t, 2> callsign_prefix{};
    const char* callsign_suffix = nullptr;
    /// Role-specific parameter currently used by slave CONNECT requests.
    /// Engines that do not use client-side address requests may ignore it.
    uint32_t requested_ip_size = 0u;
    /// Lower bound for `requested_ip_size` accepted by current slave policy.
    uint32_t min_requested_ip_size = 0u;
    uint64_t who_cadence_us = 0u;
    uint64_t reassembly_timeout_us = 0u;
    uint64_t unslotted_wake_interval_us = 0u;
    uint8_t unslotted_wake_burst_count = 0u;
    /// Master NPR interface address used in CONNECT_ACK and WHO broadcast.
    uint32_t master_ip = 0u;
    /// Master NPR subnet mask derived from configured prefix length.
    uint32_t master_subnet_mask = 0u;
    /// Optional default route advertised to connecting slave clients.
    uint32_t master_gateway = 0u;
    /// `true` when `master_gateway` should be advertised.
    bool master_gateway_active = false;
    /// Optional DNS server advertised to connecting slave clients.
    uint32_t master_dns = 0u;
    /// `true` when `master_dns` should be advertised.
    bool master_dns_active = false;
    /// First address in master-managed client pool.
    uint32_t master_pool_start = 0u;
    /// Last address in master-managed client pool.
    uint32_t master_pool_end = 0u;
    /// Optional shared IPv4 pool manager used by NPR master for client allocations.
    prf::net::pool::Ipv4PoolManager* pool_manager = nullptr;
    /// Optional pool section name for NPR master allocations, e.g. `pool3`.
    const char* master_pool_name = nullptr;
};

/// Thin role-neutral MAC boundary used by `NprRuntime`.
///
/// The interface is intentionally small. Runtime owns orchestration, queues,
/// and PHY execution. Role-specific MAC implementations own signaling policy,
/// connection/admission logic, allocation handling, and per-role state.
class IMacEngine {
public:
    virtual ~IMacEngine() = default;

    /// Initializes engine with role-neutral runtime context.
    virtual bool init(const MacInitParams& params) = 0;
    /// Resets dynamic MAC state while keeping static configuration.
    virtual void reset(uint64_t now_us) = 0;
    /// Processes one decoded-on-air packet and updates MAC state.
    virtual bool process_received_packet(
        const uint8_t* packet,
        size_t packet_size,
        uint64_t packet_time_us,
        bool local_rssi_valid,
        uint8_t local_rssi,
        MacRxProcessResult* out
    ) = 0;
    /// Computes one-step MAC execution plan for runtime.
    virtual void tick(const MacTickInput& input, MacTickPlan* out_plan) = 0;
    /// Emits role-specific unslotted signaling frame when needed.
    virtual bool plan_unslotted_tx(uint64_t now_us, MacUnslottedAction action, MacUnslottedTxPlan* out) = 0;
    /// Feeds unslotted transmission result back to MAC state.
    virtual void on_unslotted_tx_result(MacUnslottedAction action, bool sent, uint64_t now_us) = 0;
    /// Returns current slot budget in microseconds.
    virtual uint32_t slot_budget_us() const = 0;
    /// Returns whether MAC policy allows another frame in current slot burst.
    virtual bool should_continue_slot_burst(uint32_t sent_in_slot, uint64_t now_us, const SlotTxTimeBudget& slot_budget) const = 0;
    /// Plans one step of slotted burst utilization.
    virtual bool plan_slot_burst_tx(const MacSlotBurstPlanInput& in, MacSlotBurstPlanResult* out) = 0;
    /// Classifies burst-planner output into runtime action.
    virtual MacSlotBurstPlanAction on_slot_burst_plan_result(const MacSlotBurstPlanResult& plan) = 0;
    /// Applies PHY TX result to MAC state and returns whether burst should continue.
    virtual bool on_slot_burst_tx_result(const MacSlotBurstTxFeedback& feedback) = 0;
    /// Notifies MAC about successful frame transmission.
    virtual void on_tx_success(SlotTxFrameKind kind, uint64_t now_us) = 0;
    /// Notifies MAC about failed frame transmission.
    virtual void on_tx_failure() = 0;
    /// Queues one host IPv4 packet for uplink.
    virtual bool enqueue_ipv4_uplink_packet(const uint8_t* packet, size_t packet_size) = 0;
    /// Copies the current front downlink IPv4 packet without releasing ownership.
    ///
    /// Runtime uses this two-phase handoff to keep the packet in MAC-owned
    /// storage until the next queue boundary accepts it.
    virtual bool peek_ipv4_downlink_packet(uint8_t* out, size_t out_capacity, size_t* out_size) const = 0;
    /// Releases the front downlink IPv4 packet after successful handoff.
    virtual bool consume_ipv4_downlink_packet() = 0;
    /// Copies current role-specific effective network config snapshot.
    ///
    /// Current slave MAC returns CONNECT_ACK-derived client assignment state.
    /// Engines that do not expose an equivalent snapshot may return `false`.
    virtual bool network_config_snapshot(NprNetworkConfig* out) const = 0;
    /// Copies current role-neutral WHO/neighbor cache entries for external observers.
    ///
    /// Both slave and master implementations should expose the same
    /// observability model here whenever practical.
    virtual size_t who_cache_snapshot(SignalingWhoEntry* out_entries, size_t max_entries) const = 0;
    /// Returns current link state for generic runtime/status consumers.
    virtual bool connected() const = 0;
    /// Returns current local client ID, if assigned by the active role.
    virtual uint8_t client_id() const = 0;
    /// Returns sync age for diagnostics.
    virtual uint64_t sync_age_us(uint64_t now_us) const = 0;
    /// Returns allocation age for diagnostics.
    virtual uint64_t allocation_age_us(uint64_t now_us) const = 0;
    /// Emits periodic role-specific signaling diagnostics.
    virtual void log_signaling_stats_periodic(uint64_t now_us) = 0;
};

}  // namespace npr::rf
