#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/typed_section.hpp"

namespace prf::net::cfg {

/// Supported IPv4 configuration modes for host-side interfaces such as Ethernet.
enum class Ipv4ConfigMode : uint8_t {
    Disabled = 0u,
    Static,
    Dhcp,
    FromPool,
};

namespace validators {

/// Validates host-side interface mode string (`disabled|static|dhcp`) for generic host interfaces.
bool ipv4_mode(prf::config::ConfigValue* value);
/// Validates USB service interface mode string (`disabled|static|dhcp|from-pool`).
bool usb_ipv4_mode(prf::config::ConfigValue* value);
bool ppp_address_mode(prf::config::ConfigValue* value);
/// Validates optional Ethernet MAC string in `aa:bb:cc:dd:ee:ff` form.
bool optional_mac_address(prf::config::ConfigValue* value);
/// Validates PARP mode (`standard|proxy`).
bool parp_mode(prf::config::ConfigValue* value);
/// Validates PARP match policy (`in-range|out-of-range`).
bool parp_match(prf::config::ConfigValue* value);
/// Validates optional interface name used as PARP target interface.
bool optional_interface_name(prf::config::ConfigValue* value);

}  // namespace validators

/// Parses textual MAC address (`aa:bb:cc:dd:ee:ff`) into 6 bytes.
bool parse_mac_address(const std::string& text, std::array<uint8_t, 6>* out_mac);

/// Default IPv4 mode for future host-side interfaces.
inline std::string default_ipv4_mode() {
    return "dhcp";
}

inline std::string default_usb_ipv4_mode() {
    return "from-pool";
}

inline std::string default_parp_mode() {
    return "standard";
}

inline std::string default_eth_parp_mode() {
    return "proxy";
}

inline std::string default_parp_match() {
    return "in-range";
}

inline std::string default_eth_parp_match() {
    return "out-of-range";
}

#define PRF_NET_PPP_CONFIG_KEY_TABLE(X) \
    X(PppEnabled, "enabled", bool, true, nullptr) \
    X(PppAddressMode, "address_mode", std::string, std::string("static"), &validators::ppp_address_mode) \
    X(PppPool, "pool", std::string, std::string(), nullptr) \
    X(PppLocalIp, "local_ip", uint64_t, static_cast<uint64_t>(0x0A0A0001u), nullptr) \
    X(PppPeerIp, "peer_ip", uint64_t, static_cast<uint64_t>(0x0A0A0002u), nullptr) \
    X(PppDnsActive, "dns_active", bool, false, nullptr) \
    X(PppDnsServer, "dns_server", uint64_t, static_cast<uint64_t>(0u), nullptr)

PRF_NET_PPP_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

/// Typed schema definition for PPP sections such as `ppp1`.
struct PppConfigSectionDefinition final {
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        std::vector<SectionKeySpec> keys{};
        keys.reserve(7u);
        PRF_NET_PPP_CONFIG_KEY_TABLE(CONFIG_APPEND_KEY_SPEC_VALIDATED)
        prf::config::mark_schema_key_type(&keys, PppLocalIp::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, PppPeerIp::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, PppDnsServer::name(), prf::config::ConfigSchemaType::Ip4);
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

/// Typed PPP config facade.
using PppConfigSection = prf::config::TypedConfigSection<PppConfigSectionDefinition>;

inline prf::config::SectionSchema make_ppp_section_schema(const std::string& section_name) {
    return PppConfigSectionDefinition::schema(section_name);
}

inline Ipv4ConfigMode effective_ppp_address_mode(const PppConfigSection& section) {
    const std::string mode = section.get<PppAddressMode>();
    if (mode == "from-pool") {
        return Ipv4ConfigMode::FromPool;
    }
    return Ipv4ConfigMode::Static;
}

#undef PRF_NET_PPP_CONFIG_KEY_TABLE

#define PRF_NET_ETH_CONFIG_KEY_TABLE(X) \
    X(EthMode, "mode", std::string, default_ipv4_mode(), &validators::ipv4_mode) \
    X(EthPool, "pool", std::string, std::string("pool1"), nullptr) \
    X(EthIp, "ip", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(EthSubnetMask, "subnet_mask", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(EthGateway, "gateway", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(EthDnsActive, "dns_active", bool, false, nullptr) \
    X(EthDnsServer, "dns_server", uint64_t, static_cast<uint64_t>(0u), nullptr) \
    X(EthMac, "mac", std::string, std::string(), &validators::optional_mac_address) \
    X(EthParpMode, "parp_mode", std::string, default_eth_parp_mode(), &validators::parp_mode) \
    X(EthParpPool, "parp_pool", std::string, std::string("pool1"), nullptr) \
    X(EthParpMatch, "parp_match", std::string, default_eth_parp_match(), &validators::parp_match) \
    X(EthParpTargetInterface, "parp_target_interface", std::string, std::string("np2"), &validators::optional_interface_name)

PRF_NET_ETH_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

/// Typed schema definition for Ethernet-style IPv4 sections such as `et1`.
struct EthConfigSectionDefinition final {
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        std::vector<SectionKeySpec> keys{};
        keys.reserve(12u);
        PRF_NET_ETH_CONFIG_KEY_TABLE(CONFIG_APPEND_KEY_SPEC_VALIDATED)
        prf::config::mark_schema_key_type(&keys, EthIp::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, EthSubnetMask::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, EthGateway::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, EthDnsServer::name(), prf::config::ConfigSchemaType::Ip4);
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

/// Typed Ethernet config facade.
using EthConfigSection = prf::config::TypedConfigSection<EthConfigSectionDefinition>;

inline prf::config::SectionSchema make_eth_section_schema(const std::string& section_name) {
    return EthConfigSectionDefinition::schema(section_name);
}

/// Converts stored mode string to compact enum used by runtime code.
inline Ipv4ConfigMode effective_ipv4_mode(const EthConfigSection& section) {
    const std::string mode = section.get<EthMode>();
    if (mode == "static") {
        return Ipv4ConfigMode::Static;
    }
    if (mode == "dhcp") {
        return Ipv4ConfigMode::Dhcp;
    }
    return Ipv4ConfigMode::Disabled;
}

#undef PRF_NET_ETH_CONFIG_KEY_TABLE

#define PRF_NET_USB_CONFIG_KEY_TABLE(X) \
    X(UsbMode, "mode", std::string, default_usb_ipv4_mode(), &validators::usb_ipv4_mode) \
    X(UsbPool, "pool", std::string, std::string("pool2"), nullptr) \
    X(UsbIp, "ip", uint64_t, static_cast<uint64_t>(0x0A0A0002u), nullptr) \
    X(UsbSubnetMask, "subnet_mask", uint64_t, static_cast<uint64_t>(0xFFFFFF00u), nullptr) \
    X(UsbGateway, "gateway", uint64_t, static_cast<uint64_t>(0x0A0A0001u), nullptr) \
    X(UsbDnsActive, "dns_active", bool, true, nullptr) \
    X(UsbDnsServer, "dns_server", uint64_t, static_cast<uint64_t>(0x0A0A0001u), nullptr) \
    X(UsbParpMode, "parp_mode", std::string, default_parp_mode(), &validators::parp_mode) \
    X(UsbParpPool, "parp_pool", std::string, std::string("pool1"), nullptr) \
    X(UsbParpMatch, "parp_match", std::string, default_parp_match(), &validators::parp_match) \
    X(UsbParpTargetInterface, "parp_target_interface", std::string, std::string("np2"), &validators::optional_interface_name)

PRF_NET_USB_CONFIG_KEY_TABLE(CONFIG_DEFINE_KEY_STRUCT_VALIDATED)

/// Typed schema definition for USB Ethernet-style IPv4 sections such as `us0`.
struct UsbConfigSectionDefinition final {
    static prf::config::SectionSchema schema(const std::string& section_name) {
        using prf::config::SectionKeySpec;
        std::vector<SectionKeySpec> keys{};
        keys.reserve(11u);
        PRF_NET_USB_CONFIG_KEY_TABLE(CONFIG_APPEND_KEY_SPEC_VALIDATED)
        prf::config::mark_schema_key_type(&keys, UsbIp::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, UsbSubnetMask::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, UsbGateway::name(), prf::config::ConfigSchemaType::Ip4);
        prf::config::mark_schema_key_type(&keys, UsbDnsServer::name(), prf::config::ConfigSchemaType::Ip4);
        return prf::config::SectionSchema(section_name, std::move(keys));
    }
};

/// Typed USB config facade.
using UsbConfigSection = prf::config::TypedConfigSection<UsbConfigSectionDefinition>;

inline prf::config::SectionSchema make_usb_section_schema(const std::string& section_name) {
    return UsbConfigSectionDefinition::schema(section_name);
}

/// Converts stored USB mode string to compact enum used by runtime code.
inline Ipv4ConfigMode effective_ipv4_mode(const UsbConfigSection& section) {
    const std::string mode = section.get<UsbMode>();
    if (mode == "static") {
        return Ipv4ConfigMode::Static;
    }
    if (mode == "dhcp") {
        return Ipv4ConfigMode::Dhcp;
    }
    if (mode == "from-pool") {
        return Ipv4ConfigMode::FromPool;
    }
    return Ipv4ConfigMode::Disabled;
}

#undef PRF_NET_USB_CONFIG_KEY_TABLE

}  // namespace prf::net::cfg
