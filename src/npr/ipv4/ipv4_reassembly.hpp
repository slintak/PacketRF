#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "npr/protocol.hpp"

namespace npr::rf {

/// Reason why a received segment or packet was dropped during reassembly.
enum class Ipv4ReassemblyDropReason : uint8_t {
    None = 0,
    Timeout,
    GapOrCounterMismatch,
    Overflow,
    MalformedIpv4,
    OutputTooSmall,
};

/// Output status of one `Ipv4Reassembly::ingest` call.
struct Ipv4ReassemblyResult final {
    /// `true` when segment was accepted into active context.
    bool accepted = false;
    /// `true` when full packet was completed and copied to output.
    bool packet_completed = false;
    Ipv4ReassemblyDropReason drop_reason = Ipv4ReassemblyDropReason::None;
    /// Completed packet size in bytes when `packet_completed` is true.
    size_t packet_size = 0;
    /// Whether drop happened while context already held partial data.
    bool had_active_context = false;
};

// Reassembles NPR IPv4 segments according to NPR section 4.7:
// - packet counter identifies packet scope,
// - segment counter must be contiguous,
// - on continuity failure the whole packet is dropped.
class Ipv4Reassembly final {
public:
    static constexpr uint64_t kDefaultTimeoutUs = 5'000'000ull;
    // Accept limited packet-counter interleaving from legacy/heterogeneous peers.
    static constexpr size_t kMaxConcurrentPackets = 4u;

    /// Creates reassembler with configurable inactive-context timeout.
    explicit Ipv4Reassembly(uint64_t timeout_us = kDefaultTimeoutUs);

    /// Clears all active contexts and buffered data.
    void reset();
    /// Expires timed-out contexts.
    /// @param now_us Current monotonic time.
    /// @param timeout_drop_counter Optional counter incremented by number of expired contexts.
    void expire(uint64_t now_us, uint32_t* timeout_drop_counter = nullptr);
    /// Ingests one segment and updates reassembly state.
    /// @param segmenter_byte NPR segmenter byte.
    /// @param payload Segment payload bytes.
    /// @param payload_size Number of bytes in @p payload.
    /// @param now_us Current monotonic time.
    /// @param out_packet Output buffer for completed packet.
    /// @param out_capacity Capacity of @p out_packet.
    /// @return Detailed acceptance/completion/drop status.
    Ipv4ReassemblyResult ingest(
        uint8_t segmenter_byte,
        const uint8_t* payload,
        size_t payload_size,
        uint64_t now_us,
        uint8_t* out_packet,
        size_t out_capacity
    );

private:
    /// One tracked packet reassembly context (by packet-counter).
    struct Context final {
        bool active = false;
        uint8_t packet_counter = 0;
        uint8_t expected_segment_counter = 0;
        size_t size = 0;
        uint64_t last_update_us = 0;
        uint8_t buffer[protocol::segmenter::kMaxPacketBytes]{};
    };

    static bool parse_ipv4_total_length(
        const uint8_t* packet,
        size_t packet_size,
        size_t* out_total_length
    );
    bool context_timed_out(const Context& ctx, uint64_t now_us) const;
    Context* find_context_by_packet_counter(uint8_t packet_counter);
    Context* find_free_or_oldest_context();

private:
    uint64_t timeout_us_ = kDefaultTimeoutUs;
    std::array<Context, kMaxConcurrentPackets> contexts_{};
};

}  // namespace npr::rf
