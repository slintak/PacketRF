#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/common/frame_codec.hpp"
#include "npr/frames.hpp"
#include "npr/network_config.hpp"
#include "npr/common/slot_tx_types.hpp"

namespace npr::rf {

/**
 * Inputs required to build one CONNECT_REQ signaling frame.
 */
struct ConnectRequestBuildInput final {
    uint8_t client_id = 0u;
    const uint8_t* callsign_prefix = nullptr;
    const char* callsign_suffix = nullptr;
    uint32_t requested_ip_size = 0u;
    uint32_t min_requested_ip_size = 0u;
    bool top_flag = false;
    uint8_t uplink_buffer_state = 0u;
};

/**
 * Runtime state used for one slot-level frame-kind decision.
 */
struct SlotTxDecisionInput final {
    bool connected = false;
    bool connect_req_pending = false;
    bool who_pending = false;
    bool ipv4_available = false;
    bool maintenance_sent_in_slot = false;
};

/**
 * Inputs used to plan and encode one uplink frame for current slot.
 */
struct SlotPlanInput final {
    bool connected = false;
    bool connect_req_pending = false;
    bool who_pending = false;
    bool ipv4_available = false;
    bool ipv4_segment_ready = false;
    frames::Ipv4SegmentView ipv4_segment{};

    bool top_flag = false;
    uint8_t client_id = 0u;
    uint8_t uplink_buffer_state = 0u;
    const uint8_t* callsign_prefix = nullptr;
    const char* callsign_suffix = nullptr;

    uint32_t requested_ip_size = 0u;
    uint32_t min_requested_ip_size = 0u;

    const NprNetworkConfig* network_config = nullptr;
    bool downlink_rssi_valid = false;
    uint8_t downlink_rssi = 0u;

    SlotTxTimeBudget slot_budget{};
    uint64_t now_us = 0u;
    uint32_t slot_tx_safety_us = 0u;
    uint32_t estimated_ipv4_tx_us = 0u;
    uint32_t estimated_signaling_tx_us = 0u;
    uint32_t estimated_null_tx_us = 0u;
};

/**
 * Result state of one slot planning attempt.
 */
enum class SlotPlanStatus : uint8_t {
    NoFrame = 0u,
    FrameReady,
    BuildFailed,
};

/**
 * Encoded output of one slot planning attempt.
 */
struct SlotPlanResult final {
    SlotPlanStatus status = SlotPlanStatus::NoFrame;
    SlotTxFrameKind kind = SlotTxFrameKind::None;
    std::array<uint8_t, 384u> frame{};
    size_t frame_size = 0u;
};

/**
 * Builds uplink NPR frames and applies slot TX selection logic for the slave role.
 */
class UplinkFramePlanner final {
public:
    /**
     * Builds one CONNECT_REQ signaling frame for unslotted wake/discovery transmit.
     */
    bool build_connect_request(
        const NprFrameCodec& codec,
        const ConnectRequestBuildInput& input,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    ) const;

    /**
     * Plans and encodes one frame for current slot; returns false only on invalid pointers.
     */
    bool plan_slot_frame(const NprFrameCodec& codec, const SlotPlanInput& input, SlotPlanResult* out) const;

    /**
     * Selects next frame class for current slot state.
     */
    static SlotTxFrameKind select_next_frame_kind(const SlotTxDecisionInput& input);

    /**
     * Checks if one more frame can be started before slot budget closes.
     */
    static bool has_time_for_frame(
        const SlotTxTimeBudget& budget,
        uint64_t now_us,
        uint32_t estimated_frame_us,
        uint32_t safety_guard_us
    );

private:
    /**
     * Returns estimated TX duration for requested frame kind.
     */
    static uint32_t estimate_for_kind(const SlotPlanInput& input, SlotTxFrameKind kind);

    /**
     * Encodes one concrete frame kind into final on-air bytes.
     */
    static bool build_for_kind(
        const NprFrameCodec& codec,
        const SlotPlanInput& input,
        SlotTxFrameKind kind,
        uint8_t* out_frame,
        size_t out_capacity,
        size_t* out_size
    );
};

}  // namespace npr::rf
