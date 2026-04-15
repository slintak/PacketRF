#include "npr/ipv4/ipv4_reassembly.hpp"

#include <algorithm>
#include <cstring>

namespace npr::rf {

Ipv4Reassembly::Ipv4Reassembly(const uint64_t timeout_us)
    : timeout_us_(timeout_us) {}

void Ipv4Reassembly::reset() {
    for (auto& ctx : contexts_) {
        ctx = {};
    }
}

bool Ipv4Reassembly::context_timed_out(const Context& ctx, const uint64_t now_us) const {
    if (!ctx.active) {
        return false;
    }
    // Packet timestamps from radio path are expected to be monotonic, but occasional
    // sync/clock regressions can happen between consecutive segments. Do not treat a
    // backward timestamp delta as timeout (unsigned underflow would clear active context).
    if (now_us < ctx.last_update_us) {
        return false;
    }
    return (now_us - ctx.last_update_us) > timeout_us_;
}

void Ipv4Reassembly::expire(const uint64_t now_us, uint32_t* const timeout_drop_counter) {
    for (auto& ctx : contexts_) {
        if (!context_timed_out(ctx, now_us)) {
            continue;
        }
        ctx = {};
        if (timeout_drop_counter != nullptr) {
            ++(*timeout_drop_counter);
        }
    }
}

Ipv4Reassembly::Context* Ipv4Reassembly::find_context_by_packet_counter(const uint8_t packet_counter) {
    for (auto& ctx : contexts_) {
        if (ctx.active && ctx.packet_counter == packet_counter) {
            return &ctx;
        }
    }
    return nullptr;
}

Ipv4Reassembly::Context* Ipv4Reassembly::find_free_or_oldest_context() {
    for (auto& ctx : contexts_) {
        if (!ctx.active) {
            return &ctx;
        }
    }
    Context* oldest = &contexts_[0];
    for (size_t i = 1u; i < contexts_.size(); ++i) {
        if (contexts_[i].last_update_us < oldest->last_update_us) {
            oldest = &contexts_[i];
        }
    }
    return oldest;
}

bool Ipv4Reassembly::parse_ipv4_total_length(
    const uint8_t* const packet,
    const size_t packet_size,
    size_t* const out_total_length
) {
    if (packet == nullptr || out_total_length == nullptr || packet_size < 20u) {
        return false;
    }
    const uint8_t version_ihl = packet[0];
    const uint8_t version = static_cast<uint8_t>((version_ihl >> 4) & 0x0Fu);
    const size_t ihl_bytes = static_cast<size_t>(version_ihl & 0x0Fu) * 4u;
    if (version != 4u || ihl_bytes < 20u || ihl_bytes > packet_size) {
        return false;
    }
    const size_t total_length = static_cast<size_t>((static_cast<uint16_t>(packet[2]) << 8u) | packet[3]);
    if (total_length < ihl_bytes || total_length > packet_size) {
        return false;
    }
    *out_total_length = total_length;
    return true;
}

Ipv4ReassemblyResult Ipv4Reassembly::ingest(
    const uint8_t segmenter_byte,
    const uint8_t* const payload,
    const size_t payload_size,
    const uint64_t now_us,
    uint8_t* const out_packet,
    const size_t out_capacity
) {
    Ipv4ReassemblyResult result{};
    if (payload == nullptr || payload_size == 0u || payload_size > protocol::segmenter::kMaxSegmentPayloadBytes) {
        result.drop_reason = Ipv4ReassemblyDropReason::MalformedIpv4;
        return result;
    }

    for (auto& ctx : contexts_) {
        if (context_timed_out(ctx, now_us)) {
            ctx = {};
        }
    }

    const uint8_t packet_counter = protocol::segmenter::packet_counter(segmenter_byte);
    const uint8_t segment_counter = protocol::segmenter::segment_counter(segmenter_byte);
    const bool is_last = protocol::segmenter::last_segment(segmenter_byte);
    Context* ctx = nullptr;

    if (segment_counter == 0u) {
        ctx = find_context_by_packet_counter(packet_counter);
        if (ctx == nullptr) {
            ctx = find_free_or_oldest_context();
        }
        if (ctx == nullptr) {
            result.drop_reason = Ipv4ReassemblyDropReason::Overflow;
            return result;
        }
        *ctx = {};
        ctx->active = true;
        ctx->packet_counter = packet_counter;
        ctx->expected_segment_counter = 1u;
        ctx->size = payload_size;
        ctx->last_update_us = now_us;
        std::memcpy(ctx->buffer, payload, payload_size);
        result.accepted = true;
    } else {
        ctx = find_context_by_packet_counter(packet_counter);
        if (
            ctx == nullptr ||
            !ctx->active ||
            segment_counter != ctx->expected_segment_counter
        ) {
            if (ctx != nullptr && ctx->active) {
                result.had_active_context = true;
            }
            if (ctx != nullptr) {
                *ctx = {};
            }
            result.drop_reason = Ipv4ReassemblyDropReason::GapOrCounterMismatch;
            return result;
        }

        if ((ctx->size + payload_size) > protocol::segmenter::kMaxPacketBytes) {
            *ctx = {};
            result.drop_reason = Ipv4ReassemblyDropReason::Overflow;
            return result;
        }

        std::memcpy(ctx->buffer + ctx->size, payload, payload_size);
        ctx->size += payload_size;
        ctx->expected_segment_counter = static_cast<uint8_t>((ctx->expected_segment_counter + 1u) & 0x07u);
        ctx->last_update_us = now_us;
        result.accepted = true;
    }

    if (!is_last) {
        return result;
    }

    size_t total_length = 0u;
    if (ctx == nullptr || !parse_ipv4_total_length(ctx->buffer, ctx->size, &total_length)) {
        if (ctx != nullptr) {
            *ctx = {};
        }
        result.accepted = false;
        result.drop_reason = Ipv4ReassemblyDropReason::MalformedIpv4;
        return result;
    }
    if (total_length > out_capacity || out_packet == nullptr) {
        *ctx = {};
        result.accepted = false;
        result.drop_reason = Ipv4ReassemblyDropReason::OutputTooSmall;
        return result;
    }

    std::memcpy(out_packet, ctx->buffer, total_length);
    *ctx = {};
    result.packet_completed = true;
    result.packet_size = total_length;
    result.drop_reason = Ipv4ReassemblyDropReason::None;
    return result;
}

}  // namespace npr::rf
