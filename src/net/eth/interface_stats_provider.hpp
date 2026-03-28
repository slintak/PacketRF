#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "control/response_writer.hpp"
#include "net/eth/netif.hpp"

namespace prf::net::eth {
/// @namespace prf::net::eth
/// @brief Generic Ethernet-like runtime helpers shared by USB and W5500 paths.

/**
 * \brief Read-only status source contract used by Ethernet-like control providers.
 *
 * Implementations are expected to return an instantaneous snapshot of runtime
 * state that can be safely exposed through control endpoints.
 */
class IEthNetifStatsSource {
public:
    virtual ~IEthNetifStatsSource() = default;
    virtual bool status_snapshot(EthNetifStatusSnapshot* out) const = 0;
};

/**
 * \brief Renders generic Ethernet-like interface status and counters for control API.
 *
 * This provider is protocol-agnostic and can be used for both `us0` and `et1`
 * when they are backed by the same `EthNetifRuntime` contract.
 */
class EthInterfaceStatsProvider final {
public:
    /// Builds provider bound to one interface identity and one snapshot source.
    EthInterfaceStatsProvider(const IEthNetifStatsSource& source, std::string_view iface_name, std::string_view module_name);

    /// Returns interface name used in control payloads (for example `us0`).
    std::string_view iface_name() const;
    /// Returns module identity used in control payloads (for example `usb`/`eth`).
    std::string_view module_name() const;
    /// Returns true when runtime reports both ready state and link-up.
    bool connected() const;
    /// Returns supported read-only control targets.
    std::span<const char* const> targets() const;
    /// Encodes one target as wire `values` map entries.
    bool append_target_wire_values(std::string_view target, prf::control::ResponseWriter* out) const;
    size_t target_field_count(std::string_view target) const;

    static constexpr size_t kStatusFieldCount = 10u;
    static constexpr size_t kCountersFieldCount = 4u;

private:
    bool append_status_wire_values(prf::control::ResponseWriter* out) const;
    bool append_counters_wire_values(prf::control::ResponseWriter* out) const;

    const IEthNetifStatsSource& source_;
    std::string_view iface_name_{};
    std::string_view module_name_{};
};

}  // namespace prf::net::eth
