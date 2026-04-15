#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "npr/ipv4/ipv4_segmenter.hpp"

TEST_CASE("ipv4_segmenter.segment_count_boundaries") {
    using npr::rf::Ipv4Segmenter;
    REQUIRE(Ipv4Segmenter::segment_count_for_size(0u) == 0u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(1u) == 1u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(252u) == 1u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(253u) == 2u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(504u) == 2u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(505u) == 3u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(2016u) == 8u);
    REQUIRE(Ipv4Segmenter::segment_count_for_size(2017u) == 0u);
}

TEST_CASE("ipv4_segmenter.multi_segment_split") {
    using npr::protocol::segmenter::kMaxSegmentPayloadBytes;
    using npr::rf::Ipv4SegmentView;
    using npr::rf::Ipv4Segmenter;

    std::array<uint8_t, 600u> packet{};
    for (size_t i = 0; i < packet.size(); ++i) {
        packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }

    Ipv4Segmenter segmenter{};
    REQUIRE(segmenter.start_session(packet.data(), packet.size()));
    REQUIRE(segmenter.active());
    REQUIRE(Ipv4Segmenter::segment_count_for_size(packet.size()) == 3u);

    struct Expected final {
        size_t offset;
        size_t size;
        uint8_t seg_counter;
        bool is_last;
    };
    constexpr Expected expected[] = {
        {0u, kMaxSegmentPayloadBytes, 0u, false},
        {kMaxSegmentPayloadBytes, kMaxSegmentPayloadBytes, 1u, false},
        {2u * kMaxSegmentPayloadBytes, 96u, 2u, true},
    };

    for (const auto& e : expected) {
        Ipv4SegmentView view{};
        REQUIRE(segmenter.next_segment(&view));
        REQUIRE(view.payload_size == e.size);
        REQUIRE(std::memcmp(view.payload, packet.data() + e.offset, e.size) == 0);
        REQUIRE(npr::protocol::segmenter::packet_counter(view.segmenter) == 0u);
        REQUIRE(npr::protocol::segmenter::segment_counter(view.segmenter) == e.seg_counter);
        REQUIRE(npr::protocol::segmenter::last_segment(view.segmenter) == e.is_last);
        REQUIRE(segmenter.mark_segment_sent());
    }

    REQUIRE(!segmenter.active());
    Ipv4SegmentView unused{};
    REQUIRE(!segmenter.next_segment(&unused));
}

TEST_CASE("ipv4_segmenter.packet_counter_wrap") {
    using npr::rf::Ipv4SegmentView;
    using npr::rf::Ipv4Segmenter;

    const uint8_t single_byte_packet[] = {0xAAu};
    Ipv4Segmenter segmenter{};

    for (uint8_t i = 0; i < 17u; ++i) {
        REQUIRE(segmenter.start_session(single_byte_packet, sizeof(single_byte_packet)));
        Ipv4SegmentView view{};
        REQUIRE(segmenter.next_segment(&view));
        REQUIRE(npr::protocol::segmenter::packet_counter(view.segmenter) == static_cast<uint8_t>(i & 0x0Fu));
        REQUIRE(segmenter.mark_segment_sent());
    }
}

TEST_CASE("ipv4_segmenter.max_packet_2016_is_eight_segments") {
    using npr::protocol::segmenter::kMaxPacketBytes;
    using npr::protocol::segmenter::kMaxSegmentPayloadBytes;
    using npr::rf::Ipv4SegmentView;
    using npr::rf::Ipv4Segmenter;

    std::array<uint8_t, kMaxPacketBytes> packet{};
    for (size_t i = 0; i < packet.size(); ++i) {
        packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }

    Ipv4Segmenter segmenter{};
    REQUIRE(segmenter.start_session(packet.data(), packet.size()));
    REQUIRE(Ipv4Segmenter::segment_count_for_size(packet.size()) == 8u);

    for (uint8_t seg = 0u; seg < 8u; ++seg) {
        Ipv4SegmentView view{};
        REQUIRE(segmenter.next_segment(&view));
        REQUIRE(view.payload_size == kMaxSegmentPayloadBytes);
        REQUIRE(npr::protocol::segmenter::segment_counter(view.segmenter) == seg);
        REQUIRE(npr::protocol::segmenter::last_segment(view.segmenter) == (seg == 7u));
        REQUIRE(segmenter.mark_segment_sent());
    }
    REQUIRE(!segmenter.active());
}
