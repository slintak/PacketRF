#include "npr/network_config.hpp"

#include <cstring>

#include "npr/callsign_codec.hpp"

namespace {

uint32_t read_u32_be(const uint8_t* const data) {
    if (data == nullptr) {
        return 0u;
    }
    return
        (static_cast<uint32_t>(data[0]) << 24u) |
        (static_cast<uint32_t>(data[1]) << 16u) |
        (static_cast<uint32_t>(data[2]) << 8u) |
        static_cast<uint32_t>(data[3]);
}

}  // namespace

namespace npr::rf {

void NprNetworkConfig::clear() {
    *this = {};
}

NprNetworkConfig::ConnectAckApplyResult NprNetworkConfig::apply_connect_ack_payload(
    const uint8_t* const data,
    const size_t len,
    const uint64_t now_us
) {
    ConnectAckApplyResult result{};
    if (data == nullptr || len < 59u) {
        return result;
    }

    NprNetworkConfig next = *this;
    next.valid = true;
    next.client_id = static_cast<uint8_t>(data[0] & npr::protocol::kClientIdMask);
    next.ip_start = read_u32_be(data + 17u);
    next.ip_size = read_u32_be(data + 21u);
    std::memcpy(next.master_callsign_field.data(), data + 25u, next.master_callsign_field.size());
    next.modem_ip = read_u32_be(data + 41u);
    next.subnet_mask = read_u32_be(data + 45u);
    next.default_route_active = (data[49u] != 0u);
    next.default_route = read_u32_be(data + 50u);
    next.dns_active = (data[54u] != 0u);
    next.dns_value = read_u32_be(data + 55u);
    next.updated_at_us = now_us;

    result.changed =
        (!valid) ||
        (client_id != next.client_id) ||
        (ip_start != next.ip_start) ||
        (ip_size != next.ip_size) ||
        (master_callsign_field != next.master_callsign_field) ||
        (modem_ip != next.modem_ip) ||
        (subnet_mask != next.subnet_mask) ||
        (default_route_active != next.default_route_active) ||
        (default_route != next.default_route) ||
        (dns_active != next.dns_active) ||
        (dns_value != next.dns_value);

    next.revision = result.changed ? (revision + 1u) : revision;
    *this = next;
    result.parsed = true;
    return result;
}

bool NprNetworkConfig::master_callsign_display(char* const out_display, const size_t out_size) const {
    if (out_display == nullptr || out_size == 0u) {
        return false;
    }
    char raw[17]{};
    if (!callsign_suffix_from_field(master_callsign_field.data(), raw, sizeof(raw))) {
        out_display[0] = '\0';
        return false;
    }
    callsign_suffix_to_display(raw, out_display, out_size);
    return true;
}

}  // namespace npr::rf

