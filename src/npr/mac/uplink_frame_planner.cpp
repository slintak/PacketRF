#include "npr/mac/uplink_frame_planner.hpp"

#include <cstddef>

namespace npr::rf {

namespace {

bool build_connect_request_frame(
    const NprFrameCodec& codec,
    const SlotPlanInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    frames::SignalingConnectRequestEncodeInput connect_req{};
    connect_req.identity.client_id = input.client_id;
    connect_req.identity.callsign_prefix = input.callsign_prefix;
    connect_req.identity.callsign_suffix = input.callsign_suffix;
    connect_req.requested_ip_size = input.requested_ip_size;
    connect_req.min_requested_ip_size = input.min_requested_ip_size;
    connect_req.top_flag = input.top_flag;
    connect_req.uplink_buffer_state = input.uplink_buffer_state;
    return frames::SignalingFrame::encode(codec, connect_req, out_frame, out_capacity, out_size);
}

bool build_who_frame(
    const NprFrameCodec& codec,
    const SlotPlanInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (input.network_config == nullptr) {
        return false;
    }
    frames::SignalingWhoEncodeInput who_input{};
    who_input.identity.client_id = input.client_id;
    who_input.identity.callsign_prefix = input.callsign_prefix;
    who_input.identity.callsign_suffix = input.callsign_suffix;
    who_input.network_config = *input.network_config;
    who_input.downlink_rssi_valid = input.downlink_rssi_valid;
    who_input.downlink_rssi = input.downlink_rssi;
    who_input.top_flag = input.top_flag;
    who_input.uplink_buffer_state = input.uplink_buffer_state;
    return frames::SignalingFrame::encode(codec, who_input, out_frame, out_capacity, out_size);
}

bool build_null_frame(
    const NprFrameCodec& codec,
    const SlotPlanInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    frames::NullEncodeInput null_input{};
    null_input.client_id = input.client_id;
    null_input.top_flag = input.top_flag;
    null_input.uplink_buffer_state = input.uplink_buffer_state;
    return frames::NullFrame::encode(codec, null_input, out_frame, out_capacity, out_size);
}

bool build_ipv4_frame(
    const NprFrameCodec& codec,
    const SlotPlanInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (!input.ipv4_segment_ready) {
        return false;
    }
    frames::Ipv4EncodeInput ipv4{};
    ipv4.client_id = input.client_id;
    ipv4.segment_payload = input.ipv4_segment.payload;
    ipv4.segment_payload_size = input.ipv4_segment.payload_size;
    ipv4.segmenter_byte = input.ipv4_segment.segmenter;
    ipv4.top_flag = input.top_flag;
    ipv4.uplink_buffer_state = input.uplink_buffer_state;
    return frames::Ipv4Frame::encode(codec, ipv4, out_frame, out_capacity, out_size);
}

void disable_kind(SlotTxDecisionInput* const decision, const SlotTxFrameKind kind) {
    if (decision == nullptr) {
        return;
    }
    switch (kind) {
        case SlotTxFrameKind::Ipv4:
            decision->ipv4_available = false;
            break;
        case SlotTxFrameKind::ConnectReq:
            decision->connect_req_pending = false;
            break;
        case SlotTxFrameKind::Disconnect:
            decision->connect_req_pending = false;
            break;
        case SlotTxFrameKind::Who:
            decision->who_pending = false;
            break;
        case SlotTxFrameKind::NullFrame:
            decision->maintenance_sent_in_slot = true;
            break;
        case SlotTxFrameKind::None:
            break;
    }
}

}  // namespace

bool UplinkFramePlanner::build_connect_request(
    const NprFrameCodec& codec,
    const ConnectRequestBuildInput& input,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) const {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (out_frame == nullptr || out_size == nullptr) {
        return false;
    }
    SlotPlanInput slot{};
    slot.client_id = input.client_id;
    slot.callsign_prefix = input.callsign_prefix;
    slot.callsign_suffix = input.callsign_suffix;
    slot.requested_ip_size = input.requested_ip_size;
    slot.min_requested_ip_size = input.min_requested_ip_size;
    slot.top_flag = input.top_flag;
    slot.uplink_buffer_state = input.uplink_buffer_state;
    return build_connect_request_frame(codec, slot, out_frame, out_capacity, out_size);
}

bool UplinkFramePlanner::plan_slot_frame(
    const NprFrameCodec& codec,
    const SlotPlanInput& input,
    SlotPlanResult* const out
) const {
    if (out == nullptr) {
        return false;
    }
    *out = {};

    SlotTxDecisionInput decision{};
    decision.connected = input.connected;
    decision.connect_req_pending = input.connect_req_pending;
    decision.who_pending = input.who_pending;
    decision.ipv4_available = input.ipv4_available;
    decision.maintenance_sent_in_slot = false;

    for (size_t attempts = 0u; attempts < 4u; ++attempts) {
        const SlotTxFrameKind kind = select_next_frame_kind(decision);
        if (kind == SlotTxFrameKind::None) {
            out->status = SlotPlanStatus::NoFrame;
            out->kind = SlotTxFrameKind::None;
            return true;
        }

        const uint32_t estimated_tx_us = estimate_for_kind(input, kind);
        if (!has_time_for_frame(
                input.slot_budget,
                input.now_us,
                estimated_tx_us,
                input.slot_tx_safety_us
            )) {
            disable_kind(&decision, kind);
            continue;
        }

        size_t frame_size = 0u;
        const bool built =
            build_for_kind(codec, input, kind, out->frame.data(), out->frame.size(), &frame_size);
        if (built) {
            out->status = SlotPlanStatus::FrameReady;
            out->kind = kind;
            out->frame_size = frame_size;
            return true;
        }

        disable_kind(&decision, kind);
    }

    out->status = SlotPlanStatus::BuildFailed;
    out->kind = SlotTxFrameKind::None;
    return true;
}

SlotTxFrameKind UplinkFramePlanner::select_next_frame_kind(const SlotTxDecisionInput& input) {
    if (input.connected) {
        if (input.ipv4_available) {
            return SlotTxFrameKind::Ipv4;
        }
        if (input.maintenance_sent_in_slot) {
            return SlotTxFrameKind::None;
        }
        if (input.connect_req_pending) {
            return SlotTxFrameKind::ConnectReq;
        }
        if (input.who_pending) {
            return SlotTxFrameKind::Who;
        }
        return SlotTxFrameKind::NullFrame;
    }

    if (input.maintenance_sent_in_slot) {
        return SlotTxFrameKind::None;
    }
    return input.connect_req_pending ? SlotTxFrameKind::ConnectReq : SlotTxFrameKind::None;
}

bool UplinkFramePlanner::has_time_for_frame(
    const SlotTxTimeBudget& budget,
    const uint64_t now_us,
    const uint32_t estimated_frame_us,
    const uint32_t safety_guard_us
) {
    if (!budget.valid()) {
        return true;
    }
    if (estimated_frame_us == 0u) {
        return false;
    }
    const uint64_t end_us = budget.slot_end_us();
    if (now_us >= end_us) {
        return false;
    }

    const uint64_t remaining_us = end_us - now_us;
    const uint64_t required_us =
        static_cast<uint64_t>(estimated_frame_us) + static_cast<uint64_t>(safety_guard_us);
    return remaining_us >= required_us;
}

uint32_t UplinkFramePlanner::estimate_for_kind(const SlotPlanInput& input, const SlotTxFrameKind kind) {
    switch (kind) {
        case SlotTxFrameKind::Ipv4:
            return input.estimated_ipv4_tx_us;
        case SlotTxFrameKind::ConnectReq:
        case SlotTxFrameKind::Disconnect:
        case SlotTxFrameKind::Who:
            return input.estimated_signaling_tx_us;
        case SlotTxFrameKind::NullFrame:
            return input.estimated_null_tx_us;
        case SlotTxFrameKind::None:
            return 0u;
    }
    return 0u;
}

bool UplinkFramePlanner::build_for_kind(
    const NprFrameCodec& codec,
    const SlotPlanInput& input,
    const SlotTxFrameKind kind,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_frame == nullptr || out_size == nullptr) {
        return false;
    }
    *out_size = 0u;
    switch (kind) {
        case SlotTxFrameKind::Ipv4:
            return build_ipv4_frame(codec, input, out_frame, out_capacity, out_size);
        case SlotTxFrameKind::ConnectReq:
            return build_connect_request_frame(codec, input, out_frame, out_capacity, out_size);
        case SlotTxFrameKind::Disconnect:
            return false;
        case SlotTxFrameKind::Who:
            return build_who_frame(codec, input, out_frame, out_capacity, out_size);
        case SlotTxFrameKind::NullFrame:
            return build_null_frame(codec, input, out_frame, out_capacity, out_size);
        case SlotTxFrameKind::None:
            return false;
    }
    return false;
}

}  // namespace npr::rf
