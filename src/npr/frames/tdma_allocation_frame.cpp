#include "npr/frames/tdma_allocation_frame.hpp"

#include "npr/protocol.hpp"

namespace npr::rf::frames {

bool TdmaAllocationFrame::decode(const uint8_t* const decoded, const size_t decoded_size) {
    entry_count_ = 0u;
    has_end_marker_ = false;
    if (decoded == nullptr || decoded_size < 7u) {
        return false;
    }

    size_t pos = 2u;
    while ((pos + 4u) < decoded_size) {
        const uint8_t entry_id = decoded[pos];
        if (entry_id == npr::protocol::signaling_type::kEnd) {
            has_end_marker_ = true;
            break;
        }

        if (entry_count_ < entries_.size()) {
            TdmaAllocationEntry entry{};
            entry.client_id = entry_id;
            const uint16_t offset_ticks = static_cast<uint16_t>(decoded[pos + 1u] | (decoded[pos + 2u] << 8u));
            entry.offset_us = static_cast<uint32_t>(offset_ticks) * 10u;
            entry.slot_count = static_cast<uint8_t>(decoded[pos + 3u] & 0x0Fu);
            entry.multiframe_period_code = static_cast<uint8_t>((decoded[pos + 4u] >> 4u) & 0x0Fu);
            entry.multiframe_period_id = static_cast<uint8_t>(decoded[pos + 4u] & 0x0Fu);
            entries_[entry_count_] = entry;
            ++entry_count_;
        }
        pos += 5u;
    }
    if (!has_end_marker_ && pos < decoded_size && decoded[pos] == npr::protocol::signaling_type::kEnd) {
        has_end_marker_ = true;
    }
    return true;
}

const TdmaAllocationEntry* TdmaAllocationFrame::entry_at(const size_t index) const {
    if (index >= entry_count_) {
        return nullptr;
    }
    return &entries_[index];
}

bool TdmaAllocationFrame::encode(
    const TdmaAllocationEntry* const entries,
    const size_t entry_count,
    uint8_t* const out_decoded,
    const size_t out_capacity,
    size_t* const out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (entries == nullptr || out_decoded == nullptr || out_size == nullptr || out_capacity < 4u) {
        return false;
    }
    const size_t needed = 2u + (entry_count * 5u) + 1u;
    if (needed > out_capacity) {
        return false;
    }

    out_decoded[0u] = npr::protocol::kBroadcastClientId;
    out_decoded[1u] = npr::protocol::proto_id::kTdmaAllocation;
    size_t pos = 2u;
    for (size_t i = 0u; i < entry_count; ++i) {
        const TdmaAllocationEntry& e = entries[i];
        const uint16_t offset_ticks = static_cast<uint16_t>(e.offset_us / 10u);
        out_decoded[pos + 0u] = e.client_id;
        out_decoded[pos + 1u] = static_cast<uint8_t>(offset_ticks & 0xFFu);
        out_decoded[pos + 2u] = static_cast<uint8_t>((offset_ticks >> 8u) & 0xFFu);
        out_decoded[pos + 3u] = static_cast<uint8_t>(e.slot_count & 0x0Fu);
        out_decoded[pos + 4u] = static_cast<uint8_t>(((e.multiframe_period_code & 0x0Fu) << 4u) | (e.multiframe_period_id & 0x0Fu));
        pos += 5u;
    }
    out_decoded[pos++] = npr::protocol::signaling_type::kEnd;
    *out_size = pos;
    return true;
}

}  // namespace npr::rf::frames
