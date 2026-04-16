#include "npr/control/interface_stats_provider.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace npr::rf {

namespace {

constexpr std::array<const char*, 3> kTargets = {"status", "counters", "neighbors"};

double rssi_dbm_from_who(const uint8_t rssi_raw) {
    return (static_cast<double>(rssi_raw) / 2.0) - 136.0;
}

double ber_percent_from_who(const uint16_t ber_raw) {
    return static_cast<double>(ber_raw) / 500.0;
}

double ta_km_from_who(const int16_t ta_raw) {
    return 0.15 * static_cast<double>(ta_raw);
}

bool entry_field_key(
    const size_t index,
    const char* const suffix,
    std::span<char> storage,
    std::string_view* const out_key
) {
    if (suffix == nullptr || out_key == nullptr) {
        return false;
    }
    const int written = std::snprintf(
        storage.data(),
        storage.size(),
        "entry%lu.%s",
        static_cast<unsigned long>(index),
        suffix
    );
    if (written <= 0 || static_cast<size_t>(written) >= storage.size()) {
        return false;
    }
    *out_key = std::string_view(storage.data(), static_cast<size_t>(written));
    return true;
}

bool append_optional_double_field(
    prf::control::ResponseWriter* const out,
    const size_t index,
    const char* const suffix,
    const bool valid,
    const double value
) {
    if (out == nullptr || suffix == nullptr) {
        return false;
    }
    char key_storage[48]{};
    std::string_view key{};
    const double wire_value = valid ? value : std::numeric_limits<double>::quiet_NaN();
    return entry_field_key(index, suffix, key_storage, &key) && out->wire_add_key_text(key) && out->wire_add_double(wire_value);
}

bool append_network_status_fields_wire(
    prf::control::ResponseWriter* const out,
    const npr::rf::NprNetworkConfig& netcfg,
    const bool valid
) {
    if (out == nullptr) {
        return false;
    }
    return out->wire_add_key_text("network_valid") &&
           out->wire_add_bool(valid) &&
           out->wire_add_key_text("network_revision") &&
           out->wire_add_u64(netcfg.revision) &&
           out->wire_add_key_text("network_client_id") &&
           out->wire_add_u64(netcfg.client_id) &&
           out->wire_add_key_text("network_ip_start") &&
           out->wire_add_u64(netcfg.ip_start) &&
           out->wire_add_key_text("network_ip_size") &&
           out->wire_add_u64(netcfg.ip_size) &&
           out->wire_add_key_text("network_modem_ip") &&
           out->wire_add_u64(netcfg.modem_ip) &&
           out->wire_add_key_text("network_subnet_mask") &&
           out->wire_add_u64(netcfg.subnet_mask) &&
           out->wire_add_key_text("network_default_route_active") &&
           out->wire_add_bool(netcfg.default_route_active) &&
           out->wire_add_key_text("network_default_route") &&
           out->wire_add_u64(netcfg.default_route) &&
           out->wire_add_key_text("network_dns_active") &&
           out->wire_add_bool(netcfg.dns_active) &&
           out->wire_add_key_text("network_dns_value") &&
           out->wire_add_u64(netcfg.dns_value);
}

bool append_diag_counter_fields_wire(prf::control::ResponseWriter* const out, const npr::rf::NprDiagnosticsSnapshot& diag) {
    if (out == nullptr) {
        return false;
    }
    if (!(out->wire_add_key_text("tx_frames") &&
          out->wire_add_u64(diag.tx_frames) &&
          out->wire_add_key_text("rx_frames") &&
          out->wire_add_u64(diag.rx_frames) &&
          out->wire_add_key_text("fec_drop_count") &&
          out->wire_add_u64(diag.fec_drop_count) &&
          out->wire_add_key_text("parity_drop_tdma") &&
          out->wire_add_u64(diag.parity_drop_tdma) &&
          out->wire_add_key_text("parity_drop_client_id") &&
          out->wire_add_u64(diag.parity_drop_client_id) &&
          out->wire_add_key_text("filter_drop_address") &&
          out->wire_add_u64(diag.filter_drop_address) &&
          out->wire_add_key_text("signaling_rx_who") &&
          out->wire_add_u64(diag.signaling_rx_who) &&
          out->wire_add_key_text("signaling_rx_connect_req") &&
          out->wire_add_u64(diag.signaling_rx_connect_req) &&
          out->wire_add_key_text("signaling_rx_connect_ack") &&
          out->wire_add_u64(diag.signaling_rx_connect_ack) &&
          out->wire_add_key_text("signaling_rx_connect_nack") &&
          out->wire_add_u64(diag.signaling_rx_connect_nack) &&
          out->wire_add_key_text("signaling_rx_disconnect_req") &&
          out->wire_add_u64(diag.signaling_rx_disconnect_req) &&
          out->wire_add_key_text("signaling_rx_disconnect_ack") &&
          out->wire_add_u64(diag.signaling_rx_disconnect_ack) &&
          out->wire_add_key_text("signaling_rx_end") &&
          out->wire_add_u64(diag.signaling_rx_end) &&
          out->wire_add_key_text("allocation_frame_count") &&
          out->wire_add_u64(diag.allocation_frame_count) &&
          out->wire_add_key_text("slot_tx_success") &&
          out->wire_add_u64(diag.slot_tx_success) &&
          out->wire_add_key_text("slot_tx_failure") &&
          out->wire_add_u64(diag.slot_tx_failure) &&
          out->wire_add_key_text("tx_connect_req_count") &&
          out->wire_add_u64(diag.tx_connect_req_count) &&
          out->wire_add_key_text("tx_ipv4_segment_count") &&
          out->wire_add_u64(diag.tx_ipv4_segment_count) &&
          out->wire_add_key_text("tx_who_count") &&
          out->wire_add_u64(diag.tx_who_count) &&
          out->wire_add_key_text("tx_null_count") &&
          out->wire_add_u64(diag.tx_null_count) &&
          out->wire_add_key_text("rx_ipv4_segment_count") &&
          out->wire_add_u64(diag.rx_ipv4_segment_count))) {
        return false;
    }
    for (size_t i = 0u; i < diag.rx_ipv4_segment_index_count.size(); ++i) {
        char key[48]{};
        const int written = std::snprintf(key, sizeof(key), "rx_ipv4_segment_index_%lu", static_cast<unsigned long>(i));
        if (written <= 0 || static_cast<size_t>(written) >= sizeof(key) ||
            !out->wire_add_key_text(std::string_view(key, static_cast<size_t>(written))) ||
            !out->wire_add_u64(diag.rx_ipv4_segment_index_count[i])) {
            return false;
        }
    }
    return out->wire_add_key_text("rx_ipv4_last_segment_count") &&
           out->wire_add_u64(diag.rx_ipv4_last_segment_count) &&
           out->wire_add_key_text("reassembly_accept_segment_count") &&
           out->wire_add_u64(diag.reassembly_accept_segment_count) &&
           out->wire_add_key_text("reassembly_complete_count") &&
           out->wire_add_u64(diag.reassembly_complete_count) &&
           out->wire_add_key_text("reassembly_drop_gap_count") &&
           out->wire_add_u64(diag.reassembly_drop_gap_count) &&
           out->wire_add_key_text("reassembly_drop_gap_empty_ctx_count") &&
           out->wire_add_u64(diag.reassembly_drop_gap_empty_ctx_count) &&
           out->wire_add_key_text("reassembly_drop_gap_active_ctx_count") &&
           out->wire_add_u64(diag.reassembly_drop_gap_active_ctx_count) &&
           out->wire_add_key_text("reassembly_drop_timeout_count") &&
           out->wire_add_u64(diag.reassembly_drop_timeout_count) &&
           out->wire_add_key_text("reassembly_drop_overflow_count") &&
           out->wire_add_u64(diag.reassembly_drop_overflow_count) &&
           out->wire_add_key_text("reassembly_drop_malformed_count") &&
           out->wire_add_u64(diag.reassembly_drop_malformed_count) &&
           out->wire_add_key_text("reassembly_drop_output_small_count") &&
           out->wire_add_u64(diag.reassembly_drop_output_small_count) &&
           out->wire_add_key_text("irq_event_count") &&
           out->wire_add_u64(diag.irq_event_count) &&
           out->wire_add_key_text("irq_serviced_count") &&
           out->wire_add_u64(diag.irq_serviced_count) &&
           out->wire_add_key_text("irq_empty_count") &&
           out->wire_add_u64(diag.irq_empty_count);
}

}  // namespace

NprInterfaceStatsProvider::NprInterfaceStatsProvider(INprStatsSource& source, std::string iface_name)
    : source_(source), iface_name_(std::move(iface_name)) {
    if (iface_name_.empty()) {
        iface_name_ = "np2";
    }
}

const char* NprInterfaceStatsProvider::iface_name() const {
    return iface_name_.c_str();
}

const char* NprInterfaceStatsProvider::module_name() const {
    return "npr";
}

bool NprInterfaceStatsProvider::connected() const {
    return source_.connected();
}

std::span<const char* const> NprInterfaceStatsProvider::targets() const {
    return std::span<const char* const>(kTargets.data(), kTargets.size());
}

bool NprInterfaceStatsProvider::append_target_wire_values(const std::string_view target, prf::control::ResponseWriter* const out) const {
    if (out == nullptr) {
        return false;
    }
    if (target == "status") {
        NprDiagnosticsSnapshot diag{};
        if (!source_.diagnostics_snapshot(&diag)) {
            return false;
        }
        NprNetworkConfig netcfg{};
        const bool netcfg_valid = source_.network_config_snapshot(&netcfg);
        return append_network_status_fields_wire(out, netcfg, netcfg_valid) &&
               out->wire_add_key_text("sync_age_us") &&
               out->wire_add_u64(diag.sync_age_us) &&
               out->wire_add_key_text("allocation_age_us") &&
               out->wire_add_u64(diag.allocation_age_us);
    }
    if (target == "counters") {
        NprDiagnosticsSnapshot diag{};
        return source_.diagnostics_snapshot(&diag) && append_diag_counter_fields_wire(out, diag);
    }
    if (target == "neighbors") {
        std::array<SignalingWhoEntry, SignalingClientCache::kMaxEntries> entries{};
        uint64_t now_us = 0u;
        const size_t active = source_.who_cache_snapshot(entries.data(), entries.size(), &now_us);
        if (!out->wire_add_key_text("active_entries") || !out->wire_add_u64(active)) {
            return false;
        }
        for (size_t i = 0u; i < active; ++i) {
            const SignalingWhoEntry& e = entries[i];
            char key_storage[48]{};
            std::string_view key{};
            if (!entry_field_key(i, "id", key_storage, &key) || !out->wire_add_key_text(key) || !out->wire_add_u64(e.client_id) ||
                !entry_field_key(i, "callsign", key_storage, &key) || !out->wire_add_key_text(key) || !out->wire_add_text(e.callsign) ||
                !entry_field_key(i, "ip_start", key_storage, &key) || !out->wire_add_key_text(key) || !out->wire_add_u64(e.ip_start) ||
                !entry_field_key(i, "ip_size", key_storage, &key) || !out->wire_add_key_text(key) || !out->wire_add_u64(e.ip_size)) {
                return false;
            }

            if (!append_optional_double_field(out, i, "rssi_ul_dbm", e.rssi_ul_valid, rssi_dbm_from_who(e.rssi_ul)) ||
                !append_optional_double_field(out, i, "rssi_dl_dbm", e.rssi_dl_valid, rssi_dbm_from_who(e.rssi_dl)) ||
                !append_optional_double_field(out, i, "rssi_local_dbm", e.rssi_local_valid, rssi_dbm_from_who(e.rssi_local)) ||
                !append_optional_double_field(out, i, "ber_ul_percent", e.ber_ul_valid, ber_percent_from_who(e.ber_ul)) ||
                !append_optional_double_field(out, i, "ber_dl_percent", e.ber_dl_valid, ber_percent_from_who(e.ber_dl)) ||
                !append_optional_double_field(out, i, "ta_km", e.ta_valid, ta_km_from_who(e.timing_advance))) {
                return false;
            }

            const uint64_t age_us = (now_us > e.last_seen_us) ? (now_us - e.last_seen_us) : 0u;
            if (!entry_field_key(i, "age_ms", key_storage, &key) || !out->wire_add_key_text(key) ||
                !out->wire_add_u64(age_us / 1000u)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

size_t NprInterfaceStatsProvider::target_field_count(const std::string_view target) const {
    if (target == "status") {
        return 13u;
    }
    if (target == "counters") {
        constexpr size_t kIndexFields = NprDiagnosticsSnapshot{}.rx_ipv4_segment_index_count.size();
        return 34u + kIndexFields;
    }
    if (target == "neighbors") {
        std::array<SignalingWhoEntry, SignalingClientCache::kMaxEntries> entries{};
        uint64_t now_us = 0u;
        const size_t active = source_.who_cache_snapshot(entries.data(), entries.size(), &now_us);
        return 1u + (active * 11u);
    }
    return 0u;
}

}  // namespace npr::rf
