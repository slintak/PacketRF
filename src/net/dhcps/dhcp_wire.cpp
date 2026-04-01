/**
 * This file contains code derived from the DHCP server implementation
 * originally developed by Espressif Systems and distributed as part of ESP-IDF.
 *
 * Original source: ESP-IDF DHCP server (dhcpserver.c / dhcpserver.h)
 * Copyright (c) Espressif Systems.
 *
 * Portions of the original implementation have been adapted and modified
 * for use in the PacketRF project.
 *
 * The original code is licensed under the Apache License, Version 2.0.
 * In accordance with the license terms, the portions of this file derived
 * from that implementation are also distributed under the Apache License,
 * Version 2.0.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "net/dhcps/dhcp_wire.hpp"

#include <algorithm>
#include <cstring>

/// @namespace prf::net::dhcps::wire
///
/// DHCP server, wire format implementation used by the PacketRF networking stack.
///
/// This implementation is derived from the DHCP server originally provided
/// in ESP-IDF by Espressif Systems. Parts of the original C implementation
/// (dhcpserver.c / dhcpserver.h) have been adapted and refactored for use
/// in the PacketRF firmware.
///
/// The derived portions of this code are distributed under the Apache License
/// Version 2.0, in accordance with the license of the original implementation.
namespace prf::net::dhcps::wire {

namespace {

uint16_t load_be16(const uint8_t* const in) {
    return static_cast<uint16_t>((static_cast<uint16_t>(in[0]) << 8) | static_cast<uint16_t>(in[1]));
}

uint32_t load_be32(const uint8_t* const in) {
    return (static_cast<uint32_t>(in[0]) << 24) | (static_cast<uint32_t>(in[1]) << 16) | (static_cast<uint32_t>(in[2]) << 8) |
           static_cast<uint32_t>(in[3]);
}

void store_be16(const uint16_t value, uint8_t* const out) {
    out[0] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    out[1] = static_cast<uint8_t>(value & 0xFFu);
}

void store_be32(const uint32_t value, uint8_t* const out) {
    out[0] = static_cast<uint8_t>((value >> 24) & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 16) & 0xFFu);
    out[2] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    out[3] = static_cast<uint8_t>(value & 0xFFu);
}

constexpr size_t kFixedHeaderBytes = 236u;

bool append_option_header(const uint8_t code, const uint8_t len, uint8_t* const out, const size_t capacity, size_t* const cursor) {
    if (out == nullptr || cursor == nullptr || *cursor + 2u + len > capacity) {
        return false;
    }
    out[(*cursor)++] = code;
    out[(*cursor)++] = len;
    return true;
}

bool append_u8_option(const uint8_t code, const uint8_t value, uint8_t* const out, const size_t capacity, size_t* const cursor) {
    if (!append_option_header(code, 1u, out, capacity, cursor)) {
        return false;
    }
    out[(*cursor)++] = value;
    return true;
}

bool append_u16_option(const uint8_t code, const uint16_t value, uint8_t* const out, const size_t capacity, size_t* const cursor) {
    if (!append_option_header(code, 2u, out, capacity, cursor)) {
        return false;
    }
    store_be16(value, &out[*cursor]);
    *cursor += 2u;
    return true;
}

bool append_u32_option(const uint8_t code, const uint32_t value, uint8_t* const out, const size_t capacity, size_t* const cursor) {
    if (!append_option_header(code, 4u, out, capacity, cursor)) {
        return false;
    }
    store_be32(value, &out[*cursor]);
    *cursor += 4u;
    return true;
}

bool append_bytes_option(
    const uint8_t code,
    std::span<const uint8_t> value,
    uint8_t* const out,
    const size_t capacity,
    size_t* const cursor
) {
    if (value.size() > 255u || !append_option_header(code, static_cast<uint8_t>(value.size()), out, capacity, cursor)) {
        return false;
    }
    if (!value.empty()) {
        std::memcpy(&out[*cursor], value.data(), value.size());
        *cursor += value.size();
    }
    return true;
}

bool has_magic_cookie(std::span<const uint8_t> bytes) {
    return bytes.size() >= kFixedHeaderBytes + 4u && load_be32(bytes.data() + kFixedHeaderBytes) == kMagicCookie;
}

}  // namespace

bool parse_message(const std::span<const uint8_t> bytes, ParsedMessage* const out) {
    if (out == nullptr) {
        return false;
    }
    *out = {};
    if (bytes.size() < kFixedHeaderBytes + 4u || !has_magic_cookie(bytes)) {
        return false;
    }

    out->valid = true;
    out->ethernet_client = bytes[1] == kHtypeEthernet && bytes[2] >= kHlenEthernet;
    out->xid = load_be32(bytes.data() + 4u);
    out->flags = load_be16(bytes.data() + 10u);
    out->ciaddr = load_be32(bytes.data() + 12u);
    out->yiaddr = load_be32(bytes.data() + 16u);
    out->giaddr = load_be32(bytes.data() + 24u);
    std::memcpy(out->mac.data(), bytes.data() + 28u, out->mac.size());

    size_t offset = kFixedHeaderBytes + 4u;
    while (offset < bytes.size()) {
        const uint8_t code = bytes[offset++];
        if (code == static_cast<uint8_t>(OptionCode::Pad)) {
            continue;
        }
        if (code == static_cast<uint8_t>(OptionCode::End)) {
            return true;
        }
        if (offset >= bytes.size()) {
            return false;
        }
        const size_t len = bytes[offset++];
        if (offset + len > bytes.size()) {
            return false;
        }
        const uint8_t* const value = bytes.data() + offset;
        switch (static_cast<OptionCode>(code)) {
            case OptionCode::DhcpMessageType:
                if (len >= 1u) {
                    out->message_type = static_cast<MessageType>(value[0]);
                }
                break;
            case OptionCode::RequestedIpAddress:
                if (len == 4u) {
                    out->requested_ip_present = true;
                    out->requested_ip = load_be32(value);
                }
                break;
            case OptionCode::ServerIdentifier:
                if (len == 4u) {
                    out->server_identifier_present = true;
                    out->server_identifier = load_be32(value);
                }
                break;
            case OptionCode::ClientIdentifier: {
                const size_t copy_len = std::min(len, out->client_identifier.size());
                std::memcpy(out->client_identifier.data(), value, copy_len);
                out->client_identifier_len = copy_len;
                break;
            }
            case OptionCode::HostName:
                sanitize_hostname(std::span<const uint8_t>(value, len), &out->hostname, &out->hostname_present);
                break;
            default:
                break;
        }
        offset += len;
    }
    return true;
}

bool encode_reply(const ReplySpec& spec, uint8_t* const out, const size_t capacity, size_t* const out_size) {
    if (out == nullptr || out_size == nullptr || capacity < kFixedHeaderBytes + 4u) {
        return false;
    }
    std::memset(out, 0, capacity);
    out[0] = kBootReply;
    out[1] = kHtypeEthernet;
    out[2] = kHlenEthernet;
    store_be32(spec.xid, out + 4u);
    store_be16(spec.flags, out + 10u);
    store_be32(spec.ciaddr, out + 12u);
    store_be32(spec.yiaddr, out + 16u);
    store_be32(spec.server_identifier, out + 20u);
    store_be32(spec.giaddr, out + 24u);
    std::memcpy(out + 28u, spec.mac.data(), spec.mac.size());
    store_be32(kMagicCookie, out + kFixedHeaderBytes);

    size_t cursor = kFixedHeaderBytes + 4u;
    if (!append_u8_option(static_cast<uint8_t>(OptionCode::DhcpMessageType), static_cast<uint8_t>(spec.message_type), out, capacity, &cursor) ||
        !append_u32_option(static_cast<uint8_t>(OptionCode::ServerIdentifier), spec.server_identifier, out, capacity, &cursor)) {
        return false;
    }

    if (spec.message_type != MessageType::Nak) {
        if (!append_u32_option(static_cast<uint8_t>(OptionCode::SubnetMask), spec.subnet_mask, out, capacity, &cursor) ||
            !append_u32_option(static_cast<uint8_t>(OptionCode::BroadcastAddress), broadcast_address(spec.yiaddr, spec.subnet_mask), out, capacity, &cursor) ||
            !append_u32_option(static_cast<uint8_t>(OptionCode::IpAddressLeaseTime), spec.lease_time_s, out, capacity, &cursor) ||
            !append_u32_option(static_cast<uint8_t>(OptionCode::RenewalT1TimeValue), renewal_t1_s(spec.lease_time_s), out, capacity, &cursor) ||
            !append_u32_option(static_cast<uint8_t>(OptionCode::RebindingT2TimeValue), rebinding_t2_s(spec.lease_time_s), out, capacity, &cursor)) {
            return false;
        }
        if (spec.router_active &&
            !append_u32_option(static_cast<uint8_t>(OptionCode::Router), spec.router, out, capacity, &cursor)) {
            return false;
        }
        if (spec.dns_active &&
            !append_u32_option(static_cast<uint8_t>(OptionCode::DomainNameServer), spec.dns_server, out, capacity, &cursor)) {
            return false;
        }
        if (!spec.domain_name.empty() &&
            !append_bytes_option(
                static_cast<uint8_t>(OptionCode::DomainName),
                std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(spec.domain_name.data()), spec.domain_name.size()),
                out,
                capacity,
                &cursor
            )) {
            return false;
        }
        if (spec.mtu_active &&
            !append_u16_option(static_cast<uint8_t>(OptionCode::InterfaceMtu), spec.mtu, out, capacity, &cursor)) {
            return false;
        }
        if (spec.ntp_server_count != 0u) {
            const size_t bytes_len = spec.ntp_server_count * sizeof(uint32_t);
            if (!append_option_header(static_cast<uint8_t>(OptionCode::NetworkTimeProtocolServers), static_cast<uint8_t>(bytes_len), out, capacity, &cursor)) {
                return false;
            }
            for (size_t i = 0; i < spec.ntp_server_count; ++i) {
                store_be32(spec.ntp_servers[i], out + cursor);
                cursor += sizeof(uint32_t);
            }
        }
    }

    if (cursor >= capacity) {
        return false;
    }
    out[cursor++] = static_cast<uint8_t>(OptionCode::End);
    *out_size = cursor;
    return true;
}

bool encode_reply(const ReplySpec& spec, std::array<uint8_t, kMaxReplyBytes>* const out, size_t* const out_size) {
    return out != nullptr && encode_reply(spec, out->data(), out->size(), out_size);
}

ReplyDestination select_reply_destination(
    const ParsedMessage& request,
    const uint32_t reply_yiaddr,
    const uint32_t fallback_broadcast_ip
) {
    ReplyDestination out{};
    out.ipv4 = fallback_broadcast_ip;
    out.broadcast = true;
    if (request.giaddr != 0u) {
        out.ipv4 = request.giaddr;
        return out;
    }
    if (request.ciaddr != 0u) {
        out.ipv4 = request.ciaddr;
        out.broadcast = false;
        return out;
    }
    if ((request.flags & kFlagBroadcast) == 0u && reply_yiaddr != 0u) {
        out.ipv4 = reply_yiaddr;
        out.broadcast = false;
    }
    return out;
}

void sanitize_hostname(
    const std::span<const uint8_t> raw,
    std::array<uint8_t, kMaxHostnameLen>* const out,
    bool* const out_present
) {
    if (out == nullptr || out_present == nullptr) {
        return;
    }
    out->fill(0u);
    *out_present = false;
    if (raw.empty()) {
        return;
    }
    const size_t copy_len = std::min(raw.size(), out->size() - 1u);
    for (size_t i = 0; i < copy_len; ++i) {
        const char ch = static_cast<char>(raw[i]);
        const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' ||
                             ch == '_' || ch == '-';
        (*out)[i] = static_cast<uint8_t>(allowed ? ch : '-');
    }
    *out_present = true;
}

uint32_t broadcast_address(const uint32_t ip, const uint32_t subnet_mask) {
    return (ip & subnet_mask) | (~subnet_mask);
}

uint32_t renewal_t1_s(const uint32_t lease_time_s) {
    return lease_time_s / 2u;
}

uint32_t rebinding_t2_s(const uint32_t lease_time_s) {
    return (lease_time_s * 7u) / 8u;
}

}  // namespace prf::net::dhcps::wire
