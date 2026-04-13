#include "npr/mac/master_mac_engine.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>

#include "logger/logger.hpp"
#include "npr/callsign_codec.hpp"
#include "npr/frames/ipv4_frame.hpp"
#include "npr/protocol.hpp"
#include "npr/uplink_buffer_state.hpp"

namespace {

constexpr uint64_t kDiagLogCadenceUs = 10ull * 1'000'000ull;
// TDMA allocation payloads must be padded to at least 66 decoded bytes before
// FEC because the on-air sizing path expects that minimum length.
constexpr size_t kAllocationMinDecodedBytes = 66u;
constexpr uint8_t kFastUsageFrames = 32u;
constexpr uint8_t kMaxAllocatedSlots = 15u;
constexpr uint8_t kSlowMultiframePeriodCode = 2u;
constexpr int32_t kTaMinUs = -200;
constexpr int32_t kTaMaxUs = 2'000;

bool parse_ipv4_destination(const uint8_t* const packet, const size_t packet_size, uint32_t* const out_dest_ip) {
    if (out_dest_ip != nullptr) {
        *out_dest_ip = 0u;
    }
    if (packet == nullptr || out_dest_ip == nullptr || packet_size < 20u) {
        return false;
    }
    const uint8_t version = static_cast<uint8_t>((packet[0u] >> 4u) & 0x0Fu);
    const uint8_t ihl_words = static_cast<uint8_t>(packet[0u] & 0x0Fu);
    if (version != 4u || ihl_words < 5u) {
        return false;
    }
    const size_t header_size = static_cast<size_t>(ihl_words) * 4u;
    if (packet_size < header_size || packet_size > npr::protocol::segmenter::kMaxPacketBytes) {
        return false;
    }
    *out_dest_ip =
        (static_cast<uint32_t>(packet[16u]) << 24u) |
        (static_cast<uint32_t>(packet[17u]) << 16u) |
        (static_cast<uint32_t>(packet[18u]) << 8u) |
        static_cast<uint32_t>(packet[19u]);
    return true;
}

}  // namespace

namespace npr::rf {

bool MasterMacEngine::init(const MacInitParams& params) {
    if (
        params.profile == nullptr ||
        params.diagnostics == nullptr ||
        params.codec == nullptr ||
        params.callsign_suffix == nullptr ||
        params.min_requested_ip_size == 0u
    ) {
        return false;
    }

    profile_ = params.profile;
    diagnostics_ = params.diagnostics;
    codec_ = params.codec;
    frame_decoder_.bind_codec(codec_);
    callsign_prefix_ = params.callsign_prefix;
    std::snprintf(callsign_suffix_.data(), callsign_suffix_.size(), "%s", params.callsign_suffix);
    build_callsign_field(callsign_prefix_.data(), callsign_suffix_.data(), master_callsign_field_.data());
    min_requested_ip_size_ = params.min_requested_ip_size;
    who_cadence_us_ = params.who_cadence_us;
    client_timeout_us_ = who_cadence_us_ * 10u;
    master_ip_ = params.master_ip;
    master_subnet_mask_ = params.master_subnet_mask;
    master_gateway_ = params.master_gateway;
    master_gateway_active_ = params.master_gateway_active;
    master_dns_ = params.master_dns;
    master_dns_active_ = params.master_dns_active;
    pool_start_ = params.master_pool_start;
    pool_end_ = params.master_pool_end;
    pool_manager_ = params.pool_manager;
    std::snprintf(
        master_pool_name_.data(),
        master_pool_name_.size(),
        "%s",
        (params.master_pool_name != nullptr) ? params.master_pool_name : ""
    );
    for (auto& reassembly : ipv4_reassembly_) {
        reassembly = Ipv4Reassembly(params.reassembly_timeout_us);
    }

    if (
        master_ip_ == 0u ||
        master_subnet_mask_ == 0u ||
        pool_start_ == 0u ||
        pool_end_ == 0u ||
        pool_end_ < pool_start_
    ) {
        PRF_LOG_ERROR(
            "npr mac master: invalid init config master_ip=%u mask=%u pool_start=%u pool_end=%u",
            static_cast<unsigned>(master_ip_),
            static_cast<unsigned>(master_subnet_mask_),
            static_cast<unsigned>(pool_start_),
            static_cast<unsigned>(pool_end_)
        );
        return false;
    }

    if (pool_manager_ != nullptr && master_pool_name_[0] == '\0') {
        PRF_LOG_ERROR("npr mac master: pool manager provided but pool name missing");
        return false;
    }
    if (!reserve_master_pool_ip()) {
        return false;
    }

    initialized_ = true;
    reset(0u);
    return true;
}

void MasterMacEngine::reset(const uint64_t now_us) {
    for (auto& client : clients_) {
        client = {};
    }
    for (auto& reassembly : ipv4_reassembly_) {
        reassembly.reset();
    }
    pending_signals_head_ = 0u;
    pending_signals_tail_ = 0u;
    pending_signals_count_ = 0u;
    host_downlink_head_ = 0u;
    host_downlink_tail_ = 0u;
    host_downlink_count_ = 0u;
    radio_downlink_head_ = 0u;
    radio_downlink_tail_ = 0u;
    radio_downlink_count_ = 0u;
    downlink_segmenter_.reset();
    downlink_segment_client_id_ = 0u;
    reset_time_us_ = now_us;
    last_allocation_tx_us_ = 0u;
    last_diag_log_us_ = now_us;
    next_slot_target_us_ = (profile_ != nullptr) ? (now_us + static_cast<uint64_t>(profile_->tdma_frame_duration_us)) : now_us;
    next_frame_counter_ = 0u;
    active_frame_counter_ = 0u;
    next_who_due_us_ = now_us + who_cadence_us_;
    who_tx_pending_ = false;
    who_unslotted_sent_ = false;
    active_master_slot_count_ = 1u;
    active_discovery_offset_us_ = 0u;
    last_allocation_slot_target_us_ = 0u;
    sleeping_ = false;
    last_client_activity_us_ = now_us;
    signaling_client_cache_.reset();
    update_master_who_entry(now_us);
}

bool MasterMacEngine::process_received_packet(
    const uint8_t* const packet,
    const size_t packet_size,
    const uint64_t packet_time_us,
    const bool local_rssi_valid,
    const uint8_t local_rssi,
    MacRxProcessResult* const out
) {
    if (out == nullptr || !initialized_) {
        return false;
    }
    *out = {};

    frames::DecodedFrame frame{};
    if (!frame_decoder_.decode(packet, packet_size, npr::protocol::kBroadcastClientId, true, &frame)) {
        return false;
    }

    // Uplink-originated client traffic is identified by source client ID.
    // Do not gate this only by decoded direction bit: in field/HIL runs we can
    // still receive valid client WHO while `is_downlink` is not consistently
    // usable for this accounting path. Source-ID + active-client checks below
    // keep updates scoped to admitted clients.
    if (frame.source_client_id <= npr::protocol::kMaxConnectedClientId) {
        note_client_uplink_activity(frame.source_client_id, frame.tdma_low5, packet_time_us);
    }

    if (local_rssi_valid && frame.source_client_id <= npr::protocol::kMaxConnectedClientId) {
        signaling_client_cache_.update_local_rssi(frame.source_client_id, local_rssi, packet_time_us);
        signaling_client_cache_.update_uplink_rssi(frame.source_client_id, local_rssi);
    }

    int16_t ta_sample_us = 0;
    if (frame.source_client_id <= npr::protocol::kMaxConnectedClientId &&
        frame.top_flag &&
        measure_uplink_ta_sample_us(frame, packet_size, packet_time_us, &ta_sample_us)) {
        if (frame.source_client_id <= npr::protocol::kMaxConnectedClientId) {
            apply_client_timing_advance_sample(frame.source_client_id, ta_sample_us, packet_time_us);
        }
    }

    switch (frame.kind) {
        case frames::FrameKind::Signaling:
            return handle_signaling_frame(frame, packet_time_us);
        case frames::FrameKind::Ipv4:
            return handle_ipv4_frame(frame, packet_time_us);
        case frames::FrameKind::TdmaAllocation:
        case frames::FrameKind::NullFrame:
        case frames::FrameKind::Unsupported:
            return true;
        case frames::FrameKind::Invalid:
            return false;
    }
    return false;
}

void MasterMacEngine::tick(const MacTickInput& input, MacTickPlan* const out_plan) {
    if (out_plan == nullptr) {
        return;
    }
    *out_plan = {};
    if (!initialized_ || profile_ == nullptr) {
        return;
    }

    const uint64_t frame_duration_us = static_cast<uint64_t>(profile_->tdma_frame_duration_us);
    const uint64_t prep_advance_us = input.tx_prep_advance_us;

    if (next_slot_target_us_ == 0u) {
        next_slot_target_us_ = input.now_us + frame_duration_us;
    }
    expire_stale_clients(input.now_us);
    if (
        !sleeping_ &&
        current_active_client_count() == 0u &&
        !has_pending_tx_work() &&
        input.now_us >= last_client_activity_us_ &&
        (input.now_us - last_client_activity_us_) >= idle_sleep_timeout_us_
    ) {
        enter_idle_sleep(input.now_us);
    }
    if (sleeping_) {
        if (input.slot_alarm_armed) {
            out_plan->slot_alarm_action = MacSlotAlarmAction::Clear;
        }
        return;
    }
    if (!who_tx_pending_ && who_cadence_us_ > 0u && input.now_us >= next_who_due_us_) {
        who_tx_pending_ = true;
        who_unslotted_sent_ = false;
    }
    while (next_slot_target_us_ <= (input.now_us + 50u)) {
        next_slot_target_us_ += frame_duration_us;
        next_frame_counter_ = static_cast<uint8_t>((next_frame_counter_ + 1u) & npr::protocol::tdma::kLow5Mask);
    }

    PendingSignal pending{};
    if (!input.radio_rx_only && peek_pending_signal(&pending) && !pending.unslotted_sent) {
        out_plan->unslotted_action = MacUnslottedAction::SignalingReply;
    } else if (!input.radio_rx_only && who_tx_pending_ && !who_unslotted_sent_) {
        out_plan->unslotted_action = MacUnslottedAction::WhoBroadcast;
    }

    if (!input.slot_alarm_armed) {
        out_plan->slot_alarm_action = MacSlotAlarmAction::Arm;
        out_plan->slot_target_time_us = next_slot_target_us_;
        out_plan->slot_alarm_time_us =
            (next_slot_target_us_ > prep_advance_us)
                ? (next_slot_target_us_ - prep_advance_us)
                : input.now_us;
        active_frame_counter_ = next_frame_counter_;
        next_slot_target_us_ += frame_duration_us;
        next_frame_counter_ = static_cast<uint8_t>((next_frame_counter_ + 1u) & npr::protocol::tdma::kLow5Mask);
    }
}

bool MasterMacEngine::plan_unslotted_tx(
    const uint64_t /*now_us*/,
    const MacUnslottedAction action,
    MacUnslottedTxPlan* const out
) {
    if (out == nullptr) {
        return false;
    }
    *out = {};
    if (action != MacUnslottedAction::SignalingReply) {
        if (action != MacUnslottedAction::WhoBroadcast) {
            return true;
        }
    }

    MacSlotBurstPlanResult plan{};
    bool built = false;
    if (action == MacUnslottedAction::SignalingReply) {
        PendingSignal pending{};
        if (!peek_pending_signal(&pending)) {
            return true;
        }
        if (pending.kind == PendingSignal::Kind::ConnectAck) {
            built = build_connect_ack_frame(pending, false, active_frame_counter_, &plan);
        } else if (pending.kind == PendingSignal::Kind::ConnectNack) {
            built = build_connect_nack_frame(pending, false, active_frame_counter_, &plan);
        } else {
            built = build_disconnect_ack_frame(pending, false, active_frame_counter_, &plan);
        }
    } else {
        built = build_master_who_frame(false, active_frame_counter_, &plan);
    }
    if (!built || plan.status != MacSlotBurstPlanStatus::FrameReady || plan.frame_size == 0u) {
        return built;
    }

    // Peers expect immediate signaling replies in the unslotted envelope:
    // TDMA byte carries no direction bit and no frame counter.
    plan.frame[0u] = NprFrameCodec::with_even_parity_7bit(0u);

    out->action = action;
    out->kind = plan.kind;
    out->frame = plan.frame;
    out->frame_size = plan.frame_size;
    return true;
}

void MasterMacEngine::on_unslotted_tx_result(
    const MacUnslottedAction action,
    const bool sent,
    const uint64_t /*now_us*/
) {
    if (!sent) {
        return;
    }
    if (action == MacUnslottedAction::SignalingReply) {
        if (pending_signals_count_ == 0u) {
            return;
        }
        pending_signals_[pending_signals_head_].unslotted_sent = true;
        return;
    }
    if (action == MacUnslottedAction::WhoBroadcast) {
        who_unslotted_sent_ = true;
    }
}

uint32_t MasterMacEngine::slot_budget_us() const {
    AllocationPlan plan{};
    if (!compute_allocation_plan(&plan)) {
        return 0u;
    }
    return compute_master_slot_budget_us(plan.master_slot_count);
}

bool MasterMacEngine::should_continue_slot_burst(
    const uint32_t sent_in_slot,
    const uint64_t now_us,
    const SlotTxTimeBudget& slot_budget
) const {
    if (!slot_budget.valid()) {
        return false;
    }
    if (sent_in_slot >= static_cast<uint32_t>(active_master_slot_count_ + 1u)) {
        return false;
    }
    return now_us < slot_budget.slot_end_us();
}

bool MasterMacEngine::plan_slot_burst_tx(const MacSlotBurstPlanInput& in, MacSlotBurstPlanResult* const out) {
    if (out == nullptr || !initialized_) {
        return false;
    }
    *out = {};

    if (sleeping_) {
        out->status = MacSlotBurstPlanStatus::NoFrame;
        out->kind = SlotTxFrameKind::None;
        return true;
    }

    if (in.sent_in_slot == 0u) {
        return build_allocation_frame(in.slot_top_flag, active_frame_counter_, out);
    }

    if (in.sent_in_slot > active_master_slot_count_) {
        out->status = MacSlotBurstPlanStatus::NoFrame;
        out->kind = SlotTxFrameKind::None;
        return true;
    }

    PendingSignal pending{};
    if (peek_pending_signal(&pending)) {
        if (pending.kind == PendingSignal::Kind::ConnectAck) {
            return build_connect_ack_frame(pending, false, active_frame_counter_, out);
        }
        if (pending.kind == PendingSignal::Kind::ConnectNack) {
            return build_connect_nack_frame(pending, false, active_frame_counter_, out);
        }
        return build_disconnect_ack_frame(pending, false, active_frame_counter_, out);
    }

    if (who_tx_pending_) {
        return build_master_who_frame(false, active_frame_counter_, out);
    }

    if (start_next_downlink_session_if_idle()) {
        return build_downlink_ipv4_frame(false, active_frame_counter_, out);
    }

    out->status = MacSlotBurstPlanStatus::NoFrame;
    out->kind = SlotTxFrameKind::None;
    return true;
}

MacSlotBurstPlanAction MasterMacEngine::on_slot_burst_plan_result(const MacSlotBurstPlanResult& plan) {
    if (plan.status != MacSlotBurstPlanStatus::FrameReady || plan.frame_size == 0u) {
        return MacSlotBurstPlanAction::Stop;
    }
    return MacSlotBurstPlanAction::Transmit;
}

bool MasterMacEngine::on_slot_burst_tx_result(const MacSlotBurstTxFeedback& feedback) {
    if (!feedback.tx_success) {
        return false;
    }
    if (feedback.kind == SlotTxFrameKind::NullFrame) {
        last_allocation_tx_us_ = feedback.tx_done_us;
        last_allocation_slot_target_us_ = feedback.slot_budget.slot_start_us;
        if (diagnostics_ != nullptr) {
            diagnostics_->increment_allocation_frame();
        }
        advance_allocation_state_after_tx();
    } else if (feedback.kind == SlotTxFrameKind::ConnectReq || feedback.kind == SlotTxFrameKind::Disconnect) {
        PendingSignal ignored{};
        (void)dequeue_pending_signal(&ignored);
    } else if (feedback.kind == SlotTxFrameKind::Who) {
        who_tx_pending_ = false;
        who_unslotted_sent_ = false;
        next_who_due_us_ = feedback.tx_done_us + who_cadence_us_;
    } else if (feedback.kind == SlotTxFrameKind::Ipv4) {
        (void)downlink_segmenter_.mark_segment_sent();
    }
    return feedback.continue_burst_after_success;
}

void MasterMacEngine::on_tx_success(const SlotTxFrameKind kind, const uint64_t /*now_us*/) {
    if (diagnostics_ == nullptr) {
        return;
    }
    diagnostics_->increment_slot_tx_success();
    if (kind == SlotTxFrameKind::Ipv4) {
        diagnostics_->increment_tx_ipv4_segment();
    }
}

void MasterMacEngine::on_tx_failure() {
    if (diagnostics_ != nullptr) {
        diagnostics_->increment_slot_tx_failure();
    }
}

bool MasterMacEngine::enqueue_ipv4_uplink_packet(const uint8_t* const packet, const size_t packet_size) {
    uint32_t dest_ip = 0u;
    if (!parse_ipv4_destination(packet, packet_size, &dest_ip)) {
        return false;
    }
    for (const auto& client : clients_) {
        if (!client.active || client.ip_size == 0u) {
            continue;
        }
        const uint32_t client_ip_end = client.ip_start + client.ip_size;
        if (dest_ip >= client.ip_start && dest_ip < client_ip_end) {
            return enqueue_radio_downlink_packet(client.client_id, packet, packet_size);
        }
    }
    return false;
}

bool MasterMacEngine::peek_ipv4_downlink_packet(uint8_t* const out, const size_t out_capacity, size_t* const out_size) const {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (out == nullptr || out_size == nullptr || host_downlink_count_ == 0u) {
        return false;
    }

    const HostIpv4Datagram& pkt = host_downlink_queue_[host_downlink_head_];
    if (pkt.size == 0u || pkt.size > out_capacity) {
        return false;
    }
    std::memcpy(out, pkt.bytes.data(), pkt.size);
    *out_size = pkt.size;
    return true;
}

bool MasterMacEngine::consume_ipv4_downlink_packet() {
    if (host_downlink_count_ == 0u) {
        return false;
    }
    host_downlink_head_ = (host_downlink_head_ + 1u) % host_downlink_queue_.size();
    --host_downlink_count_;
    return true;
}

bool MasterMacEngine::network_config_snapshot(NprNetworkConfig* const out) const {
    if (out == nullptr || !initialized_) {
        return false;
    }
    out->clear();
    out->valid = true;
    out->client_id = npr::protocol::kBroadcastClientId;
    out->ip_start = master_ip_;
    out->ip_size = 0u;
    out->master_callsign_field = master_callsign_field_;
    out->modem_ip = master_ip_;
    out->subnet_mask = master_subnet_mask_;
    out->default_route_active = master_gateway_active_;
    out->default_route = master_gateway_;
    out->dns_active = master_dns_active_;
    out->dns_value = master_dns_;
    out->updated_at_us = reset_time_us_;
    out->revision = 1u;
    return true;
}

size_t MasterMacEngine::who_cache_snapshot(SignalingWhoEntry* const out_entries, const size_t max_entries) const {
    return signaling_client_cache_.snapshot(out_entries, max_entries);
}

uint64_t MasterMacEngine::sync_age_us(const uint64_t now_us) const {
    return initialized_ ? (now_us - reset_time_us_) : UINT64_MAX;
}

uint64_t MasterMacEngine::allocation_age_us(const uint64_t now_us) const {
    return (last_allocation_tx_us_ != 0u) ? (now_us - last_allocation_tx_us_) : UINT64_MAX;
}

void MasterMacEngine::log_signaling_stats_periodic(const uint64_t now_us) {
    if ((now_us - last_diag_log_us_) < kDiagLogCadenceUs) {
        return;
    }
    last_diag_log_us_ = now_us;
    signaling_client_cache_.prune_stale(now_us, client_timeout_us_);
    signaling_client_cache_.log_periodic(now_us);
}

bool MasterMacEngine::handle_signaling_frame(const frames::DecodedFrame& frame, const uint64_t now_us) {
    if (diagnostics_ == nullptr) {
        return false;
    }

    frames::SignalingFrame signaling{};
    if (!signaling.decode(frame.decoded.data(), frame.decoded_size)) {
        return false;
    }

    int16_t ta_feedback = 0;
    bool ta_valid = false;
    for (size_t i = 0u; i < signaling.element_count(); ++i) {
        const frames::SignalingElement* const elem = signaling.element_at(i);
        if (elem == nullptr) {
            continue;
        }
        if (elem->kind == frames::SignalingElementKind::End) {
            diagnostics_->increment_signaling_end();
            break;
        }
        if (elem->kind == frames::SignalingElementKind::Who) {
            diagnostics_->increment_signaling_who();
            if (elem->who_valid) {
                handle_who_payload(frame.source_client_id, elem->who, now_us);
                if (frame.source_client_id == elem->who.who_id) {
                    ta_feedback = elem->who.timing_advance;
                    ta_valid = true;
                }
            }
            continue;
        }
        if (elem->kind == frames::SignalingElementKind::ConnectReq) {
            diagnostics_->increment_signaling_connect_req();
            frames::ConnectRequestPayload request{};
            if (frames::SignalingFrame::parse_connect_request_payload(elem->payload.data(), elem->length, &request)) {
                return handle_connect_request(
                    request,
                    frame.source_client_id,
                    frame.tdma_low5,
                    ta_valid ? ta_feedback : 0,
                    now_us
                );
            }
        } else if (elem->kind == frames::SignalingElementKind::DisconnectReq) {
            diagnostics_->increment_signaling_disconnect_req();
            if (elem->length >= 17u) {
                return handle_disconnect_request(
                    elem->payload.data() + 1u,
                    static_cast<uint8_t>(elem->payload[0u] & npr::protocol::kClientIdMask),
                    now_us
                );
            }
        } else if (elem->kind == frames::SignalingElementKind::DisconnectAck) {
            diagnostics_->increment_signaling_disconnect_ack();
        }
    }
    return true;
}

bool MasterMacEngine::handle_connect_request(
    const frames::ConnectRequestPayload& request,
    const uint8_t source_client_id,
    const uint8_t uplink_demand,
    const int16_t ta_feedback,
    const uint64_t now_us
) {
    char client_callsign[17]{};
    (void)callsign_suffix_from_field(request.callsign_field.data(), client_callsign, sizeof(client_callsign));
    const uint32_t requested_ip_size = std::max<uint32_t>(request.requested_ip_size, min_requested_ip_size_);
    const int existing_index = find_client_by_callsign(request.callsign_field.data());
    const int source_active_index =
        (source_client_id <= npr::protocol::kMaxConnectedClientId && clients_[source_client_id].active) ?
            static_cast<int>(source_client_id) :
            -1;
    const bool refresh_from_active_source = (existing_index < 0) && (source_active_index >= 0);
    int client_index = refresh_from_active_source ? source_active_index : existing_index;
    uint32_t assigned_ip_start = 0u;
    std::array<uint8_t, kCallsignFieldBytes> effective_callsign_field = request.callsign_field;
    if (refresh_from_active_source) {
        effective_callsign_field = clients_[static_cast<size_t>(source_active_index)].callsign_field;
    }

    if (sleeping_) {
        wake_from_idle_sleep(now_us, client_callsign);
    }

    if (client_index < 0) {
        client_index = find_free_client_slot();
        if (client_index < 0) {
            PendingSignal nack{};
            nack.kind = PendingSignal::Kind::ConnectNack;
            nack.nack_reason = npr::protocol::nack_reason::kMaxClientsReached;
            nack.client_callsign_field = request.callsign_field;
            PRF_LOG_INFO("npr master: connect req rejected call=%s reason=max_clients", client_callsign);
            return enqueue_pending_signal(nack);
        }
        ClientEntry& client = clients_[static_cast<size_t>(client_index)];
        client.active = true;
        client.client_id = static_cast<uint8_t>(client_index);
        client.callsign_field = effective_callsign_field;
        client.fast_path = true;
        client.uplink_usage_frames = kFastUsageFrames;
    }

    uint32_t effective_requested_ip_size = requested_ip_size;
    if (refresh_from_active_source && clients_[static_cast<size_t>(source_active_index)].ip_size > 0u) {
        effective_requested_ip_size = clients_[static_cast<size_t>(source_active_index)].ip_size;
    }
    uint32_t assigned_ip_size = effective_requested_ip_size;
    if (pool_manager_ == nullptr || master_pool_name_[0] == '\0') {
        const bool has_existing_assignment = (existing_index >= 0) || refresh_from_active_source;
        if (has_existing_assignment) {
            const ClientEntry& existing = clients_[static_cast<size_t>(client_index)];
            assigned_ip_start = existing.ip_start;
            if (existing.ip_size != effective_requested_ip_size) {
                assigned_ip_start = find_free_ip_range(effective_requested_ip_size);
                if (assigned_ip_start == 0u) {
                    PendingSignal nack{};
                    nack.kind = PendingSignal::Kind::ConnectNack;
                    nack.nack_reason = npr::protocol::nack_reason::kNotEnoughIps;
                    nack.client_callsign_field = request.callsign_field;
                    PRF_LOG_INFO("npr master: connect req rejected call=%s reason=no_ip_range", client_callsign);
                    return enqueue_pending_signal(nack);
                }
            }
        } else {
            assigned_ip_start = find_free_ip_range(effective_requested_ip_size);
            if (assigned_ip_start == 0u) {
                clients_[static_cast<size_t>(client_index)] = {};
                PendingSignal nack{};
                nack.kind = PendingSignal::Kind::ConnectNack;
                nack.nack_reason = npr::protocol::nack_reason::kNotEnoughIps;
                nack.client_callsign_field = request.callsign_field;
                PRF_LOG_INFO("npr master: connect req rejected call=%s reason=no_ip_range", client_callsign);
                return enqueue_pending_signal(nack);
            }
        }
    } else if (!acquire_pool_allocation_for_client(
                   effective_callsign_field,
                   static_cast<uint16_t>(effective_requested_ip_size),
                   &assigned_ip_start,
                   &assigned_ip_size
               )) {
        if (existing_index < 0) {
            clients_[static_cast<size_t>(client_index)] = {};
        }
        PendingSignal nack{};
        nack.kind = PendingSignal::Kind::ConnectNack;
        nack.nack_reason = npr::protocol::nack_reason::kNotEnoughIps;
        nack.client_callsign_field = request.callsign_field;
        PRF_LOG_INFO("npr master: connect req rejected call=%s reason=no_ip_range", client_callsign);
        return enqueue_pending_signal(nack);
    }

    ClientEntry& client = clients_[static_cast<size_t>(client_index)];
    client.active = true;
    client.ip_start = assigned_ip_start;
    client.ip_size = assigned_ip_size;
    client.last_seen_us = now_us;
    client.advertised_uplink_demand = uplink_demand;
    client.updated_this_frame = true;
    last_client_activity_us_ = now_us;
    if (ta_feedback >= kTaMinUs && ta_feedback <= kTaMaxUs) {
        client.timing_advance_valid = true;
        client.timing_advance_us = ta_feedback;
    }
    if (uplink_demand > 1u) {
        client.fast_path = true;
        client.uplink_usage_frames = kFastUsageFrames;
    }
    update_client_who_entry(client, now_us);

    PendingSignal ack{};
    ack.kind = PendingSignal::Kind::ConnectAck;
    ack.assigned_client_id = client.client_id;
    ack.client_callsign_field = client.callsign_field;
    ack.ip_start = client.ip_start;
    ack.ip_size = client.ip_size;
    const bool refreshed_existing_assignment =
        (existing_index >= 0) &&
        clients_[static_cast<size_t>(existing_index)].active &&
        clients_[static_cast<size_t>(existing_index)].ip_start == client.ip_start &&
        clients_[static_cast<size_t>(existing_index)].ip_size == client.ip_size;
    if (refreshed_existing_assignment) {
        PRF_LOG_DEBUG(
            "npr master: connect req refresh call=%s client_id=%u ip_start=%lu ip_size=%lu",
            client_callsign,
            static_cast<unsigned>(client.client_id),
            static_cast<unsigned long>(client.ip_start),
            static_cast<unsigned long>(client.ip_size)
        );
    } else {
        PRF_LOG_INFO(
            "npr master: connect req accepted call=%s client_id=%u ip_start=%lu ip_size=%lu",
            client_callsign,
            static_cast<unsigned>(client.client_id),
            static_cast<unsigned long>(client.ip_start),
            static_cast<unsigned long>(client.ip_size)
        );
    }
    return enqueue_pending_signal(ack);
}

bool MasterMacEngine::handle_disconnect_request(
    const uint8_t* const callsign_field,
    const uint8_t requested_client_id,
    const uint64_t /*now_us*/
) {
    if (callsign_field == nullptr) {
        return false;
    }
    const int client_index = find_client_by_callsign(callsign_field);
    if (client_index < 0) {
        return true;
    }

    ClientEntry& client = clients_[static_cast<size_t>(client_index)];
    if (!client.active) {
        return true;
    }

    char callsign_suffix[17]{};
    (void)callsign_suffix_from_field(client.callsign_field.data(), callsign_suffix, sizeof(callsign_suffix));
    PRF_LOG_INFO(
        "npr master: disconnect req accepted call=%s client_id=%u requested_id=%u",
        callsign_suffix,
        static_cast<unsigned>(client.client_id),
        static_cast<unsigned>(requested_client_id)
    );

    PendingSignal ack{};
    ack.kind = PendingSignal::Kind::DisconnectAck;
    ack.assigned_client_id = client.client_id;
    ack.client_callsign_field = client.callsign_field;

    release_pool_allocation_for_client(client.callsign_field);
    signaling_client_cache_.invalidate(client.client_id);
    client = {};
    const bool first = enqueue_pending_signal(ack);
    const bool second = enqueue_pending_signal(ack);
    return first || second;
}

void MasterMacEngine::handle_who_payload(const uint8_t source_client_id, const frames::WhoPayload& who, const uint64_t now_us) {
    if (source_client_id != npr::protocol::kBroadcastClientId) {
        if (source_client_id > npr::protocol::kMaxConnectedClientId) {
            return;
        }
        ClientEntry& client = clients_[static_cast<size_t>(source_client_id)];
        // Master-side neighbor view should only expose admitted clients. We may
        // overhear WHO from discovery/unregistered slaves after a reset, but
        // those observations must not create persistent neighbor entries.
        if (!client.active) {
            return;
        }
        client.last_seen_us = now_us;
        last_client_activity_us_ = now_us;
    }

    char callsign_suffix[17]{};
    (void)callsign_suffix_from_field(who.callsign_field.data(), callsign_suffix, sizeof(callsign_suffix));
    signaling_client_cache_.update_who(
        source_client_id,
        who.who_id,
        callsign_suffix,
        who.ip_start,
        who.ip_size,
        who.rssi,
        who.ber,
        who.timing_advance,
        now_us
    );
}

void MasterMacEngine::update_client_who_entry(const ClientEntry& client, const uint64_t now_us) {
    char callsign_suffix[17]{};
    (void)callsign_suffix_from_field(client.callsign_field.data(), callsign_suffix, sizeof(callsign_suffix));
    signaling_client_cache_.upsert_identity(
        client.client_id,
        callsign_suffix,
        client.ip_start,
        client.ip_size,
        now_us
    );
    if (client.timing_advance_valid) {
        signaling_client_cache_.update_timing_advance(client.client_id, client.timing_advance_us, now_us);
    }
}

void MasterMacEngine::note_client_uplink_activity(const uint8_t client_id, const uint8_t demand, const uint64_t now_us) {
    if (client_id > npr::protocol::kMaxConnectedClientId) {
        return;
    }
    ClientEntry& client = clients_[static_cast<size_t>(client_id)];
    if (!client.active) {
        return;
    }
    client.advertised_uplink_demand = demand;
    client.updated_this_frame = true;
    client.last_seen_us = now_us;
    last_client_activity_us_ = now_us;
    if (demand > 1u) {
        client.fast_path = true;
        client.uplink_usage_frames = kFastUsageFrames;
    }
}

bool MasterMacEngine::measure_uplink_ta_sample_us(
    const frames::DecodedFrame& frame,
    const size_t packet_size,
    const uint64_t packet_time_us,
    int16_t* const out_sample_us
) const {
    if (out_sample_us == nullptr || last_allocation_slot_target_us_ == 0u) {
        return false;
    }

    uint32_t expected_offset_us = 0u;
    if (frame.source_client_id == npr::protocol::kDiscoveryClientId) {
        expected_offset_us = active_discovery_offset_us_;
    } else if (frame.source_client_id <= npr::protocol::kMaxConnectedClientId) {
        const ClientEntry& client = clients_[static_cast<size_t>(frame.source_client_id)];
        if (!client.active || client.allocated_offset_us == 0u) {
            return false;
        }
        expected_offset_us = client.allocated_offset_us;
    } else {
        return false;
    }

    int64_t sample_us =
        static_cast<int64_t>(packet_time_us) -
        static_cast<int64_t>(last_allocation_slot_target_us_) -
        static_cast<int64_t>(expected_offset_us);
    if (packet_size < 114u) {
        sample_us += static_cast<int64_t>((114u - packet_size) * 85u / 100u);
    }
    if (sample_us < kTaMinUs || sample_us > kTaMaxUs) {
        return false;
    }
    *out_sample_us = static_cast<int16_t>(sample_us);
    return true;
}

void MasterMacEngine::apply_client_timing_advance_sample(
    const uint8_t client_id,
    const int16_t sample_us,
    const uint64_t now_us
) {
    if (client_id > npr::protocol::kMaxConnectedClientId) {
        return;
    }
    ClientEntry& client = clients_[static_cast<size_t>(client_id)];
    if (!client.active) {
        return;
    }

    if (!client.timing_advance_valid) {
        client.timing_advance_valid = true;
        client.timing_advance_us = sample_us;
    } else {
        const int32_t filtered =
            (static_cast<int32_t>(client.timing_advance_us) * 9) / 10 +
            static_cast<int32_t>(sample_us);
        client.timing_advance_us = static_cast<int16_t>(std::clamp(filtered, kTaMinUs, kTaMaxUs));
    }
    update_client_who_entry(client, now_us);
}

void MasterMacEngine::expire_stale_clients(const uint64_t now_us) {
    if (client_timeout_us_ == 0u) {
        return;
    }

    signaling_client_cache_.prune_stale(now_us, client_timeout_us_);

    for (auto& client : clients_) {
        if (!client.active || client.last_seen_us == 0u) {
            continue;
        }
        if ((now_us - client.last_seen_us) <= client_timeout_us_) {
            continue;
        }

        char callsign_suffix[17]{};
        (void)callsign_suffix_from_field(client.callsign_field.data(), callsign_suffix, sizeof(callsign_suffix));
        PRF_LOG_INFO(
            "npr master: client expired call=%s client_id=%u age_ms=%llu",
            callsign_suffix,
            static_cast<unsigned>(client.client_id),
            static_cast<unsigned long long>((now_us - client.last_seen_us) / 1000ull)
        );
        release_pool_allocation_for_client(client.callsign_field);
        signaling_client_cache_.invalidate(client.client_id);
        client = {};
    }
}

uint8_t MasterMacEngine::current_active_client_count() const {
    uint8_t count = 0u;
    for (const auto& client : clients_) {
        if (client.active) {
            ++count;
        }
    }
    return count;
}

bool MasterMacEngine::has_pending_tx_work() const {
    return
        pending_signals_count_ > 0u ||
        who_tx_pending_ ||
        radio_downlink_count_ > 0u ||
        downlink_segmenter_.active();
}

void MasterMacEngine::enter_idle_sleep(const uint64_t now_us) {
    if (sleeping_) {
        return;
    }
    sleeping_ = true;
    next_slot_target_us_ = 0u;
    next_frame_counter_ = 0u;
    active_frame_counter_ = 0u;
    last_allocation_slot_target_us_ = 0u;
    active_master_slot_count_ = 0u;
    active_discovery_offset_us_ = 0u;
    who_tx_pending_ = false;
    who_unslotted_sent_ = false;
    const uint64_t age_us = (now_us >= last_client_activity_us_) ? (now_us - last_client_activity_us_) : 0u;
    PRF_LOG_INFO(
        "npr master: entering idle rx-only mode age_ms=%llu",
        static_cast<unsigned long long>(age_us / 1000u)
    );
}

void MasterMacEngine::wake_from_idle_sleep(const uint64_t now_us, const char* const reason) {
    if (!sleeping_ || profile_ == nullptr) {
        return;
    }
    sleeping_ = false;
    next_slot_target_us_ = now_us + static_cast<uint64_t>(profile_->tdma_frame_duration_us);
    next_frame_counter_ = 0u;
    active_frame_counter_ = 0u;
    last_allocation_slot_target_us_ = 0u;
    active_master_slot_count_ = 1u;
    active_discovery_offset_us_ = 0u;
    next_who_due_us_ = now_us + who_cadence_us_;
    who_tx_pending_ = false;
    who_unslotted_sent_ = false;
    last_client_activity_us_ = now_us;
    PRF_LOG_INFO(
        "npr master: waking from idle rx-only mode by %s",
        (reason != nullptr && reason[0] != '\0') ? reason : "activity"
    );
}

bool MasterMacEngine::handle_ipv4_frame(const frames::DecodedFrame& frame, const uint64_t now_us) {
    if (frame.is_downlink || frame.source_client_id > npr::protocol::kMaxConnectedClientId) {
        return true;
    }
    if (!clients_[static_cast<size_t>(frame.source_client_id)].active) {
        return true;
    }
    clients_[static_cast<size_t>(frame.source_client_id)].last_seen_us = now_us;
    last_client_activity_us_ = now_us;

    size_t packet_size = 0u;
    frames::Ipv4SegmentView segment{};
    if (!frames::Ipv4Frame::decode(frame.decoded.data(), frame.decoded_size, &segment)) {
        return true;
    }
    const Ipv4ReassemblyResult result = ipv4_reassembly_[protocol::reassembly_index_for_client_id(frame.source_client_id)].ingest(
        segment.segmenter,
        segment.payload,
        segment.payload_size,
        now_us,
        host_downlink_queue_[host_downlink_tail_].bytes.data(),
        host_downlink_queue_[host_downlink_tail_].bytes.size()
    );
    if (!result.packet_completed) {
        return true;
    }
    packet_size = result.packet_size;
    if (packet_size == 0u || host_downlink_count_ >= host_downlink_queue_.size()) {
        return true;
    }
    host_downlink_queue_[host_downlink_tail_].size = static_cast<uint16_t>(packet_size);
    host_downlink_tail_ = (host_downlink_tail_ + 1u) % host_downlink_queue_.size();
    ++host_downlink_count_;
    return true;
}

int MasterMacEngine::find_client_by_callsign(const uint8_t callsign_field[kCallsignFieldBytes]) const {
    if (callsign_field == nullptr) {
        return -1;
    }
    for (size_t i = 0u; i < clients_.size(); ++i) {
        const ClientEntry& client = clients_[i];
        if (!client.active) {
            continue;
        }
        if (std::memcmp(client.callsign_field.data(), callsign_field, kCallsignFieldBytes) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int MasterMacEngine::find_free_client_slot() const {
    for (size_t i = 0u; i < clients_.size(); ++i) {
        if (!clients_[i].active) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

uint32_t MasterMacEngine::find_free_ip_range(const uint32_t requested_ip_size) const {
    if (requested_ip_size == 0u || pool_start_ == 0u || pool_end_ == 0u || pool_end_ < pool_start_) {
        return 0u;
    }

    uint32_t current = pool_start_;
    while (current <= pool_end_) {
        const uint64_t candidate_end_u64 = static_cast<uint64_t>(current) + static_cast<uint64_t>(requested_ip_size) - 1u;
        if (candidate_end_u64 > static_cast<uint64_t>(pool_end_)) {
            break;
        }
        const uint32_t candidate_end = static_cast<uint32_t>(candidate_end_u64);

        bool occupied = (master_ip_ >= current && master_ip_ <= candidate_end);
        for (const auto& client : clients_) {
            if (!client.active || client.ip_size == 0u) {
                continue;
            }
            const uint64_t client_end_u64 =
                static_cast<uint64_t>(client.ip_start) + static_cast<uint64_t>(client.ip_size) - 1u;
            if (client_end_u64 > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())) {
                occupied = true;
                break;
            }
            const uint32_t client_end = static_cast<uint32_t>(client_end_u64);
            if (!(candidate_end < client.ip_start || current > client_end)) {
                occupied = true;
                break;
            }
        }
        if (!occupied) {
            return current;
        }
        ++current;
    }
    return 0u;
}

bool MasterMacEngine::make_pool_client_identity_for_callsign(
    const std::array<uint8_t, kCallsignFieldBytes>& callsign_field,
    prf::net::pool::PoolClientIdentity* const out_client
) const {
    if (out_client == nullptr) {
        return false;
    }
    *out_client = {};
    const size_t payload_len = 1u + callsign_field.size();
    if (payload_len > out_client->client_id.size()) {
        return false;
    }
    out_client->client_id_len = static_cast<uint8_t>(payload_len);
    out_client->client_id[0] = static_cast<uint8_t>('n');
    for (size_t i = 0u; i < callsign_field.size(); ++i) {
        out_client->client_id[1u + i] = callsign_field[i];
    }
    return true;
}

bool MasterMacEngine::reserve_master_pool_ip() {
    if (pool_manager_ == nullptr || master_pool_name_[0] == '\0') {
        return true;
    }
    prf::net::pool::PoolClientIdentity master_client{};
    if (!prf::net::pool::make_pool_client_identity("np2-master", &master_client)) {
        PRF_LOG_ERROR("npr mac master: failed to build master pool identity");
        return false;
    }
    prf::net::pool::PoolAllocation allocation{};
    if (!pool_manager_->acquire_committed(
            master_pool_name_.data(),
            master_client,
            1u,
            std::numeric_limits<uint64_t>::max(),
            &allocation
        ) ||
        !allocation.valid) {
        PRF_LOG_ERROR("npr mac master: failed to reserve master IP in pool '%s'", master_pool_name_.data());
        return false;
    }
    if (allocation.ip_start != master_ip_) {
        PRF_LOG_ERROR(
            "npr mac master: reserved IP mismatch in pool '%s' expected=%u got=%u",
            master_pool_name_.data(),
            static_cast<unsigned>(master_ip_),
            static_cast<unsigned>(allocation.ip_start)
        );
        return false;
    }
    return true;
}

bool MasterMacEngine::acquire_pool_allocation_for_client(
    const std::array<uint8_t, kCallsignFieldBytes>& callsign_field,
    const uint16_t requested_ip_size,
    uint32_t* const out_ip_start,
    uint32_t* const out_ip_size
) {
    if (out_ip_start != nullptr) {
        *out_ip_start = 0u;
    }
    if (out_ip_size != nullptr) {
        *out_ip_size = 0u;
    }
    if (requested_ip_size == 0u) {
        return false;
    }
    if (pool_manager_ == nullptr || master_pool_name_[0] == '\0') {
        const int existing_index = find_client_by_callsign(callsign_field.data());
        if (existing_index >= 0) {
            const ClientEntry& client = clients_[static_cast<size_t>(existing_index)];
            if (client.active && client.ip_size == requested_ip_size) {
                if (out_ip_start != nullptr) {
                    *out_ip_start = client.ip_start;
                }
                if (out_ip_size != nullptr) {
                    *out_ip_size = client.ip_size;
                }
                return true;
            }
        }
        const uint32_t ip = find_free_ip_range(requested_ip_size);
        if (ip == 0u) {
            return false;
        }
        if (out_ip_start != nullptr) {
            *out_ip_start = ip;
        }
        if (out_ip_size != nullptr) {
            *out_ip_size = requested_ip_size;
        }
        return true;
    }

    prf::net::pool::PoolClientIdentity client_id{};
    if (!make_pool_client_identity_for_callsign(callsign_field, &client_id)) {
        return false;
    }
    prf::net::pool::PoolAllocation existing{};
    const bool has_existing = pool_manager_->acquire_committed(
        master_pool_name_.data(),
        client_id,
        requested_ip_size,
        std::numeric_limits<uint64_t>::max(),
        &existing
    );
    if (has_existing && existing.valid) {
        if (out_ip_start != nullptr) {
            *out_ip_start = existing.ip_start;
        }
        if (out_ip_size != nullptr) {
            *out_ip_size = existing.ip_count;
        }
        return true;
    }

    (void)pool_manager_->release_allocation(master_pool_name_.data(), client_id);
    prf::net::pool::PoolAllocation allocation{};
    if (!pool_manager_->acquire_committed(
            master_pool_name_.data(),
            client_id,
            requested_ip_size,
            std::numeric_limits<uint64_t>::max(),
            &allocation
        ) ||
        !allocation.valid) {
        return false;
    }
    if (out_ip_start != nullptr) {
        *out_ip_start = allocation.ip_start;
    }
    if (out_ip_size != nullptr) {
        *out_ip_size = allocation.ip_count;
    }
    return true;
}

void MasterMacEngine::release_pool_allocation_for_client(const std::array<uint8_t, kCallsignFieldBytes>& callsign_field) {
    if (pool_manager_ == nullptr || master_pool_name_[0] == '\0') {
        return;
    }
    prf::net::pool::PoolClientIdentity client_id{};
    if (!make_pool_client_identity_for_callsign(callsign_field, &client_id)) {
        return;
    }
    (void)pool_manager_->release_allocation(master_pool_name_.data(), client_id);
}

void MasterMacEngine::update_master_who_entry(const uint64_t now_us) {
    char callsign_suffix[17]{};
    std::snprintf(callsign_suffix, sizeof(callsign_suffix), "%s", callsign_suffix_.data());
    signaling_client_cache_.upsert_identity(
        npr::protocol::kBroadcastClientId,
        callsign_suffix,
        master_ip_,
        0u,
        now_us
    );
}

bool MasterMacEngine::enqueue_pending_signal(const PendingSignal& signal) {
    if (replace_pending_signal_if_same_target(signal)) {
        return true;
    }
    if (pending_signals_count_ >= pending_signals_.size()) {
        return false;
    }
    pending_signals_[pending_signals_tail_] = signal;
    pending_signals_[pending_signals_tail_].unslotted_sent = false;
    pending_signals_tail_ = (pending_signals_tail_ + 1u) % pending_signals_.size();
    ++pending_signals_count_;
    return true;
}

bool MasterMacEngine::replace_pending_signal_if_same_target(const PendingSignal& signal) {
    for (size_t i = 0u; i < pending_signals_count_; ++i) {
        const size_t index = (pending_signals_head_ + i) % pending_signals_.size();
        PendingSignal& queued = pending_signals_[index];
        if (
            queued.kind == signal.kind &&
            std::memcmp(
                queued.client_callsign_field.data(),
                signal.client_callsign_field.data(),
                queued.client_callsign_field.size()
            ) == 0
        ) {
            const bool unslotted_sent = queued.unslotted_sent;
            queued = signal;
            queued.unslotted_sent = unslotted_sent;
            return true;
        }
    }
    return false;
}

bool MasterMacEngine::dequeue_pending_signal(PendingSignal* const out_signal) {
    if (pending_signals_count_ == 0u || out_signal == nullptr) {
        return false;
    }
    *out_signal = pending_signals_[pending_signals_head_];
    pending_signals_head_ = (pending_signals_head_ + 1u) % pending_signals_.size();
    --pending_signals_count_;
    return true;
}

bool MasterMacEngine::peek_pending_signal(PendingSignal* const out_signal) const {
    if (pending_signals_count_ == 0u || out_signal == nullptr) {
        return false;
    }
    *out_signal = pending_signals_[pending_signals_head_];
    return true;
}

bool MasterMacEngine::enqueue_radio_downlink_packet(
    const uint8_t client_id,
    const uint8_t* const packet,
    const size_t packet_size
) {
    if (
        packet == nullptr ||
        packet_size == 0u ||
        packet_size > kMaxIpv4DatagramBytes ||
        radio_downlink_count_ >= radio_downlink_queue_.size()
    ) {
        return false;
    }
    RadioIpv4Datagram& item = radio_downlink_queue_[radio_downlink_tail_];
    item.client_id = client_id;
    item.size = static_cast<uint16_t>(packet_size);
    std::memcpy(item.bytes.data(), packet, packet_size);
    radio_downlink_tail_ = (radio_downlink_tail_ + 1u) % radio_downlink_queue_.size();
    ++radio_downlink_count_;
    return true;
}

bool MasterMacEngine::start_next_downlink_session_if_idle() {
    if (downlink_segmenter_.active()) {
        return true;
    }
    if (radio_downlink_count_ == 0u) {
        return false;
    }
    const RadioIpv4Datagram& item = radio_downlink_queue_[radio_downlink_head_];
    if (!downlink_segmenter_.start_session(item.bytes.data(), item.size)) {
        return false;
    }
    downlink_segment_client_id_ = item.client_id;
    radio_downlink_head_ = (radio_downlink_head_ + 1u) % radio_downlink_queue_.size();
    --radio_downlink_count_;
    return true;
}

uint8_t MasterMacEngine::current_downlink_segment_demand() const {
    uint32_t segments = 0u;
    if (downlink_segmenter_.active()) {
        npr::rf::Ipv4SegmentView view{};
        if (downlink_segmenter_.next_segment(&view)) {
            segments += 1u;
        }
    }
    for (size_t i = 0u; i < radio_downlink_count_; ++i) {
        const size_t index = (radio_downlink_head_ + i) % radio_downlink_queue_.size();
        segments += Ipv4Segmenter::segment_count_for_size(radio_downlink_queue_[index].size);
    }
    return clamp_uplink_buffer_state(static_cast<uint16_t>(segments));
}

uint8_t MasterMacEngine::current_active_fast_client_count() const {
    uint8_t count = 0u;
    for (const auto& client : clients_) {
        if (client.active && client.fast_path) {
            ++count;
        }
    }
    return count;
}

bool MasterMacEngine::compute_allocation_plan(AllocationPlan* const out) const {
    if (out == nullptr || profile_ == nullptr) {
        return false;
    }
    *out = {};

    std::array<uint8_t, kMaxClients> local_client_needs{};
    uint8_t active_fast_clients = 0u;
    uint8_t active_total_clients = 0u;
    uint8_t allocated_slots = 1u;
    uint8_t master_slots = 1u;
    uint8_t master_needs = current_downlink_segment_demand();
    if (master_needs > 0u) {
        --master_needs;
    }

    for (size_t i = 0u; i < clients_.size(); ++i) {
        const ClientEntry& client = clients_[i];
        if (!client.active) {
            continue;
        }
        ++active_total_clients;
        if (!client.fast_path) {
            continue;
        }
        ++active_fast_clients;
        local_client_needs[i] = client.advertised_uplink_demand;
        out->client_slot_counts[i] = 1u;
        if (local_client_needs[i] > 0u) {
            --local_client_needs[i];
        }
        ++allocated_slots;
    }

    uint8_t remaining_needs = master_needs;
    while (allocated_slots < kMaxAllocatedSlots && remaining_needs > 0u) {
        if (master_needs > 0u && allocated_slots < kMaxAllocatedSlots) {
            ++master_slots;
            --master_needs;
            ++allocated_slots;
        }
        if (master_needs > 0u && allocated_slots < kMaxAllocatedSlots && active_fast_clients > 1u) {
            ++master_slots;
            --master_needs;
            ++allocated_slots;
        }
        remaining_needs = master_needs;
        for (size_t i = 0u; i < clients_.size() && allocated_slots < kMaxAllocatedSlots; ++i) {
            if (!clients_[i].active || !clients_[i].fast_path || local_client_needs[i] == 0u) {
                continue;
            }
            ++out->client_slot_counts[i];
            --local_client_needs[i];
            ++allocated_slots;
            remaining_needs = static_cast<uint8_t>(remaining_needs + local_client_needs[i]);
        }
    }

    while (allocated_slots < kMaxAllocatedSlots) {
        ++master_slots;
        ++allocated_slots;
        for (size_t i = 0u; i < clients_.size() && allocated_slots < kMaxAllocatedSlots; ++i) {
            if (!clients_[i].active || !clients_[i].fast_path) {
                continue;
            }
            ++out->client_slot_counts[i];
            ++allocated_slots;
        }
    }

    out->master_slot_count = master_slots;
    out->active_client_count = active_total_clients;

    const uint32_t time_max_tx_burst = compute_master_slot_budget_us(master_slots);
    uint32_t offset_us = time_max_tx_burst + profile_->interslot_margin_us + profile_->tx_rx_margin_us + profile_->ta_margin_us;

    for (size_t i = 0u; i < clients_.size(); ++i) {
        const ClientEntry& client = clients_[i];
        if (!client.active || !client.fast_path || out->client_slot_counts[i] == 0u) {
            continue;
        }
        uint32_t client_offset_us = offset_us;
        if (client.timing_advance_valid && client.timing_advance_us > 0) {
            client_offset_us = (client_offset_us > static_cast<uint32_t>(client.timing_advance_us))
                ? (client_offset_us - static_cast<uint32_t>(client.timing_advance_us))
                : 0u;
        }
        out->entries[out->entry_count++] = frames::TdmaAllocationEntry{
            client.client_id,
            client_offset_us,
            out->client_slot_counts[i],
            0u,
            0u,
        };
        offset_us +=
            (static_cast<uint32_t>(out->client_slot_counts[i]) * profile_->microslot_duration_us) +
            ((out->client_slot_counts[i] > 0u) ? ((static_cast<uint32_t>(out->client_slot_counts[i]) - 1u) * profile_->interslot_margin_us) : 0u);
    }

    const uint32_t slow_group0_offset_us = offset_us;
    const uint32_t slow_slot_span_us = profile_->microslot_duration_us + profile_->interslot_margin_us;
    const uint32_t slow_group1_offset_us = slow_group0_offset_us + slow_slot_span_us;

    for (size_t i = 0u; i < clients_.size(); ++i) {
        const ClientEntry& client = clients_[i];
        if (!client.active || client.fast_path) {
            continue;
        }
        const bool group0 = (client.client_id < 4u);
        uint32_t client_offset_us = group0 ? slow_group0_offset_us : slow_group1_offset_us;
        if (client.timing_advance_valid && client.timing_advance_us > 0) {
            client_offset_us = (client_offset_us > static_cast<uint32_t>(client.timing_advance_us))
                ? (client_offset_us - static_cast<uint32_t>(client.timing_advance_us))
                : 0u;
        }
        out->entries[out->entry_count++] = frames::TdmaAllocationEntry{
            client.client_id,
            client_offset_us,
            1u,
            kSlowMultiframePeriodCode,
            static_cast<uint8_t>(client.client_id & 0x03u),
        };
    }

    out->discovery_offset_us = slow_group1_offset_us;
    out->entries[out->entry_count++] = frames::TdmaAllocationEntry{
        npr::protocol::kDiscoveryClientId,
        out->discovery_offset_us,
        1u,
        2u,
        3u,
    };
    return true;
}

void MasterMacEngine::advance_allocation_state_after_tx() {
    const bool slow_pass = ((active_frame_counter_ & 0x03u) == 0u);
    for (auto& client : clients_) {
        if (!client.active) {
            client.advertised_uplink_demand = 0u;
            client.allocated_slot_count = 0u;
            client.uplink_usage_frames = kFastUsageFrames;
            client.fast_path = true;
            client.updated_this_frame = false;
            continue;
        }
        if (!client.updated_this_frame && client.advertised_uplink_demand > 0u) {
            --client.advertised_uplink_demand;
        }
        client.updated_this_frame = false;
        if (client.uplink_usage_frames > 0u) {
            --client.uplink_usage_frames;
        }
        if (slow_pass && client.uplink_usage_frames == 0u) {
            client.fast_path = false;
        }
    }
}

uint32_t MasterMacEngine::compute_master_slot_budget_us(const uint8_t master_slot_count) const {
    if (profile_ == nullptr || master_slot_count == 0u) {
        return 0u;
    }
    const uint32_t master_slots = static_cast<uint32_t>(master_slot_count);
    return
        (profile_->reduced_microslot_duration_us + profile_->interslot_margin_us) +
        (master_slots * profile_->microslot_duration_us) +
        ((master_slots - 1u) * profile_->interslot_margin_us);
}

bool MasterMacEngine::build_connect_ack_frame(
    const PendingSignal& signal,
    const bool top_flag,
    const uint8_t frame_counter,
    MacSlotBurstPlanResult* const out
) const {
    if (out == nullptr || codec_ == nullptr) {
        return false;
    }
    frames::SignalingConnectAckEncodeInput input{};
    input.assigned_client_id = signal.assigned_client_id;
    input.client_callsign_field = signal.client_callsign_field.data();
    input.master_callsign_field = master_callsign_field_.data();
    input.ip_start = signal.ip_start;
    input.ip_size = signal.ip_size;
    input.modem_ip = master_ip_;
    input.subnet_mask = master_subnet_mask_;
    input.default_route_active = master_gateway_active_;
    input.default_route = master_gateway_;
    input.dns_active = master_dns_active_;
    input.dns_value = master_dns_;
    input.top_flag = top_flag;
    input.frame_counter = frame_counter;
    out->status = frames::SignalingFrame::encode(
        *codec_,
        input,
        out->frame.data(),
        out->frame.size(),
        &out->frame_size
    ) ? MacSlotBurstPlanStatus::FrameReady : MacSlotBurstPlanStatus::BuildFailed;
    // Runtime already has signaling timing estimates under ConnectReq kind.
    out->kind = SlotTxFrameKind::ConnectReq;
    out->estimated_tx_us = out->frame_size > 0u && profile_ != nullptr
        ? static_cast<uint32_t>(
            (static_cast<uint64_t>(out->frame_size) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
            static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
            (top_flag ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull)
        )
        : 0u;
    out->continue_burst_after_success = who_tx_pending_;
    PRF_LOG_DEBUG(
        "npr master: tx connect_ack client_id=%u frame=%u top=%u bytes=%lu",
        static_cast<unsigned>(signal.assigned_client_id),
        static_cast<unsigned>(frame_counter),
        static_cast<unsigned>(top_flag ? 1u : 0u),
        static_cast<unsigned long>(out->frame_size)
    );
    return true;
}

bool MasterMacEngine::build_connect_nack_frame(
    const PendingSignal& signal,
    const bool top_flag,
    const uint8_t frame_counter,
    MacSlotBurstPlanResult* const out
) const {
    if (out == nullptr || codec_ == nullptr) {
        return false;
    }
    frames::SignalingConnectNackEncodeInput input{};
    input.client_callsign_field = signal.client_callsign_field.data();
    input.master_callsign_field = master_callsign_field_.data();
    input.reason = signal.nack_reason;
    input.top_flag = top_flag;
    input.frame_counter = frame_counter;
    out->status = frames::SignalingFrame::encode(
        *codec_,
        input,
        out->frame.data(),
        out->frame.size(),
        &out->frame_size
    ) ? MacSlotBurstPlanStatus::FrameReady : MacSlotBurstPlanStatus::BuildFailed;
    // Runtime already has signaling timing estimates under ConnectReq kind.
    out->kind = SlotTxFrameKind::ConnectReq;
    out->estimated_tx_us = out->frame_size > 0u && profile_ != nullptr
        ? static_cast<uint32_t>(
            (static_cast<uint64_t>(out->frame_size) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
            static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
            (top_flag ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull)
        )
        : 0u;
    out->continue_burst_after_success = who_tx_pending_;
    PRF_LOG_DEBUG(
        "npr master: tx connect_nack reason=%u frame=%u top=%u bytes=%lu",
        static_cast<unsigned>(signal.nack_reason),
        static_cast<unsigned>(frame_counter),
        static_cast<unsigned>(top_flag ? 1u : 0u),
        static_cast<unsigned long>(out->frame_size)
    );
    return true;
}

bool MasterMacEngine::build_disconnect_ack_frame(
    const PendingSignal& signal,
    const bool top_flag,
    const uint8_t frame_counter,
    MacSlotBurstPlanResult* const out
) const {
    if (out == nullptr || codec_ == nullptr) {
        return false;
    }
    frames::SignalingDisconnectAckEncodeInput input{};
    input.assigned_client_id = signal.assigned_client_id;
    input.client_callsign_field = signal.client_callsign_field.data();
    input.top_flag = top_flag;
    input.frame_counter = frame_counter;
    out->status = frames::SignalingFrame::encode(
        *codec_,
        input,
        out->frame.data(),
        out->frame.size(),
        &out->frame_size
    ) ? MacSlotBurstPlanStatus::FrameReady : MacSlotBurstPlanStatus::BuildFailed;
    out->kind = SlotTxFrameKind::Disconnect;
    out->estimated_tx_us = out->frame_size > 0u && profile_ != nullptr
        ? static_cast<uint32_t>(
            (static_cast<uint64_t>(out->frame_size) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
            static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
            (top_flag ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull)
        )
        : 0u;
    out->continue_burst_after_success = who_tx_pending_;
    PRF_LOG_DEBUG(
        "npr master: tx disconnect_ack client_id=%u frame=%u top=%u bytes=%lu",
        static_cast<unsigned>(signal.assigned_client_id),
        static_cast<unsigned>(frame_counter),
        static_cast<unsigned>(top_flag ? 1u : 0u),
        static_cast<unsigned long>(out->frame_size)
    );
    return true;
}

bool MasterMacEngine::build_master_who_frame(
    const bool top_flag,
    const uint8_t frame_counter,
    MacSlotBurstPlanResult* const out
) const {
    if (out == nullptr || codec_ == nullptr) {
        return false;
    }
    std::array<uint8_t, 320u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(npr::protocol::kBroadcastClientId);
    payload[1u] = npr::protocol::proto_id::kSignaling;
    size_t pos = 2u;

    frames::WhoPayload master_who{};
    master_who.who_id = npr::protocol::kBroadcastClientId;
    std::memcpy(master_who.callsign_field.data(), master_callsign_field_.data(), master_who.callsign_field.size());
    master_who.ip_start = master_ip_;
    master_who.ip_size = 0u;
    if (!frames::SignalingFrame::append_who_tlv(payload.data(), payload.size(), &pos, master_who)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        out->kind = SlotTxFrameKind::Who;
        return true;
    }

    std::array<SignalingWhoEntry, SignalingClientCache::kMaxEntries> who_entries{};
    const size_t who_count = signaling_client_cache_.snapshot(who_entries.data(), who_entries.size());
    for (size_t i = 0u; i < who_count; ++i) {
        const SignalingWhoEntry& entry = who_entries[i];
        if (!entry.valid || entry.client_id == npr::protocol::kBroadcastClientId) {
            continue;
        }
        if (entry.client_id > npr::protocol::kMaxConnectedClientId) {
            continue;
        }
        const ClientEntry& client = clients_[entry.client_id];
        if (!client.active) {
            continue;
        }

        frames::WhoPayload who{};
        who.who_id = entry.client_id;
        std::memcpy(who.callsign_field.data(), client.callsign_field.data(), who.callsign_field.size());
        who.ip_start = client.ip_start;
        who.ip_size = client.ip_size;
        if (entry.rssi_ul_valid) {
            who.rssi = entry.rssi_ul;
        }
        if (entry.ber_ul_valid) {
            who.ber = entry.ber_ul;
        }
        if (entry.ta_valid) {
            who.timing_advance = entry.timing_advance;
        }
        if (!frames::SignalingFrame::append_who_tlv(payload.data(), payload.size(), &pos, who)) {
            break;
        }
    }

    payload[pos++] = npr::protocol::signaling_type::kEnd;
    payload[pos++] = 0u;
    if (pos < 69u) {
        pos = 69u;
    }

    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec_->encode(payload.data(), pos, fec.data(), fec.size(), &fec_size)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        out->kind = SlotTxFrameKind::Who;
        return true;
    }
    if (out->frame.size() < (fec_size + 1u)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        out->kind = SlotTxFrameKind::Who;
        return true;
    }

    uint8_t tdma = static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | (frame_counter & npr::protocol::tdma::kLow5Mask));
    if (top_flag) {
        tdma |= npr::protocol::tdma::kTopMask;
    }
    out->frame[0u] = NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out->frame.data() + 1u, fec.data(), fec_size);
    out->frame_size = fec_size + 1u;
    out->status = MacSlotBurstPlanStatus::FrameReady;
    out->kind = SlotTxFrameKind::Who;
    out->estimated_tx_us = out->frame_size > 0u && profile_ != nullptr
        ? static_cast<uint32_t>(
            (static_cast<uint64_t>(out->frame_size) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
            static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
            (top_flag ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull)
        )
        : 0u;
    out->continue_burst_after_success = false;
    PRF_LOG_DEBUG(
        "npr master: tx who frame=%u top=%u bytes=%lu",
        static_cast<unsigned>(frame_counter),
        static_cast<unsigned>(top_flag ? 1u : 0u),
        static_cast<unsigned long>(out->frame_size)
    );
    return true;
}

bool MasterMacEngine::build_downlink_ipv4_frame(
    const bool top_flag,
    const uint8_t frame_counter,
    MacSlotBurstPlanResult* const out
) {
    if (out == nullptr || codec_ == nullptr || profile_ == nullptr) {
        return false;
    }
    npr::rf::Ipv4SegmentView segment{};
    if (!downlink_segmenter_.next_segment(&segment)) {
        out->status = MacSlotBurstPlanStatus::NoFrame;
        out->kind = SlotTxFrameKind::None;
        return true;
    }

    std::array<uint8_t, 300u> payload{};
    payload[0u] = NprFrameCodec::with_even_parity_7bit(downlink_segment_client_id_);
    payload[1u] = npr::protocol::proto_id::kIpv4;
    payload[2u] = segment.segmenter;
    std::memcpy(payload.data() + 3u, segment.payload, segment.payload_size);
    size_t payload_size = 3u + segment.payload_size;
    if (payload_size < 64u) {
        payload_size = 64u;
    }

    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec_->encode(payload.data(), payload_size, fec.data(), fec.size(), &fec_size)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        out->kind = SlotTxFrameKind::Ipv4;
        return true;
    }

    uint8_t tdma = static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | (frame_counter & npr::protocol::tdma::kLow5Mask));
    if (top_flag) {
        tdma |= npr::protocol::tdma::kTopMask;
    }
    out->frame[0u] = NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out->frame.data() + 1u, fec.data(), fec_size);
    out->frame_size = fec_size + 1u;
    out->status = MacSlotBurstPlanStatus::FrameReady;
    out->kind = SlotTxFrameKind::Ipv4;
    out->estimated_tx_us = static_cast<uint32_t>(
        (static_cast<uint64_t>(out->frame_size) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
        static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
        (top_flag ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull)
    );
    out->continue_burst_after_success =
        (downlink_segmenter_.active() || radio_downlink_count_ > 0u) &&
        (active_master_slot_count_ > 0u);
    return true;
}

bool MasterMacEngine::build_allocation_frame(
    const bool top_flag,
    const uint8_t frame_counter,
    MacSlotBurstPlanResult* const out
) {
    if (out == nullptr || codec_ == nullptr || profile_ == nullptr) {
        return false;
    }

    AllocationPlan plan{};
    if (!compute_allocation_plan(&plan)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        out->kind = SlotTxFrameKind::NullFrame;
        return true;
    }
    active_master_slot_count_ = plan.master_slot_count;
    active_discovery_offset_us_ = plan.discovery_offset_us;
    for (size_t i = 0u; i < clients_.size(); ++i) {
        clients_[i].allocated_slot_count = 0u;
        clients_[i].allocated_offset_us = 0u;
        clients_[i].allocated_multiframe_period_code = 0u;
        clients_[i].allocated_multiframe_period_id = 0u;
    }
    for (size_t i = 0u; i < plan.entry_count; ++i) {
        const auto& entry = plan.entries[i];
        if (entry.client_id > npr::protocol::kMaxConnectedClientId) {
            continue;
        }
        ClientEntry& client = clients_[static_cast<size_t>(entry.client_id)];
        client.allocated_slot_count = entry.slot_count;
        client.allocated_offset_us = entry.offset_us;
        client.allocated_multiframe_period_code = entry.multiframe_period_code;
        client.allocated_multiframe_period_id = entry.multiframe_period_id;
    }
    PRF_LOG_DEBUG(
        "npr master: allocation frame=%u clients=%u master_slots=%u discovery_offset_us=%lu",
        static_cast<unsigned>(frame_counter),
        static_cast<unsigned>(plan.active_client_count),
        static_cast<unsigned>(plan.master_slot_count),
        static_cast<unsigned long>(plan.discovery_offset_us)
    );
    for (size_t i = 0u; i < plan.entry_count; ++i) {
        const auto& entry = plan.entries[i];
        if (entry.client_id == npr::protocol::kDiscoveryClientId || entry.multiframe_period_code == 0u) {
            continue;
        }
        PRF_LOG_DEBUG(
            "npr master: alloc slow client_id=%u offset_us=%lu slots=%u period_code=%u period_id=%u",
            static_cast<unsigned>(entry.client_id),
            static_cast<unsigned long>(entry.offset_us),
            static_cast<unsigned>(entry.slot_count),
            static_cast<unsigned>(entry.multiframe_period_code),
            static_cast<unsigned>(entry.multiframe_period_id)
        );
    }

    std::array<uint8_t, 128u> decoded{};
    size_t decoded_size = 0u;
    if (!frames::TdmaAllocationFrame::encode(plan.entries.data(), plan.entry_count, decoded.data(), decoded.size(), &decoded_size)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        // Runtime already has allocation/null timing estimates under NullFrame kind.
        out->kind = SlotTxFrameKind::NullFrame;
        return true;
    }
    // Keep the minimum allocation payload length even when only a discovery
    // slot (or one client) is present. Without this padding the
    // resulting on-air frame is too short for the current SI4463 slotted TX
    // path and no downlink burst is emitted.
    if (decoded_size < kAllocationMinDecodedBytes) {
        decoded_size = kAllocationMinDecodedBytes;
    }
    decoded[0u] = NprFrameCodec::with_even_parity_7bit(decoded[0u] & 0x7Fu);

    out->status = MacSlotBurstPlanStatus::FrameReady;
    // Runtime already has allocation/null timing estimates under NullFrame kind.
    out->kind = SlotTxFrameKind::NullFrame;
    out->continue_burst_after_success = false;
    out->estimated_tx_us = static_cast<uint32_t>(
        (static_cast<uint64_t>(decoded_size + 1u) * static_cast<uint64_t>(profile_->approx_byte_duration_us)) +
        static_cast<uint64_t>(profile_->tx_decide_preamble_us) +
        (top_flag ? static_cast<uint64_t>(profile_->tx_first_frame_extra_us) : 0ull)
    );

    // Reuse downlink signaling helper for the radio/FEC envelope.
    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec_->encode(decoded.data(), decoded_size, fec.data(), fec.size(), &fec_size)) {
        out->status = MacSlotBurstPlanStatus::BuildFailed;
        out->frame_size = 0u;
        return true;
    }
    uint8_t tdma = static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | (frame_counter & npr::protocol::tdma::kLow5Mask));
    if (top_flag) {
        tdma |= npr::protocol::tdma::kTopMask;
    }
    out->frame[0u] = NprFrameCodec::with_even_parity_7bit(tdma);
    std::memcpy(out->frame.data() + 1u, fec.data(), fec_size);
    out->frame_size = fec_size + 1u;
    out->continue_burst_after_success =
        (active_master_slot_count_ > 0u) &&
        ((pending_signals_count_ > 0u) || who_tx_pending_ || downlink_segmenter_.active() || radio_downlink_count_ > 0u);
    return true;
}

}  // namespace npr::rf
