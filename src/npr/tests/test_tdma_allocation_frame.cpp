#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "npr/frames/tdma_allocation_frame.hpp"
#include "npr/protocol.hpp"

TEST_CASE("tdma_allocation_frame.parses_entries_and_end_marker") {
    std::array<uint8_t, 16u> decoded{
        0x7Fu,
        npr::protocol::proto_id::kTdmaAllocation,
        0x7Eu,
        0x10u,
        0x02u,
        0x03u,
        0x21u,
        0x01u,
        0x20u,
        0x00u,
        0x02u,
        0x74u,
        npr::protocol::signaling_type::kEnd,
        0u,
        0u,
        0u
    };

    npr::rf::frames::TdmaAllocationFrame frame{};
    REQUIRE(frame.decode(decoded.data(), 13u));
    REQUIRE(frame.has_end_marker());
    REQUIRE(frame.entry_count() == 2u);

    const auto* e0 = frame.entry_at(0u);
    REQUIRE(e0 != nullptr);
    REQUIRE(e0->client_id == 0x7Eu);
    REQUIRE(e0->offset_us == 5280u);
    REQUIRE(e0->slot_count == 3u);
    REQUIRE(e0->multiframe_period_code == 2u);
    REQUIRE(e0->multiframe_period_id == 1u);

    const auto* e1 = frame.entry_at(1u);
    REQUIRE(e1 != nullptr);
    REQUIRE(e1->client_id == 0x01u);
    REQUIRE(e1->offset_us == 320u);
    REQUIRE(e1->slot_count == 2u);
    REQUIRE(e1->multiframe_period_code == 7u);
    REQUIRE(e1->multiframe_period_id == 4u);
}

TEST_CASE("tdma_allocation_frame.capacity_limits_output_entries") {
    std::array<uint8_t, 13u> decoded{
        0x7Fu,
        npr::protocol::proto_id::kTdmaAllocation,
        0x7Eu, 0x01u, 0x00u, 0x01u, 0x00u,
        0x01u, 0x02u, 0x00u, 0x01u, 0x00u,
        npr::protocol::signaling_type::kEnd
    };

    npr::rf::frames::TdmaAllocationFrame frame{};
    REQUIRE(frame.decode(decoded.data(), decoded.size()));
    REQUIRE(frame.entry_count() == 2u);
}

TEST_CASE("tdma_allocation_frame.decode_short_and_no_end") {
    {
        std::array<uint8_t, 6u> short_decoded{};
        npr::rf::frames::TdmaAllocationFrame frame{};
        REQUIRE_FALSE(frame.decode(short_decoded.data(), short_decoded.size()));
    }
    {
        std::array<uint8_t, 12u> decoded{
            0x7Fu,
            npr::protocol::proto_id::kTdmaAllocation,
            0x01u, 0x10u, 0x00u, 0x01u, 0x00u,
            0x02u, 0x20u, 0x00u, 0x01u, 0x00u
        };
        npr::rf::frames::TdmaAllocationFrame frame{};
        REQUIRE(frame.decode(decoded.data(), decoded.size()));
        REQUIRE_FALSE(frame.has_end_marker());
        REQUIRE(frame.entry_count() == 2u);
    }
}

TEST_CASE("tdma_allocation_frame.encode_roundtrip_and_negative") {
    const std::array<npr::rf::frames::TdmaAllocationEntry, 2u> entries{
        npr::rf::frames::TdmaAllocationEntry{.client_id = 0x7Eu, .offset_us = 150u, .slot_count = 3u, .multiframe_period_code = 2u, .multiframe_period_id = 1u},
        npr::rf::frames::TdmaAllocationEntry{.client_id = 0x02u, .offset_us = 320u, .slot_count = 1u, .multiframe_period_code = 0u, .multiframe_period_id = 0u}
    };
    std::array<uint8_t, 32u> encoded{};
    size_t encoded_size = 0u;
    REQUIRE(npr::rf::frames::TdmaAllocationFrame::encode(
        entries.data(),
        entries.size(),
        encoded.data(),
        encoded.size(),
        &encoded_size
    ));

    npr::rf::frames::TdmaAllocationFrame decoded{};
    REQUIRE(decoded.decode(encoded.data(), encoded_size));
    REQUIRE(decoded.has_end_marker());
    REQUIRE(decoded.entry_count() == 2u);
    const auto* e0 = decoded.entry_at(0u);
    REQUIRE(e0 != nullptr);
    REQUIRE(e0->client_id == 0x7Eu);
    REQUIRE(e0->offset_us == 150u);

    // negative paths
    REQUIRE_FALSE(npr::rf::frames::TdmaAllocationFrame::encode(
        entries.data(),
        entries.size(),
        encoded.data(),
        3u,
        &encoded_size
    ));
    REQUIRE_FALSE(npr::rf::frames::TdmaAllocationFrame::encode(
        nullptr,
        entries.size(),
        encoded.data(),
        encoded.size(),
        &encoded_size
    ));
    REQUIRE_FALSE(npr::rf::frames::TdmaAllocationFrame::encode(
        entries.data(),
        entries.size(),
        nullptr,
        encoded.size(),
        &encoded_size
    ));
    REQUIRE_FALSE(npr::rf::frames::TdmaAllocationFrame::encode(
        entries.data(),
        entries.size(),
        encoded.data(),
        encoded.size(),
        nullptr
    ));
}

TEST_CASE("tdma_allocation_frame.decode_limits_to_internal_capacity") {
    std::array<uint8_t, 2u + 20u * 5u + 1u> decoded{};
    decoded[0u] = npr::protocol::kBroadcastClientId;
    decoded[1u] = npr::protocol::proto_id::kTdmaAllocation;
    size_t pos = 2u;
    for (size_t i = 0u; i < 20u; ++i) {
        decoded[pos + 0u] = static_cast<uint8_t>(i & 0x7Fu);
        decoded[pos + 1u] = static_cast<uint8_t>(i & 0xFFu);
        decoded[pos + 2u] = 0u;
        decoded[pos + 3u] = 1u;
        decoded[pos + 4u] = 0u;
        pos += 5u;
    }
    decoded[pos++] = npr::protocol::signaling_type::kEnd;

    npr::rf::frames::TdmaAllocationFrame frame{};
    REQUIRE(frame.decode(decoded.data(), pos));
    REQUIRE(frame.has_end_marker());
    REQUIRE(frame.entry_count() == npr::rf::frames::TdmaAllocationFrame::kMaxEntries);
}
