#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "coap/coap.hpp"
#include "coap/control_interface_service.hpp"
#include "config/backend.hpp"
#include "config/config_store.hpp"
#include "control/default_commands.hpp"
#include "control/tests/control_test_support.hpp"
#include "cose/cose.hpp"
#include "net/dhcps/control_commands.hpp"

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

class FakeBindingProvider final : public prf::net::dhcps::IDhcpInterfaceBindingProvider {
public:
    prf::net::dhcps::BoundDhcpInterface snapshot{};

    bool snapshot_bound_interface(std::string_view iface_name, prf::net::dhcps::BoundDhcpInterface* const out) override {
        if (out == nullptr) {
            return false;
        }
        *out = {};
        if (iface_name == "us0") {
            *out = snapshot;
        }
        return true;
    }
};

std::vector<uint8_t> make_request(
    const uint8_t method,
    const std::string& path,
    const std::vector<uint8_t>& payload,
    const uint16_t message_id,
    const bool has_content_format = false,
    const uint16_t content_format = 0u
) {
    std::vector<uint8_t> bytes{};
    bytes.push_back(static_cast<uint8_t>((1u << 6) | (0u << 4)));
    bytes.push_back(method);
    bytes.push_back(static_cast<uint8_t>((message_id >> 8) & 0xFFu));
    bytes.push_back(static_cast<uint8_t>(message_id & 0xFFu));
    std::string segment{};
    bool first_segment = true;
    uint16_t previous_option = 0u;
    for (const char ch : path) {
        if (ch == '/') {
            if (!segment.empty()) {
                bytes.push_back(static_cast<uint8_t>(((first_segment ? 11u : 0u) << 4) | static_cast<uint8_t>(segment.size())));
                bytes.insert(bytes.end(), segment.begin(), segment.end());
                first_segment = false;
                previous_option = 11u;
                segment.clear();
            }
            continue;
        }
        segment.push_back(ch);
    }
    if (!segment.empty()) {
        bytes.push_back(static_cast<uint8_t>(((first_segment ? 11u : 0u) << 4) | static_cast<uint8_t>(segment.size())));
        bytes.insert(bytes.end(), segment.begin(), segment.end());
        previous_option = 11u;
    }
    if (has_content_format && !payload.empty()) {
        bytes.push_back(static_cast<uint8_t>(((12u - previous_option) << 4) | 1u));
        bytes.push_back(static_cast<uint8_t>(content_format & 0xFFu));
    }
    if (!payload.empty()) {
        bytes.push_back(0xFFu);
        bytes.insert(bytes.end(), payload.begin(), payload.end());
    }
    return bytes;
}

bool handle_datagram(
    const prf::coap::Server& server,
    const std::span<const uint8_t> datagram,
    std::vector<uint8_t>* const out_response
) {
    if (out_response == nullptr) {
        return false;
    }
    std::array<uint8_t, prf::coap::kCoapMaxDatagramBytes> response_buffer{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> scratch_buffer{};
    std::array<char, prf::coap::kCoapMaxUriPathBytes> path_buffer{};
    std::span<const uint8_t> encoded{};
    if (!server.handle_datagram_into(
            datagram,
            std::span<uint8_t>(response_buffer),
            std::span<uint8_t>(scratch_buffer),
            std::span<char>(path_buffer),
            &encoded
        )) {
        return false;
    }
    out_response->assign(encoded.begin(), encoded.end());
    return true;
}

std::vector<uint8_t> make_post_request(const std::string& path, const std::vector<uint8_t>& payload, const uint16_t message_id) {
    return make_request(2u, path, payload, message_id);
}

std::vector<uint8_t> encode_control_request(const std::string_view command_path) {
    std::vector<uint8_t> out{};
    REQUIRE(prf::control::test::encode_control_request_payload(command_path, {}, &out));
    return out;
}

prf::cbor::StringKeyValueMap parse_response(const std::vector<uint8_t>& datagram) {
    std::vector<uint8_t> payload{};
    for (size_t i = 4u; i < datagram.size(); ++i) {
        if (datagram[i] == 0xFFu) {
            payload.assign(datagram.begin() + static_cast<std::ptrdiff_t>(i + 1u), datagram.end());
            break;
        }
    }
    prf::cbor::StringKeyValueMap map{};
    REQUIRE(prf::control::test::decode_data_values_map_payload(payload, &map));
    return map;
}

const prf::cbor::Value* find_key(const prf::cbor::StringKeyValueMap& map, const std::string_view key) {
    for (const auto& [name, value] : map) {
        if (name == key) {
            return &value;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("dhcp_server_control_commands.expose_list_info_and_schema") {
    prf::control::test::FakeClock clock(1700000000u);
    prf::control::test::FakeDeviceIdentity device{};

    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);

    prf::net::pool::cfg::PoolConfigSection pool_section(store.open_section(prf::net::pool::cfg::make_pool_section_schema("pool1")));
    REQUIRE(pool_section.valid());
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80120u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    REQUIRE(pool_section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));

    prf::net::dhcps::cfg::DhcpServerConfigSection dhcp_section(store.open_section(prf::net::dhcps::cfg::make_dhcp_server_section_schema("dhcps1")));
    REQUIRE(dhcp_section.valid());
    REQUIRE(dhcp_section.set<prf::net::dhcps::cfg::DhcpPool>("pool1"));

    prf::net::pool::Ipv4PoolManager pool_manager{};
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> pools{{&pool_section}};
    REQUIRE(pool_manager.init(pools));

    FakeBindingProvider bindings{};
    bindings.snapshot.valid = true;
    bindings.snapshot.name = "us0";
    bindings.snapshot.lwip_netif = reinterpret_cast<netif*>(0x1);
    bindings.snapshot.ipv4 = 0xC0A80101u;
    bindings.snapshot.subnet_mask = 0xFFFFFF00u;
    bindings.snapshot.link_up = true;

    prf::net::dhcps::DhcpServerManager manager{};
    std::array<prf::net::dhcps::cfg::DhcpServerConfigSection*, 1> servers{{&dhcp_section}};
    REQUIRE(manager.init(servers, pool_manager, bindings));
    manager.service(1000u);

    prf::net::dhcps::DhcpServerControlCommands commands(manager, servers);
    const auto base = prf::control::make_default_commands();
    std::array<prf::control::CommandDescriptor, prf::control::kDefaultCommandCount + 3> registry{};
    size_t index = 0u;
    for (const auto& cmd : base) {
        registry[index++] = cmd;
    }
    for (const auto& cmd : commands.descriptors()) {
        registry[index++] = cmd;
    }

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(registry.data(), registry.size()));
    prf::coap::Server server(service.endpoints());

    std::vector<uint8_t> response{};
    REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/dhcps/list"), 0x6600u), &response));
    const auto list_payload = prf::control::test::extract_payload_from_datagram(response);
    REQUIRE(list_payload.size() > 16u);
    CHECK(list_payload[0] == 0xA4u);
    CHECK(list_payload[1] == 0x00u);
    CHECK(list_payload[2] == 0x00u);
    CHECK(list_payload[3] == 0x01u);
    CHECK(list_payload[4] == 0x03u);
    CHECK(prf::control::test::payload_contains_text(list_payload, "/ip/dhcps/list"));
    CHECK(prf::control::test::payload_contains_text(list_payload, "dhcps1"));

    response.clear();
    REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/dhcps/dhcps1/info"), 0x6601u), &response));
    const auto info_map = parse_response(response);
    bool runtime_active = false;
    REQUIRE(find_key(info_map, "runtime_active") != nullptr);
    REQUIRE(find_key(info_map, "runtime_active")->as_bool(&runtime_active));
    CHECK(runtime_active);

    response.clear();
    REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/dhcps/dhcps1/schema"), 0x6602u), &response));
    const auto schema_payload = prf::control::test::extract_payload_from_datagram(response);
    REQUIRE(schema_payload.size() > 20u);
    CHECK(schema_payload[0] == 0xA5u);
    CHECK(schema_payload[1] == 0x00u);
    CHECK(schema_payload[2] == 0x00u);
    CHECK(schema_payload[3] == 0x01u);
    CHECK(schema_payload[4] == 0x01u);
    CHECK(prf::control::test::payload_contains_text(schema_payload, "/ip/dhcps/dhcps1/schema"));
    CHECK(prf::control::test::payload_contains_text(schema_payload, "info"));
    CHECK(prf::control::test::payload_contains_text(schema_payload, "set"));
}
