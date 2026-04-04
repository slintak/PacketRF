#include <array>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "net/dhcps/dhcp_wire.hpp"

namespace {

std::vector<uint8_t> make_request(
    const prf::net::dhcps::wire::MessageType message_type,
    const uint32_t xid,
    const std::array<uint8_t, 6>& mac,
    const uint32_t requested_ip = 0u,
    const uint32_t server_id = 0u,
    const std::vector<uint8_t>& client_id = {},
    const char* hostname = nullptr,
    const uint16_t flags = 0x8000u
) {
    std::vector<uint8_t> bytes(240u, 0u);
    bytes[0] = prf::net::dhcps::wire::kBootRequest;
    bytes[1] = prf::net::dhcps::wire::kHtypeEthernet;
    bytes[2] = prf::net::dhcps::wire::kHlenEthernet;
    bytes[4] = static_cast<uint8_t>((xid >> 24) & 0xFFu);
    bytes[5] = static_cast<uint8_t>((xid >> 16) & 0xFFu);
    bytes[6] = static_cast<uint8_t>((xid >> 8) & 0xFFu);
    bytes[7] = static_cast<uint8_t>(xid & 0xFFu);
    bytes[10] = static_cast<uint8_t>((flags >> 8) & 0xFFu);
    bytes[11] = static_cast<uint8_t>(flags & 0xFFu);
    for (size_t i = 0; i < mac.size(); ++i) {
        bytes[28u + i] = mac[i];
    }
    bytes[236] = 0x63u;
    bytes[237] = 0x82u;
    bytes[238] = 0x53u;
    bytes[239] = 0x63u;

    auto append = [&](const uint8_t code, const std::vector<uint8_t>& payload) {
        bytes.push_back(code);
        bytes.push_back(static_cast<uint8_t>(payload.size()));
        bytes.insert(bytes.end(), payload.begin(), payload.end());
    };

    append(53u, {static_cast<uint8_t>(message_type)});
    if (requested_ip != 0u) {
        append(50u, {
                        static_cast<uint8_t>((requested_ip >> 24) & 0xFFu),
                        static_cast<uint8_t>((requested_ip >> 16) & 0xFFu),
                        static_cast<uint8_t>((requested_ip >> 8) & 0xFFu),
                        static_cast<uint8_t>(requested_ip & 0xFFu),
                    });
    }
    if (server_id != 0u) {
        append(54u, {
                        static_cast<uint8_t>((server_id >> 24) & 0xFFu),
                        static_cast<uint8_t>((server_id >> 16) & 0xFFu),
                        static_cast<uint8_t>((server_id >> 8) & 0xFFu),
                        static_cast<uint8_t>(server_id & 0xFFu),
                    });
    }
    if (!client_id.empty()) {
        append(61u, client_id);
    }
    if (hostname != nullptr) {
        append(12u, std::vector<uint8_t>(hostname, hostname + std::char_traits<char>::length(hostname)));
    }
    bytes.push_back(255u);
    return bytes;
}

}  // namespace

TEST_CASE("dhcp_wire.parses_message_type_and_identity") {
    const auto bytes = make_request(
        prf::net::dhcps::wire::MessageType::Request,
        0x12345678u,
        {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u},
        0xC0A80120u,
        0xC0A80101u,
        {0x01u, 0xAAu, 0xBBu},
        "bad host!"
    );
    prf::net::dhcps::wire::ParsedMessage parsed{};
    REQUIRE(prf::net::dhcps::wire::parse_message(bytes, &parsed));
    CHECK(parsed.message_type == prf::net::dhcps::wire::MessageType::Request);
    CHECK(parsed.requested_ip_present);
    CHECK(parsed.requested_ip == 0xC0A80120u);
    CHECK(parsed.server_identifier_present);
    CHECK(parsed.server_identifier == 0xC0A80101u);
    CHECK(parsed.client_identifier_len == 3u);
    CHECK(parsed.hostname_present);
    CHECK(std::string(reinterpret_cast<const char*>(parsed.hostname.data())) == "bad-host-");
}

TEST_CASE("dhcp_wire.encodes_response_options_and_reply_destination") {
    prf::net::dhcps::wire::ReplySpec spec{};
    spec.message_type = prf::net::dhcps::wire::MessageType::Ack;
    spec.xid = 0x01020304u;
    spec.flags = 0x8000u;
    spec.yiaddr = 0xC0A80120u;
    spec.mac = {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u};
    spec.server_identifier = 0xC0A80101u;
    spec.subnet_mask = 0xFFFFFF00u;
    spec.router_active = true;
    spec.router = 0xC0A80101u;
    spec.dns_active = true;
    spec.dns_server = 0x08080808u;
    spec.domain_name = "packetrf";
    spec.mtu_active = true;
    spec.mtu = 1500u;
    spec.ntp_servers[0] = 0x01020304u;
    spec.ntp_server_count = 1u;
    spec.lease_time_s = 3600u;

    std::array<uint8_t, prf::net::dhcps::wire::kMaxReplyBytes> bytes{};
    size_t out_size = 0u;
    REQUIRE(prf::net::dhcps::wire::encode_reply(spec, &bytes, &out_size));
    CHECK(out_size > 240u);
    CHECK(prf::net::dhcps::wire::renewal_t1_s(3600u) == 1800u);
    CHECK(prf::net::dhcps::wire::rebinding_t2_s(3600u) == 3150u);
    CHECK(prf::net::dhcps::wire::broadcast_address(0xC0A80120u, 0xFFFFFF00u) == 0xC0A801FFu);

    const auto req = make_request(prf::net::dhcps::wire::MessageType::Discover, 1u, {1, 2, 3, 4, 5, 6}, 0u, 0u, {}, nullptr, 0u);
    prf::net::dhcps::wire::ParsedMessage parsed{};
    REQUIRE(prf::net::dhcps::wire::parse_message(req, &parsed));
    parsed.yiaddr = 0xC0A80120u;
    const auto dst = prf::net::dhcps::wire::select_reply_destination(parsed, 0xC0A80120u);
    CHECK(dst.ipv4 == 0xC0A80120u);
    CHECK_FALSE(dst.broadcast);
}
