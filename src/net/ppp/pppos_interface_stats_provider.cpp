#include "net/ppp/pppos_interface_stats_provider.hpp"

#include <array>
#include <cstdint>

namespace prf::net {

namespace {

constexpr std::array<const char*, 2> kTargets = {"status", "counters"};

}  // namespace

PpposInterfaceStatsProvider::PpposInterfaceStatsProvider(const IPpposStatsSource& source)
    : source_(source) {
    initialize_iface_name();
}

const char* PpposInterfaceStatsProvider::iface_name() const {
    return iface_name_.c_str();
}

const char* PpposInterfaceStatsProvider::module_name() const {
    return "pppos";
}

bool PpposInterfaceStatsProvider::connected() const {
    PpposStatusSnapshot snapshot{};
    if (!read_snapshot(&snapshot)) {
        return false;
    }
    return snapshot.link_up;
}

std::span<const char* const> PpposInterfaceStatsProvider::targets() const {
    return std::span<const char* const>(kTargets.data(), kTargets.size());
}

bool PpposInterfaceStatsProvider::append_target_wire_values(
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

size_t PpposInterfaceStatsProvider::target_field_count(const std::string_view target) const {
    if (target == "status") {
        PpposStatusSnapshot snapshot{};
        if (!read_snapshot(&snapshot)) {
            return 0u;
        }
        return snapshot.netif_available ? 15u : 10u;
    }
    if (target == "counters") {
        return 2u;
    }
    return 0u;
}

bool PpposInterfaceStatsProvider::append_status_wire_values(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }

    PpposStatusSnapshot snapshot{};
    if (!read_snapshot(&snapshot)) {
        return false;
    }

    if (!out->wire_add_key_text("pppos_initialized") ||
        !out->wire_add_bool(snapshot.initialized) ||
        !out->wire_add_key_text("pppos_link_up") ||
        !out->wire_add_bool(snapshot.link_up) ||
        !out->wire_add_key_text("pppos_relisten_pending") ||
        !out->wire_add_bool(snapshot.relisten_pending) ||
        !out->wire_add_key_text("pppos_phase") ||
        !out->wire_add_u64(snapshot.phase) ||
        !out->wire_add_key_text("cdc_interface") ||
        !out->wire_add_u64(snapshot.cdc_interface) ||
        !out->wire_add_key_text("cdc_backend_ready") ||
        !out->wire_add_bool(snapshot.cdc_backend_ready) ||
        !out->wire_add_key_text("cdc_connected") ||
        !out->wire_add_bool(snapshot.cdc_connected) ||
        !out->wire_add_key_text("cdc_line_state") ||
        !out->wire_add_u64(snapshot.cdc_line_state) ||
        !out->wire_add_key_text("cdc_available_bytes") ||
        !out->wire_add_u64(snapshot.cdc_available_bytes) ||
        !out->wire_add_key_text("netif_available") ||
        !out->wire_add_bool(snapshot.netif_available)) {
        return false;
    }
    if (snapshot.netif_available) {
        if (!out->wire_add_key_text("netif_name") ||
            !out->wire_add_text(snapshot.netif_name) ||
            !out->wire_add_key_text("netif_up") ||
            !out->wire_add_bool(snapshot.netif_up) ||
            !out->wire_add_key_text("netif_link_up") ||
            !out->wire_add_bool(snapshot.netif_link_up) ||
            !out->wire_add_key_text("local_ip") ||
            !out->wire_add_u64(snapshot.local_ip) ||
            !out->wire_add_key_text("peer_ip") ||
            !out->wire_add_u64(snapshot.peer_ip)) {
            return false;
        }
    }
    return true;
}

bool PpposInterfaceStatsProvider::append_counters_wire_values(prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }

    PpposStatusSnapshot snapshot{};
    if (!read_snapshot(&snapshot)) {
        return false;
    }

    return out->wire_add_key_text("rx_bytes") &&
           out->wire_add_u64(snapshot.rx_bytes) &&
           out->wire_add_key_text("tx_bytes") &&
           out->wire_add_u64(snapshot.tx_bytes);
}

bool PpposInterfaceStatsProvider::read_snapshot(PpposStatusSnapshot* const out) const {
    return source_.status_snapshot(out);
}

void PpposInterfaceStatsProvider::initialize_iface_name() {
    PpposStatusSnapshot snapshot{};
    if (!read_snapshot(&snapshot)) {
        return;
    }
    if (!snapshot.netif_available || snapshot.netif_name[0] == '\0') {
        iface_name_ = std::string("pp") + std::to_string(snapshot.cdc_interface);
        return;
    }
    iface_name_ = snapshot.netif_name;
}

}  // namespace prf::net
