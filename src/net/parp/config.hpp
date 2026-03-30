#pragma once

#include <optional>
#include <cstdint>
#include <string>

#include "net/interface_config.hpp"

namespace prf::net::parp {

/// Proxy ARP operation mode for one Ethernet-like ingress interface.
enum class ParpMode : uint8_t {
    Standard = 0u,
    Proxy,
};

/// Match selector mapped from pool IP classification.
enum class ParpMatch : uint8_t {
    InRange = 0u,
    OutOfRange,
};

/// Parsed PARP policy bound to one interface section.
struct ParpConfig final {
    ParpMode mode = ParpMode::Standard;
    std::string pool{};
    ParpMatch match = ParpMatch::InRange;
    std::string target_interface{};
};

/// Parses PARP config from Ethernet interface section.
std::optional<ParpConfig> parse_parp_config(const cfg::EthConfigSection& section);
/// Parses PARP config from USB Ethernet-like interface section.
std::optional<ParpConfig> parse_parp_config(const cfg::UsbConfigSection& section);

}  // namespace prf::net::parp
