#include <array>

#include <catch2/catch_test_macros.hpp>

#include "net/eth/arp_event.hpp"

namespace {

std::array<uint8_t, 42> make_arp_request_frame() {
    std::array<uint8_t, 42> frame{};
    // Ethernet header.
    frame[0] = 0xFF; frame[1] = 0xFF; frame[2] = 0xFF; frame[3] = 0xFF; frame[4] = 0xFF; frame[5] = 0xFF;
    frame[6] = 0x02; frame[7] = 0x11; frame[8] = 0x22; frame[9] = 0x33; frame[10] = 0x44; frame[11] = 0x55;
    frame[12] = 0x08; frame[13] = 0x06;
    // ARP payload.
    frame[14] = 0x00; frame[15] = 0x01;  // htype ethernet
    frame[16] = 0x08; frame[17] = 0x00;  // ptype ipv4
    frame[18] = 0x06;                    // hlen
    frame[19] = 0x04;                    // plen
    frame[20] = 0x00; frame[21] = 0x01;  // op request
    frame[22] = 0x02; frame[23] = 0x11; frame[24] = 0x22; frame[25] = 0x33; frame[26] = 0x44; frame[27] = 0x55;
    frame[28] = 192; frame[29] = 168; frame[30] = 1; frame[31] = 77;  // sender ip
    frame[32] = 0x00; frame[33] = 0x00; frame[34] = 0x00; frame[35] = 0x00; frame[36] = 0x00; frame[37] = 0x00;
    frame[38] = 192; frame[39] = 168; frame[40] = 1; frame[41] = 1;  // target ip
    return frame;
}

}  // namespace

TEST_CASE("eth_arp_event.parser_extracts_request_fields") {
    const auto frame = make_arp_request_frame();
    prf::net::eth::ArpFrameEvent event{};
    REQUIRE(prf::net::eth::parse_arp_frame_event(frame.data(), frame.size(), true, &event));
    CHECK(event.ingress);
    CHECK(event.operation == 1u);
    CHECK(event.sender_mac[0] == 0x02u);
    CHECK(event.sender_mac[5] == 0x55u);
    CHECK(event.sender_ip == 0xC0A8014Du);
    CHECK(event.target_ip == 0xC0A80101u);
}

TEST_CASE("eth_arp_event.parser_rejects_non_arp_or_invalid_shape") {
    auto frame = make_arp_request_frame();
    frame[12] = 0x08;
    frame[13] = 0x00;  // ipv4 ethertype
    prf::net::eth::ArpFrameEvent event{};
    CHECK_FALSE(prf::net::eth::parse_arp_frame_event(frame.data(), frame.size(), true, &event));

    frame = make_arp_request_frame();
    frame[19] = 0x06;  // invalid plen
    CHECK_FALSE(prf::net::eth::parse_arp_frame_event(frame.data(), frame.size(), true, &event));
}
