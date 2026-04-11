#include <catch2/catch_test_macros.hpp>

#include "npr/protocol.hpp"

TEST_CASE("protocol.client_id_contract") {
    using namespace npr::protocol;

    REQUIRE(kMaxConnectedClientId == 0x06u);
    REQUIRE(kDiscoveryClientId == 0x7Eu);
    REQUIRE(kBroadcastClientId == 0x7Fu);
    REQUIRE(kMaxNetworkNodes == 8u);
}

TEST_CASE("protocol.segmenter_contract") {
    using namespace npr::protocol::segmenter;

    REQUIRE(kMaxSegmentsPerPacket == 8u);
    REQUIRE(kMaxSegmentPayloadBytes == 252u);
    REQUIRE(kMaxPacketBytes == 2016u);

    const uint8_t b0 = make(0u, false, 0u);
    REQUIRE(packet_counter(b0) == 0u);
    REQUIRE(segment_counter(b0) == 0u);
    REQUIRE_FALSE(last_segment(b0));

    const uint8_t b1 = make(15u, true, 7u);
    REQUIRE(packet_counter(b1) == 15u);
    REQUIRE(segment_counter(b1) == 7u);
    REQUIRE(last_segment(b1));
}

TEST_CASE("protocol.reassembly_source_bucket_mapping") {
    using namespace npr::protocol;

    REQUIRE(reassembly_index_for_client_id(0x00u) == 0u);
    REQUIRE(reassembly_index_for_client_id(0x06u) == 6u);

    // Discovery, broadcast, and any non-connected ID map to the shared "other/master" bucket.
    REQUIRE(reassembly_index_for_client_id(0x7Eu) == 7u);
    REQUIRE(reassembly_index_for_client_id(0x7Fu) == 7u);
    REQUIRE(reassembly_index_for_client_id(0x40u) == 7u);
}
