#pragma once

#include <cstddef>
#include <cstdint>

#include "npr/protocol.hpp"

namespace npr::rf {

/// Borrowed view for next segment produced by `Ipv4Segmenter`.
struct Ipv4SegmentView final {
    uint8_t segmenter = 0;
    const uint8_t* payload = nullptr;
    size_t payload_size = 0;
};

/// Packet splitter with internal packet-counter generator.
/// One segmenter instance owns one active packet session at a time.
class Ipv4Segmenter final {
public:
    /// Returns required number of NPR segments for given packet size.
    static uint8_t segment_count_for_size(size_t packet_size);

    /// Resets internal state and current session.
    void reset();
    /// Starts segmentation session for one IPv4 packet copy.
    /// @return `true` when packet was accepted.
    bool start_session(const uint8_t* ipv4_packet, size_t packet_size);
    /// `true` when segmentation session is active.
    bool active() const;
    /// Returns current segment view without advancing internal cursor.
    /// @return `true` when segment is available.
    bool next_segment(Ipv4SegmentView* out_segment) const;
    /// Commits current segment as sent and advances to next one.
    /// @return `true` when segment cursor was advanced.
    bool mark_segment_sent();

private:
    /// Internal mutable state for one packet segmentation session.
    struct Session final {
        bool active = false;
        uint8_t packet_counter = 0;
        uint8_t next_segment_counter = 0;
        size_t total_size = 0;
        size_t offset = 0;
        uint8_t packet[protocol::segmenter::kMaxPacketBytes]{};
    };

private:
    Session session_{};
    uint8_t next_packet_counter_ = 0;
};

}  // namespace npr::rf
