#include "net/eth/interface_stats_provider.hpp"

#include <array>

namespace prf::net::eth {

namespace {

constexpr std::array<const char*, 2> kTargets = {"status", "counters"};

}  // namespace

EthInterfaceStatsProvider::EthInterfaceStatsProvider(
    const IEthNetifStatsSource& source,
    const std::string_view iface_name,
    const std::string_view module_name
)
    : source_(source), iface_name_(iface_name), module_name_(module_name) {}

std::string_view EthInterfaceStatsProvider::iface_name() const {
    return iface_name_;
}

std::string_view EthInterfaceStatsProvider::module_name() const {
    return module_name_;
}

bool EthInterfaceStatsProvider::connected() const {
    EthNetifStatusSnapshot snapshot{};
    if (!source_.status_snapshot(&snapshot)) {
        return false;
    }
    return snapshot.ready && snapshot.link_up;
}

std::span<const char* const> EthInterfaceStatsProvider::targets() const {
    return std::span<const char* const>(kTargets.data(), kTargets.size());
}

bool EthInterfaceStatsProvider::append_target_wire_values(
    const std::string_view target,
    prf::control::ResponseWriter* const out
) const {
    if (out == nullptr) {
        return false;
    }
    if (target == "status") {
        return append_status_wire_values(out);
    }
    if (target == "counters") {
        return append_counters_wire_values(out);
    }
    return false;
}

size_t EthInterfaceStatsProvider::target_field_count(const std::string_view target) const {
    if (target == "status") {
        return kStatusFieldCount;
    }
    if (target == "counters") {
        return kCountersFieldCount;
    }
    return 0u;
}

bool EthInterfaceStatsProvider::append_status_wire_values(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    EthNetifStatusSnapshot snapshot{};
    if (!source_.status_snapshot(&snapshot)) {
        return false;
    }
    return out->wire_add_key_text("initialized") &&
           out->wire_add_bool(snapshot.initialized) &&
           out->wire_add_key_text("ready") &&
           out->wire_add_bool(snapshot.ready) &&
           out->wire_add_key_text("link_up") &&
           out->wire_add_bool(snapshot.link_up) &&
           out->wire_add_key_text("netif_up") &&
           out->wire_add_bool(snapshot.netif_up) &&
           out->wire_add_key_text("netif_link_up") &&
           out->wire_add_bool(snapshot.netif_link_up) &&
           out->wire_add_key_text("ip") &&
           out->wire_add_u64(snapshot.ip) &&
           out->wire_add_key_text("subnet_mask") &&
           out->wire_add_u64(snapshot.subnet_mask) &&
           out->wire_add_key_text("gateway") &&
           out->wire_add_u64(snapshot.gateway) &&
           out->wire_add_key_text("dns_active") &&
           out->wire_add_bool(snapshot.dns_active) &&
           out->wire_add_key_text("dns_server") &&
           out->wire_add_u64(snapshot.dns_server);
}

bool EthInterfaceStatsProvider::append_counters_wire_values(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    EthNetifStatusSnapshot snapshot{};
    if (!source_.status_snapshot(&snapshot)) {
        return false;
    }
    return out->wire_add_key_text("rx_frames") &&
           out->wire_add_u64(snapshot.rx_frames) &&
           out->wire_add_key_text("tx_frames") &&
           out->wire_add_u64(snapshot.tx_frames) &&
           out->wire_add_key_text("rx_bytes") &&
           out->wire_add_u64(snapshot.rx_bytes) &&
           out->wire_add_key_text("tx_bytes") &&
           out->wire_add_u64(snapshot.tx_bytes);
}

}  // namespace prf::net::eth
