#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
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
#include "net/pool/control_commands.hpp"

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

std::vector<uint8_t> make_signed_post_request(
    const prf::control::test::FakeKeyService& key_service,
    const prf::control::test::FakeNonceSource& nonce_source,
    const std::string& path,
    const std::vector<uint8_t>& payload,
    const uint16_t message_id
) {
    return make_request(2u, path, key_service.sign_admin_cose(payload, 60u, nonce_source.nonce()), message_id, true, prf::cose::kCoseSign1ContentFormat);
}

std::vector<uint8_t> encode_control_request(const std::string_view command_path, const prf::cbor::StringKeyValueMap& args = {}) {
    std::vector<uint8_t> out{};
    REQUIRE(prf::control::test::encode_control_request_payload(command_path, args, &out));
    return out;
}

prf::cbor::StringKeyValueMap parse_response(const std::vector<uint8_t>& datagram, uint8_t* const out_code = nullptr) {
    REQUIRE(datagram.size() >= 4u);
    if (out_code != nullptr) {
        *out_code = datagram[1];
    }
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

prf::net::pool::cfg::PoolConfigSection make_static_pool(prf::config::ConfigStore& store, const std::string& name) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    REQUIRE(section.valid());
    REQUIRE(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(section.set<prf::net::pool::cfg::PoolTypeKey>("static"));
    REQUIRE(section.set<prf::net::pool::cfg::PoolSourceInterface>(""));
    REQUIRE(section.set<prf::net::pool::cfg::PoolIpStart>(0xC0A80110u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolIpSize>(8u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolSubnetMask>(0xFFFFFF00u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolGatewayActive>(false));
    REQUIRE(section.set<prf::net::pool::cfg::PoolGateway>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(section.set<prf::net::pool::cfg::PoolDnsServer>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolMaxAllocations>(8u));
    return section;
}

prf::net::pool::cfg::PoolConfigSection make_dynamic_pool(prf::config::ConfigStore& store, const std::string& name) {
    prf::net::pool::cfg::PoolConfigSection section(store.open_section(prf::net::pool::cfg::make_pool_section_schema(name)));
    REQUIRE(section.valid());
    REQUIRE(section.set<prf::net::pool::cfg::PoolEnabled>(true));
    REQUIRE(section.set<prf::net::pool::cfg::PoolTypeKey>("dynamic"));
    REQUIRE(section.set<prf::net::pool::cfg::PoolSourceInterface>("np2"));
    REQUIRE(section.set<prf::net::pool::cfg::PoolIpStart>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolIpSize>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolSubnetMask>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolGatewayActive>(false));
    REQUIRE(section.set<prf::net::pool::cfg::PoolGateway>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolDnsActive>(false));
    REQUIRE(section.set<prf::net::pool::cfg::PoolDnsServer>(0u));
    REQUIRE(section.set<prf::net::pool::cfg::PoolMaxAllocations>(8u));
    return section;
}

prf::net::pool::PoolClientIdentity client_id(std::string_view text) {
    prf::net::pool::PoolClientIdentity out{};
    REQUIRE(prf::net::pool::make_pool_client_identity(text, &out));
    out.mac_valid = true;
    out.mac = {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u};
    return out;
}

}  // namespace

TEST_CASE("pool_control_commands.expose_pool_list_info_leases_and_set") {
    prf::control::test::FakeClock clock(1700000000u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    key_service.add_admin_key();

    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    auto pool1 = make_static_pool(store, "pool1");
    auto pool2 = make_dynamic_pool(store, "pool2");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 2> sections{{&pool1, &pool2}};

    prf::net::pool::Ipv4PoolManager manager{};
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolSourceSnapshot source{};
    source.valid = true;
    source.source_revision = 3u;
    source.ip_start = 0x0A0A0001u;
    source.ip_size = 8u;
    source.subnet_mask = 0xFFFFFF00u;
    source.gateway_active = true;
    source.gateway = 0x0A0A0001u;
    source.interface_ip_valid = true;
    source.interface_ip = 0x0A0A0002u;
    REQUIRE(manager.publish_source_snapshot("np2", source));

    prf::net::pool::PoolAllocation lease{};
    REQUIRE(manager.acquire_committed("pool2", client_id("us0"), 1u, 7'000u, &lease));

    prf::net::pool::PoolControlCommands pool_commands(manager, sections);
    const auto base_commands = prf::control::make_default_commands();
    std::array<prf::control::CommandDescriptor, prf::control::kDefaultCommandCount + 3> commands{};
    size_t index = 0u;
    for (const auto& command : base_commands) {
        commands[index++] = command;
    }
    for (const auto& command : pool_commands.descriptors()) {
        commands[index++] = command;
    }

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_nonce_source(&nonce_source);
    prf::coap::Server server(service.endpoints());

    SECTION("root schema exposes ip root and pool commands") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/schema"), 0x6400u), &response));
        REQUIRE(response.size() >= 2u);
        CHECK(response[1] == prf::coap::make_code(2u, 5u));
        auto payload = prf::control::test::extract_payload_from_datagram(response);
        REQUIRE(payload.size() > 14u);
        CHECK(payload[0] == 0xA4u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x00u);
        CHECK(payload[5] == 0x02u);
        CHECK(prf::control::test::payload_contains_text(payload, "/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "/ip/pool/schema"));

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/pool/schema"), 0x6401u), &response));
        REQUIRE(response.size() >= 2u);
        CHECK(response[1] == prf::coap::make_code(2u, 5u));
        payload = prf::control::test::extract_payload_from_datagram(response);
        REQUIRE(payload.size() > 20u);
        CHECK(payload[0] == 0xA4u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x00u);
        CHECK(prf::control::test::payload_contains_text(payload, "/ip/pool/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "list"));
    }

    SECTION("list and info expose configured pools and runtime state") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/pool/list"), 0x6402u), &response));
        uint8_t code = 0u;
        const auto list_payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(list_payload.size() > 16u);
        CHECK(list_payload[0] == 0xA4u);
        CHECK(list_payload[1] == 0x00u);
        CHECK(list_payload[2] == 0x00u);
        CHECK(list_payload[3] == 0x01u);
        CHECK(list_payload[4] == 0x03u);
        CHECK(prf::control::test::payload_contains_text(list_payload, "/ip/pool/list"));
        CHECK(prf::control::test::payload_contains_text(list_payload, "pool1"));
        CHECK(prf::control::test::payload_contains_text(list_payload, "pool2"));
        CHECK(prf::control::test::payload_contains_text(list_payload, "active"));

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/pool/pool2/info"), 0x6403u), &response));
        const auto info_map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        std::string type{};
        REQUIRE(find_key(info_map, "type") != nullptr);
        REQUIRE(find_key(info_map, "type")->as_string(&type));
        CHECK(type == "dynamic");
        uint64_t lease_count = 0u;
        REQUIRE(find_key(info_map, "lease_count") != nullptr);
        REQUIRE(find_key(info_map, "lease_count")->as_uint64(&lease_count));
        CHECK(lease_count == 2u);
    }

    SECTION("leases expose client identity and expiration") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/pool/pool2/leases"), 0x6404u), &response));
        uint8_t code = 0u;
        const auto leases_payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(leases_payload.size() > 16u);
        CHECK(leases_payload[0] == 0xA4u);
        CHECK(leases_payload[1] == 0x00u);
        CHECK(leases_payload[2] == 0x00u);
        CHECK(leases_payload[3] == 0x01u);
        CHECK(leases_payload[4] == 0x03u);
        CHECK(prf::control::test::payload_contains_text(leases_payload, "/ip/pool/pool2/leases"));
        CHECK(prf::control::test::payload_contains_text(leases_payload, "state"));
        CHECK(prf::control::test::payload_contains_text(leases_payload, "client_id"));
        CHECK(prf::control::test::payload_contains_text(leases_payload, "us0"));
    }

    SECTION("config schema and set work for concrete pool section") {
        std::vector<uint8_t> response{};
        uint8_t code = 0u;
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/pool/pool2/schema"), 0x6405u), &response));
        REQUIRE(response.size() >= 2u);
        CHECK(response[1] == prf::coap::make_code(2u, 5u));
        const auto schema_payload = prf::control::test::extract_payload_from_datagram(response);
        REQUIRE(schema_payload.size() > 20u);
        CHECK(schema_payload[0] == 0xA5u);
        CHECK(schema_payload[1] == 0x00u);
        CHECK(schema_payload[2] == 0x00u);
        CHECK(schema_payload[3] == 0x01u);
        CHECK(schema_payload[4] == 0x01u);
        CHECK(prf::control::test::payload_contains_text(schema_payload, "/ip/pool/pool2/schema"));
        CHECK(prf::control::test::payload_contains_text(schema_payload, "ip_start"));
        CHECK(prf::control::test::payload_contains_text(schema_payload, "set"));

        response.clear();
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(
                key_service,
                nonce_source,
                "/mgmt",
                encode_control_request(
                    "/ip/pool/pool2/set",
                    {
                        {"max_allocations", prf::cbor::Value(static_cast<uint64_t>(6u))},
                        {"gateway", prf::cbor::Value(static_cast<uint64_t>(0x0A0A0001u))},
                    }
                ),
                0x6406u
            ),
            &response
        ));
        const auto set_map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        uint64_t max_allocations = 0u;
        REQUIRE(find_key(set_map, "max_allocations") != nullptr);
        REQUIRE(find_key(set_map, "max_allocations")->as_uint64(&max_allocations));
        CHECK(max_allocations == 6u);
        uint64_t gateway = 0u;
        REQUIRE(find_key(set_map, "gateway") != nullptr);
        REQUIRE(find_key(set_map, "gateway")->as_uint64(&gateway));
        CHECK(gateway == 0x0A0A0001u);
    }
}

TEST_CASE("pool_control_commands.leases_render_non_printable_client_id_as_dots") {
    prf::control::test::FakeClock clock(1700000000u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    key_service.add_admin_key();

    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    auto pool1 = make_static_pool(store, "pool1");
    std::array<prf::net::pool::cfg::PoolConfigSection*, 1> sections{{&pool1}};

    prf::net::pool::Ipv4PoolManager manager{};
    REQUIRE(manager.init(sections));

    prf::net::pool::PoolClientIdentity mixed_id{};
    mixed_id.client_id_len = 4u;
    mixed_id.client_id[0] = static_cast<uint8_t>('A');
    mixed_id.client_id[1] = 0x00u;
    mixed_id.client_id[2] = static_cast<uint8_t>('Z');
    mixed_id.client_id[3] = 0x7Fu;

    prf::net::pool::PoolAllocation lease{};
    REQUIRE(manager.acquire_committed("pool1", mixed_id, 1u, 7'000u, &lease));

    prf::net::pool::PoolControlCommands pool_commands(manager, sections);
    const auto base_commands = prf::control::make_default_commands();
    std::array<prf::control::CommandDescriptor, prf::control::kDefaultCommandCount + 3> commands{};
    size_t index = 0u;
    for (const auto& command : base_commands) {
        commands[index++] = command;
    }
    for (const auto& command : pool_commands.descriptors()) {
        commands[index++] = command;
    }

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_nonce_source(&nonce_source);
    prf::coap::Server server(service.endpoints());

    std::vector<uint8_t> response{};
    REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/ip/pool/pool1/leases"), 0x6500u), &response));

    uint8_t code = 0u;
    const auto leases_payload = prf::control::test::extract_payload_from_datagram(response, &code);
    CHECK(code == prf::coap::make_code(2u, 5u));
    CHECK(prf::control::test::payload_contains_text(leases_payload, "/ip/pool/pool1/leases"));
    CHECK(prf::control::test::payload_contains_text(leases_payload, "client_id"));
    CHECK(prf::control::test::payload_contains_text(leases_payload, "A.Z."));
    CHECK(prf::control::test::payload_contains_text(leases_payload, "41005a7f"));
}
