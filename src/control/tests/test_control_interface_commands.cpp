#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "coap/coap.hpp"
#include "coap/control_interface_service.hpp"
#include "config/backend.hpp"
#include "config/config_store.hpp"
#include "config/section_schema.hpp"
#include "config/validators.hpp"
#include "control/default_commands.hpp"
#include "control/errors.hpp"
#include "control/control_services.hpp"
#include "control/tests/control_test_support.hpp"
#include "cose/cose.hpp"
#include "crypto/control_commands.hpp"
#include "crypto/key_service.hpp"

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

void encode_uri_path_option(const std::string& segment, const bool first_segment, std::vector<uint8_t>* const out) {
    REQUIRE(out != nullptr);
    REQUIRE(segment.size() <= 12u);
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

std::vector<uint8_t> encode_control_request_entries(const prf::cbor::StringKeyValueMap& entries) {
    std::vector<uint8_t> out{};
    REQUIRE(prf::cbor::encode_string_map(entries, &out));
    return out;
}

prf::cbor::StringKeyValueMap parse_response_map(const std::vector<uint8_t>& datagram, uint8_t* const out_code = nullptr) {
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
    if (prf::control::test::decode_data_values_map_payload(payload, &map)) {
        return map;
    }
    prf::cbor::UnsignedKeyValueMap error_map{};
    REQUIRE(prf::cbor::decode_unsigned_map(payload, &error_map));
    for (const auto& [key, value] : error_map) {
        if (key == 3u) {
            map.emplace_back("error_code", value);
        }
    }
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

TEST_CASE("control_interface.crypto_paths_manage_keys") {
    prf::control::test::FakeClock clock(1700000000u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    key_service.add_admin_key();
    prf::crypto::CryptoControlCommands crypto_commands(&key_service);

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    std::array<prf::control::CommandDescriptor, prf::control::kDefaultCommandCount + 6> commands{};
    const auto base_commands = prf::control::make_default_commands();
    size_t index = 0u;
    for (const auto& command : base_commands) {
        commands[index++] = command;
    }
    for (const auto& command : crypto_commands.descriptors()) {
        commands[index++] = command;
    }
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_nonce_source(&nonce_source);
    prf::coap::Server server(service.endpoints());

    SECTION("device identity path returns public key and key id") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/crypto/device"), 0x6200u), &response));
        uint8_t code = 0u;
        auto map = parse_response_map(response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        CHECK(find_key(map, "public_key") != nullptr);
        CHECK(find_key(map, "key_id") != nullptr);
    }

    SECTION("schema publishes crypto command inventory") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/crypto/schema"), 0x6205u), &response));
        REQUIRE(response.size() >= 2u);
        CHECK(response[1] == prf::coap::make_code(2u, 5u));

        const auto payload = prf::control::test::extract_payload_from_datagram(response);
        REQUIRE(payload.size() > 20u);
        CHECK(payload[0] == 0xA4u);
        CHECK(payload[1] == 0x00u);
        CHECK(payload[2] == 0x00u);
        CHECK(payload[3] == 0x01u);
        CHECK(payload[4] == 0x00u);
        CHECK(payload[5] == 0x02u);
        CHECK(prf::control::test::payload_contains_text(payload, "/crypto/schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "schema"));
        CHECK(prf::control::test::payload_contains_text(payload, "device"));
        CHECK(prf::control::test::payload_contains_text(payload, "keys/"));
    }

    SECTION("admin can add list update and remove trusted keys") {
        prf::crypto::DeviceKeyPair device_keys{};
        prf::crypto::Ed25519Seed seed{};
        for (size_t i = 0; i < seed.size(); ++i) {
            seed[i] = static_cast<uint8_t>(0x30u + i);
        }
        REQUIRE(prf::crypto::Ed25519::key_pair_from_seed(seed, &device_keys));

        prf::cbor::StringKeyValueMap add_args{
            {"public_key", prf::cbor::Value(std::vector<uint8_t>(device_keys.public_key.begin(), device_keys.public_key.end()))},
            {"trusted", prf::cbor::Value(true)},
        };
        std::vector<uint8_t> add_response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/crypto/keys/add", add_args), 0x6201u),
            &add_response
        ));
        uint8_t code = 0u;
        auto add_map = parse_response_map(add_response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));

        std::vector<uint8_t> key_id{};
        REQUIRE(find_key(add_map, "key_id") != nullptr);
        REQUIRE(find_key(add_map, "key_id")->as_bytes(&key_id));

        std::vector<uint8_t> list_response{};
        REQUIRE(handle_datagram(server, make_post_request("/mgmt", encode_control_request("/crypto/keys/list"), 0x6202u), &list_response));
        const auto list_payload = prf::control::test::extract_payload_from_datagram(list_response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        REQUIRE(list_payload.size() > 16u);
        CHECK(list_payload[0] == 0xA4u);
        CHECK(list_payload[1] == 0x00u);
        CHECK(list_payload[2] == 0x00u);
        CHECK(list_payload[3] == 0x01u);
        CHECK(list_payload[4] == 0x03u);
        CHECK(prf::control::test::payload_contains_text(list_payload, "/crypto/keys/list"));
        CHECK(prf::control::test::payload_contains_text(list_payload, "key_id"));
        CHECK(prf::control::test::payload_contains_text(list_payload, "public_key"));

        prf::cbor::StringKeyValueMap flag_args{
            {"key_id", prf::cbor::Value(key_id)},
            {"admin", prf::cbor::Value(true)},
        };
        std::vector<uint8_t> flag_response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/crypto/keys/set-flags", flag_args), 0x6203u),
            &flag_response
        ));
        CHECK(parse_response_map(flag_response, &code).size() >= 1u);

        prf::cbor::StringKeyValueMap remove_args{{"key_id", prf::cbor::Value(key_id)}};
        std::vector<uint8_t> remove_response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/crypto/keys/remove", remove_args), 0x6204u),
            &remove_response
        ));
        auto remove_map = parse_response_map(remove_response, &code);
        CHECK(code == prf::coap::make_code(2u, 5u));
        bool removed = false;
        REQUIRE(find_key(remove_map, "removed") != nullptr);
        REQUIRE(find_key(remove_map, "removed")->as_bool(&removed));
        CHECK(removed);
    }

    SECTION("set-flags rejects requests without any flag updates") {
        prf::crypto::DeviceKeyPair device_keys{};
        prf::crypto::Ed25519Seed seed{};
        for (size_t i = 0; i < seed.size(); ++i) {
            seed[i] = static_cast<uint8_t>(0x40u + i);
        }
        REQUIRE(prf::crypto::Ed25519::key_pair_from_seed(seed, &device_keys));

        prf::cbor::StringKeyValueMap add_args{
            {"public_key", prf::cbor::Value(std::vector<uint8_t>(device_keys.public_key.begin(), device_keys.public_key.end()))},
            {"trusted", prf::cbor::Value(true)},
        };
        std::vector<uint8_t> add_response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/crypto/keys/add", add_args), 0x6210u),
            &add_response
        ));
        uint8_t code = 0u;
        const auto add_map = parse_response_map(add_response, &code);

        std::vector<uint8_t> key_id{};
        REQUIRE(find_key(add_map, "key_id") != nullptr);
        REQUIRE(find_key(add_map, "key_id")->as_bytes(&key_id));

        prf::cbor::StringKeyValueMap flag_args{
            {"key_id", prf::cbor::Value(key_id)},
        };
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/crypto/keys/set-flags", flag_args), 0x6211u),
            &response
        ));
        const auto map = parse_response_map(response, &code);
        CHECK(code == prf::coap::make_code(4u, 0u));

        uint64_t error_code = 0u;
        REQUIRE(find_key(map, "error_code") != nullptr);
        REQUIRE(find_key(map, "error_code")->as_uint64(&error_code));
        CHECK(error_code == static_cast<uint64_t>(prf::control::ErrorCode::InvalidRequest));
    }

    SECTION("remove rejects requests without key id") {
        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/crypto/keys/remove"), 0x6212u),
            &response
        ));
        uint8_t code = 0u;
        const auto map = parse_response_map(response, &code);
        CHECK(code == prf::coap::make_code(4u, 0u));

        uint64_t error_code = 0u;
        REQUIRE(find_key(map, "error_code") != nullptr);
        REQUIRE(find_key(map, "error_code")->as_uint64(&error_code));
        CHECK(error_code == static_cast<uint64_t>(prf::control::ErrorCode::InvalidRequest));
    }

    SECTION("duplicate non-config argument key is rejected by request parser") {
        const prf::cbor::StringKeyValueMap duplicate_request{
            {"path", prf::cbor::Value(std::string("/crypto/keys/remove"))},
            {"key_id", prf::cbor::Value(std::vector<uint8_t>{0x01u, 0x02u})},
            {"key_id", prf::cbor::Value(std::vector<uint8_t>{0x03u, 0x04u})},
        };

        std::vector<uint8_t> response{};
        REQUIRE(handle_datagram(server, 
            make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request_entries(duplicate_request), 0x6213u),
            &response
        ));

        REQUIRE(response.size() >= 4u);
        CHECK(response[1] == prf::coap::make_code(4u, 0u));
    }
}
