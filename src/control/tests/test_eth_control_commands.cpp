#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "config/backend.hpp"
#include "config/config_store.hpp"
#include "config/section_schema.hpp"
#include "control/errors.hpp"
#include "control/interface_list_commands.hpp"
#include "control/limits.hpp"
#include "control/request.hpp"
#include "control/response_writer.hpp"
#include "control/tests/control_test_support.hpp"
#include "net/eth/control_commands.hpp"
#include "net/eth/interface_stats_provider.hpp"
#include "net/interface_config.hpp"
#include "net/parp/runtime.hpp"

namespace {

class InMemoryBackend final : public prf::config::IConfigBackend {
public:
    prf::config::ConfigReadStatus read_file(std::string_view relative_path, std::vector<uint8_t>* out_bytes) override {
        if (out_bytes == nullptr) {
            return prf::config::ConfigReadStatus::Error;
        }
        const auto it = files_.find(std::string(relative_path));
        if (it == files_.end()) {
            return prf::config::ConfigReadStatus::NotFound;
        }
        *out_bytes = it->second;
        return prf::config::ConfigReadStatus::Ok;
    }

    bool write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) override {
        files_[std::string(relative_path)] = bytes;
        return true;
    }

    bool remove_file(std::string_view relative_path) override {
        files_.erase(std::string(relative_path));
        return true;
    }

private:
    std::map<std::string, std::vector<uint8_t>> files_{};
};

class FakeEthStatsSource final : public prf::net::eth::IEthNetifStatsSource {
public:
    bool status_snapshot(prf::net::eth::EthNetifStatusSnapshot* const out) const override {
        if (out == nullptr || !ok_) {
            return false;
        }
        *out = snapshot_;
        return true;
    }

    bool ok_ = true;
    prf::net::eth::EthNetifStatusSnapshot snapshot_{};
};

class FakeParpStatusSource final : public prf::net::parp::IParpStatusSource {
public:
    bool status_snapshot(prf::net::parp::ParpStatusSnapshot* const out) const override {
        if (out == nullptr) {
            return false;
        }
        *out = snapshot_;
        return true;
    }

    prf::net::parp::ParpStatusSnapshot snapshot_{};
};

prf::cbor::StringKeyValueMap decode_payload_map(const prf::control::ResponseWriter& writer) {
    const auto payload = writer.payload();
    prf::cbor::StringKeyValueMap map{};
    REQUIRE(prf::cbor::decode_string_map(std::vector<uint8_t>(payload.begin(), payload.end()), &map));
    return map;
}

prf::cbor::StringKeyValueMap decode_payload_values_map(const prf::control::ResponseWriter& writer) {
    const auto payload = writer.payload();
    prf::cbor::StringKeyValueMap map{};
    REQUIRE(prf::control::test::decode_data_values_map_payload(std::vector<uint8_t>(payload.begin(), payload.end()), &map));
    return map;
}

std::vector<uint8_t> decode_payload_bytes(const prf::control::ResponseWriter& writer) {
    const auto payload = writer.payload();
    return std::vector<uint8_t>(payload.begin(), payload.end());
}

const prf::cbor::Value* find_key(const prf::cbor::StringKeyValueMap& map, const std::string_view key) {
    for (const auto& [k, v] : map) {
        if (k == key) {
            return &v;
        }
    }
    return nullptr;
}

prf::control::ResponseWriter invoke(
    const prf::control::CommandDescriptor& descriptor,
    const prf::control::Request& request
) {
    static std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    buffer.fill(0u);
    prf::control::ResponseWriter out{std::span<uint8_t>(buffer)};
    descriptor.handler(request, &out, prf::control::ControlServices{}, descriptor.user_ctx);
    return out;
}

}  // namespace

TEST_CASE("eth_interface_stats_provider_supports_usb_and_eth_snapshots") {
    FakeEthStatsSource source{};
    source.snapshot_.initialized = true;
    source.snapshot_.ready = true;
    source.snapshot_.link_up = true;
    source.snapshot_.ip = PRF_IPV4_U32(192u, 168u, 0u, 2u);
    source.snapshot_.rx_frames = 11u;
    source.snapshot_.tx_bytes = 1234u;

    prf::net::eth::EthInterfaceStatsProvider usb_provider(source, "us0", "usb");
    CHECK(usb_provider.iface_name() == "us0");
    CHECK(usb_provider.module_name() == "usb");
    CHECK(usb_provider.connected());

    std::array<uint8_t, prf::control::kControlMaxWireBytes> status_buf{};
    prf::control::ResponseWriter status_out{std::span<uint8_t>(status_buf)};
    REQUIRE(status_out.wire_start_map(usb_provider.target_field_count("status")));
    REQUIRE(usb_provider.append_target_wire_values("status", &status_out));
    auto status = decode_payload_map(status_out);
    REQUIRE(find_key(status, "ready") != nullptr);
    REQUIRE(find_key(status, "ip") != nullptr);
    uint64_t ip_raw = 0u;
    REQUIRE(find_key(status, "ip")->as_uint64(&ip_raw));
    CHECK(ip_raw == PRF_IPV4_U64(192u, 168u, 0u, 2u));

    std::array<uint8_t, prf::control::kControlMaxWireBytes> counters_buf{};
    prf::control::ResponseWriter counters_out{std::span<uint8_t>(counters_buf)};
    REQUIRE(counters_out.wire_start_map(usb_provider.target_field_count("counters")));
    REQUIRE(usb_provider.append_target_wire_values("counters", &counters_out));
    auto counters = decode_payload_map(counters_out);
    REQUIRE(find_key(counters, "rx_frames") != nullptr);
    REQUIRE(find_key(counters, "tx_bytes") != nullptr);

    prf::net::eth::EthInterfaceStatsProvider eth_provider(source, "et1", "eth");
    CHECK(eth_provider.iface_name() == "et1");
    CHECK(eth_provider.module_name() == "eth");
}

TEST_CASE("eth_interface_stats_provider_handles_snapshot_failure") {
    FakeEthStatsSource source{};
    source.ok_ = false;

    prf::net::eth::EthInterfaceStatsProvider provider(source, "et1", "eth");
    CHECK_FALSE(provider.connected());

    std::array<uint8_t, prf::control::kControlMaxWireBytes> buffer{};
    prf::control::ResponseWriter out{std::span<uint8_t>(buffer)};
    REQUIRE(out.wire_start_map(provider.target_field_count("status")));
    CHECK_FALSE(provider.append_target_wire_values("status", &out));
    REQUIRE(out.wire_start_map(provider.target_field_count("counters")));
    CHECK_FALSE(provider.append_target_wire_values("counters", &out));
}

TEST_CASE("ethernet_control_commands_cover_schema_config_status_counters_and_set") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);

    prf::net::cfg::UsbConfigSection usb_cfg(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::EthConfigSection eth_cfg(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(usb_cfg.valid());
    REQUIRE(eth_cfg.valid());

    FakeEthStatsSource usb_stats{};
    usb_stats.snapshot_.ready = true;
    usb_stats.snapshot_.link_up = true;
    usb_stats.snapshot_.ip = PRF_IPV4_U32(10u, 10u, 0u, 2u);

    FakeEthStatsSource eth_stats{};
    eth_stats.snapshot_.ready = true;
    eth_stats.snapshot_.link_up = true;
    eth_stats.snapshot_.ip = PRF_IPV4_U32(192u, 168u, 0u, 2u);
    FakeParpStatusSource parp{};
    parp.snapshot_.enabled = true;
    parp.snapshot_.valid = true;
    parp.snapshot_.pool = "pool1";
    parp.snapshot_.target_interface = "np2";
    parp.snapshot_.subnet_ip = PRF_IPV4_U32(192u, 168u, 0u, 0u);
    parp.snapshot_.subnet_mask = PRF_IPV4_U32(255u, 255u, 255u, 0u);

    prf::net::eth::EthernetControlCommands<prf::net::cfg::UsbConfigSection> usb_commands(
        usb_stats,
        usb_cfg,
        "us0",
        "usb",
        &parp
    );
    prf::net::eth::EthernetControlCommands<prf::net::cfg::EthConfigSection> eth_commands(
        eth_stats,
        eth_cfg,
        "et1",
        "eth",
        &parp
    );

    const auto usb_desc = usb_commands.descriptors();
    const auto eth_desc = eth_commands.descriptors();
    REQUIRE(usb_desc.size() == 1u);
    REQUIRE(eth_desc.size() == 1u);

    {
        prf::control::Request req{};
        req.path = "/interface/us0/status";
        auto out = invoke(usb_desc[0], req);
        REQUIRE(out.ok());
        const auto map = decode_payload_values_map(out);
        REQUIRE(find_key(map, "module") != nullptr);
        REQUIRE(find_key(map, "iface") != nullptr);
        REQUIRE(find_key(map, "connected") != nullptr);
        REQUIRE(find_key(map, "ready") != nullptr);
    }

    {
        prf::control::Request req{};
        req.path = "/interface/et1/schema";
        auto out = invoke(eth_desc[0], req);
        REQUIRE(out.ok());
        const auto payload = decode_payload_bytes(out);
        REQUIRE(payload.size() > 20u);
        CHECK(payload[0] == 0xA5u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x01u);
        CHECK(prf::control::test::payload_contains_text(payload, "/interface/et1/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "status"));
        CHECK(prf::control::test::payload_contains_text(payload, "set"));
        CHECK(prf::control::test::payload_contains_text(payload, "mode"));
    }

    {
        prf::control::Request req{};
        req.path = "/interface/et1/config";
        auto out = invoke(eth_desc[0], req);
        REQUIRE(out.ok());
        const auto map = decode_payload_values_map(out);
        REQUIRE(find_key(map, "mode") != nullptr);
    }

    {
        prf::control::Request req{};
        req.path = "/interface/et1/counters";
        auto out = invoke(eth_desc[0], req);
        REQUIRE(out.ok());
        const auto map = decode_payload_values_map(out);
        REQUIRE(find_key(map, "rx_frames") != nullptr);
        REQUIRE(find_key(map, "tx_bytes") != nullptr);
    }

    {
        prf::control::Request req{};
        req.path = "/interface/et1/parp";
        auto out = invoke(eth_desc[0], req);
        REQUIRE(out.ok());
        const auto map = decode_payload_values_map(out);
        REQUIRE(find_key(map, "enabled") != nullptr);
        REQUIRE(find_key(map, "target_interface") != nullptr);
        REQUIRE(find_key(map, "subnet_ip") != nullptr);
        REQUIRE(find_key(map, "subnet_mask") != nullptr);
        uint64_t subnet_ip = 0u;
        uint64_t subnet_mask = 0u;
        REQUIRE(find_key(map, "subnet_ip")->as_uint64(&subnet_ip));
        REQUIRE(find_key(map, "subnet_mask")->as_uint64(&subnet_mask));
        CHECK(subnet_ip == PRF_IPV4_U64(192u, 168u, 0u, 0u));
        CHECK(subnet_mask == PRF_IPV4_U64(255u, 255u, 255u, 0u));
    }

    {
        prf::control::Request req{};
        req.path = "/interface/et1/set";
        req.signer_is_admin = false;
        auto out = invoke(eth_desc[0], req);
        REQUIRE_FALSE(out.ok());
        CHECK(std::string(out.error_code()) == prf::control::to_string(prf::control::ErrorCode::Unauthorized));
    }

    {
        prf::control::RequestValueView value{};
        value.type = prf::control::RequestValueType::String;
        value.string_value = "static";
        const std::array<prf::control::RequestArgView, 1> args{{prf::control::RequestArgView{"mode", value}}};

        prf::control::Request req{};
        req.path = "/interface/et1/set";
        req.signer_is_admin = true;
        req.args = std::span<const prf::control::RequestArgView>(args.data(), args.size());

        auto out = invoke(eth_desc[0], req);
        REQUIRE(out.ok());
        CHECK(eth_cfg.get<prf::net::cfg::EthMode>() == "static");
    }
}

TEST_CASE("ethernet_control_commands_report_service_unavailable_when_snapshot_fails") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);

    prf::net::cfg::EthConfigSection eth_cfg(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth_cfg.valid());

    FakeEthStatsSource stats{};
    stats.ok_ = false;

    prf::net::eth::EthernetControlCommands<prf::net::cfg::EthConfigSection> commands(stats, eth_cfg, "et1", "eth");
    const auto desc = commands.descriptors();
    REQUIRE(desc.size() == 1u);

    prf::control::Request req{};
    req.path = "/interface/et1/status";
    auto out = invoke(desc[0], req);
    REQUIRE_FALSE(out.ok());
    CHECK(std::string(out.error_code()) == prf::control::to_string(prf::control::ErrorCode::ServiceUnavailable));
}

TEST_CASE("interface_list_contains_eth1_in_generic_ethernet_layout") {
    std::array<const char*, 3> names{{"np2", "us0", "et1"}};
    prf::control::InterfaceListCommands list(names);
    const auto desc = list.descriptors();
    REQUIRE(desc.size() >= 1u);

    const auto list_it = std::find_if(
        desc.begin(),
        desc.end(),
        [](const prf::control::CommandDescriptor& item) { return std::string_view(item.path) == "/interface/list"; }
    );
    REQUIRE(list_it != desc.end());

    prf::control::Request req{};
    req.path = "/interface/list";
    auto out = invoke(*list_it, req);
    REQUIRE(out.ok());

    const auto payload = decode_payload_bytes(out);
    REQUIRE(payload.size() > 16u);
    CHECK(payload[0] == 0xA4u);
    CHECK(payload[1] == 0x00u);
    CHECK(payload[2] == 0x00u);
    CHECK(payload[3] == 0x01u);
    CHECK(payload[4] == 0x03u);
    CHECK(prf::control::test::payload_contains_text(payload, "/interface/list"));
    CHECK(prf::control::test::payload_contains_text(payload, "id"));
    CHECK(prf::control::test::payload_contains_text(payload, "np2"));
    CHECK(prf::control::test::payload_contains_text(payload, "et1"));
}

TEST_CASE("interface_list_fails_closed_when_item_count_exceeds_hard_cap") {
    std::array<const char*, 65> names{};
    for (size_t i = 0; i < names.size(); ++i) {
        names[i] = "ifx";
    }
    prf::control::InterfaceListCommands list(names);
    const auto desc = list.descriptors();
    REQUIRE(desc.size() >= 1u);

    const auto list_it = std::find_if(
        desc.begin(),
        desc.end(),
        [](const prf::control::CommandDescriptor& item) { return std::string_view(item.path) == "/interface/list"; }
    );
    REQUIRE(list_it != desc.end());

    prf::control::Request req{};
    req.path = "/interface/list";
    auto out = invoke(*list_it, req);
    REQUIRE_FALSE(out.ok());
    CHECK(std::string(out.error_code()) == prf::control::to_string(prf::control::ErrorCode::ServiceUnavailable));
}
