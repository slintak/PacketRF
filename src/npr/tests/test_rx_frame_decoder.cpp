#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "npr/frames/frame_decoder.hpp"
#include "npr/protocol.hpp"

namespace {

bool make_raw_frame(
    npr::rf::NprFrameCodec& codec,
    uint8_t tdma_raw,
    uint8_t source_client_id,
    uint8_t protocol_id,
    const uint8_t* payload,
    size_t payload_size,
    uint8_t* out,
    size_t out_capacity,
    size_t* out_size
) {
    if (out_size != nullptr) {
        *out_size = 0u;
    }
    if (out == nullptr || out_size == nullptr || out_capacity < 2u) {
        return false;
    }
    std::array<uint8_t, 384u> decoded{};
    decoded[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(source_client_id);
    decoded[1u] = protocol_id;
    if (payload != nullptr && payload_size > 0u) {
        if ((2u + payload_size) > decoded.size()) {
            return false;
        }
        std::memcpy(decoded.data() + 2u, payload, payload_size);
    }
    const size_t decoded_size = 2u + payload_size;

    std::array<uint8_t, 384u> fec{};
    size_t fec_size = 0u;
    if (!codec.encode(decoded.data(), decoded_size, fec.data(), fec.size(), &fec_size)) {
        return false;
    }
    if ((fec_size + 1u) > out_capacity) {
        return false;
    }
    out[0u] = npr::rf::NprFrameCodec::with_even_parity_7bit(tdma_raw);
    std::memcpy(out + 1u, fec.data(), fec_size);
    *out_size = fec_size + 1u;
    return true;
}

}  // namespace

TEST_CASE("rx_frame_decoder.classifies_signaling_downlink") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::frames::FrameDecoder decoder(&codec);

    std::array<uint8_t, 384u> raw{};
    size_t raw_size = 0u;
    REQUIRE(make_raw_frame(
        codec,
        static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask | npr::protocol::tdma::kTopMask),
        npr::protocol::kBroadcastClientId,
        npr::protocol::proto_id::kSignaling,
        nullptr,
        0u,
        raw.data(),
        raw.size(),
        &raw_size
    ));

    npr::rf::frames::DecodedFrame view{};
    REQUIRE(decoder.decode(raw.data(), raw_size, 0x00u, true, &view));
    REQUIRE(view.kind == npr::rf::frames::FrameKind::Signaling);
    REQUIRE(view.is_downlink);
    REQUIRE(view.source_client_id == npr::protocol::kBroadcastClientId);
    REQUIRE(view.addressed_to_local);
    REQUIRE(view.keep_for_observation);
}

TEST_CASE("rx_frame_decoder.drops_unaddressed_ipv4") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::frames::FrameDecoder decoder(&codec);

    const uint8_t ipv4_stub[1] = {0x45u};
    std::array<uint8_t, 384u> raw{};
    size_t raw_size = 0u;
    REQUIRE(make_raw_frame(
        codec,
        static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask),
        0x03u,
        npr::protocol::proto_id::kIpv4,
        ipv4_stub,
        sizeof(ipv4_stub),
        raw.data(),
        raw.size(),
        &raw_size
    ));

    npr::rf::frames::DecodedFrame view{};
    REQUIRE(decoder.decode(raw.data(), raw_size, 0x00u, true, &view));
    REQUIRE(view.kind == npr::rf::frames::FrameKind::Ipv4);
    REQUIRE_FALSE(view.addressed_to_local);
    REQUIRE_FALSE(view.keep_for_observation);
}

TEST_CASE("rx_frame_decoder.discovery_address_when_disconnected") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::frames::FrameDecoder decoder(&codec);

    std::array<uint8_t, 384u> raw{};
    size_t raw_size = 0u;
    REQUIRE(make_raw_frame(
        codec,
        static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask),
        npr::protocol::kDiscoveryClientId,
        npr::protocol::proto_id::kSignaling,
        nullptr,
        0u,
        raw.data(),
        raw.size(),
        &raw_size
    ));

    npr::rf::frames::DecodedFrame view{};
    REQUIRE(decoder.decode(raw.data(), raw_size, 0x00u, false, &view));
    REQUIRE(view.addressed_to_local);
}

TEST_CASE("rx_frame_decoder.rejects_broken_header_parity") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::frames::FrameDecoder decoder(&codec);

    std::array<uint8_t, 384u> raw{};
    size_t raw_size = 0u;
    REQUIRE(make_raw_frame(
        codec,
        static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask),
        0x00u,
        npr::protocol::proto_id::kNull,
        nullptr,
        0u,
        raw.data(),
        raw.size(),
        &raw_size
    ));
    raw[0u] ^= 0x80u;

    npr::rf::frames::DecodedFrame view{};
    REQUIRE_FALSE(decoder.decode(raw.data(), raw_size, 0x00u, true, &view));
}

TEST_CASE("rx_frame_decoder.classifies_unsupported_and_uplink_broadcast") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::frames::FrameDecoder decoder(&codec);

    // Unsupported protocol should still decode, but not be observation-worthy.
    std::array<uint8_t, 384u> raw{};
    size_t raw_size = 0u;
    REQUIRE(make_raw_frame(
        codec,
        static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask),
        0x02u,
        0x55u,
        nullptr,
        0u,
        raw.data(),
        raw.size(),
        &raw_size
    ));
    npr::rf::frames::DecodedFrame unsupported{};
    REQUIRE(decoder.decode(raw.data(), raw_size, 0x00u, true, &unsupported));
    REQUIRE(unsupported.kind == npr::rf::frames::FrameKind::Unsupported);
    REQUIRE_FALSE(unsupported.keep_for_observation);

    // Uplink broadcast is addressed locally by explicit rule.
    REQUIRE(make_raw_frame(
        codec,
        0x00u,  // uplink
        npr::protocol::kBroadcastClientId,
        npr::protocol::proto_id::kNull,
        nullptr,
        0u,
        raw.data(),
        raw.size(),
        &raw_size
    ));
    npr::rf::frames::DecodedFrame uplink_bcast{};
    REQUIRE(decoder.decode(raw.data(), raw_size, 0x01u, true, &uplink_bcast));
    REQUIRE_FALSE(uplink_bcast.is_downlink);
    REQUIRE(uplink_bcast.addressed_to_local);
}

TEST_CASE("rx_frame_decoder.discovery_not_addressed_when_connected_and_fec_fail") {
    npr::rf::NprFrameCodec codec{};
    npr::rf::frames::FrameDecoder decoder(&codec);

    std::array<uint8_t, 384u> raw{};
    size_t raw_size = 0u;
    REQUIRE(make_raw_frame(
        codec,
        static_cast<uint8_t>(npr::protocol::tdma::kDirectionMask),
        npr::protocol::kDiscoveryClientId,
        npr::protocol::proto_id::kSignaling,
        nullptr,
        0u,
        raw.data(),
        raw.size(),
        &raw_size
    ));
    npr::rf::frames::DecodedFrame discovery{};
    REQUIRE(decoder.decode(raw.data(), raw_size, 0x00u, true, &discovery));
    REQUIRE_FALSE(discovery.addressed_to_local);

    // FEC failure by truncating encoded data.
    npr::rf::frames::DecodedFrame bad{};
    REQUIRE_FALSE(decoder.decode(raw.data(), 2u, 0x00u, true, &bad));
    REQUIRE_FALSE(decoder.decode(raw.data(), raw_size, 0x00u, true, nullptr));
}
