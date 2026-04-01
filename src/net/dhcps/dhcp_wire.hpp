#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

/*
 * SPDX-FileCopyrightText: 2015-2025 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 */

/// Contains code adapted from Espressif DHCP server (tmp/dhcpserver.c/.h), Apache-2.0.
namespace prf::net::dhcps::wire {

constexpr uint8_t kBootRequest = 1u;
constexpr uint8_t kBootReply = 2u;
constexpr uint8_t kHtypeEthernet = 1u;
constexpr uint8_t kHlenEthernet = 6u;
constexpr uint16_t kServerPort = 67u;
constexpr uint16_t kClientPort = 68u;
constexpr uint16_t kFlagBroadcast = 0x8000u;
constexpr uint32_t kMagicCookie = 0x63825363u;
constexpr uint32_t kBroadcastIpv4 = 0xFFFFFFFFu;
constexpr size_t kOptionsCapacity = 312u;
constexpr size_t kMaxHostnameLen = 64u;
constexpr size_t kMaxClientIdentifierLen = 64u;
constexpr size_t kMaxReplyBytes = 576u;

enum class MessageType : uint8_t {
    Invalid = 0u,
    Discover = 1u,
    Offer = 2u,
    Request = 3u,
    Decline = 4u,
    Ack = 5u,
    Nak = 6u,
    Release = 7u,
};

enum class OptionCode : uint8_t {
    Pad = 0u,
    SubnetMask = 1u,
    Router = 3u,
    DomainNameServer = 6u,
    HostName = 12u,
    DomainName = 15u,
    InterfaceMtu = 26u,
    BroadcastAddress = 28u,
    NetworkTimeProtocolServers = 42u,
    RequestedIpAddress = 50u,
    IpAddressLeaseTime = 51u,
    DhcpMessageType = 53u,
    ServerIdentifier = 54u,
    ParameterRequestList = 55u,
    RenewalT1TimeValue = 58u,
    RebindingT2TimeValue = 59u,
    ClientIdentifier = 61u,
    End = 255u,
};

struct Packet final {
    uint8_t op = 0u;
    uint8_t htype = 0u;
    uint8_t hlen = 0u;
    uint8_t hops = 0u;
    uint32_t xid = 0u;
    uint16_t secs = 0u;
    uint16_t flags = 0u;
    uint32_t ciaddr = 0u;
    uint32_t yiaddr = 0u;
    uint32_t siaddr = 0u;
    uint32_t giaddr = 0u;
    std::array<uint8_t, 16> chaddr{};
    std::array<uint8_t, 64> sname{};
    std::array<uint8_t, 128> file{};
    std::array<uint8_t, kOptionsCapacity> options{};
};

struct ParsedMessage final {
    bool valid = false;
    bool ethernet_client = false;
    MessageType message_type = MessageType::Invalid;
    uint32_t xid = 0u;
    uint16_t flags = 0u;
    uint32_t ciaddr = 0u;
    uint32_t yiaddr = 0u;
    uint32_t giaddr = 0u;
    std::array<uint8_t, 6> mac{};
    bool requested_ip_present = false;
    uint32_t requested_ip = 0u;
    bool server_identifier_present = false;
    uint32_t server_identifier = 0u;
    size_t client_identifier_len = 0u;
    std::array<uint8_t, kMaxClientIdentifierLen> client_identifier{};
    std::array<uint8_t, kMaxHostnameLen> hostname{};
    bool hostname_present = false;
};

struct ReplySpec final {
    MessageType message_type = MessageType::Invalid;
    uint32_t xid = 0u;
    uint16_t flags = 0u;
    uint32_t ciaddr = 0u;
    uint32_t yiaddr = 0u;
    uint32_t giaddr = 0u;
    std::array<uint8_t, 6> mac{};
    uint32_t server_identifier = 0u;
    uint32_t subnet_mask = 0u;
    bool router_active = false;
    uint32_t router = 0u;
    bool dns_active = false;
    uint32_t dns_server = 0u;
    std::string_view domain_name{};
    bool mtu_active = false;
    uint16_t mtu = 0u;
    std::array<uint32_t, 2> ntp_servers{};
    size_t ntp_server_count = 0u;
    uint32_t lease_time_s = 0u;
};

struct ReplyDestination final {
    uint32_t ipv4 = kBroadcastIpv4;
    bool broadcast = true;
};

bool parse_message(std::span<const uint8_t> bytes, ParsedMessage* out);
bool encode_reply(const ReplySpec& spec, uint8_t* out, size_t capacity, size_t* out_size);
bool encode_reply(const ReplySpec& spec, std::array<uint8_t, kMaxReplyBytes>* out, size_t* out_size);
ReplyDestination select_reply_destination(
    const ParsedMessage& request,
    uint32_t reply_yiaddr,
    uint32_t fallback_broadcast_ip = kBroadcastIpv4
);
void sanitize_hostname(std::span<const uint8_t> raw, std::array<uint8_t, kMaxHostnameLen>* out, bool* out_present);
uint32_t broadcast_address(uint32_t ip, uint32_t subnet_mask);
uint32_t renewal_t1_s(uint32_t lease_time_s);
uint32_t rebinding_t2_s(uint32_t lease_time_s);

}  // namespace prf::net::dhcps::wire
