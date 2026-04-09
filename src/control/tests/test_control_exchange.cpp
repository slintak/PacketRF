#include <string>
#include <string_view>
#include <array>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "control/default_commands.hpp"
#include "control/exchange_guard.hpp"
#include "control/exchange_service.hpp"
#include "control/limits.hpp"
#include "control/tests/control_test_support.hpp"
#include "cose/cose.hpp"
#include "crypto/control_commands.hpp"

namespace {

class FakeRebootController final : public prf::control::ISystemRebootController {
public:
    bool request_reboot() override {
        ++request_count_;
        return true;
    }

    int request_count() const { return request_count_; }

private:
    int request_count_ = 0;
};

class FakeManyStatusSource final : public prf::control::ISystemStatusSource {
public:
    size_t system_view_field_count(prf::control::SystemView view) const override {
        return view == prf::control::SystemView::Status ? 30u : 0u;
    }

    bool append_system_view(prf::control::SystemView view, prf::control::ResponseWriter* const out) const override {
        if (out == nullptr || view != prf::control::SystemView::Status) {
            return false;
        }
        for (size_t i = 0; i < 30u; ++i) {
            if (!out->wire_add_key_text("metric" + std::to_string(i)) || !out->wire_add_u64(i)) {
                return false;
            }
        }
        return true;
    }
};

class FakeBootstrapService final : public prf::crypto::IBootstrapService {
public:
    explicit FakeBootstrapService(const uint8_t bootstrap_code) : bootstrap_code_(bootstrap_code) {}

    bool bootstrap_required() const override { return true; }

    bool current_bootstrap_code(uint8_t* const out_code) const override {
        if (out_code == nullptr) {
            return false;
        }
        *out_code = bootstrap_code_;
        return true;
    }

private:
    uint8_t bootstrap_code_ = 0u;
};

std::vector<uint8_t> encode_control_request(const std::string_view command_path, const prf::cbor::StringKeyValueMap& args = {}) {
    std::vector<uint8_t> payload{};
    REQUIRE(prf::control::test::encode_control_request_payload(command_path, args, &payload));
    return payload;
}

prf::cbor::StringKeyValueMap decode_response_map(const std::vector<uint8_t>& payload) {
    prf::cbor::StringKeyValueMap fields{};
    REQUIRE(prf::control::test::decode_data_values_map_payload(payload, &fields));
    return fields;
}

const prf::cbor::Value* find_key(const prf::cbor::UnsignedKeyValueMap& map, const uint64_t key) {
    for (const auto& [name, value] : map) {
        if (name == key) {
            return &value;
        }
    }
    return nullptr;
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

TEST_CASE("control.exchange_dispatches_signed_admin_request") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    key_service.add_admin_key();
    FakeRebootController reboot_controller{};

    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    service.set_reboot_controller(&reboot_controller);
    service.set_key_service(&key_service);
    service.set_nonce_source(&nonce_source);

    const std::vector<uint8_t> request_payload = key_service.sign_admin_cose(
        encode_control_request("/system/reboot"),
        60u,
        nonce_source.nonce()
    );

    prf::control::ExchangeResponse response{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> rx_scratch{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> tx_buffer{};
    REQUIRE(service.dispatch(
        prf::control::ExchangeRequest{
            .payload = request_payload,
            .has_content_format = true,
            .content_format = prf::cose::kCoseSign1ContentFormat,
        },
        prf::control::ExchangeBuffers{
            .rx_scratch = std::span<uint8_t>(rx_scratch),
            .tx_buffer = std::span<uint8_t>(tx_buffer),
        },
        &response
    ));

    CHECK(response.ok);
    CHECK(response.use_changed_code);
    CHECK(response.error_code == nullptr);
    CHECK(response.has_content_format);
    CHECK(response.content_format == 60u);
    CHECK(reboot_controller.request_count() == 1);

    const auto fields = decode_response_map(std::vector<uint8_t>(response.payload.begin(), response.payload.end()));
    bool reboot_scheduled = false;
    REQUIRE(find_key(fields, "reboot_scheduled") != nullptr);
    REQUIRE(find_key(fields, "reboot_scheduled")->as_bool(&reboot_scheduled));
    CHECK(reboot_scheduled);
}

TEST_CASE("control.exchange_signs_response_when_configured") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};

    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    service.set_key_service(&key_service);
    service.set_nonce_source(&nonce_source);
    service.set_response_signing_policy(prf::control::ResponseSigningPolicy::WhenPossible);

    prf::control::ExchangeResponse response{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> rx_scratch{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> tx_buffer{};
    REQUIRE(service.dispatch(
        prf::control::ExchangeRequest{
            .payload = encode_control_request("/system/healthcheck"),
            .has_content_format = true,
            .content_format = 60u,
        },
        prf::control::ExchangeBuffers{
            .rx_scratch = std::span<uint8_t>(rx_scratch),
            .tx_buffer = std::span<uint8_t>(tx_buffer),
        },
        &response
    ));

    CHECK(response.ok);
    CHECK(response.has_content_format);
    CHECK(response.content_format == prf::cose::kCoseSign1ContentFormat);

    std::array<uint8_t, prf::control::kControlMaxWireBytes + 128u> verify_scratch{};
    prf::cose::CoseSign1View signed_view{};
    bool verified = false;
    REQUIRE(prf::cose::cose_sign1_verify_view(
        response.payload,
        &key_service,
        std::span<uint8_t>(verify_scratch),
        &signed_view,
        &verified
    ));
    CHECK(verified);
    CHECK(signed_view.has_content_format);
    CHECK(signed_view.content_format == 60u);

    const auto fields = decode_response_map(std::vector<uint8_t>(signed_view.payload.begin(), signed_view.payload.end()));
    uint64_t timestamp = 0u;
    REQUIRE(find_key(fields, "timestamp") != nullptr);
    REQUIRE(find_key(fields, "timestamp")->as_uint64(&timestamp));
    CHECK(timestamp == 1700001234u);
}

TEST_CASE("control.exchange_signs_large_system_status_without_corrupting_inner_cbor") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    FakeManyStatusSource status_source{};

    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    service.set_key_service(&key_service);
    service.set_nonce_source(&nonce_source);
    service.set_system_status_source(&status_source);
    service.set_response_signing_policy(prf::control::ResponseSigningPolicy::WhenPossible);

    prf::control::ExchangeResponse response{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> rx_scratch{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> tx_buffer{};
    REQUIRE(service.dispatch(
        prf::control::ExchangeRequest{
            .payload = encode_control_request("/system/status"),
            .has_content_format = true,
            .content_format = 60u,
        },
        prf::control::ExchangeBuffers{
            .rx_scratch = std::span<uint8_t>(rx_scratch),
            .tx_buffer = std::span<uint8_t>(tx_buffer),
        },
        &response
    ));

    CHECK(response.ok);
    CHECK(response.has_content_format);
    CHECK(response.content_format == prf::cose::kCoseSign1ContentFormat);

    std::array<uint8_t, prf::control::kControlMaxWireBytes + 128u> verify_scratch{};
    prf::cose::CoseSign1View signed_view{};
    bool verified = false;
    REQUIRE(prf::cose::cose_sign1_verify_view(
        response.payload,
        &key_service,
        std::span<uint8_t>(verify_scratch),
        &signed_view,
        &verified
    ));
    REQUIRE(verified);
    REQUIRE(signed_view.has_content_format);
    CHECK(signed_view.content_format == 60u);

    const auto fields = decode_response_map(std::vector<uint8_t>(signed_view.payload.begin(), signed_view.payload.end()));
    uint64_t metric_value = 0u;
    REQUIRE(find_key(fields, "metric29") != nullptr);
    REQUIRE(find_key(fields, "metric29")->as_uint64(&metric_value));
    CHECK(metric_value == 29u);
}

TEST_CASE("control.exchange_returns_busy_when_guard_is_held") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};

    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));

    const prf::control::ExchangeGuard held = prf::control::try_acquire_exchange_guard();
    REQUIRE(held.owns_lock());

    prf::control::ExchangeResponse response{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> rx_scratch{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> tx_buffer{};
    REQUIRE(service.dispatch(
        prf::control::ExchangeRequest{
            .payload = encode_control_request("/system/healthcheck"),
            .has_content_format = true,
            .content_format = 60u,
        },
        prf::control::ExchangeBuffers{
            .rx_scratch = std::span<uint8_t>(rx_scratch),
            .tx_buffer = std::span<uint8_t>(tx_buffer),
        },
        &response
    ));

    CHECK_FALSE(response.ok);
    REQUIRE(response.error_code != nullptr);
    CHECK(std::string_view(response.error_code) == prf::control::to_string(prf::control::ErrorCode::Busy));

    prf::cbor::UnsignedKeyValueMap fields{};
    REQUIRE(prf::cbor::decode_unsigned_map(std::vector<uint8_t>(response.payload.begin(), response.payload.end()), &fields));
    uint64_t status = 0u;
    uint64_t wire_error = 0u;
    REQUIRE(find_key(fields, 0u) != nullptr);
    REQUIRE(find_key(fields, 3u) != nullptr);
    REQUIRE(find_key(fields, 0u)->as_uint64(&status));
    REQUIRE(find_key(fields, 3u)->as_uint64(&wire_error));
    CHECK(status == 1u);
    CHECK(wire_error == static_cast<uint64_t>(prf::control::ErrorCode::Busy));
}

TEST_CASE("control.exchange_accepts_bootstrap_request_with_all_protected_auth_headers") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};
    prf::control::test::FakeNonceSource nonce_source{};
    FakeBootstrapService bootstrap_service(0b1010u);
    FakeRebootController reboot_controller{};
    prf::crypto::CryptoControlCommands crypto_commands(&key_service, &bootstrap_service);

    prf::control::ExchangeService service(clock, device);
    service.set_commands(crypto_commands.descriptors());
    service.set_key_service(&key_service);
    service.set_nonce_source(&nonce_source);
    service.set_bootstrap_service(&bootstrap_service);
    service.set_reboot_controller(&reboot_controller);

    const std::vector<uint8_t> request_payload = key_service.sign_admin_cose_bootstrap(
        encode_control_request("/crypto/bootstrap/install"),
        60u,
        nonce_source.nonce(),
        0b1010u
    );

    prf::control::ExchangeResponse response{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> rx_scratch{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> tx_buffer{};
    REQUIRE(service.dispatch(
        prf::control::ExchangeRequest{
            .payload = request_payload,
            .has_content_format = true,
            .content_format = prf::cose::kCoseSign1ContentFormat,
        },
        prf::control::ExchangeBuffers{
            .rx_scratch = std::span<uint8_t>(rx_scratch),
            .tx_buffer = std::span<uint8_t>(tx_buffer),
        },
        &response
    ));

    CHECK(response.ok);
    CHECK(response.error_code == nullptr);
    CHECK(reboot_controller.request_count() == 1);

    const auto fields = decode_response_map(std::vector<uint8_t>(response.payload.begin(), response.payload.end()));
    std::string ownership_state{};
    REQUIRE(find_key(fields, "ownership_state") != nullptr);
    REQUIRE(find_key(fields, "ownership_state")->as_string(&ownership_state));
    CHECK(ownership_state == "owned");
    REQUIRE(find_key(fields, "key_id") != nullptr);
}
