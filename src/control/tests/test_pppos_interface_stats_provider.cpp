#include <array>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "net/ppp/pppos_interface_stats_provider.hpp"

namespace {

class FakePpposStatsSource final : public prf::net::IPpposStatsSource {
public:
    bool status_snapshot(prf::net::PpposStatusSnapshot* const out) const override {
        if (out == nullptr || !ok_) {
            return false;
        }
        *out = snapshot_;
        return true;
    }

    bool ok_ = true;
    prf::net::PpposStatusSnapshot snapshot_{};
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

TEST_CASE("pppos_interface_stats_provider_maps_status_and_counters") {
    FakePpposStatsSource source{};
    source.snapshot_.initialized = true;
    source.snapshot_.link_up = true;
    source.snapshot_.relisten_pending = false;
    source.snapshot_.phase = 6u;
    source.snapshot_.tx_bytes = 2048u;
    source.snapshot_.rx_bytes = 4096u;
    source.snapshot_.cdc_interface = 1u;
    source.snapshot_.cdc_backend_ready = true;
    source.snapshot_.cdc_connected = true;
    source.snapshot_.cdc_line_state = 0x03u;
    source.snapshot_.cdc_available_bytes = 77u;
    source.snapshot_.netif_available = true;
    std::snprintf(source.snapshot_.netif_name, sizeof(source.snapshot_.netif_name), "pp1");
    source.snapshot_.netif_up = true;
    source.snapshot_.netif_link_up = true;
    source.snapshot_.local_ip = 0xC0A80042u;
    source.snapshot_.peer_ip = 0xC0A80043u;

    prf::net::PpposInterfaceStatsProvider provider(source);
    CHECK(std::string(provider.iface_name()) == "pp1");
    CHECK(std::string(provider.module_name()) == "pppos");
    CHECK(provider.connected());

    const auto targets = provider.targets();
    REQUIRE(targets.size() == 2u);
    CHECK(std::string(targets[0]) == "status");
    CHECK(std::string(targets[1]) == "counters");

    std::array<uint8_t, prf::control::kControlMaxWireBytes> status_buffer{};
    prf::control::ResponseWriter status_writer{std::span<uint8_t>(status_buffer)};
    REQUIRE(status_writer.wire_start_map(provider.target_field_count("status")));
    REQUIRE(provider.append_target_wire_values("status", &status_writer));
    const auto status = decode_writer_map(status_writer);

    bool ppp_link_up = false;
    uint64_t phase = 0u;
    uint64_t line_state = 0u;
    uint64_t local_ip = 0u;
    REQUIRE(find_key(status, "pppos_link_up") != nullptr);
    REQUIRE(find_key(status, "pppos_phase") != nullptr);
    REQUIRE(find_key(status, "cdc_line_state") != nullptr);
    REQUIRE(find_key(status, "local_ip") != nullptr);
    REQUIRE(find_key(status, "pppos_link_up")->as_bool(&ppp_link_up));
    REQUIRE(find_key(status, "pppos_phase")->as_uint64(&phase));
    REQUIRE(find_key(status, "cdc_line_state")->as_uint64(&line_state));
    REQUIRE(find_key(status, "local_ip")->as_uint64(&local_ip));
    CHECK(ppp_link_up);
    CHECK(phase == 6u);
    CHECK(line_state == 0x03u);
    CHECK(local_ip == 0xC0A80042u);

    std::array<uint8_t, prf::control::kControlMaxWireBytes> counters_buffer{};
    prf::control::ResponseWriter counters_writer{std::span<uint8_t>(counters_buffer)};
    REQUIRE(counters_writer.wire_start_map(provider.target_field_count("counters")));
    REQUIRE(provider.append_target_wire_values("counters", &counters_writer));
    const auto counters = decode_writer_map(counters_writer);
    uint64_t rx_bytes = 0u;
    uint64_t tx_bytes = 0u;
    REQUIRE(find_key(counters, "rx_bytes") != nullptr);
    REQUIRE(find_key(counters, "tx_bytes") != nullptr);
    REQUIRE(find_key(counters, "rx_bytes")->as_uint64(&rx_bytes));
    REQUIRE(find_key(counters, "tx_bytes")->as_uint64(&tx_bytes));
    CHECK(rx_bytes == 4096u);
    CHECK(tx_bytes == 2048u);
}

TEST_CASE("pppos_interface_stats_provider_reports_disconnected_when_snapshot_unavailable") {
    FakePpposStatsSource source{};
    source.ok_ = false;

    prf::net::PpposInterfaceStatsProvider provider(source);
    CHECK_FALSE(provider.connected());

    std::array<uint8_t, prf::control::kControlMaxWireBytes> status_buffer{};
    prf::control::ResponseWriter status_writer{std::span<uint8_t>(status_buffer)};
    CHECK(provider.target_field_count("status") == 0u);
    CHECK_FALSE(provider.append_target_wire_values("status", &status_writer));

    std::array<uint8_t, prf::control::kControlMaxWireBytes> counters_buffer{};
    prf::control::ResponseWriter counters_writer{std::span<uint8_t>(counters_buffer)};
    CHECK(provider.target_field_count("counters") == 2u);
    REQUIRE(counters_writer.wire_start_map(provider.target_field_count("counters")));
    CHECK_FALSE(provider.append_target_wire_values("counters", &counters_writer));
}
