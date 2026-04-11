#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace npr::rf::frames {

/// One TDMA allocation tuple parsed from allocation payload.
struct TdmaAllocationEntry final {
    uint8_t client_id = 0u;
    uint32_t offset_us = 0u;
    uint8_t slot_count = 0u;
    uint8_t multiframe_period_code = 0u;
    uint8_t multiframe_period_id = 0u;
};

/// Encoder/decoder for TDMA allocation payload (protocol-id `kTdmaAllocation`).
class TdmaAllocationFrame final {
public:
    static constexpr size_t kMaxEntries = 16u;

    /// Parses decoded payload and extracts allocation entries.
    bool decode(const uint8_t* decoded, size_t decoded_size);
    /// Number of parsed entries.
    size_t entry_count() const { return entry_count_; }
    /// `true` when END marker was found in payload.
    bool has_end_marker() const { return has_end_marker_; }
    /// Returns entry by index or `nullptr` for invalid index.
    const TdmaAllocationEntry* entry_at(size_t index) const;

    /// Builds decoded TDMA allocation payload layout (without FEC/radio envelope).
    /// @param entries Input entry array.
    /// @param entry_count Number of entries in @p entries.
    /// @param out_decoded Output payload buffer.
    /// @param out_capacity Capacity of @p out_decoded.
    /// @param out_size Written payload size.
    /// @return `true` when output was encoded successfully.
    static bool encode(
        const TdmaAllocationEntry* entries,
        size_t entry_count,
        uint8_t* out_decoded,
        size_t out_capacity,
        size_t* out_size
    );

private:
    std::array<TdmaAllocationEntry, kMaxEntries> entries_{};
    size_t entry_count_ = 0u;
    bool has_end_marker_ = false;
};

}  // namespace npr::rf::frames
