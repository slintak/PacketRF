#include "net/interface_config.hpp"

#include <string>

namespace prf::net::cfg::validators {

namespace {

bool is_valid_iface_char(const char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

}  // namespace

bool ipv4_mode(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw == "disabled" || raw == "static" || raw == "dhcp";
}

bool usb_ipv4_mode(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw == "disabled" || raw == "static" || raw == "dhcp" || raw == "from-pool";
}

bool ppp_address_mode(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw == "static" || raw == "from-pool";
}

bool optional_mac_address(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    if (raw.empty()) {
        return true;
    }
    std::array<uint8_t, 6> parsed{};
    return parse_mac_address(raw, &parsed);
}

bool parp_mode(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw == "standard" || raw == "disabled" || raw == "proxy";
}

bool parp_match(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    return raw == "in-range" || raw == "out-of-range";
}

bool optional_interface_name(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    if (raw.empty()) {
        return true;
    }
    if (raw.size() > 15u) {
        return false;
    }
    for (const char ch : raw) {
        if (!is_valid_iface_char(ch)) {
            return false;
        }
    }
    return true;
}

}  // namespace prf::net::cfg::validators

namespace prf::net::cfg {

namespace {

int hex_nibble(const char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

}  // namespace

bool parse_mac_address(const std::string& text, std::array<uint8_t, 6>* const out_mac) {
    if (out_mac == nullptr) {
        return false;
    }
    if (text.size() != 17u) {
        return false;
    }
    std::array<uint8_t, 6> parsed{};
    for (size_t i = 0; i < 6u; ++i) {
        const size_t base = i * 3u;
        const int hi = hex_nibble(text[base]);
        const int lo = hex_nibble(text[base + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        parsed[i] = static_cast<uint8_t>((hi << 4) | lo);
        if (i < 5u && text[base + 2u] != ':') {
            return false;
        }
    }
    // Require unicast address. Multicast L2 source identity is invalid.
    if ((parsed[0] & 0x01u) != 0u) {
        return false;
    }
    *out_mac = parsed;
    return true;
}

}  // namespace prf::net::cfg
