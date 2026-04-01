#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/typed_section.hpp"

/// DHCP server configuration schema and validation helpers.
namespace prf::net::dhcps::cfg {

struct DhcpServerStaticConfig final {
    bool enabled = false;
    std::string interface{};
    std::string pool{};
    uint32_t lease_time_s = 43200u;
    uint32_t offer_timeout_s = 15u;
    bool send_router = true;
    bool send_dns = true;
    bool send_ntp = false;
    bool ntp_server1_active = false;
    uint32_t ntp_server1 = 0u;
    bool ntp_server2_active = false;
    uint32_t ntp_server2 = 0u;
    std::string domain_name{};
    bool mtu_active = false;
    uint16_t mtu = 1500u;
};

struct DhcpServerSectionDefaults final {
    bool enabled = false;
    std::string interface{};
    std::string pool{};
    uint64_t lease_time_s = 43200u;
    uint64_t offer_timeout_s = 15u;
    bool send_router = true;
    bool send_dns = true;
    bool send_ntp = false;
    bool ntp_server1_active = false;
    uint64_t ntp_server1 = 0u;
    bool ntp_server2_active = false;
    uint64_t ntp_server2 = 0u;
    std::string domain_name{};
    bool mtu_active = false;
    uint64_t mtu = 1500u;
};

namespace validators {

bool lease_time_s(prf::config::ConfigValue* value);
bool offer_timeout_s(prf::config::ConfigValue* value);
bool mtu(prf::config::ConfigValue* value);

}  // namespace validators

#define PRF_NET_DHCPS_CONFIG_KEY_TABLE(X) \
    X(DhcpEnabled, "enabled", bool, false, nullptr) \
    X(DhcpInterface, "interface", std::string, std::string(), nullptr) \
    X(DhcpPool, "pool", std::string, std::string(), nullptr) \
    X(DhcpLeaseTimeS, "lease_time_s", uint64_t, static_cast<uint64_t>(43200u), &validators::lease_time_s) \
    X(DhcpOfferTimeoutS, "offer_timeout_s", uint64_t, static_cast<uint64_t>(15u), &validators::offer_timeout_s) \
    X(DhcpSendRouter, "send_router", bool, true, nullptr) \
    X(DhcpSendDns, "send_dns", bool, true, nullptr) \
    X(DhcpSendNtp, "send_ntp", bool, false, nullptr) \
    X(DhcpNtpServer1Active, "ntp_server1_active", bool, false, nullptr) \
    X(DhcpNtpServer1, "ntp_server1", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(DhcpNtpServer2Active, "ntp_server2_active", bool, false, nullptr) \
    X(DhcpNtpServer2, "ntp_server2", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(DhcpDomainName, "domain_name", std::string, std::string(), nullptr) \
    X(DhcpMtuActive, "mtu_active", bool, false, nullptr) \
    X(DhcpMtu, "mtu", uint64_t, static_cast<uint64_t>(1500u), &validators::mtu)

PRF_NET_DHCPS_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

DhcpServerSectionDefaults dhcp_server_section_defaults(std::string_view section_name);

struct DhcpServerConfigSectionDefinition final {
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        const DhcpServerSectionDefaults defaults = dhcp_server_section_defaults(section_name);
        std::vector<SectionKeySpec> keys{};
        keys.reserve(15u);
        keys.push_back(SectionKeySpec{std::string(DhcpEnabled::name()), prf::config::ConfigValue(defaults.enabled), DhcpEnabled::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpInterface::name()), prf::config::ConfigValue(defaults.interface), DhcpInterface::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpPool::name()), prf::config::ConfigValue(defaults.pool), DhcpPool::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpLeaseTimeS::name()), prf::config::ConfigValue(defaults.lease_time_s), DhcpLeaseTimeS::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpOfferTimeoutS::name()), prf::config::ConfigValue(defaults.offer_timeout_s), DhcpOfferTimeoutS::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpSendRouter::name()), prf::config::ConfigValue(defaults.send_router), DhcpSendRouter::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpSendDns::name()), prf::config::ConfigValue(defaults.send_dns), DhcpSendDns::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpSendNtp::name()), prf::config::ConfigValue(defaults.send_ntp), DhcpSendNtp::validator()});
        keys.push_back(SectionKeySpec{
            std::string(DhcpNtpServer1Active::name()),
            prf::config::ConfigValue(defaults.ntp_server1_active),
            DhcpNtpServer1Active::validator(),
        });
        keys.push_back(SectionKeySpec{
            std::string(DhcpNtpServer1::name()),
            prf::config::ConfigValue(defaults.ntp_server1),
            DhcpNtpServer1::validator(),
            prf::config::ConfigSchemaType::Ip4,
        });
        keys.push_back(SectionKeySpec{
            std::string(DhcpNtpServer2Active::name()),
            prf::config::ConfigValue(defaults.ntp_server2_active),
            DhcpNtpServer2Active::validator(),
        });
        keys.push_back(SectionKeySpec{
            std::string(DhcpNtpServer2::name()),
            prf::config::ConfigValue(defaults.ntp_server2),
            DhcpNtpServer2::validator(),
            prf::config::ConfigSchemaType::Ip4,
        });
        keys.push_back(SectionKeySpec{std::string(DhcpDomainName::name()), prf::config::ConfigValue(defaults.domain_name), DhcpDomainName::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpMtuActive::name()), prf::config::ConfigValue(defaults.mtu_active), DhcpMtuActive::validator()});
        keys.push_back(SectionKeySpec{std::string(DhcpMtu::name()), prf::config::ConfigValue(defaults.mtu), DhcpMtu::validator()});
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

using DhcpServerConfigSection = prf::config::TypedConfigSection<DhcpServerConfigSectionDefinition>;

inline prf::config::SectionSchema make_dhcp_server_section_schema(const std::string& section_name) {
    return DhcpServerConfigSectionDefinition::schema(section_name);
}

std::optional<DhcpServerStaticConfig> parse_dhcp_server_config(const DhcpServerConfigSection& section);
bool dhcp_server_config_is_valid(const DhcpServerConfigSection& section);

#undef PRF_NET_DHCPS_CONFIG_KEY_TABLE

}  // namespace prf::net::dhcps::cfg
