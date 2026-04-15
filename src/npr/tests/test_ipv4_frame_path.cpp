#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "npr/common/frame_codec.hpp"
#include "npr/ipv4/ipv4_reassembly.hpp"
#include "npr/ipv4/ipv4_segmenter.hpp"
#include "npr/protocol.hpp"

namespace {

constexpr uint8_t kClientId = 0x00u;
constexpr size_t kMinEncodedPayloadBytes = 64u;

uint16_t ones_complement_sum16(const uint8_t* const data, const size_t size, uint32_t seed = 0u) {
    uint32_t sum = seed;
    size_t i = 0u;
    while ((i + 1u) < size) {
        const uint16_t word = static_cast<uint16_t>((static_cast<uint16_t>(data[i]) << 8u) | data[i + 1u]);
        sum += word;
        i += 2u;
    }
    if (i < size) {
        sum += static_cast<uint16_t>(static_cast<uint16_t>(data[i]) << 8u);
    }
    while ((sum >> 16u) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16u);
    }
    return static_cast<uint16_t>(~sum);
}

std::vector<uint8_t> make_icmp_echo_ipv4_packet(const size_t total_size, const uint16_t seq) {
    if (total_size < 28u) {
        return {};
    }
    std::vector<uint8_t> packet(total_size, 0u);

    packet[0] = 0x45u;  // IPv4, IHL=5
    packet[1] = 0x00u;
    packet[2] = static_cast<uint8_t>((total_size >> 8u) & 0xFFu);
    packet[3] = static_cast<uint8_t>(total_size & 0xFFu);
    packet[4] = 0x12u;
    packet[5] = 0x34u;
    packet[6] = 0x00u;
    packet[7] = 0x00u;
    packet[8] = 64u;
    packet[9] = 1u;  // ICMP
    packet[12] = 192u;
    packet[13] = 168u;
    packet[14] = 0u;
    packet[15] = 1u;
    packet[16] = 192u;
    packet[17] = 168u;
    packet[18] = 0u;
    packet[19] = 67u;

    packet[20] = 8u;  // echo request
    packet[21] = 0u;
    packet[22] = 0u;
    packet[23] = 0u;
    packet[24] = 0xABu;
    packet[25] = 0xCDu;
    packet[26] = static_cast<uint8_t>((seq >> 8u) & 0xFFu);
    packet[27] = static_cast<uint8_t>(seq & 0xFFu);
    for (size_t i = 28u; i < packet.size(); ++i) {
        packet[i] = static_cast<uint8_t>(i & 0xFFu);
    }

    packet[10] = 0u;
    packet[11] = 0u;
    const uint16_t ip_checksum = ones_complement_sum16(packet.data(), 20u);
    packet[10] = static_cast<uint8_t>((ip_checksum >> 8u) & 0xFFu);
    packet[11] = static_cast<uint8_t>(ip_checksum & 0xFFu);

    packet[22] = 0u;
    packet[23] = 0u;
    const uint16_t icmp_checksum = ones_complement_sum16(packet.data() + 20u, packet.size() - 20u);
    packet[22] = static_cast<uint8_t>((icmp_checksum >> 8u) & 0xFFu);
    packet[23] = static_cast<uint8_t>(icmp_checksum & 0xFFu);

    return packet;
}

bool roundtrip_over_npr_frame_path(const std::vector<uint8_t>& original) {
    npr::rf::NprFrameCodec codec{};
    npr::rf::Ipv4Segmenter segmenter{};
    if (!segmenter.start_session(original.data(), original.size())) {
        return false;
    }

    npr::rf::Ipv4Reassembly reassembly{};
    std::array<uint8_t, npr::protocol::segmenter::kMaxPacketBytes> out{};
    uint64_t now_us = 0u;
    bool completed = false;
    size_t completed_size = 0u;

    while (segmenter.active()) {
        npr::rf::Ipv4SegmentView seg{};
        if (!segmenter.next_segment(&seg)) {
            return false;
        }

        std::array<uint8_t, 300u> payload{};
        payload[0] = npr::rf::NprFrameCodec::with_even_parity_7bit(kClientId);
        payload[1] = npr::protocol::proto_id::kIpv4;
        payload[2] = seg.segmenter;
        std::memcpy(payload.data() + 3u, seg.payload, seg.payload_size);

        size_t payload_size = 3u + seg.payload_size;
        if (payload_size < kMinEncodedPayloadBytes) {
            payload_size = kMinEncodedPayloadBytes;
        }

        std::array<uint8_t, 384u> fec{};
        size_t fec_size = 0u;
        if (!codec.encode(payload.data(), payload_size, fec.data(), fec.size(), &fec_size)) {
            return false;
        }

        std::array<uint8_t, 384u> decoded{};
        const auto dec = codec.decode(fec.data(), fec_size, decoded.data(), decoded.size());
        if (!dec.ok || dec.decoded_size < 4u) {
            return false;
        }
        if ((decoded[1] & 0x7Fu) != npr::protocol::proto_id::kIpv4) {
            return false;
        }

        const auto reasm = reassembly.ingest(
            decoded[2],
            decoded.data() + 3u,
            dec.decoded_size - 3u,
            now_us,
            out.data(),
            out.size()
        );
        if (reasm.packet_completed) {
            completed = true;
            completed_size = reasm.packet_size;
        }

        if (!segmenter.mark_segment_sent()) {
            return false;
        }
        now_us += 1000u;
    }

    if (!completed || completed_size != original.size()) {
        return false;
    }
    return std::memcmp(out.data(), original.data(), original.size()) == 0;
}

}  // namespace

TEST_CASE("ipv4_frame_path.roundtrip_300B_with_short_last_segment_padding") {
    const auto packet = make_icmp_echo_ipv4_packet(300u, 0x1234u);
    REQUIRE(roundtrip_over_npr_frame_path(packet));
}

TEST_CASE("ipv4_frame_path.roundtrip_selected_sizes") {
    const std::array<size_t, 9u> sizes = {56u, 84u, 128u, 253u, 300u, 512u, 777u, 1024u, 1500u};
    uint16_t seq = 1u;
    for (const size_t size : sizes) {
        const auto packet = make_icmp_echo_ipv4_packet(size, seq++);
        REQUIRE(roundtrip_over_npr_frame_path(packet));
    }
}
