#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "npr/ipv4/ipv4_reassembly.hpp"
#include "npr/ipv4/ipv4_segmenter.hpp"

namespace {

struct SegmentBlob final {
    uint8_t segmenter = 0u;
    std::vector<uint8_t> payload{};
};

std::vector<uint8_t> build_ipv4_packet(const size_t payload_size) {
    std::vector<uint8_t> packet(20u + payload_size, 0u);
    packet[0] = 0x45u;
    const uint16_t total_len = static_cast<uint16_t>(packet.size());
    packet[2] = static_cast<uint8_t>((total_len >> 8u) & 0xFFu);
    packet[3] = static_cast<uint8_t>(total_len & 0xFFu);
    packet[8] = 64u;
    packet[9] = 17u;
    for (size_t i = 20u; i < packet.size(); ++i) {
        packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }
    return packet;
}

std::vector<SegmentBlob> split_with_segmenter(const std::vector<uint8_t>& packet) {
    npr::rf::Ipv4Segmenter segmenter{};
    if (!segmenter.start_session(packet.data(), packet.size())) {
        return {};
    }

    std::vector<SegmentBlob> out{};
    while (segmenter.active()) {
        npr::rf::Ipv4SegmentView view{};
        if (!segmenter.next_segment(&view)) {
            break;
        }
        SegmentBlob blob{};
        blob.segmenter = view.segmenter;
        blob.payload.assign(view.payload, view.payload + view.payload_size);
        out.push_back(blob);
        if (!segmenter.mark_segment_sent()) {
            break;
        }
    }
    return out;
}

std::vector<SegmentBlob> remap_packet_counter(const std::vector<SegmentBlob>& in, const uint8_t packet_counter) {
    std::vector<SegmentBlob> out = in;
    for (auto& seg : out) {
        const uint8_t segment_counter = npr::protocol::segmenter::segment_counter(seg.segmenter);
        const bool is_last = npr::protocol::segmenter::last_segment(seg.segmenter);
        seg.segmenter = npr::protocol::segmenter::make(packet_counter, is_last, segment_counter);
    }
    return out;
}

}  // namespace

TEST_CASE("ipv4_reassembly.single_segment_complete") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(16u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 1u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    const npr::rf::Ipv4ReassemblyResult result = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        1'000u,
        out.data(),
        out.size()
    );
    REQUIRE(result.accepted);
    REQUIRE(result.packet_completed);
    REQUIRE(result.drop_reason == npr::rf::Ipv4ReassemblyDropReason::None);
    REQUIRE(result.packet_size == packet.size());
    REQUIRE(std::memcmp(out.data(), packet.data(), packet.size()) == 0);
}

TEST_CASE("ipv4_reassembly.multi_segment_complete") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(700u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    npr::rf::Ipv4ReassemblyResult last{};
    uint64_t now_us = 10'000u;
    for (const auto& seg : segments) {
        last = reassembly.ingest(seg.segmenter, seg.payload.data(), seg.payload.size(), now_us, out.data(), out.size());
        now_us += 100u;
    }

    REQUIRE(last.accepted);
    REQUIRE(last.packet_completed);
    REQUIRE(last.packet_size == packet.size());
    REQUIRE(std::memcmp(out.data(), packet.data(), packet.size()) == 0);
}

TEST_CASE("ipv4_reassembly.gap_drop_and_recovery") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(600u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    const auto first = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        100u,
        out.data(),
        out.size()
    );
    REQUIRE(first.accepted);
    REQUIRE(!first.packet_completed);

    const auto gap = reassembly.ingest(segments[2].segmenter,
        segments[2].payload.data(),
        segments[2].payload.size(),
        200u,
        out.data(),
        out.size()
    );
    REQUIRE(!gap.accepted);
    REQUIRE(gap.drop_reason == npr::rf::Ipv4ReassemblyDropReason::GapOrCounterMismatch);

    const auto packet2 = build_ipv4_packet(24u);
    const auto seg2 = split_with_segmenter(packet2);
    REQUIRE(seg2.size() == 1u);
    const auto recover = reassembly.ingest(seg2[0].segmenter,
        seg2[0].payload.data(),
        seg2[0].payload.size(),
        300u,
        out.data(),
        out.size()
    );
    REQUIRE(recover.accepted);
    REQUIRE(recover.packet_completed);
    REQUIRE(recover.packet_size == packet2.size());
    REQUIRE(std::memcmp(out.data(), packet2.data(), packet2.size()) == 0);
}

TEST_CASE("ipv4_reassembly.timeout_expire") {
    constexpr uint64_t kTimeoutUs = 1'000u;
    npr::rf::Ipv4Reassembly reassembly(kTimeoutUs);
    const auto packet = build_ipv4_packet(600u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    const auto first = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        0u,
        out.data(),
        out.size()
    );
    REQUIRE(first.accepted);
    uint32_t dropped = 0u;
    reassembly.expire(kTimeoutUs + 1u, &dropped);
    REQUIRE(dropped == 1u);

    const auto second = reassembly.ingest(segments[1].segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        kTimeoutUs + 2u,
        out.data(),
        out.size()
    );
    REQUIRE(!second.accepted);
    REQUIRE(second.drop_reason == npr::rf::Ipv4ReassemblyDropReason::GapOrCounterMismatch);
}

TEST_CASE("ipv4_reassembly.timestamp_regression_does_not_clear_active_context") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(800u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 4u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    auto r = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        10'000u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);

    // Simulate slight backward jump in packet timestamp between consecutive segments.
    r = reassembly.ingest(segments[1].segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        9'900u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);

    r = reassembly.ingest(segments[2].segmenter,
        segments[2].payload.data(),
        segments[2].payload.size(),
        10'100u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);

    r = reassembly.ingest(segments[3].segmenter,
        segments[3].payload.data(),
        segments[3].payload.size(),
        10'200u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet.size());
    REQUIRE(std::memcmp(out.data(), packet.data(), packet.size()) == 0);
}

TEST_CASE("ipv4_reassembly.output_too_small") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(80u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 1u);

    std::array<uint8_t, 16u> small{};
    const auto result = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        123u,
        small.data(),
        small.size()
    );
    REQUIRE(!result.accepted);
    REQUIRE(!result.packet_completed);
    REQUIRE(result.drop_reason == npr::rf::Ipv4ReassemblyDropReason::OutputTooSmall);
}

TEST_CASE("ipv4_reassembly.malformed_ipv4_length") {
    npr::rf::Ipv4Reassembly reassembly{};
    auto malformed = build_ipv4_packet(8u);
    malformed[2] = 0x01u;
    malformed[3] = 0x00u;

    const auto segments = split_with_segmenter(malformed);
    REQUIRE(segments.size() == 1u);
    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    const auto result = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        300u,
        out.data(),
        out.size()
    );
    REQUIRE(!result.accepted);
    REQUIRE(result.drop_reason == npr::rf::Ipv4ReassemblyDropReason::MalformedIpv4);
}

TEST_CASE("ipv4_reassembly.packet_counter_mismatch_drop") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(600u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    const auto first = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        100u,
        out.data(),
        out.size()
    );
    REQUIRE(first.accepted);
    REQUIRE(!first.packet_completed);

    // Continuation with wrong packet counter must invalidate in-progress context.
    const uint8_t wrong_packet_counter = static_cast<uint8_t>(
        (npr::protocol::segmenter::packet_counter(segments[1].segmenter) + 1u) & 0x0Fu
    );
    const uint8_t wrong_segmenter = npr::protocol::segmenter::make(
        wrong_packet_counter,
        npr::protocol::segmenter::last_segment(segments[1].segmenter),
        npr::protocol::segmenter::segment_counter(segments[1].segmenter)
    );
    const auto mismatch = reassembly.ingest(wrong_segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        200u,
        out.data(),
        out.size()
    );
    REQUIRE(!mismatch.accepted);
    REQUIRE(mismatch.drop_reason == npr::rf::Ipv4ReassemblyDropReason::GapOrCounterMismatch);

    const auto restart = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        300u,
        out.data(),
        out.size()
    );
    REQUIRE(restart.accepted);
    REQUIRE(!restart.packet_completed);
}

TEST_CASE("ipv4_reassembly.context_eviction_reports_empty_gap_for_evicted_packet") {
    npr::rf::Ipv4Reassembly reassembly{};
    constexpr size_t kContexts = npr::rf::Ipv4Reassembly::kMaxConcurrentPackets;
    REQUIRE(kContexts >= 2u);

    std::vector<std::vector<SegmentBlob>> streams{};
    streams.reserve(kContexts + 1u);
    for (size_t i = 0u; i < (kContexts + 1u); ++i) {
        const auto packet = build_ipv4_packet(600u + (i * 16u));
        const auto segments = remap_packet_counter(
            split_with_segmenter(packet),
            static_cast<uint8_t>((i + 1u) & 0x0Fu)
        );
        REQUIRE(segments.size() == 3u);
        streams.push_back(segments);
    }

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    uint64_t now_us = 100u;
    for (size_t i = 0u; i < kContexts; ++i) {
        const auto r = reassembly.ingest(streams[i][0].segmenter,
            streams[i][0].payload.data(),
            streams[i][0].payload.size(),
            now_us,
            out.data(),
            out.size()
        );
        REQUIRE(r.accepted);
        REQUIRE(!r.packet_completed);
        now_us += 100u;
    }

    // kContexts+1-th seg0 evicts the oldest active context.
    auto r = reassembly.ingest(streams[kContexts][0].segmenter,
        streams[kContexts][0].payload.data(),
        streams[kContexts][0].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);
    now_us += 100u;

    // Continuation of evicted oldest context is treated as empty-context gap.
    r = reassembly.ingest(streams[0][1].segmenter,
        streams[0][1].payload.data(),
        streams[0][1].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE_FALSE(r.accepted);
    REQUIRE(r.drop_reason == npr::rf::Ipv4ReassemblyDropReason::GapOrCounterMismatch);
    REQUIRE_FALSE(r.had_active_context);
    now_us += 100u;

    // A non-evicted context continues normally.
    r = reassembly.ingest(streams[1][1].segmenter,
        streams[1][1].payload.data(),
        streams[1][1].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);
}

TEST_CASE("ipv4_reassembly.interleaved_packet_counters_single_instance") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet_a = build_ipv4_packet(600u);
    const auto packet_b = build_ipv4_packet(620u);
    const auto segments_a = remap_packet_counter(split_with_segmenter(packet_a), 0x01u);
    const auto segments_b = remap_packet_counter(split_with_segmenter(packet_b), 0x02u);
    REQUIRE(segments_a.size() == 3u);
    REQUIRE(segments_b.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    npr::rf::Ipv4ReassemblyResult r{};

    // Interleave two packet-counters inside one source stream.
    r = reassembly.ingest(segments_a[0].segmenter,
        segments_a[0].payload.data(),
        segments_a[0].payload.size(),
        10'000u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments_b[0].segmenter,
        segments_b[0].payload.data(),
        segments_b[0].payload.size(),
        10'100u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments_a[1].segmenter,
        segments_a[1].payload.data(),
        segments_a[1].payload.size(),
        10'200u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments_b[1].segmenter,
        segments_b[1].payload.data(),
        segments_b[1].payload.size(),
        10'300u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments_a[2].segmenter,
        segments_a[2].payload.data(),
        segments_a[2].payload.size(),
        10'400u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet_a.size());
    REQUIRE(std::memcmp(out.data(), packet_a.data(), packet_a.size()) == 0);

    r = reassembly.ingest(segments_b[2].segmenter,
        segments_b[2].payload.data(),
        segments_b[2].payload.size(),
        10'500u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet_b.size());
    REQUIRE(std::memcmp(out.data(), packet_b.data(), packet_b.size()) == 0);
}

TEST_CASE("ipv4_reassembly.max_concurrent_packet_counters_complete") {
    npr::rf::Ipv4Reassembly reassembly{};
    constexpr size_t kContexts = npr::rf::Ipv4Reassembly::kMaxConcurrentPackets;
    REQUIRE(kContexts >= 2u);

    std::vector<std::vector<uint8_t>> packets{};
    std::vector<std::vector<SegmentBlob>> streams{};
    packets.reserve(kContexts);
    streams.reserve(kContexts);
    for (size_t i = 0u; i < kContexts; ++i) {
        const auto packet = build_ipv4_packet(600u + (i * 8u));
        const auto segments = remap_packet_counter(
            split_with_segmenter(packet),
            static_cast<uint8_t>((i + 1u) & 0x0Fu)
        );
        REQUIRE(segments.size() == 3u);
        packets.push_back(packet);
        streams.push_back(segments);
    }

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    uint64_t now_us = 10'000u;

    for (size_t i = 0u; i < kContexts; ++i) {
        const auto r = reassembly.ingest(streams[i][0].segmenter,
            streams[i][0].payload.data(),
            streams[i][0].payload.size(),
            now_us,
            out.data(),
            out.size()
        );
        REQUIRE(r.accepted);
        REQUIRE_FALSE(r.packet_completed);
        now_us += 100u;
    }

    for (size_t i = 0u; i < kContexts; ++i) {
        const auto r = reassembly.ingest(streams[i][1].segmenter,
            streams[i][1].payload.data(),
            streams[i][1].payload.size(),
            now_us,
            out.data(),
            out.size()
        );
        REQUIRE(r.accepted);
        REQUIRE_FALSE(r.packet_completed);
        now_us += 100u;
    }

    for (size_t i = 0u; i < kContexts; ++i) {
        const auto r = reassembly.ingest(streams[i][2].segmenter,
            streams[i][2].payload.data(),
            streams[i][2].payload.size(),
            now_us,
            out.data(),
            out.size()
        );
        REQUIRE(r.accepted);
        REQUIRE(r.packet_completed);
        REQUIRE(r.packet_size == packets[i].size());
        REQUIRE(std::memcmp(out.data(), packets[i].data(), packets[i].size()) == 0);
        now_us += 100u;
    }
}

TEST_CASE("ipv4_reassembly.packet_counter_wrap_with_background_interleaving_keeps_context") {
    npr::rf::Ipv4Reassembly reassembly{};

    const auto main_packet = build_ipv4_packet(800u);
    const auto bg_a_packet = build_ipv4_packet(300u);
    const auto bg_b_packet = build_ipv4_packet(320u);
    const auto bg_c_packet = build_ipv4_packet(340u);

    const auto main_segments = remap_packet_counter(split_with_segmenter(main_packet), 0x0Eu);
    const auto bg_a_segments = remap_packet_counter(split_with_segmenter(bg_a_packet), 0x0Fu);
    const auto bg_b_segments = remap_packet_counter(split_with_segmenter(bg_b_packet), 0x00u);
    const auto bg_c_segments = remap_packet_counter(split_with_segmenter(bg_c_packet), 0x01u);

    REQUIRE(main_segments.size() == 4u);
    REQUIRE(bg_a_segments.size() == 2u);
    REQUIRE(bg_b_segments.size() == 2u);
    REQUIRE(bg_c_segments.size() == 2u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    uint64_t now_us = 20'000u;

    auto r = reassembly.ingest(main_segments[0].segmenter,
        main_segments[0].payload.data(),
        main_segments[0].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);
    now_us += 100u;

    r = reassembly.ingest(bg_a_segments[0].segmenter,
        bg_a_segments[0].payload.data(),
        bg_a_segments[0].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);
    now_us += 100u;

    r = reassembly.ingest(bg_b_segments[0].segmenter,
        bg_b_segments[0].payload.data(),
        bg_b_segments[0].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);
    now_us += 100u;

    r = reassembly.ingest(bg_c_segments[0].segmenter,
        bg_c_segments[0].payload.data(),
        bg_c_segments[0].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);
    now_us += 100u;

    r = reassembly.ingest(main_segments[1].segmenter,
        main_segments[1].payload.data(),
        main_segments[1].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);
    now_us += 100u;

    r = reassembly.ingest(main_segments[2].segmenter,
        main_segments[2].payload.data(),
        main_segments[2].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE_FALSE(r.packet_completed);
    now_us += 100u;

    r = reassembly.ingest(main_segments[3].segmenter,
        main_segments[3].payload.data(),
        main_segments[3].payload.size(),
        now_us,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == main_packet.size());
    REQUIRE(std::memcmp(out.data(), main_packet.data(), main_packet.size()) == 0);
}

TEST_CASE("ipv4_reassembly.interleaved_instances_isolated") {
    npr::rf::Ipv4Reassembly reassembly_a{};
    npr::rf::Ipv4Reassembly reassembly_b{};
    const auto packet_a = build_ipv4_packet(700u);
    const auto packet_b = build_ipv4_packet(640u);
    const auto segments_a = split_with_segmenter(packet_a);
    const auto segments_b = split_with_segmenter(packet_b);
    REQUIRE(segments_a.size() == 3u);
    REQUIRE(segments_b.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    // Interleave A/B segments; each source must keep independent reassembly state.
    auto r = reassembly_a.ingest(segments_a[0].segmenter,
        segments_a[0].payload.data(),
        segments_a[0].payload.size(),
        1'000u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly_b.ingest(segments_b[0].segmenter,
        segments_b[0].payload.data(),
        segments_b[0].payload.size(),
        1'100u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly_a.ingest(segments_a[1].segmenter,
        segments_a[1].payload.data(),
        segments_a[1].payload.size(),
        1'200u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly_b.ingest(segments_b[1].segmenter,
        segments_b[1].payload.data(),
        segments_b[1].payload.size(),
        1'300u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly_a.ingest(segments_a[2].segmenter,
        segments_a[2].payload.data(),
        segments_a[2].payload.size(),
        1'400u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet_a.size());
    REQUIRE(std::memcmp(out.data(), packet_a.data(), packet_a.size()) == 0);

    r = reassembly_b.ingest(segments_b[2].segmenter,
        segments_b[2].payload.data(),
        segments_b[2].payload.size(),
        1'500u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet_b.size());
    REQUIRE(std::memcmp(out.data(), packet_b.data(), packet_b.size()) == 0);
}

TEST_CASE("ipv4_reassembly.randomized_loss_reorder_invariants") {
    npr::rf::Ipv4Reassembly reassembly{};
    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    std::mt19937 rng(0xD4A7B11Eu);
    std::uniform_int_distribution<int> payload_dist(0, 1480);
    std::uniform_int_distribution<int> action_dist(0, 99);

    // Deterministic fuzz-style sweep:
    // - random packet sizes up to MTU,
    // - random segment drops and random ordering.
    // If reassembly completes, reconstructed packet must be byte-exact original.
    for (size_t iter = 0; iter < 256u; ++iter) {
        const auto packet = build_ipv4_packet(static_cast<size_t>(payload_dist(rng)));
        auto segments = split_with_segmenter(packet);
        REQUIRE(!segments.empty());

        segments.erase(
            std::remove_if(
                segments.begin(),
                segments.end(),
                [&](const SegmentBlob&) {
                    // Keep at least one segment in the test stream.
                    return segments.size() > 1u && action_dist(rng) < 20;
                }
            ),
            segments.end()
        );
        std::shuffle(segments.begin(), segments.end(), rng);

        uint64_t now_us = 10'000u + static_cast<uint64_t>(iter) * 10'000u;
        bool completed = false;
        for (const auto& seg : segments) {
            const auto result = reassembly.ingest(seg.segmenter,
                seg.payload.data(),
                seg.payload.size(),
                now_us,
                out.data(),
                out.size()
            );
            if (result.packet_completed) {
                completed = true;
                REQUIRE(result.accepted);
                REQUIRE(result.drop_reason == npr::rf::Ipv4ReassemblyDropReason::None);
                REQUIRE(result.packet_size == packet.size());
                REQUIRE(std::memcmp(out.data(), packet.data(), packet.size()) == 0);
            }
            now_us += 100u;
        }

        // Ensure no stale context survives across iterations.
        uint32_t timeout_drops = 0u;
        reassembly.expire(now_us + npr::rf::Ipv4Reassembly::kDefaultTimeoutUs + 1u, &timeout_drops);
        (void)completed;
    }
}

TEST_CASE("ipv4_reassembly.max_packet_2016_complete") {
    npr::rf::Ipv4Reassembly reassembly{};
    // NPR segmenter allows up to 2016B unsegmented payload (8 x 252B segments).
    // For IPv4 frame builder this means 20B header + 1996B payload.
    const auto packet = build_ipv4_packet(1996u);
    REQUIRE(packet.size() == npr::protocol::segmenter::kMaxPacketBytes);

    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 8u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    npr::rf::Ipv4ReassemblyResult last{};
    uint64_t now_us = 1'000u;
    for (const auto& seg : segments) {
        last = reassembly.ingest(seg.segmenter, seg.payload.data(), seg.payload.size(), now_us, out.data(), out.size());
        now_us += 50u;
    }

    REQUIRE(last.accepted);
    REQUIRE(last.packet_completed);
    REQUIRE(last.packet_size == packet.size());
    REQUIRE(std::memcmp(out.data(), packet.data(), packet.size()) == 0);
}

TEST_CASE("ipv4_reassembly.out_of_order_rejected_then_ordered_recovers") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(600u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    // Segment 1 before segment 0 is invalid (no active packet context yet).
    auto r = reassembly.ingest(segments[1].segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        1'000u,
        out.data(),
        out.size()
    );
    REQUIRE(!r.accepted);
    REQUIRE(r.drop_reason == npr::rf::Ipv4ReassemblyDropReason::GapOrCounterMismatch);

    // Proper order should then work normally.
    r = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        1'100u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments[1].segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        1'200u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments[2].segmenter,
        segments[2].payload.data(),
        segments[2].payload.size(),
        1'300u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet.size());
    REQUIRE(std::memcmp(out.data(), packet.data(), packet.size()) == 0);
}

TEST_CASE("ipv4_reassembly.duplicate_segment_rejected") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet = build_ipv4_packet(600u);
    const auto segments = split_with_segmenter(packet);
    REQUIRE(segments.size() == 3u);

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    auto r = reassembly.ingest(segments[0].segmenter,
        segments[0].payload.data(),
        segments[0].payload.size(),
        2'000u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments[1].segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        2'100u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    // Duplicate of seg=1 while seg=2 is expected -> continuity error.
    r = reassembly.ingest(segments[1].segmenter,
        segments[1].payload.data(),
        segments[1].payload.size(),
        2'200u,
        out.data(),
        out.size()
    );
    REQUIRE_FALSE(r.accepted);
    REQUIRE(r.drop_reason == npr::rf::Ipv4ReassemblyDropReason::GapOrCounterMismatch);
}

TEST_CASE("ipv4_reassembly.new_seg0_restarts_in_progress_packet") {
    npr::rf::Ipv4Reassembly reassembly{};
    const auto packet_a = build_ipv4_packet(600u);
    const auto packet_b = build_ipv4_packet(620u);
    const auto segments_a = split_with_segmenter(packet_a);
    const auto segments_b = split_with_segmenter(packet_b);
    REQUIRE(segments_a.size() == 3u);
    REQUIRE(segments_b.size() == 3u);

    // split_with_segmenter creates packet_counter=0 for both packets; this checks restart behavior
    // when a new seg=0 arrives with same packet-counter value.
    REQUIRE(
        npr::protocol::segmenter::packet_counter(segments_a[0].segmenter) ==
        npr::protocol::segmenter::packet_counter(segments_b[0].segmenter)
    );

    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};

    auto r = reassembly.ingest(segments_a[0].segmenter,
        segments_a[0].payload.data(),
        segments_a[0].payload.size(),
        3'000u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    // New seg=0 must reset previous in-progress context and start new packet.
    r = reassembly.ingest(segments_b[0].segmenter,
        segments_b[0].payload.data(),
        segments_b[0].payload.size(),
        3'100u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments_b[1].segmenter,
        segments_b[1].payload.data(),
        segments_b[1].payload.size(),
        3'200u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(!r.packet_completed);

    r = reassembly.ingest(segments_b[2].segmenter,
        segments_b[2].payload.data(),
        segments_b[2].payload.size(),
        3'300u,
        out.data(),
        out.size()
    );
    REQUIRE(r.accepted);
    REQUIRE(r.packet_completed);
    REQUIRE(r.packet_size == packet_b.size());
    REQUIRE(std::memcmp(out.data(), packet_b.data(), packet_b.size()) == 0);
}
