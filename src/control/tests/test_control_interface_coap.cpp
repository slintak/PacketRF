#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "coap/coap.hpp"
#include "coap/control_interface_service.hpp"
#include "control/default_commands.hpp"
#include "control/limits.hpp"
#include "control/exchange_guard.hpp"
#include "control/exchange_service.hpp"
#include "control/control_services.hpp"
#include "control/errors.hpp"
#include "control/tests/control_test_support.hpp"
#include "cose/cose.hpp"

namespace {

class FakeSystemStatusSource final : public prf::control::ISystemStatusSource {
public:
    size_t system_view_field_count(prf::control::SystemView view) const override {
        return view == prf::control::SystemView::Status ? 2u : 0u;
    }

    bool append_system_view(prf::control::SystemView view, prf::control::ResponseWriter* const out) const override {
        if (view != prf::control::SystemView::Status) {
            return false;
        }
        return out != nullptr &&
            out->wire_add_key_text("uptime_ms") && out->wire_add_u64(1234u) &&
            out->wire_add_key_text("task_count") && out->wire_add_u64(2u);
    }
};

class FakeRebootController final : public prf::control::ISystemRebootController {
public:
    bool request_reboot() override {
        ++request_count_;
        return allow_reboot_;
    }

    int request_count() const { return request_count_; }
    void set_allow_reboot(const bool allow) { allow_reboot_ = allow; }

private:
    int request_count_ = 0;
    bool allow_reboot_ = true;
};

void encode_uri_path_option(
    const std::string& segment,
    const bool first_segment,
    std::vector<uint8_t>* const out
) {
    REQUIRE(out != nullptr);
    REQUIRE(segment.size() <= 12u);
    const uint8_t delta = first_segment ? 11u : 0u;
    out->push_back(static_cast<uint8_t>((delta << 4) | static_cast<uint8_t>(segment.size())));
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
    const std::vector<uint8_t> signed_payload = key_service.sign_admin_cose(payload, 60u, nonce_source.nonce());
    return make_request(2u, path, signed_payload, message_id, true, prf::cose::kCoseSign1ContentFormat);
}

std::vector<uint8_t> encode_control_request(const std::string_view command_path, const prf::cbor::StringKeyValueMap& args = {}) {
    std::vector<uint8_t> payload{};
    REQUIRE(prf::control::test::encode_control_request_payload(command_path, args, &payload));
    return payload;
}

std::vector<uint8_t> encode_control_request_entries(const prf::cbor::StringKeyValueMap& entries) {
    std::vector<uint8_t> payload{};
    REQUIRE(prf::cbor::encode_string_map(entries, &payload));
    return payload;
}

struct ParsedResponse final {
    uint8_t code = 0u;
    bool has_content_format = false;
    uint16_t content_format = 0u;
    prf::cbor::StringKeyValueMap payload{};
};

ParsedResponse parse_response(const std::vector<uint8_t>& datagram) {
    REQUIRE(datagram.size() >= 4u);
    ParsedResponse response{};
    response.code = datagram[1];

    size_t cursor = 4u;
    uint16_t current_option_number = 0u;
    std::vector<uint8_t> payload{};

    while (cursor < datagram.size()) {
        if (datagram[cursor] == 0xFFu) {
            payload.assign(datagram.begin() + static_cast<std::ptrdiff_t>(cursor + 1u), datagram.end());
            break;
        }

        const uint8_t marker = datagram[cursor++];
        const uint8_t delta_nibble = static_cast<uint8_t>(marker >> 4);
        const uint8_t len_nibble = static_cast<uint8_t>(marker & 0x0Fu);
        REQUIRE(delta_nibble <= 12u);
        REQUIRE(len_nibble <= 12u);

        current_option_number = static_cast<uint16_t>(current_option_number + delta_nibble);
        REQUIRE(cursor + len_nibble <= datagram.size());
        if (current_option_number == 12u) {
            response.has_content_format = true;
            if (len_nibble == 1u) {
                response.content_format = datagram[cursor];
            } else if (len_nibble == 2u) {
                response.content_format =
                    static_cast<uint16_t>((static_cast<uint16_t>(datagram[cursor]) << 8) | datagram[cursor + 1u]);
            } else {
                FAIL("unexpected content-format option length");
            }
        }
        cursor += len_nibble;
    }

    if (!payload.empty() && (!response.has_content_format || response.content_format == 60u)) {
        if (!prf::control::test::decode_data_values_map_payload(payload, &response.payload)) {
            prf::cbor::UnsignedKeyValueMap error_map{};
            REQUIRE(prf::cbor::decode_unsigned_map(payload, &error_map));
            for (const auto& [key, value] : error_map) {
                if (key == 3u) {
                    response.payload.emplace_back("error_code", value);
                }
            }
        }
    }
    return response;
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

TEST_CASE("control_interface.healthcheck_returns_ok_envelope") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device({0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u});
    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    prf::coap::Server server(service.endpoints());

    const auto request = make_post_request("/mgmt", encode_control_request("/system/healthcheck"), 0x5100u);
    std::vector<uint8_t> response_datagram{};
    REQUIRE(handle_datagram(server, request, &response_datagram));

    const ParsedResponse response = parse_response(response_datagram);
    CHECK(response.code == prf::coap::make_code(2u, 5u));

    uint64_t timestamp = 0u;
    REQUIRE(find_key(response.payload, "timestamp") != nullptr);
    REQUIRE(find_key(response.payload, "timestamp")->as_uint64(&timestamp));
    CHECK(timestamp == 1700001234u);
}

TEST_CASE("control_interface.system_status_uses_runtime_provider") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    FakeSystemStatusSource status_source{};
    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_system_status_source(&status_source);
    prf::coap::Server server(service.endpoints());

    const auto request = make_post_request("/mgmt", encode_control_request("/system/status"), 0x5101u);
    std::vector<uint8_t> response_datagram{};
    REQUIRE(handle_datagram(server, request, &response_datagram));

    const ParsedResponse response = parse_response(response_datagram);
    CHECK(response.code == prf::coap::make_code(2u, 5u));

    uint64_t uptime_ms = 0u;
    REQUIRE(find_key(response.payload, "uptime_ms") != nullptr);
    REQUIRE(find_key(response.payload, "uptime_ms")->as_uint64(&uptime_ms));
    CHECK(uptime_ms == 1234u);
}

TEST_CASE("control_interface.rejects_duplicate_path_field") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    prf::coap::Server server(service.endpoints());

    const prf::cbor::StringKeyValueMap request_fields{
        {"path", prf::cbor::Value(std::string("/system/healthcheck"))},
        {"path", prf::cbor::Value(std::string("/system/status"))},
    };
    const auto request = make_post_request("/mgmt", encode_control_request_entries(request_fields), 0x5105u);
    std::vector<uint8_t> response_datagram{};
    REQUIRE(handle_datagram(server, request, &response_datagram));

    const ParsedResponse response = parse_response(response_datagram);
    CHECK(response.code == prf::coap::make_code(4u, 0u));

    uint64_t error_code = 0u;
    REQUIRE(find_key(response.payload, "error_code") != nullptr);
    REQUIRE(find_key(response.payload, "error_code")->as_uint64(&error_code));
    CHECK(error_code == static_cast<uint64_t>(prf::control::ErrorCode::InvalidRequest));
}

TEST_CASE("control_interface.maps_busy_exchange_to_service_unavailable_with_busy_error") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    prf::coap::Server server(service.endpoints());

    const prf::control::ExchangeGuard held = prf::control::try_acquire_exchange_guard();
    REQUIRE(held.owns_lock());

    const auto request = make_post_request("/mgmt", encode_control_request("/system/healthcheck"), 0x5102u);
    std::vector<uint8_t> response_datagram{};
    REQUIRE(handle_datagram(server, request, &response_datagram));

    const ParsedResponse response = parse_response(response_datagram);
    CHECK(response.code == prf::coap::make_code(5u, 3u));

    uint64_t error_code = 0u;
    REQUIRE(find_key(response.payload, "error_code") != nullptr);
    REQUIRE(find_key(response.payload, "error_code")->as_uint64(&error_code));
    CHECK(error_code == static_cast<uint64_t>(prf::control::ErrorCode::Busy));
}

TEST_CASE("control_interface.schema_lists_registered_roots") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    FakeSystemStatusSource status_source{};
    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_system_status_source(&status_source);
    prf::coap::Server server(service.endpoints());

    const auto request = make_post_request("/mgmt", encode_control_request("/schema"), 0x5104u);
    std::vector<uint8_t> response_datagram{};
    REQUIRE(handle_datagram(server, request, &response_datagram));

    REQUIRE(response_datagram.size() >= 2u);
    CHECK(response_datagram[1] == prf::coap::make_code(2u, 5u));

    const auto payload = prf::control::test::extract_payload_from_datagram(response_datagram);
    REQUIRE(payload.size() > 14u);
    CHECK(payload[0] == 0xA4u);
    CHECK(payload[1] == 0x00u);
    CHECK(payload[2] == 0x00u);
    CHECK(payload[3] == 0x01u);
    CHECK(payload[4] == 0x00u);
    CHECK(payload[5] == 0x02u);
    CHECK(payload[6] == 0x67u);
    CHECK(prf::control::test::payload_contains_text(payload, "/schema"));
    CHECK(prf::control::test::payload_contains_text(payload, "/system/status"));
}

TEST_CASE("control_interface.system_reboot_requires_admin_signature") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    FakeRebootController reboot_controller{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_reboot_controller(&reboot_controller);
    exchange.set_key_service(&key_service);
    exchange.set_nonce_source(&nonce_source);
    prf::coap::Server server(service.endpoints());

    SECTION("unsigned request is rejected") {
        const auto request = make_post_request("/mgmt", encode_control_request("/system/reboot"), 0x5102u);
        std::vector<uint8_t> response_datagram{};
        REQUIRE(handle_datagram(server, request, &response_datagram));

        const ParsedResponse response = parse_response(response_datagram);
        CHECK(response.code == prf::coap::make_code(4u, 1u));
        CHECK(reboot_controller.request_count() == 0);
    }

    SECTION("signed admin request schedules reboot") {
        key_service.add_admin_key();
        const auto request = make_signed_post_request(key_service, nonce_source, "/mgmt", encode_control_request("/system/reboot"), 0x5103u);
        std::vector<uint8_t> response_datagram{};
        REQUIRE(handle_datagram(server, request, &response_datagram));

        const ParsedResponse response = parse_response(response_datagram);
        CHECK(response.code == prf::coap::make_code(2u, 4u));
        CHECK(reboot_controller.request_count() == 1);

        bool reboot_scheduled = false;
        REQUIRE(find_key(response.payload, "reboot_scheduled") != nullptr);
        REQUIRE(find_key(response.payload, "reboot_scheduled")->as_bool(&reboot_scheduled));
        CHECK(reboot_scheduled);
    }
}

TEST_CASE("control_interface.can_return_signed_response_through_coap_datagram") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};

    prf::control::ExchangeService exchange(clock, device);
    prf::coap::ControlInterfaceService service(exchange);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_response_signing_policy(prf::control::ResponseSigningPolicy::WhenPossible);
    prf::coap::Server server(service.endpoints());

    const auto request = make_post_request("/mgmt", encode_control_request("/system/healthcheck"), 0x5106u);
    std::vector<uint8_t> response_datagram{};
    REQUIRE(handle_datagram(server, request, &response_datagram));

    const ParsedResponse response = parse_response(response_datagram);
    CHECK(response.code == prf::coap::make_code(2u, 5u));
    CHECK(response.has_content_format);
    CHECK(response.content_format == prf::cose::kCoseSign1ContentFormat);

    std::vector<uint8_t> cose_payload{};
    for (size_t i = 4u; i < response_datagram.size(); ++i) {
        if (response_datagram[i] == 0xFFu) {
            cose_payload.assign(response_datagram.begin() + static_cast<std::ptrdiff_t>(i + 1u), response_datagram.end());
            break;
        }
    }
    REQUIRE(!cose_payload.empty());

    std::array<uint8_t, prf::control::kControlMaxWireBytes + 128u> verify_scratch{};
    prf::cose::CoseSign1View signed_view{};
    bool verified = false;
    REQUIRE(prf::cose::cose_sign1_verify_view(
        cose_payload,
        &key_service,
        std::span<uint8_t>(verify_scratch),
        &signed_view,
        &verified
    ));
    CHECK(verified);
    CHECK(signed_view.has_content_format);
    CHECK(signed_view.content_format == 60u);

    prf::cbor::StringKeyValueMap map{};
    REQUIRE(prf::control::test::decode_data_values_map_payload(
        std::vector<uint8_t>(signed_view.payload.begin(), signed_view.payload.end()),
        &map
    ));
    uint64_t timestamp = 0u;
    REQUIRE(find_key(map, "timestamp") != nullptr);
    REQUIRE(find_key(map, "timestamp")->as_uint64(&timestamp));
    CHECK(timestamp == 1700001234u);
}
