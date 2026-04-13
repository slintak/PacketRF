#include "npr/mac/slave_mac_engine.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "logger/logger.hpp"
#include "npr/callsign_codec.hpp"
#include "npr/frames.hpp"
#include "npr/uplink_buffer_state.hpp"

namespace {

constexpr uint8_t kDiscoveryClientId = npr::protocol::kDiscoveryClientId;
constexpr uint8_t kBroadcastClientId = npr::protocol::kBroadcastClientId;
constexpr uint8_t kMaxConnectedClientId = npr::protocol::kMaxConnectedClientId;

template <size_t N>
size_t ring_next(const size_t idx) {
    static_assert(N > 0u);
    return (idx + 1u) % N;
}

uint32_t estimated_tx_for_kind(
    const npr::rf::SlotTxFrameKind kind,
    const uint32_t estimated_ipv4_tx_us,
    const uint32_t estimated_signaling_tx_us,
    const uint32_t estimated_null_tx_us
) {
    switch (kind) {
        case npr::rf::SlotTxFrameKind::Ipv4:
            return estimated_ipv4_tx_us;
        case npr::rf::SlotTxFrameKind::NullFrame:
            return estimated_null_tx_us;
        case npr::rf::SlotTxFrameKind::ConnectReq:
        case npr::rf::SlotTxFrameKind::Disconnect:
        case npr::rf::SlotTxFrameKind::Who:
            return estimated_signaling_tx_us;
        case npr::rf::SlotTxFrameKind::None:
            return 0u;
    }
    return 0u;
}

}  // namespace

namespace npr::rf {

bool SlaveMacEngine::init(const MacInitParams& params) {
    if (params.profile == nullptr || params.diagnostics == nullptr || params.codec == nullptr) {
        return false;
    }
    return init(
        *params.profile,
        *params.diagnostics,
        *params.codec,
        params.callsign_prefix.data(),
        params.callsign_suffix,
        params.requested_ip_size,
        params.min_requested_ip_size,
        params.who_cadence_us,
        params.reassembly_timeout_us,
        params.unslotted_wake_interval_us,
        params.unslotted_wake_burst_count
    );
}

bool SlaveMacEngine::init(
    const RadioProfile& profile,
    NprDiagnostics& diagnostics,
    NprFrameCodec& codec,
    const uint8_t callsign_prefix[2],
    const char* const callsign_suffix,
    const uint32_t requested_ip_size,
    const uint32_t min_requested_ip_size,
    const uint64_t who_cadence_us,
    const uint64_t reassembly_timeout_us,
    const uint64_t unslotted_wake_interval_us,
    const uint8_t unslotted_wake_burst_count
) {
    if (callsign_prefix == nullptr || callsign_suffix == nullptr) {
        return false;
    }
    profile_ = &profile;
    diagnostics_ = &diagnostics;
    codec_ = &codec;
    frame_decoder_.bind_codec(codec_);
    tdma_sync_state_.init(profile);
    signaling_client_cache_.reset();

    who_cadence_us_ = who_cadence_us;
    client_timeout_us_ = who_cadence_us_ * 10u;
    unslotted_wake_interval_us_ = unslotted_wake_interval_us;
    unslotted_wake_burst_count_ = unslotted_wake_burst_count;
    requested_ip_size_ = requested_ip_size;
    min_requested_ip_size_ = min_requested_ip_size;
    callsign_prefix_[0] = callsign_prefix[0];
    callsign_prefix_[1] = callsign_prefix[1];
    std::snprintf(callsign_suffix_, sizeof(callsign_suffix_), "%s", callsign_suffix);

    for (auto& reassembly : ipv4_reassembly_) {
        reassembly = Ipv4Reassembly(reassembly_timeout_us);
        reassembly.reset();
    }
    tx_segmenter_.reset();
    ipv4_pending_segment_count_ = 0u;
    uplink_head_ = uplink_tail_ = uplink_count_ = 0u;
    downlink_head_ = downlink_tail_ = downlink_count_ = 0u;
    reset(0u);
    return true;
}

void SlaveMacEngine::reset(const uint64_t now_us) {
    if (profile_ != nullptr) {
        tdma_sync_state_.init(*profile_);
    }
    connection_fsm_.reset(now_us);
    signaling_client_cache_.reset();
    network_config_.clear();
    for (auto& reassembly : ipv4_reassembly_) {
        reassembly.reset();
    }
    tx_segmenter_.reset();
    ipv4_pending_segment_count_ = 0u;
    uplink_head_ = uplink_tail_ = uplink_count_ = 0u;
    downlink_head_ = downlink_tail_ = downlink_count_ = 0u;
    who_tx_pending_ = false;
    next_who_due_us_ = 0u;
    last_unslotted_connect_tx_us_ = now_us;
    next_wake_probe_us_ = 0u;
    wake_probe_budget_ = 0u;
    downlink_rssi_valid_ = false;
    downlink_rssi_ = 0u;
    uplink_demand_last_update_us_ = now_us;
    uplink_demand_ema_q8_ = 0u;
    advertised_uplink_buffer_state_ = 0u;
}

bool SlaveMacEngine::process_received_packet(
    const uint8_t* const packet,
    const size_t packet_size,
    const uint64_t packet_time_us,
    const bool local_rssi_valid,
    const uint8_t local_rssi,
    SlaveMacRxProcessResult* const out
) {
    if (out == nullptr || packet == nullptr || packet_size == 0u || diagnostics_ == nullptr) {
        return false;
    }
    *out = {};

    frames::DecodedFrame frame{};
    if (!frame_decoder_.decode(
            packet,
            packet_size,
            connection_fsm_.client_id(),
            connection_fsm_.connected(),
            &frame
        )) {
        return false;
    }

    if (frame.is_downlink) {
        tdma_sync_state_.on_downlink_tdma_byte(packet[0u], packet_time_us);
    }
    if (local_rssi_valid) {
        // Local RSSI is a per-transmitter observation.
        // Keep it only for concrete client IDs that were directly heard on-air.
        // Do not attach local RSSI to broadcast/master envelope rows.
        if (frame.source_client_id <= kMaxConnectedClientId) {
            signaling_client_cache_.update_local_rssi(frame.source_client_id, local_rssi, packet_time_us);
        }
        if (frame.is_downlink && frame.source_client_id == kBroadcastClientId) {
            downlink_rssi_valid_ = true;
            downlink_rssi_ = local_rssi;
        }
    }
    if (!frame.addressed_to_local && !frame.keep_for_observation) {
        diagnostics_->increment_filter_drop_address();
        return true;
    }

    switch (frame.kind) {
        case frames::FrameKind::TdmaAllocation:
            if (frame.is_downlink) {
                handle_tdma_allocation_frame(frame.decoded.data(), frame.decoded_size, packet_time_us);
            }
            break;
        case frames::FrameKind::Signaling: {
            frames::SignalingFrame signaling{};
            if (!signaling.decode(frame.decoded.data(), frame.decoded_size)) {
                break;
            }
            handle_signaling_frame(signaling, packet_time_us, frame.source_client_id, frame.is_downlink, out);
            break;
        }
        case frames::FrameKind::Ipv4:
            handle_ipv4_frame(
                frame.decoded.data(),
                frame.decoded_size,
                frame.is_downlink,
                frame.source_client_id,
                packet_time_us,
                out
            );
            break;
        case frames::FrameKind::NullFrame:
        case frames::FrameKind::Unsupported:
        case frames::FrameKind::Invalid:
            break;
    }

    return true;
}

void SlaveMacEngine::handle_tdma_allocation_frame(
    const uint8_t* const decoded,
    const size_t decoded_size,
    const uint64_t now_us
) {
    if (decoded == nullptr || decoded_size < 7 || diagnostics_ == nullptr) {
        return;
    }
    diagnostics_->increment_allocation_frame();

    frames::TdmaAllocationFrame frame{};
    if (!frame.decode(decoded, decoded_size)) {
        return;
    }

    bool saw_local_allocation = false;
    for (size_t i = 0u; i < frame.entry_count(); ++i) {
        const frames::TdmaAllocationEntry* const entry = frame.entry_at(i);
        if (entry == nullptr) {
            continue;
        }
        const bool is_target =
            (entry->client_id == connection_fsm_.client_id()) ||
            (!connection_fsm_.connected() && entry->client_id == kDiscoveryClientId);
        if (is_target && entry->slot_count > 0u) {
            saw_local_allocation = true;
            tdma_sync_state_.update_allocation(
                entry->offset_us,
                entry->slot_count,
                entry->multiframe_period_code,
                entry->multiframe_period_id,
                now_us
            );
        }
    }

    // Fresh allocation frame without local entry means we must stop slot TX immediately.
    if (!saw_local_allocation) {
        tdma_sync_state_.clear_allocation();
    }
}

void SlaveMacEngine::handle_signaling_frame(
    const frames::SignalingFrame& frame,
    const uint64_t now_us,
    const uint8_t source_client_id,
    const bool is_downlink,
    SlaveMacRxProcessResult* const out
) {
    if (diagnostics_ == nullptr || out == nullptr) {
        return;
    }

    for (size_t i = 0u; i < frame.element_count(); ++i) {
        const frames::SignalingElement* const elem = frame.element_at(i);
        if (elem == nullptr) {
            continue;
        }
        const uint8_t len = elem->length;
        const uint8_t* const data = elem->payload.data();

        if (elem->kind == frames::SignalingElementKind::End && len == 0u) {
            diagnostics_->increment_signaling_end();
            break;
        }

        if (elem->kind == frames::SignalingElementKind::Who) {
            diagnostics_->increment_signaling_who();
            if (elem->who_valid) {
                const frames::WhoPayload& who = elem->who;
                char who_callsign[17]{};
                (void)callsign_suffix_from_field(who.callsign_field.data(), who_callsign, sizeof(who_callsign));
                signaling_client_cache_.update_who(
                    source_client_id,
                    who.who_id,
                    who_callsign,
                    who.ip_start,
                    who.ip_size,
                    who.rssi,
                    who.ber,
                    who.timing_advance,
                    now_us
                );
                if (
                    is_downlink &&
                    connection_fsm_.connected() &&
                    (source_client_id == kBroadcastClientId) &&
                    (who.who_id == connection_fsm_.client_id())
                ) {
                    out->have_master_ta_feedback = true;
                    out->master_ta_feedback_us = who.timing_advance;
                }
            }
        } else if (elem->kind == frames::SignalingElementKind::ConnectReq) {
            diagnostics_->increment_signaling_connect_req();
        } else if (elem->kind == frames::SignalingElementKind::ConnectAck) {
            diagnostics_->increment_signaling_connect_ack();
            if (is_downlink && len >= 59u) {
                const uint8_t assigned_id = static_cast<uint8_t>(data[0] & npr::protocol::kClientIdMask);
                char ack_callsign[17]{};
                (void)callsign_suffix_from_field(data + 1u, ack_callsign, sizeof(ack_callsign));
                char ack_callsign_display[17]{};
                callsign_suffix_to_display(ack_callsign, ack_callsign_display, sizeof(ack_callsign_display));
                const bool match = callsign_identity_matches_field(callsign_prefix_, callsign_suffix_, data + 1u);
                if (assigned_id <= kMaxConnectedClientId && match) {
                    const auto cfg_apply = network_config_.apply_connect_ack_payload(data, len, now_us);
                    const bool netcfg_changed = cfg_apply.parsed && cfg_apply.changed;
                    const bool was_connected = connection_fsm_.connected();
                    const uint8_t previous_client_id = connection_fsm_.client_id();
                    connection_fsm_.on_connect_ack(assigned_id, now_us);
                    who_tx_pending_ = true;
                    next_who_due_us_ = now_us;
                    if (!was_connected || previous_client_id != assigned_id) {
                        PRF_LOG_INFO(
                            "npr mac: connect ACK matched, assigned client_id=0x%02X ip_start=%lu ip_size=%lu",
                            static_cast<unsigned>(assigned_id),
                            static_cast<unsigned long>(network_config_.ip_start),
                            static_cast<unsigned long>(network_config_.ip_size)
                        );
                    } else {
                        PRF_LOG_DEBUG(
                            "npr mac: connect ACK refresh assigned=0x%02X",
                            static_cast<unsigned>(assigned_id)
                        );
                    }
                    out->network_config_changed = netcfg_changed;
                } else {
                    PRF_LOG_DEBUG(
                        "npr mac: connect ACK observed assigned=0x%02X call='%s' match=%s",
                        static_cast<unsigned>(assigned_id),
                        ack_callsign_display,
                        match ? "yes" : "no"
                    );
                }
            }
        } else if (elem->kind == frames::SignalingElementKind::ConnectNack) {
            diagnostics_->increment_signaling_connect_nack();
            if (is_downlink && len >= 33u) {
                const uint8_t reason = data[16];
                char nack_callsign[17]{};
                (void)callsign_suffix_from_field(data, nack_callsign, sizeof(nack_callsign));
                char nack_callsign_display[17]{};
                callsign_suffix_to_display(nack_callsign, nack_callsign_display, sizeof(nack_callsign_display));
                const bool match = callsign_identity_matches_field(callsign_prefix_, callsign_suffix_, data);
                if (match) {
                    connection_fsm_.on_connect_nack(reason, now_us);
                    PRF_LOG_WARNING(
                        "npr mac: connect NACK matched, reason=0x%02X (%s)",
                        static_cast<unsigned>(reason),
                        frames::SignalingFrame::nack_reason_name(reason)
                    );
                } else {
                    PRF_LOG_DEBUG(
                        "npr mac: connect NACK observed reason=0x%02X(%s) call='%s' match=%s",
                        static_cast<unsigned>(reason),
                        frames::SignalingFrame::nack_reason_name(reason),
                        nack_callsign_display,
                        match ? "yes" : "no"
                    );
                }
            }
        } else if (elem->kind == frames::SignalingElementKind::DisconnectReq) {
            diagnostics_->increment_signaling_disconnect_req();
            const bool match =
                is_downlink &&
                source_client_id == kBroadcastClientId &&
                len >= 17u &&
                callsign_identity_matches_field(callsign_prefix_, callsign_suffix_, data + 1u) &&
                ((data[0u] & npr::protocol::kClientIdMask) == connection_fsm_.client_id());
            if (match) {
                connection_fsm_.on_disconnect_request(now_us);
                tdma_sync_state_.clear_allocation();
                network_config_.clear();
                who_tx_pending_ = false;
                next_who_due_us_ = 0u;
                tx_segmenter_.reset();
                ipv4_pending_segment_count_ = 0u;
                uplink_head_ = uplink_tail_ = uplink_count_ = 0u;
                downlink_head_ = downlink_tail_ = downlink_count_ = 0u;
                PRF_LOG_INFO("npr mac: disconnect request observed from master");
                out->network_config_changed = true;
            }
        } else if (elem->kind == frames::SignalingElementKind::DisconnectAck) {
            diagnostics_->increment_signaling_disconnect_ack();
            const bool match =
                is_downlink &&
                source_client_id == kBroadcastClientId &&
                len >= 17u &&
                callsign_identity_matches_field(callsign_prefix_, callsign_suffix_, data + 1u) &&
                ((data[0u] & npr::protocol::kClientIdMask) == connection_fsm_.client_id());
            if (match) {
                connection_fsm_.on_disconnect_ack(now_us);
                tdma_sync_state_.clear_allocation();
                network_config_.clear();
                who_tx_pending_ = false;
                next_who_due_us_ = 0u;
                tx_segmenter_.reset();
                ipv4_pending_segment_count_ = 0u;
                uplink_head_ = uplink_tail_ = uplink_count_ = 0u;
                downlink_head_ = downlink_tail_ = downlink_count_ = 0u;
                PRF_LOG_INFO("npr mac: disconnect ACK matched, link reset to discovery");
                out->network_config_changed = true;
            }
        }
    }
}

void SlaveMacEngine::handle_ipv4_frame(
    const uint8_t* const decoded,
    const size_t decoded_size,
    const bool is_downlink,
    const uint8_t source_client_id,
    const uint64_t now_us,
    SlaveMacRxProcessResult* const out
) {
    if (decoded == nullptr || decoded_size < 4u || !is_downlink || out == nullptr) {
        return;
    }
    frames::Ipv4SegmentView segment{};
    if (!frames::Ipv4Frame::decode(decoded, decoded_size, &segment)) {
        return;
    }
    if (diagnostics_ != nullptr) {
        diagnostics_->increment_rx_ipv4_segment();
        diagnostics_->increment_rx_ipv4_segment_index(protocol::segmenter::segment_counter(segment.segmenter));
        if (protocol::segmenter::last_segment(segment.segmenter)) {
            diagnostics_->increment_rx_ipv4_last_segment();
        }
    }
    const size_t reassembly_index = protocol::reassembly_index_for_client_id(source_client_id);
    auto& reassembly = ipv4_reassembly_[reassembly_index];
    std::array<uint8_t, kMaxIpv4DatagramBytes> packet{};
    const Ipv4ReassemblyResult result = reassembly.ingest(
        segment.segmenter,
        segment.payload,
        segment.payload_size,
        now_us,
        packet.data(),
        packet.size()
    );
    if (diagnostics_ != nullptr) {
        if (result.accepted) {
            diagnostics_->increment_reassembly_accept_segment();
        }
        switch (result.drop_reason) {
            case Ipv4ReassemblyDropReason::GapOrCounterMismatch:
                diagnostics_->increment_reassembly_drop_gap();
                if (result.had_active_context) {
                    diagnostics_->increment_reassembly_drop_gap_active_ctx();
                } else {
                    diagnostics_->increment_reassembly_drop_gap_empty_ctx();
                }
                break;
            case Ipv4ReassemblyDropReason::Overflow:
                diagnostics_->increment_reassembly_drop_overflow();
                break;
            case Ipv4ReassemblyDropReason::MalformedIpv4:
                diagnostics_->increment_reassembly_drop_malformed();
                break;
            case Ipv4ReassemblyDropReason::OutputTooSmall:
                diagnostics_->increment_reassembly_drop_output_small();
                break;
            case Ipv4ReassemblyDropReason::Timeout:
                diagnostics_->increment_reassembly_drop_timeout();
                break;
            case Ipv4ReassemblyDropReason::None:
                break;
        }
    }
    if (!result.packet_completed) {
        return;
    }
    if (diagnostics_ != nullptr) {
        diagnostics_->increment_reassembly_complete();
    }
    if (result.packet_size == 0u || result.packet_size > packet.size()) {
        return;
    }
    if (downlink_count_ >= downlink_queue_.size()) {
        return;
    }
    auto& item = downlink_queue_[downlink_tail_];
    item.size = static_cast<uint16_t>(result.packet_size);
    std::memcpy(item.bytes.data(), packet.data(), result.packet_size);
    downlink_tail_ = ring_next<kDownlinkQueueDepth>(downlink_tail_);
    ++downlink_count_;
}

void SlaveMacEngine::periodic(const uint64_t now_us, uint32_t* const out_reassembly_timeout_drops) {
    if (out_reassembly_timeout_drops != nullptr) {
        *out_reassembly_timeout_drops = 0u;
    }

    uint32_t reassembly_timeout_drops = 0u;
    for (auto& reassembly : ipv4_reassembly_) {
        reassembly.expire(now_us, &reassembly_timeout_drops);
    }
    if (out_reassembly_timeout_drops != nullptr) {
        *out_reassembly_timeout_drops = reassembly_timeout_drops;
    }

    connection_fsm_.periodic(now_us);
    if (connection_fsm_.connected()) {
        if (next_who_due_us_ == 0u) {
            next_who_due_us_ = now_us + who_cadence_us_;
        }
        if (now_us >= next_who_due_us_) {
            who_tx_pending_ = true;
        }
    } else {
        who_tx_pending_ = false;
        next_who_due_us_ = 0u;
    }
}

void SlaveMacEngine::tick(const SlaveMacTickInput& input, SlaveMacTickPlan* const out_plan) {
    if (out_plan == nullptr) {
        return;
    }
    *out_plan = {};
    periodic(input.now_us, &out_plan->reassembly_timeout_drops);

    if (input.radio_rx_only) {
        wake_probe_budget_ = 0u;
        next_wake_probe_us_ = 0u;
        if (input.slot_alarm_armed) {
            out_plan->slot_alarm_action = SlaveMacSlotAlarmAction::Clear;
        }
        return;
    }

    const bool sync_ok = sync_valid(input.now_us);
    const bool alloc_ok = allocation_valid(input.now_us);
    if (sync_ok && alloc_ok) {
        wake_probe_budget_ = 0u;
        next_wake_probe_us_ = 0u;

        if (input.sync_tx_stale_limit_us > 0u && sync_age_us(input.now_us) > input.sync_tx_stale_limit_us) {
            if (input.slot_alarm_armed) {
                out_plan->slot_alarm_action = SlaveMacSlotAlarmAction::Clear;
            }
            return;
        }

        if (!should_transmit_in_allocated_slot(input.now_us)) {
            if (input.slot_alarm_armed) {
                out_plan->slot_alarm_action = SlaveMacSlotAlarmAction::Clear;
            }
            return;
        }

        if (!input.slot_alarm_armed) {
            uint64_t tx_start_us = 0u;
            const uint64_t scheduling_reference_us = input.now_us + input.tx_prep_advance_us;
            if (next_slot_start_us(scheduling_reference_us, &tx_start_us)) {
                out_plan->slot_alarm_action = SlaveMacSlotAlarmAction::Arm;
                out_plan->slot_target_time_us = tx_start_us;
                out_plan->slot_alarm_time_us = (tx_start_us > input.tx_prep_advance_us)
                    ? (tx_start_us - input.tx_prep_advance_us)
                    : tx_start_us;
            }
        }
        return;
    }

    if (input.slot_alarm_armed) {
        out_plan->slot_alarm_action = SlaveMacSlotAlarmAction::Clear;
    }

    if (connected()) {
        wake_probe_budget_ = 0u;
        next_wake_probe_us_ = 0u;
        return;
    }

    if (should_send_disconnect_req(input.now_us)) {
        if ((input.now_us - last_unslotted_connect_tx_us_) >= unslotted_wake_interval_us_) {
            out_plan->unslotted_action = SlaveMacUnslottedConnectAction::DisconnectReq;
        }
        return;
    }

    if (should_send_connect_req(input.now_us)) {
        if ((input.now_us - last_unslotted_connect_tx_us_) >= unslotted_wake_interval_us_) {
            out_plan->unslotted_action = SlaveMacUnslottedConnectAction::ConnectReq;
        }
        return;
    }

    if (wake_probe_budget_ == 0u || input.now_us < next_wake_probe_us_) {
        return;
    }
    if ((input.now_us - last_unslotted_connect_tx_us_) < unslotted_wake_interval_us_) {
        return;
    }
    out_plan->unslotted_action = SlaveMacUnslottedConnectAction::WakeProbe;
}

void SlaveMacEngine::log_signaling_stats_periodic(const uint64_t now_us) {
    signaling_client_cache_.prune_stale(now_us, client_timeout_us_);
    signaling_client_cache_.log_periodic(now_us);
}

bool SlaveMacEngine::should_transmit_in_allocated_slot(const uint64_t now_us) const {
    if (connection_fsm_.connected()) {
        // NPR section 5.6: connected clients must send at least one frame in each allocated slot.
        return true;
    }
    return connection_fsm_.should_send_connect_req(now_us);
}

uint8_t SlaveMacEngine::instantaneous_uplink_buffer_state(const uint64_t now_us) const {
    return compute_uplink_buffer_state(
        connection_fsm_.should_send_connect_req(now_us),
        who_pending(),
        queued_ipv4_pending_frames()
    );
}

void SlaveMacEngine::update_advertised_uplink_buffer_state(const uint64_t now_us) {
    const uint8_t instant = instantaneous_uplink_buffer_state(now_us);
    const uint32_t instant_q8 = static_cast<uint32_t>(instant) << 8u;

    if (uplink_demand_last_update_us_ == 0u) {
        uplink_demand_last_update_us_ = now_us;
        uplink_demand_ema_q8_ = instant_q8;
        advertised_uplink_buffer_state_ = instant;
        return;
    }

    const uint64_t elapsed_us =
        (now_us >= uplink_demand_last_update_us_) ? (now_us - uplink_demand_last_update_us_) : 0ull;
    uplink_demand_last_update_us_ = now_us;

    // Fast attack, slow decay:
    // - demand increases are applied immediately to react quickly to new bursts,
    // - demand decreases use 1st-order decay with 10s time constant to keep
    //   allocation briefly elevated after traffic stops.
    if (instant_q8 >= uplink_demand_ema_q8_) {
        uplink_demand_ema_q8_ = instant_q8;
    } else if (elapsed_us > 0u) {
        const uint32_t diff_q8 = uplink_demand_ema_q8_ - instant_q8;
        uint32_t decay_q8 = static_cast<uint32_t>(
            (static_cast<uint64_t>(diff_q8) * elapsed_us) / kUplinkDemandDecayTauUs
        );
        if (decay_q8 == 0u) {
            decay_q8 = 1u;
        }
        if (decay_q8 >= diff_q8) {
            uplink_demand_ema_q8_ = instant_q8;
        } else {
            uplink_demand_ema_q8_ -= decay_q8;
        }
    }

    uint8_t smooth = clamp_uplink_buffer_state(static_cast<uint16_t>((uplink_demand_ema_q8_ + 255u) >> 8u));
    if (smooth < instant) {
        smooth = instant;
    }
    advertised_uplink_buffer_state_ = smooth;
}

uint8_t SlaveMacEngine::advertised_uplink_buffer_state(const uint64_t now_us) {
    update_advertised_uplink_buffer_state(now_us);
    return advertised_uplink_buffer_state_;
}

bool SlaveMacEngine::plan_unslotted_connect_request(
    const uint8_t uplink_buffer_state,
    const bool top_flag,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (codec_ == nullptr || out_frame == nullptr || out_size == nullptr) {
        return false;
    }
    ConnectRequestBuildInput connect{};
    connect.client_id = connection_fsm_.client_id();
    connect.callsign_prefix = callsign_prefix_;
    connect.callsign_suffix = callsign_suffix_;
    connect.requested_ip_size = requested_ip_size_;
    connect.min_requested_ip_size = min_requested_ip_size_;
    connect.top_flag = top_flag;
    connect.uplink_buffer_state = uplink_buffer_state;
    return uplink_frame_planner_.build_connect_request(*codec_, connect, out_frame, out_capacity, out_size);
}

bool SlaveMacEngine::plan_unslotted_disconnect_request(
    const uint8_t uplink_buffer_state,
    const bool top_flag,
    uint8_t* const out_frame,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (codec_ == nullptr || out_frame == nullptr || out_size == nullptr) {
        return false;
    }
    frames::SignalingDisconnectRequestEncodeInput input{};
    input.identity.client_id = connection_fsm_.client_id();
    input.identity.callsign_prefix = callsign_prefix_;
    input.identity.callsign_suffix = callsign_suffix_;
    input.top_flag = top_flag;
    input.uplink_buffer_state = uplink_buffer_state;
    return frames::SignalingFrame::encode(*codec_, input, out_frame, out_capacity, out_size);
}

bool SlaveMacEngine::plan_unslotted_connect_frame(
    const uint64_t now_us,
    const SlaveMacUnslottedConnectAction action,
    SlaveMacUnslottedConnectTxPlan* const out
) {
    if (out == nullptr) {
        return false;
    }
    *out = {};
    if (action == SlaveMacUnslottedConnectAction::None) {
        return true;
    }
    out->action = action;
    const uint8_t uplink_buffer_state = advertised_uplink_buffer_state(now_us);
    if (action == SlaveMacUnslottedConnectAction::DisconnectReq) {
        out->kind = SlotTxFrameKind::Disconnect;
        return plan_unslotted_disconnect_request(
            uplink_buffer_state,
            true,
            out->frame.data(),
            out->frame.size(),
            &out->frame_size
        );
    }
    out->kind = SlotTxFrameKind::ConnectReq;
    return plan_unslotted_connect_request(
        uplink_buffer_state,
        true,
        out->frame.data(),
        out->frame.size(),
        &out->frame_size
    );
}

bool SlaveMacEngine::plan_slot_frame(const SlaveMacSlotPlanInput& in, SlaveMacSlotPlanResult* const out) {
    if (codec_ == nullptr || out == nullptr) {
        return false;
    }
    if (in.allow_ipv4 && !tx_segmenter_.active() && uplink_count_ > 0u) {
        const auto& item = uplink_queue_[uplink_head_];
        const bool started = tx_segmenter_.start_session(item.bytes.data(), item.size);
        if (started) {
            uplink_head_ = ring_next<kUplinkQueueDepth>(uplink_head_);
            --uplink_count_;
        }
    }

    const bool ipv4_active = tx_segmenter_.active();
    Ipv4SegmentView segment{};
    bool segment_ready = false;
    if (ipv4_active && in.allow_ipv4) {
        segment_ready = tx_segmenter_.next_segment(&segment);
    }

    SlotPlanInput plan{};
    plan.connected = connection_fsm_.connected();
    plan.connect_req_pending = connection_fsm_.should_send_connect_req(in.now_us);
    plan.who_pending = who_pending();
    plan.ipv4_available = in.allow_ipv4 && (ipv4_active || (uplink_count_ > 0u));
    plan.ipv4_segment_ready = segment_ready;
    plan.ipv4_segment.segmenter = segment.segmenter;
    plan.ipv4_segment.payload = segment.payload;
    plan.ipv4_segment.payload_size = segment.payload_size;

    plan.top_flag = in.top_flag;
    plan.client_id = connection_fsm_.client_id();
    plan.uplink_buffer_state = advertised_uplink_buffer_state(in.now_us);
    plan.callsign_prefix = callsign_prefix_;
    plan.callsign_suffix = callsign_suffix_;

    plan.requested_ip_size = requested_ip_size_;
    plan.min_requested_ip_size = min_requested_ip_size_;
    plan.network_config = &network_config_;
    plan.downlink_rssi_valid = downlink_rssi_valid_;
    plan.downlink_rssi = downlink_rssi_;

    plan.slot_budget = in.slot_budget;
    plan.now_us = in.now_us;
    plan.slot_tx_safety_us = in.slot_tx_safety_us;
    plan.estimated_ipv4_tx_us = in.estimated_ipv4_tx_us;
    plan.estimated_signaling_tx_us = in.estimated_signaling_tx_us;
    plan.estimated_null_tx_us = in.estimated_null_tx_us;

    SlotPlanResult tx_result{};
    if (!uplink_frame_planner_.plan_slot_frame(*codec_, plan, &tx_result)) {
        return false;
    }

    out->frame_size = tx_result.frame_size;
    out->kind = tx_result.kind;
    out->frame = tx_result.frame;
    switch (tx_result.status) {
        case SlotPlanStatus::NoFrame:
            out->status = SlaveMacSlotPlanStatus::NoFrame;
            break;
        case SlotPlanStatus::FrameReady:
            out->status = SlaveMacSlotPlanStatus::FrameReady;
            break;
        case SlotPlanStatus::BuildFailed:
            out->status = SlaveMacSlotPlanStatus::BuildFailed;
            break;
    }
    return true;
}

bool SlaveMacEngine::plan_slot_burst_frame(
    const SlaveMacSlotBurstPlanInput& in,
    SlaveMacSlotBurstPlanResult* const out
) {
    if (out == nullptr) {
        return false;
    }
    *out = {};

    if (in.slot_budget.slot_budget_us > 0u && in.now_us >= in.slot_budget.slot_end_us()) {
        return true;
    }

    SlaveMacSlotPlanInput plan_in{};
    plan_in.top_flag = (in.sent_in_slot == 0u) ? in.slot_top_flag : false;
    plan_in.now_us = in.now_us;
    plan_in.slot_budget = in.slot_budget;
    plan_in.slot_tx_safety_us = in.slot_tx_safety_us;
    plan_in.estimated_ipv4_tx_us = in.estimated_ipv4_tx_us;
    plan_in.estimated_signaling_tx_us = in.estimated_signaling_tx_us;
    plan_in.estimated_null_tx_us = in.estimated_null_tx_us;
    plan_in.allow_ipv4 = in.allow_ipv4;

    SlaveMacSlotPlanResult plan_out{};
    if (!plan_slot_frame(plan_in, &plan_out)) {
        out->status = SlaveMacSlotBurstPlanStatus::BuildFailed;
        return true;
    }

    switch (plan_out.status) {
        case SlaveMacSlotPlanStatus::NoFrame:
            out->status = SlaveMacSlotBurstPlanStatus::NoFrame;
            break;
        case SlaveMacSlotPlanStatus::BuildFailed:
            out->status = SlaveMacSlotBurstPlanStatus::BuildFailed;
            break;
        case SlaveMacSlotPlanStatus::FrameReady:
            if (plan_out.kind == SlotTxFrameKind::None || plan_out.frame_size == 0u) {
                out->status = SlaveMacSlotBurstPlanStatus::NoFrame;
                break;
            }
            out->status = SlaveMacSlotBurstPlanStatus::FrameReady;
            out->kind = plan_out.kind;
            out->frame = plan_out.frame;
            out->frame_size = plan_out.frame_size;
            out->estimated_tx_us = estimated_tx_for_kind(
                out->kind,
                in.estimated_ipv4_tx_us,
                in.estimated_signaling_tx_us,
                in.estimated_null_tx_us
            );
            // Only IPv4 payload frames should continue as slot burst payload fill.
            out->continue_burst_after_success = (out->kind == SlotTxFrameKind::Ipv4);
            break;
    }
    return true;
}

SlaveMacSlotBurstPlanAction SlaveMacEngine::on_slot_burst_plan_result(const SlaveMacSlotBurstPlanResult& plan) {
    if (plan.status == SlaveMacSlotBurstPlanStatus::BuildFailed) {
        on_tx_failure();
        return SlaveMacSlotBurstPlanAction::Stop;
    }
    if (
        plan.status != SlaveMacSlotBurstPlanStatus::FrameReady ||
        plan.kind == SlotTxFrameKind::None ||
        plan.frame_size == 0u
    ) {
        return SlaveMacSlotBurstPlanAction::Stop;
    }
    return SlaveMacSlotBurstPlanAction::Transmit;
}

bool SlaveMacEngine::should_continue_slot_burst(
    const uint32_t sent_in_slot,
    const uint64_t now_us,
    const SlotTxTimeBudget& slot_budget
) const {
    if (sent_in_slot >= kMaxFramesPerSlotBurst) {
        return false;
    }
    if (slot_budget.slot_budget_us > 0u && now_us >= slot_budget.slot_end_us()) {
        return false;
    }
    return true;
}

bool SlaveMacEngine::on_slot_burst_tx_result(const SlaveMacSlotBurstTxFeedback& feedback) {
    if (!feedback.tx_success) {
        on_tx_failure();
        PRF_LOG_WARNING(
            "npr mac: slot tx failed kind=%u mode=slot",
            static_cast<unsigned>(feedback.kind)
        );
        return false;
    }

    const uint64_t tx_elapsed_us =
        (feedback.tx_done_us >= feedback.tx_start_us) ? (feedback.tx_done_us - feedback.tx_start_us) : 0u;
    if (feedback.slot_budget.valid() && feedback.tx_done_us > feedback.slot_budget.slot_end_us()) {
        const uint64_t over_us = feedback.tx_done_us - feedback.slot_budget.slot_end_us();
        if (over_us >= 200u) {
            PRF_LOG_WARNING(
                "npr mac: slot overrun kind=%u over=%lluus elapsed=%lluus est=%luus",
                static_cast<unsigned>(feedback.kind),
                static_cast<unsigned long long>(over_us),
                static_cast<unsigned long long>(tx_elapsed_us),
                static_cast<unsigned long>(feedback.estimated_tx_us)
            );
        }
        on_tx_success(feedback.kind, feedback.tx_start_us);
        return false;
    }

    on_tx_success(feedback.kind, feedback.tx_start_us);
    return feedback.continue_burst_after_success;
}

void SlaveMacEngine::on_tx_success(const SlotTxFrameKind kind, const uint64_t now_us) {
    if (diagnostics_ == nullptr) {
        return;
    }
    diagnostics_->increment_slot_tx_success();
    switch (kind) {
        case SlotTxFrameKind::ConnectReq:
            diagnostics_->increment_tx_connect_req();
            connection_fsm_.mark_connect_req_sent(now_us);
            break;
        case SlotTxFrameKind::Disconnect:
            connection_fsm_.mark_disconnect_req_sent(now_us);
            break;
        case SlotTxFrameKind::Ipv4:
            (void)tx_segmenter_.mark_segment_sent();
            if (ipv4_pending_segment_count_ > 0u) {
                --ipv4_pending_segment_count_;
            }
            diagnostics_->increment_tx_ipv4_segment();
            break;
        case SlotTxFrameKind::Who:
            diagnostics_->increment_tx_who();
            who_tx_pending_ = false;
            next_who_due_us_ = now_us + who_cadence_us_;
            break;
        case SlotTxFrameKind::NullFrame:
            diagnostics_->increment_tx_null();
            break;
        case SlotTxFrameKind::None:
            break;
    }
}

void SlaveMacEngine::on_tx_failure() {
    if (diagnostics_ != nullptr) {
        diagnostics_->increment_slot_tx_failure();
    }
}

void SlaveMacEngine::on_unslotted_connect_tx_result(
    const SlaveMacUnslottedConnectAction action,
    const bool sent,
    const uint64_t now_us
) {
    if (action == SlaveMacUnslottedConnectAction::None || !sent) {
        return;
    }
    last_unslotted_connect_tx_us_ = now_us;
    next_wake_probe_us_ = now_us + unslotted_wake_interval_us_;
    if (action == SlaveMacUnslottedConnectAction::ConnectReq) {
        wake_probe_budget_ = unslotted_wake_burst_count_;
        return;
    }
    if (action == SlaveMacUnslottedConnectAction::DisconnectReq) {
        connection_fsm_.mark_disconnect_req_sent(now_us);
        return;
    }
    if (action == SlaveMacUnslottedConnectAction::WakeProbe && wake_probe_budget_ > 0u) {
        --wake_probe_budget_;
    }
}

void SlaveMacEngine::request_disconnect(const uint64_t now_us) {
    connection_fsm_.request_disconnect(now_us);
    who_tx_pending_ = false;
    next_who_due_us_ = 0u;
}

bool SlaveMacEngine::network_config_snapshot(NprNetworkConfig* const out) const {
    if (out == nullptr) {
        return false;
    }
    *out = network_config_;
    out->valid = network_config_.valid && connection_fsm_.connected();
    return out->valid;
}

size_t SlaveMacEngine::who_cache_snapshot(
    SignalingWhoEntry* const out_entries,
    const size_t max_entries
) const {
    return signaling_client_cache_.snapshot(out_entries, max_entries);
}

bool SlaveMacEngine::enqueue_ipv4_uplink_packet(const uint8_t* const packet, const size_t packet_size) {
    if (packet == nullptr || packet_size == 0u || packet_size > kMaxIpv4DatagramBytes) {
        return false;
    }
    if (uplink_count_ >= uplink_queue_.size()) {
        return false;
    }
    const uint8_t segment_count = Ipv4Segmenter::segment_count_for_size(packet_size);
    if (segment_count == 0u) {
        return false;
    }
    auto& item = uplink_queue_[uplink_tail_];
    item.size = static_cast<uint16_t>(packet_size);
    std::memcpy(item.bytes.data(), packet, packet_size);
    uplink_tail_ = ring_next<kUplinkQueueDepth>(uplink_tail_);
    ++uplink_count_;
    ipv4_pending_segment_count_ = static_cast<uint16_t>(ipv4_pending_segment_count_ + segment_count);
    return true;
}

bool SlaveMacEngine::peek_ipv4_downlink_packet(
    uint8_t* const out,
    const size_t out_capacity,
    size_t* const out_size
) const {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (out == nullptr || out_size == nullptr || downlink_count_ == 0u) {
        return false;
    }
    const auto& item = downlink_queue_[downlink_head_];
    const size_t payload_size = static_cast<size_t>(item.size);
    if (payload_size == 0u || payload_size > out_capacity || payload_size > kMaxIpv4DatagramBytes) {
        return false;
    }
    std::memcpy(out, item.bytes.data(), payload_size);
    *out_size = payload_size;
    return true;
}

bool SlaveMacEngine::consume_ipv4_downlink_packet() {
    if (downlink_count_ == 0u) {
        return false;
    }
    downlink_head_ = ring_next<kDownlinkQueueDepth>(downlink_head_);
    --downlink_count_;
    return true;
}

uint8_t SlaveMacEngine::queued_ipv4_pending_frames() const {
    return clamp_uplink_buffer_state(ipv4_pending_segment_count_);
}

}  // namespace npr::rf
