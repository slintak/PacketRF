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
#include "control/errors.hpp"
#include "control/interface_list_commands.hpp"
#include "control/schema.hpp"
#include "net/eth/control_commands.hpp"
#include "net/interface_config.hpp"
#include "npr/config.hpp"
#include "npr/control/control_commands.hpp"
#include "npr/network_config.hpp"
#include "npr/stats/npr_stats.hpp"
#include "npr/stats/signaling_client_cache.hpp"
#include "control/tests/control_test_support.hpp"
#include "cose/cose.hpp"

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

class FakeNprStatsSource final : public npr::rf::INprStatsSource {
public:
    bool connected() const override { return connected_; }

    bool diagnostics_snapshot(npr::rf::NprDiagnosticsSnapshot* const out) const override {
        if (out == nullptr || !ok_) {
            return false;
        }
        *out = diagnostics_;
        return true;
    }

    bool network_config_snapshot(npr::rf::NprNetworkConfig* const out) const override {
        if (out == nullptr || !ok_) {
            return false;
        }
        *out = network_;
        return true;
    }

    size_t who_cache_snapshot(npr::rf::SignalingWhoEntry* const out_entries, const size_t max_entries, uint64_t* const out_now_us) const override {
        if (out_now_us != nullptr) {
            *out_now_us = now_us_;
        }
        if (out_entries == nullptr || max_entries == 0u || !ok_) {
            return 0u;
        }
        return 0u;
    }

    bool ok_ = true;
    bool connected_ = true;
    uint64_t now_us_ = 1'000'000u;
    npr::rf::NprDiagnosticsSnapshot diagnostics_{};
    npr::rf::NprNetworkConfig network_{};
};

class FakeUsbStatsSource final : public prf::net::eth::IEthNetifStatsSource {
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

class FakeInterfaceCommands final {
public:
    FakeInterfaceCommands()
        : descriptors_{{
              prf::control::CommandDescriptor{
                  "/interface/np2/",
                  prf::control::MatchMode::Prefix,
                  prf::control::AuthPolicy::PublicRead,
                  &FakeInterfaceCommands::handle,
                  this,
              },
          }} {}

    std::span<const prf::control::CommandDescriptor> descriptors() const {
        return std::span<const prf::control::CommandDescriptor>(descriptors_.data(), descriptors_.size());
    }

private:
    static void handle(
        const prf::control::Request& request,
        prf::control::ResponseWriter* const out_response,
        const prf::control::ControlServices&,
        void* const user_ctx
    ) {
        REQUIRE(out_response != nullptr);
        REQUIRE(user_ctx != nullptr);
        auto& self = *static_cast<FakeInterfaceCommands*>(user_ctx);
        const std::string_view target = request.path.substr(std::string_view("/interface/np2/").size());
        out_response->add_text("module", "npr");
        out_response->add_text("iface", "np2");
        out_response->add_bool("connected", true);

        if (target == "status") {
            out_response->add_i64("rssi_dbm", -74);
            return;
        }
        if (target == "schema") {
            out_response->add_u64("target_count", 5u);
            out_response->add_text("target0", "status");
            out_response->add_text("target1", "config");
            out_response->add_text("target2", "counters");
            out_response->add_text("target3", "neighbors");
            out_response->add_text("target4", "set");
            out_response->add_u64("set_key_count", 2u);
            out_response->add_text("set_key0", "callsign");
            out_response->add_text("set_key1", "modulation_id");
            return;
        }
        if (target == "config") {
            out_response->add_text("callsign", "N0CALL");
            out_response->add_u64("modulation_id", 1u);
            return;
        }
        if (target == "set") {
            if (!request.signer_is_admin) {
                out_response->set_error(prf::control::ErrorCode::Unauthorized);
                return;
            }
            self.callsign_ = "OK5VAS-RP";
            out_response->add_text("callsign", self.callsign_);
            return;
        }

        out_response->set_error(prf::control::ErrorCode::NotFound);
    }

    std::string callsign_{"N0CALL"};
    std::array<prf::control::CommandDescriptor, 1> descriptors_{};
};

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

void encode_uri_path_option(const std::string& segment, const bool first_segment, std::vector<uint8_t>* const out) {
    REQUIRE(out != nullptr);
    out->push_back(static_cast<uint8_t>(((first_segment ? 11u : 0u) << 4) | static_cast<uint8_t>(segment.size())));
    out->insert(out->end(), segment.begin(), segment.end());
}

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
                encode_uri_path_option(segment, first_segment, &bytes);
                first_segment = false;
                previous_option = 11u;
                segment.clear();
            }
            continue;
        }
        segment.push_back(ch);
    }
    if (!segment.empty()) {
        encode_uri_path_option(segment, first_segment, &bytes);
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

std::vector<uint8_t> encode_control_request_entries(const prf::cbor::StringKeyValueMap& entries) {
    std::vector<uint8_t> out{};
    REQUIRE(prf::cbor::encode_string_map(entries, &out));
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

}  // namespace

TEST_CASE("control_interface.interface_commands_are_registered_by_modules") {
    prf::control::test::FakeClock clock(1700000000u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    key_service.add_admin_key();

    FakeInterfaceCommands interface_commands{};
    std::array<const char*, 1> iface_names{{"np2"}};
    prf::control::InterfaceListCommands catalog(iface_names);
    const auto base_commands = prf::control::make_default_commands();
    std::vector<prf::control::CommandDescriptor> commands{};
    commands.reserve(
        base_commands.size() +
        catalog.descriptors().size() +
        interface_commands.descriptors().size()
    );
    for (const auto& command : base_commands) {
        commands.push_back(command);
    }
    for (const auto& command : catalog.descriptors()) {
        commands.push_back(command);
    }
    for (const auto& command : interface_commands.descriptors()) {
        commands.push_back(command);
    }

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_nonce_source(&nonce_source);
    prf::coap::Server server(service.endpoints());

    SECTION("list returns registered interfaces") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/list"), 0x6300u), &response));
        uint8_t code = 0u;
        const auto payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(payload.size() > 16u);
        CHECK(payload[0] == 0xA4u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x03u);
        CHECK(prf::control::test::payload_contains_text(payload, "/interface/list"));
        CHECK(prf::control::test::payload_contains_text(payload, "id"));
        CHECK(prf::control::test::payload_contains_text(payload, "np2"));
    }

    SECTION("interface schema advertises template descriptor for completion discovery") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/schema"), 0x6306u), &response));
        uint8_t code = 0u;
        const auto payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        CHECK(prf::control::test::payload_contains_text(payload, "/interface/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "<iface>/schema"));
    }

    SECTION("schema and set are provided by module-owned callbacks") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/np2/schema"), 0x6301u), &response));
        uint8_t code = 0u;
        auto map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        uint64_t target_count = 0u;
        REQUIRE(find_key(map, "target_count") != nullptr);
        REQUIRE(find_key(map, "target_count")->as_uint64(&target_count));
        CHECK(target_count == 5u);

        prf::cbor::StringKeyValueMap args{{"callsign", prf::cbor::Value(std::string("OK5VAS-RP"))}};
        response.clear();
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/interface/np2/set", args), 0x6302u),
            &response
        ));
        map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        std::string callsign{};
        REQUIRE(find_key(map, "callsign") != nullptr);
        REQUIRE(find_key(map, "callsign")->as_string(&callsign));
        CHECK(callsign == "OK5VAS-RP");

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/np2/config"), 0x6303u), &response));
        map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(find_key(map, "callsign") != nullptr);
    }

    SECTION("duplicate config key is rejected before interface handler mutates state") {
        const prf::cbor::StringKeyValueMap duplicate_request{
            {"path", prf::cbor::Value(std::string("/interface/np2/set"))},
            {"callsign", prf::cbor::Value(std::string("FIRST"))},
            {"callsign", prf::cbor::Value(std::string("SECOND"))},
        };

        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request_entries(duplicate_request), 0x6304u),
            &response
        ));

        REQUIRE(response.size() >= 4u);
        CHECK(response[1] == prf::coap::make_code(4u, 0u));

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/np2/config"), 0x6305u), &response));
        uint8_t code = 0u;
        auto map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));

        std::string callsign{};
        REQUIRE(find_key(map, "callsign") != nullptr);
        REQUIRE(find_key(map, "callsign")->as_string(&callsign));
        CHECK(callsign == "N0CALL");

        response.clear();
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(
                key_service,
                nonce_source,
                "/mgmt",
                encode_control_request("/interface/np2/set", {{"callsign", prf::cbor::Value(std::string("OK5VAS-RP"))}}),
                0x6306u
            ),
            &response
        ));
        map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
    }
}

TEST_CASE("control_interface.real_interface_schema_exposes_types_and_auth_metadata") {
    prf::control::test::FakeClock clock(1700000000u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    key_service.add_admin_key();

    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection npr_config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    prf::net::cfg::UsbConfigSection usb_config(store.open_section(prf::net::cfg::make_usb_section_schema("us0")));
    prf::net::cfg::EthConfigSection eth_config(store.open_section(prf::net::cfg::make_eth_section_schema("et1")));
    REQUIRE(eth_config.valid());
    REQUIRE(eth_config.set<prf::net::cfg::EthMode>("static"));
    REQUIRE(eth_config.set<prf::net::cfg::EthIp>(0xC0A80102u));
    REQUIRE(eth_config.set<prf::net::cfg::EthSubnetMask>(0xFFFFFF00u));

    FakeNprStatsSource npr_stats{};
    npr_stats.network_.valid = true;
    npr_stats.network_.ip_start = 0xC0A80041u;
    npr_stats.network_.ip_size = 2u;

    FakeUsbStatsSource usb_stats{};
    usb_stats.snapshot_.initialized = true;
    usb_stats.snapshot_.ready = true;
    usb_stats.snapshot_.link_up = true;
    usb_stats.snapshot_.netif_up = true;
    usb_stats.snapshot_.netif_link_up = true;
    usb_stats.snapshot_.ip = 0x0A0A0002u;
    usb_stats.snapshot_.subnet_mask = 0xFFFFFF00u;
    usb_stats.snapshot_.gateway = 0x0A0A0001u;

    FakeUsbStatsSource eth_stats{};
    eth_stats.snapshot_.initialized = true;
    eth_stats.snapshot_.ready = true;
    eth_stats.snapshot_.link_up = true;
    eth_stats.snapshot_.netif_up = true;
    eth_stats.snapshot_.netif_link_up = true;
    eth_stats.snapshot_.ip = 0xC0A80102u;
    eth_stats.snapshot_.subnet_mask = 0xFFFFFF00u;
    eth_stats.snapshot_.gateway = 0xC0A80101u;

    npr::rf::NprControlCommands npr_commands(npr_stats, npr_config, "np2");
    prf::net::eth::EthernetControlCommands<prf::net::cfg::UsbConfigSection> usb_commands(usb_stats, usb_config, "us0", "usb");
    prf::net::eth::EthernetControlCommands<prf::net::cfg::EthConfigSection> eth_commands(eth_stats, eth_config, "et1", "eth");
    std::array<const char*, 3> iface_names{{"np2", "us0", "et1"}};
    prf::control::InterfaceListCommands catalog(iface_names);

    const auto base_commands = prf::control::make_default_commands();
    std::vector<prf::control::CommandDescriptor> commands{};
    commands.reserve(
        base_commands.size() +
        catalog.descriptors().size() +
        npr_commands.descriptors().size() +
        usb_commands.descriptors().size() +
        eth_commands.descriptors().size()
    );
    for (const auto& command : base_commands) {
        commands.push_back(command);
    }
    for (const auto& command : catalog.descriptors()) {
        commands.push_back(command);
    }
    for (const auto& command : npr_commands.descriptors()) {
        commands.push_back(command);
    }
    for (const auto& command : usb_commands.descriptors()) {
        commands.push_back(command);
    }
    for (const auto& command : eth_commands.descriptors()) {
        commands.push_back(command);
    }

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_nonce_source(&nonce_source);
    prf::coap::Server server(service.endpoints());

    SECTION("npr schema exports real targets and config field metadata") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/np2/schema"), 0x6310u), &response));

        uint8_t code = 0u;
        const auto payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(payload.size() > 20u);
        CHECK(payload[0] == 0xA5u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x01u);
        CHECK(prf::control::test::payload_contains_text(payload, "/interface/np2/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "config"));
        CHECK(prf::control::test::payload_contains_text(payload, "neighbors"));
        CHECK(prf::control::test::payload_contains_text(payload, "callsign"));
        CHECK(prf::control::test::payload_contains_text(payload, "radio_enabled"));
        CHECK(prf::control::test::payload_contains_text(payload, "center_frequency_mhz"));
        CHECK(prf::control::test::payload_contains_text(payload, "network_ip_start"));
        CHECK(prf::control::test::payload_contains_text(payload, "network_subnet_mask"));
        CHECK(prf::control::test::payload_contains_text(payload, "network_default_route"));
        CHECK_FALSE(prf::control::test::payload_contains_text(payload, "requested_ip_pool_size"));
    }

    SECTION("usb schema exports interface-specific writable keys") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/us0/schema"), 0x6311u), &response));

        uint8_t code = 0u;
        const auto payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(payload.size() > 20u);
        CHECK(payload[0] == 0xA5u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x01u);
        CHECK(prf::control::test::payload_contains_text(payload, "/interface/us0/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "status"));
        CHECK(prf::control::test::payload_contains_text(payload, "config"));
        CHECK(prf::control::test::payload_contains_text(payload, "mode"));
        CHECK(prf::control::test::payload_contains_text(payload, "dns_active"));
        CHECK(prf::control::test::payload_contains_text(payload, "gateway"));
    }

    SECTION("eth schema and status use generic ethernet path") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/et1/schema"), 0x6314u), &response));

        uint8_t code = 0u;
        const auto schema_payload = prf::control::test::extract_payload_from_datagram(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(schema_payload.size() > 20u);
        CHECK(schema_payload[0] == 0xA5u);
        CHECK(schema_payload[1] == 0x00u);
        CHECK(schema_payload[2] == 0x00u);
        CHECK(schema_payload[3] == 0x01u);
        CHECK(schema_payload[4] == 0x01u);
        CHECK(prf::control::test::payload_contains_text(schema_payload, "/interface/et1/schema"));
        CHECK(prf::control::test::payload_contains_text(schema_payload, "parp"));

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/et1/status"), 0x6315u), &response));
        auto map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        bool connected = false;
        REQUIRE(find_key(map, "connected") != nullptr);
        REQUIRE(find_key(map, "connected")->as_bool(&connected));
        CHECK(connected);
    }

    SECTION("interface config returns current pending values") {
        prf::cbor::StringKeyValueMap set_args{{"callsign", prf::cbor::Value(std::string("OK5VAS-RP"))}};
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/interface/np2/set", set_args), 0x6312u),
            &response
        ));

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/np2/config"), 0x6312u), &response));

        uint8_t code = 0u;
        const auto map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));

        std::string callsign{};
        REQUIRE(find_key(map, "callsign") != nullptr);
        REQUIRE(find_key(map, "callsign")->as_string(&callsign));
        CHECK(callsign == "OK5VAS-RP");

        REQUIRE(find_key(map, "center_frequency_mhz") != nullptr);
        REQUIRE(find_key(map, "slave_requested_ip_size") != nullptr);
        CHECK(find_key(map, "requested_ip_pool_size") == nullptr);

        response.clear();
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/interface/us0/config"), 0x6313u), &response));
        const auto usb_map = parse_response(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(find_key(usb_map, "mode") != nullptr);
        REQUIRE(find_key(usb_map, "gateway") != nullptr);
        uint64_t gateway = 0u;
        REQUIRE(find_key(usb_map, "gateway")->as_uint64(&gateway));
        CHECK(gateway == 0x0A0A0001u);
    }
}
