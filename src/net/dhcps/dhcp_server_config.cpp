#include "net/dhcps/dhcp_server_config.hpp"

namespace prf::net::dhcps::cfg {

namespace {

bool validate_ntp_server(const bool active, const uint32_t ip) {
    return !active || ip != 0u;
}

}  // namespace

namespace validators {

bool lease_time_s(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    return value->as_uint64(&raw) && raw >= 60u && raw <= 604800u;
}

bool offer_timeout_s(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    return value->as_uint64(&raw) && raw >= 1u && raw <= 60u;
}

bool mtu(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t raw = 0u;
    return value->as_uint64(&raw) && raw >= 576u && raw <= 1500u;
}

}  // namespace validators

DhcpServerSectionDefaults dhcp_server_section_defaults(const std::string_view section_name) {
    DhcpServerSectionDefaults defaults{};
    if (section_name == "dhcps1") {
        defaults.enabled = true;
        defaults.interface = "us0";
        defaults.pool = "pool2";
    } else if (section_name == "dhcps2") {
        defaults.enabled = true;
        defaults.interface = "et1";
        defaults.pool = "pool1";
    }
    return defaults;
}

std::optional<DhcpServerStaticConfig> parse_dhcp_server_config(const DhcpServerConfigSection& section) {
    if (!section.valid()) {
        return std::nullopt;
    }

    DhcpServerStaticConfig out{};
    out.enabled = section.get<DhcpEnabled>();
    out.interface = section.get<DhcpInterface>();
    out.pool = section.get<DhcpPool>();
    out.lease_time_s = static_cast<uint32_t>(section.get<DhcpLeaseTimeS>());
    out.offer_timeout_s = static_cast<uint32_t>(section.get<DhcpOfferTimeoutS>());
    out.send_router = section.get<DhcpSendRouter>();
    out.send_dns = section.get<DhcpSendDns>();
    out.send_ntp = section.get<DhcpSendNtp>();
    out.ntp_server1_active = section.get<DhcpNtpServer1Active>();
    out.ntp_server1 = static_cast<uint32_t>(section.get<DhcpNtpServer1>());
    out.ntp_server2_active = section.get<DhcpNtpServer2Active>();
    out.ntp_server2 = static_cast<uint32_t>(section.get<DhcpNtpServer2>());
    out.domain_name = section.get<DhcpDomainName>();
    out.mtu_active = section.get<DhcpMtuActive>();
    out.mtu = static_cast<uint16_t>(section.get<DhcpMtu>());

    if (!out.enabled) {
        return out;
    }
    if (out.interface.empty() || out.pool.empty()) {
        return std::nullopt;
    }
    if (out.lease_time_s < 60u || out.lease_time_s > 604800u) {
        return std::nullopt;
    }
    if (out.offer_timeout_s < 1u || out.offer_timeout_s > 60u) {
        return std::nullopt;
    }
    if (!validate_ntp_server(out.ntp_server1_active, out.ntp_server1) || !validate_ntp_server(out.ntp_server2_active, out.ntp_server2)) {
        return std::nullopt;
    }
    if (out.mtu_active && (out.mtu < 576u || out.mtu > 1500u)) {
        return std::nullopt;
    }
    return out;
}

bool dhcp_server_config_is_valid(const DhcpServerConfigSection& section) {
    return parse_dhcp_server_config(section).has_value();
}

}  // namespace prf::net::dhcps::cfg
