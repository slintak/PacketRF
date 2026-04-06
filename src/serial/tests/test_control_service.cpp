#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "control/default_commands.hpp"
#include "control/errors.hpp"
#include "control/exchange_guard.hpp"
#include "control/exchange_service.hpp"
#include "control/limits.hpp"
#include "control/tests/control_test_support.hpp"
#include "cose/cose.hpp"
#include "serial/control_protocol.hpp"
#include "serial/control_service.hpp"

namespace {

class FakeStreamIo final : public prf::serial::IStreamIo {
public:
    bool init() override {
        initialized = true;
        return true;
    }

    void service() override {}

    uint32_t available() override {
        return static_cast<uint32_t>(rx.size());
    }

    uint32_t read(void* const buffer, const uint32_t length) override {
        if (buffer == nullptr || length == 0u || rx.empty()) {
            return 0u;
        }

        const uint32_t count = std::min<uint32_t>(length, static_cast<uint32_t>(rx.size()));
        auto* const out = static_cast<uint8_t*>(buffer);
        for (uint32_t i = 0u; i < count; ++i) {
            out[i] = rx.front();
            rx.erase(rx.begin());
        }
        return count;
    }

    uint32_t write(const void* const buffer, const uint32_t length, uint32_t) override {
        if (buffer == nullptr || length == 0u) {
            return 0u;
        }
        const auto* const bytes = static_cast<const uint8_t*>(buffer);
        tx.insert(tx.end(), bytes, bytes + static_cast<std::ptrdiff_t>(length));
        return length;
    }

    const char* label() const override { return "fake"; }

    bool initialized = false;
    std::vector<uint8_t> rx{};
    std::vector<uint8_t> tx{};
};

class FakeLargeStatusSource final : public prf::control::ISystemStatusSource {
public:
    size_t system_view_field_count(prf::control::SystemView view) const override {
        return view == prf::control::SystemView::Status ? 40u : 0u;
    }

    bool append_system_view(prf::control::SystemView view, prf::control::ResponseWriter* const out) const override {
        if (out == nullptr || view != prf::control::SystemView::Status) {
            return false;
        }
        const std::string large_value(80u, 'x');
        for (size_t i = 0; i < 40u; ++i) {
            if (!out->wire_add_key_text("task" + std::to_string(i) + ".status") ||
                !out->wire_add_text(large_value)) {
                return false;
            }
        }
        return true;
    }
};

struct OwnedControlFrame final {
    prf::serial::ControlFrameKind kind = prf::serial::ControlFrameKind::Request;
    uint8_t sequence = 0u;
    prf::serial::ControlTransportStatus transport_status = prf::serial::ControlTransportStatus::Ok;
    prf::serial::ControlResponseCode response_code = prf::serial::ControlResponseCode::Ok;
    bool has_content_format = false;
    uint16_t content_format = 0u;
    std::vector<uint8_t> payload{};
};

std::vector<uint8_t> encode_control_request(const std::string_view command_path) {
    std::vector<uint8_t> payload{};
    REQUIRE(prf::control::test::encode_control_request_payload(command_path, {}, &payload));
    return payload;
}

prf::cbor::StringKeyValueMap decode_response_map(const std::vector<uint8_t>& payload) {
    prf::cbor::StringKeyValueMap fields{};
    if (prf::control::test::decode_data_values_map_payload(payload, &fields)) {
        return fields;
    }
    prf::cbor::UnsignedKeyValueMap error_map{};
    REQUIRE(prf::cbor::decode_unsigned_map(payload, &error_map));
    for (const auto& [key, value] : error_map) {
        if (key == 3u) {
            fields.emplace_back("error_code", value);
        }
    }
    return fields;
}

const prf::cbor::Value* find_key(const prf::cbor::StringKeyValueMap& map, const std::string_view key) {
    for (const auto& [name, value] : map) {
        if (name == key) {
            return &value;
        }
    }
    return nullptr;
}

bool encode_control_frame(const OwnedControlFrame& frame, std::vector<uint8_t>* const out_encoded) {
    if (out_encoded == nullptr) {
        return false;
    }

    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    std::array<uint8_t, prf::serial::kDefaultMaxEncodedControlFrameBytes> encoded_buffer{};
    std::span<const uint8_t> encoded{};
    if (!prf::serial::encode_control_frame_into(
            prf::serial::ControlFrameView{
                .kind = frame.kind,
                .sequence = frame.sequence,
                .transport_status = frame.transport_status,
                .response_code = frame.response_code,
                .has_content_format = frame.has_content_format,
                .content_format = frame.content_format,
                .payload = std::span<const uint8_t>(frame.payload.data(), frame.payload.size()),
            },
            std::span<uint8_t>(raw_scratch),
            std::span<uint8_t>(encoded_buffer),
            &encoded
        )) {
        return false;
    }
    out_encoded->assign(encoded.begin(), encoded.end());
    return true;
}

prf::serial::ControlFrameViewDecodeResult decode_control_frame(
    const std::vector<uint8_t>& encoded,
    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes>* const raw_scratch
) {
    REQUIRE(raw_scratch != nullptr);
    REQUIRE(!encoded.empty());
    REQUIRE(encoded.back() == 0u);

    prf::serial::ControlFrameViewDecodeResult decoded{};
    REQUIRE(prf::serial::decode_control_frame_view(
        std::span<const uint8_t>(encoded.data(), encoded.size() - 1u),
        std::span<uint8_t>(*raw_scratch),
        &decoded
    ));
    return decoded;
}

OwnedControlFrame decode_output_frame(const std::vector<uint8_t>& encoded) {
    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    const prf::serial::ControlFrameViewDecodeResult decoded = decode_control_frame(encoded, &raw_scratch);
    REQUIRE(decoded.frame_ready);
    REQUIRE(decoded.status == prf::serial::ControlTransportStatus::Ok);

    OwnedControlFrame out{};
    out.kind = decoded.frame.kind;
    out.sequence = decoded.frame.sequence;
    out.transport_status = decoded.frame.transport_status;
    out.response_code = decoded.frame.response_code;
    out.has_content_format = decoded.frame.has_content_format;
    out.content_format = decoded.frame.content_format;
    out.payload.assign(decoded.frame.payload.begin(), decoded.frame.payload.end());
    return out;
}

}  // namespace

TEST_CASE("serial.control_protocol_roundtrips_request_frame") {
    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x42u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.response_code = prf::serial::ControlResponseCode::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");

    std::vector<uint8_t> encoded{};
    REQUIRE(encode_control_frame(request, &encoded));
    REQUIRE(!encoded.empty());
    REQUIRE(encoded.back() == 0u);

    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    const prf::serial::ControlFrameViewDecodeResult decoded = decode_control_frame(encoded, &raw_scratch);
    REQUIRE(decoded.frame_ready);
    CHECK(decoded.frame.kind == prf::serial::ControlFrameKind::Request);
    CHECK(decoded.frame.sequence == 0x42u);
    CHECK(decoded.frame.transport_status == prf::serial::ControlTransportStatus::Ok);
    CHECK(decoded.frame.response_code == prf::serial::ControlResponseCode::Ok);
    CHECK(decoded.frame.has_content_format);
    CHECK(decoded.frame.content_format == 60u);
    CHECK(std::equal(decoded.frame.payload.begin(), decoded.frame.payload.end(), request.payload.begin(), request.payload.end()));
}

TEST_CASE("serial.control_protocol_reports_bad_crc_with_reply_sequence") {
    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x33u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");

    std::vector<uint8_t> encoded{};
    REQUIRE(encode_control_frame(request, &encoded));
    REQUIRE(encoded.size() > 3u);
    encoded[encoded.size() - 2u] ^= 0x55u;

    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    const prf::serial::ControlFrameViewDecodeResult decoded = decode_control_frame(encoded, &raw_scratch);
    CHECK_FALSE(decoded.frame_ready);
    CHECK(decoded.status == prf::serial::ControlTransportStatus::BadCrc);
    CHECK(decoded.reply_ready);
    CHECK(decoded.reply_sequence == 0x33u);
}

TEST_CASE("serial.control_protocol_rejects_request_with_noncanonical_metadata") {
    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x21u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.response_code = prf::serial::ControlResponseCode::Changed;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");

    std::vector<uint8_t> encoded{};
    REQUIRE(encode_control_frame(request, &encoded));

    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    const prf::serial::ControlFrameViewDecodeResult decoded = decode_control_frame(encoded, &raw_scratch);
    CHECK_FALSE(decoded.frame_ready);
    CHECK(decoded.status == prf::serial::ControlTransportStatus::InvalidFrame);
}

TEST_CASE("serial.control_protocol_rejects_response_with_unknown_response_code") {
    OwnedControlFrame response{};
    response.kind = prf::serial::ControlFrameKind::Response;
    response.sequence = 0x22u;
    response.transport_status = prf::serial::ControlTransportStatus::Ok;
    response.response_code = static_cast<prf::serial::ControlResponseCode>(0x7Fu);

    std::vector<uint8_t> encoded{};
    REQUIRE(encode_control_frame(response, &encoded));

    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    const prf::serial::ControlFrameViewDecodeResult decoded = decode_control_frame(encoded, &raw_scratch);
    CHECK_FALSE(decoded.frame_ready);
    CHECK(decoded.status == prf::serial::ControlTransportStatus::InvalidFrame);
}

TEST_CASE("serial.control_protocol_rejects_response_with_unknown_transport_status") {
    OwnedControlFrame response{};
    response.kind = prf::serial::ControlFrameKind::Response;
    response.sequence = 0x23u;
    response.transport_status = static_cast<prf::serial::ControlTransportStatus>(0x7Fu);
    response.response_code = prf::serial::ControlResponseCode::Ok;

    std::vector<uint8_t> encoded{};
    REQUIRE(encode_control_frame(response, &encoded));

    std::array<uint8_t, prf::serial::kDefaultMaxRawControlFrameBytes> raw_scratch{};
    const prf::serial::ControlFrameViewDecodeResult decoded = decode_control_frame(encoded, &raw_scratch);
    CHECK_FALSE(decoded.frame_ready);
    CHECK(decoded.status == prf::serial::ControlTransportStatus::InvalidFrame);
}

TEST_CASE("serial.control_service_dispatches_healthcheck_request") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService exchange(clock, device);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));

    FakeStreamIo io{};
    prf::serial::ControlService service(exchange, io);
    REQUIRE(service.start());
    REQUIRE(io.initialized);

    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x11u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");
    REQUIRE(encode_control_frame(request, &io.rx));

    service.service();

    const OwnedControlFrame response = decode_output_frame(io.tx);
    CHECK(response.kind == prf::serial::ControlFrameKind::Response);
    CHECK(response.sequence == 0x11u);
    CHECK(response.transport_status == prf::serial::ControlTransportStatus::Ok);
    CHECK(response.response_code == prf::serial::ControlResponseCode::Ok);
    CHECK(response.has_content_format);
    CHECK(response.content_format == 60u);

    const auto fields = decode_response_map(response.payload);
    REQUIRE(find_key(fields, "timestamp") != nullptr);
}

TEST_CASE("serial.control_service_signs_response_when_exchange_requires_it") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::test::FakeKeyService key_service{};

    prf::control::ExchangeService exchange(clock, device);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_key_service(&key_service);
    exchange.set_response_signing_policy(prf::control::ResponseSigningPolicy::WhenPossible);

    FakeStreamIo io{};
    prf::serial::ControlService service(exchange, io);
    REQUIRE(service.start());

    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x19u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");
    REQUIRE(encode_control_frame(request, &io.rx));

    service.service();

    const OwnedControlFrame response = decode_output_frame(io.tx);
    CHECK(response.transport_status == prf::serial::ControlTransportStatus::Ok);
    CHECK(response.response_code == prf::serial::ControlResponseCode::Ok);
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
}

TEST_CASE("serial.control_service_returns_transport_error_for_bad_crc_frame") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService exchange(clock, device);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));

    FakeStreamIo io{};
    prf::serial::ControlService service(exchange, io);
    REQUIRE(service.start());

    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x7Eu;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");
    REQUIRE(encode_control_frame(request, &io.rx));
    REQUIRE(io.rx.size() > 3u);
    io.rx[io.rx.size() - 2u] ^= 0x7Fu;

    service.service();

    const OwnedControlFrame response = decode_output_frame(io.tx);
    CHECK(response.kind == prf::serial::ControlFrameKind::Response);
    CHECK(response.sequence == 0x7Eu);
    CHECK(response.transport_status == prf::serial::ControlTransportStatus::BadCrc);
    CHECK(response.response_code == prf::serial::ControlResponseCode::Ok);
    CHECK(response.payload.empty());
}

TEST_CASE("serial.control_service_fails_closed_when_response_exceeds_frame_budget") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    FakeLargeStatusSource status_source{};

    prf::control::ExchangeService exchange(clock, device);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    exchange.set_system_status_source(&status_source);

    FakeStreamIo io{};
    prf::serial::ControlService service(exchange, io);
    REQUIRE(service.start());

    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x55u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/status");
    REQUIRE(encode_control_frame(request, &io.rx));

    service.service();

    const OwnedControlFrame response = decode_output_frame(io.tx);
    CHECK(response.kind == prf::serial::ControlFrameKind::Response);
    CHECK(response.sequence == 0x55u);
    CHECK(response.transport_status == prf::serial::ControlTransportStatus::Ok);
    CHECK(response.response_code == prf::serial::ControlResponseCode::ServiceUnavailable);
    CHECK(response.has_content_format);
    CHECK(response.content_format == 60u);

    const auto fields = decode_response_map(response.payload);
    uint64_t error_code = 0u;
    REQUIRE(find_key(fields, "error_code") != nullptr);
    REQUIRE(find_key(fields, "error_code")->as_uint64(&error_code));
    CHECK(error_code == static_cast<uint64_t>(prf::control::ErrorCode::ServiceUnavailable));
}

TEST_CASE("serial.control_service_maps_busy_exchange_to_busy_response_code") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService exchange(clock, device);
    const auto commands = prf::control::make_default_commands();
    exchange.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));

    FakeStreamIo io{};
    prf::serial::ControlService service(exchange, io);
    REQUIRE(service.start());

    const prf::control::ExchangeGuard held = prf::control::try_acquire_exchange_guard();
    REQUIRE(held.owns_lock());

    OwnedControlFrame request{};
    request.kind = prf::serial::ControlFrameKind::Request;
    request.sequence = 0x56u;
    request.transport_status = prf::serial::ControlTransportStatus::Ok;
    request.has_content_format = true;
    request.content_format = 60u;
    request.payload = encode_control_request("/system/healthcheck");
    REQUIRE(encode_control_frame(request, &io.rx));

    service.service();

    const OwnedControlFrame response = decode_output_frame(io.tx);
    CHECK(response.kind == prf::serial::ControlFrameKind::Response);
    CHECK(response.sequence == 0x56u);
    CHECK(response.transport_status == prf::serial::ControlTransportStatus::Ok);
    CHECK(response.response_code == prf::serial::ControlResponseCode::Busy);
    CHECK(response.has_content_format);
    CHECK(response.content_format == 60u);

    const auto fields = decode_response_map(response.payload);
    uint64_t error_code = 0u;
    REQUIRE(find_key(fields, "error_code") != nullptr);
    REQUIRE(find_key(fields, "error_code")->as_uint64(&error_code));
    CHECK(error_code == static_cast<uint64_t>(prf::control::ErrorCode::Busy));
}
