#include <array>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "control/limits.hpp"
#include "control/response_writer.hpp"
#include "net/usb/interface_stats_provider.hpp"

namespace {

class FakeUsbStatsSource final : public prf::net::IUsbNetifStatsSource {
public:
    bool status_snapshot(prf::net::UsbNetifStatusSnapshot* const out) const override {
        if (out == nullptr || !ok_) {
            return false;
        }
        *out = snapshot_;
        return true;
    }

    bool ok_ = true;
    prf::net::UsbNetifStatusSnapshot snapshot_{};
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

TEST_CASE("usb_interface_stats_provider_maps_status_and_counters") {
    FakeUsbStatsSource source{};
    source.snapshot_.initialized = true;
    source.snapshot_.ready = true;
    source.snapshot_.link_up = true;
    source.snapshot_.netif_up = true;
    source.snapshot_.netif_link_up = true;
    source.snapshot_.ip = 0x0A0A0002u;
    source.snapshot_.subnet_mask = 0xFFFFFF00u;
    source.snapshot_.gateway = 0x0A0A0001u;
    source.snapshot_.dns_active = true;
    source.snapshot_.dns_server = 0x0A0A0001u;
    source.snapshot_.rx_frames = 7u;
    source.snapshot_.tx_frames = 5u;
    source.snapshot_.rx_bytes = 700u;
    source.snapshot_.tx_bytes = 500u;

    prf::net::UsbInterfaceStatsProvider provider(source);
    CHECK(std::string(provider.iface_name()) == "us0");
    CHECK(std::string(provider.module_name()) == "usb");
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
    bool usb_ready = false;
    uint64_t ip = 0u;
    REQUIRE(find_key(status, "usb_ready") != nullptr);
    REQUIRE(find_key(status, "ip") != nullptr);
    REQUIRE(find_key(status, "usb_ready")->as_bool(&usb_ready));
    REQUIRE(find_key(status, "ip")->as_uint64(&ip));
    CHECK(usb_ready);
    CHECK(ip == 0x0A0A0002u);

    std::array<uint8_t, prf::control::kControlMaxWireBytes> counters_buffer{};
    prf::control::ResponseWriter counters_writer{std::span<uint8_t>(counters_buffer)};
    REQUIRE(counters_writer.wire_start_map(provider.target_field_count("counters")));
    REQUIRE(provider.append_target_wire_values("counters", &counters_writer));
    const auto counters = decode_writer_map(counters_writer);
    uint64_t rx_frames = 0u;
    uint64_t tx_bytes = 0u;
    REQUIRE(find_key(counters, "rx_frames") != nullptr);
    REQUIRE(find_key(counters, "tx_bytes") != nullptr);
    REQUIRE(find_key(counters, "rx_frames")->as_uint64(&rx_frames));
    REQUIRE(find_key(counters, "tx_bytes")->as_uint64(&tx_bytes));
    CHECK(rx_frames == 7u);
    CHECK(tx_bytes == 500u);
}

TEST_CASE("usb_interface_stats_provider_reports_disconnected_when_snapshot_unavailable") {
    FakeUsbStatsSource source{};
    source.ok_ = false;

    prf::net::UsbInterfaceStatsProvider provider(source);
    CHECK_FALSE(provider.connected());

    std::array<uint8_t, prf::control::kControlMaxWireBytes> status_buffer{};
    prf::control::ResponseWriter status_writer{std::span<uint8_t>(status_buffer)};
    REQUIRE(status_writer.wire_start_map(provider.target_field_count("status")));
    CHECK_FALSE(provider.append_target_wire_values("status", &status_writer));

    std::array<uint8_t, prf::control::kControlMaxWireBytes> counters_buffer{};
    prf::control::ResponseWriter counters_writer{std::span<uint8_t>(counters_buffer)};
    REQUIRE(counters_writer.wire_start_map(provider.target_field_count("counters")));
    CHECK_FALSE(provider.append_target_wire_values("counters", &counters_writer));
}
