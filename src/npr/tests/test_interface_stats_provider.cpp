#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "cbor/cbor.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "npr/control/interface_stats_provider.hpp"

namespace {

class FakeStatsSource final : public npr::rf::INprStatsSource {
public:
    bool connected() const override {
        return connected_;
    }

    bool diagnostics_snapshot(npr::rf::NprDiagnosticsSnapshot* const out) const override {
        if (out == nullptr) {
            return false;
        }
        *out = diag_;
        return diagnostics_ok_;
    }

    bool network_config_snapshot(npr::rf::NprNetworkConfig* const out) const override {
        if (out == nullptr) {
            return false;
        }
        *out = netcfg_;
        return network_ok_;
    }

    size_t who_cache_snapshot(
        npr::rf::SignalingWhoEntry* const out_entries,
        const size_t max_entries,
        uint64_t* const out_now_us
    ) const override {
        if (out_now_us != nullptr) {
            *out_now_us = now_us_;
        }
        if (out_entries == nullptr || max_entries == 0u || !who_ok_) {
            return 0u;
        }
        const size_t n = (who_count_ < max_entries) ? who_count_ : max_entries;
        for (size_t i = 0u; i < n; ++i) {
            out_entries[i] = who_[i];
        }
        return n;
    }

    bool connected_ = true;
    bool diagnostics_ok_ = true;
    bool network_ok_ = true;
    bool who_ok_ = true;
    npr::rf::NprDiagnosticsSnapshot diag_{};
    npr::rf::NprNetworkConfig netcfg_{};
    uint64_t now_us_ = 0u;
    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> who_{};
    size_t who_count_ = 0u;
};

const prf::cbor::Value* find_key(const prf::cbor::StringKeyValueMap& map, const std::string& key) {
    for (const auto& [k, v] : map) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

prf::cbor::StringKeyValueMap decode_writer_map(const prf::control::ResponseWriter& writer) {
    prf::cbor::StringKeyValueMap map{};
    const auto payload = writer.payload();
    REQUIRE(prf::cbor::decode_string_map(std::vector<uint8_t>(payload.begin(), payload.end()), &map));
    return map;
}

}  // namespace

TEST_CASE("interface_stats_provider_identity") {
    FakeStatsSource source{};
    npr::rf::NprInterfaceStatsProvider provider(source, "np2");

    CHECK(std::string(provider.module_name()) == "npr");
    CHECK(std::string(provider.iface_name()) == "np2");
    CHECK(provider.connected());

    const auto targets = provider.targets();
    REQUIRE(targets.size() == 3u);
    CHECK(std::string(targets[0]) == "status");
    CHECK(std::string(targets[1]) == "counters");
    CHECK(std::string(targets[2]) == "neighbors");
}

TEST_CASE("interface_stats_provider_status_snapshot") {
    FakeStatsSource source{};
    source.diag_.sync_age_us = 111u;
    source.diag_.allocation_age_us = 222u;
    source.netcfg_.valid = true;
    source.netcfg_.ip_size = 2u;
    source.netcfg_.revision = 7u;

    npr::rf::NprInterfaceStatsProvider provider(source, "np2");
    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    REQUIRE(writer.wire_start_map(provider.target_field_count("status")));
    REQUIRE(provider.append_target_wire_values("status", &writer));
    const auto map = decode_writer_map(writer);

    const auto* sync_age = find_key(map, "sync_age_us");
    const auto* ip_size = find_key(map, "network_ip_size");
    REQUIRE(sync_age != nullptr);
    REQUIRE(ip_size != nullptr);

    uint64_t sync_age_u = 0u;
    uint64_t ip_size_u = 0u;
    REQUIRE(sync_age->as_uint64(&sync_age_u));
    REQUIRE(ip_size->as_uint64(&ip_size_u));
    CHECK(sync_age_u == 111u);
    CHECK(ip_size_u == 2u);
}

TEST_CASE("interface_stats_provider_counters_snapshot") {
    FakeStatsSource source{};
    source.diag_.tx_frames = 12u;
    source.diag_.rx_frames = 34u;
    source.diag_.slot_tx_success = 7u;

    npr::rf::NprInterfaceStatsProvider provider(source, "np2");
    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    REQUIRE(writer.wire_start_map(provider.target_field_count("counters")));
    REQUIRE(provider.append_target_wire_values("counters", &writer));
    const auto map = decode_writer_map(writer);

    const auto* tx_frames = find_key(map, "tx_frames");
    const auto* rx_frames = find_key(map, "rx_frames");
    const auto* slot_tx_success = find_key(map, "slot_tx_success");
    REQUIRE(tx_frames != nullptr);
    REQUIRE(rx_frames != nullptr);
    REQUIRE(slot_tx_success != nullptr);

    uint64_t tx_frames_u = 0u;
    uint64_t rx_frames_u = 0u;
    uint64_t slot_tx_success_u = 0u;
    REQUIRE(tx_frames->as_uint64(&tx_frames_u));
    REQUIRE(rx_frames->as_uint64(&rx_frames_u));
    REQUIRE(slot_tx_success->as_uint64(&slot_tx_success_u));
    CHECK(tx_frames_u == 12u);
    CHECK(rx_frames_u == 34u);
    CHECK(slot_tx_success_u == 7u);
}

TEST_CASE("interface_stats_provider_neighbors_snapshot") {
    FakeStatsSource source{};
    source.now_us_ = 2'000'000u;
    source.who_count_ = 1u;
    source.who_[0].valid = true;
    source.who_[0].client_id = 0x01u;
    std::snprintf(source.who_[0].callsign, sizeof(source.who_[0].callsign), "%s", "OK5VAS-10");
    source.who_[0].ip_start = 0xC0A80044u;
    source.who_[0].ip_size = 1u;
    source.who_[0].rssi_ul_valid = true;
    source.who_[0].rssi_ul = 190u;
    source.who_[0].ber_ul_valid = true;
    source.who_[0].ber_ul = 10u;
    source.who_[0].ta_valid = true;
    source.who_[0].timing_advance = 44;
    source.who_[0].last_seen_us = 1'000'000u;

    npr::rf::NprInterfaceStatsProvider provider(source, "np2");
    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    REQUIRE(writer.wire_start_map(provider.target_field_count("neighbors")));
    REQUIRE(provider.append_target_wire_values("neighbors", &writer));
    const auto map = decode_writer_map(writer);

    const auto* active_entries = find_key(map, "active_entries");
    const auto* callsign = find_key(map, "entry0.callsign");
    const auto* age_ms = find_key(map, "entry0.age_ms");
    const auto* ta_km = find_key(map, "entry0.ta_km");
    REQUIRE(active_entries != nullptr);
    REQUIRE(callsign != nullptr);
    REQUIRE(age_ms != nullptr);
    REQUIRE(ta_km != nullptr);

    uint64_t active_entries_u = 0u;
    std::string callsign_s{};
    uint64_t age_ms_u = 0u;
    double ta_km_d = 0.0;
    REQUIRE(active_entries->as_uint64(&active_entries_u));
    REQUIRE(callsign->as_string(&callsign_s));
    REQUIRE(age_ms->as_uint64(&age_ms_u));
    REQUIRE(ta_km->as_double(&ta_km_d));
    CHECK(active_entries_u == 1u);
    CHECK(callsign_s == "OK5VAS-10");
    CHECK(age_ms_u == 1000u);
    CHECK(ta_km_d == Catch::Approx(6.6).epsilon(0.001));
}

TEST_CASE("interface_stats_provider_status_failure") {
    FakeStatsSource source{};
    source.diagnostics_ok_ = false;
    npr::rf::NprInterfaceStatsProvider provider(source, "np2");
    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter writer{std::span<uint8_t>(buffer)};
    CHECK_FALSE(provider.append_target_wire_values("status", &writer));
}
