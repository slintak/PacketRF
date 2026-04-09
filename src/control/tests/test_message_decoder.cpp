#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/protocol/message_decoder.hpp"
#include "control/request.hpp"

namespace {

void append_u64(const uint64_t value, std::vector<uint8_t>* const out) {
    REQUIRE(out != nullptr);
    if (value <= 23u) {
        out->push_back(static_cast<uint8_t>(value));
        return;
    }
    if (value <= 0xFFu) {
        out->push_back(0x18u);
        out->push_back(static_cast<uint8_t>(value));
        return;
    }
    if (value <= 0xFFFFu) {
        out->push_back(0x19u);
        out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
        out->push_back(static_cast<uint8_t>(value & 0xFFu));
        return;
    }
    out->push_back(0x1Au);
    out->push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
    out->push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out->push_back(static_cast<uint8_t>(value & 0xFFu));
}

void append_text(std::string_view value, std::vector<uint8_t>* const out) {
    REQUIRE(out != nullptr);
    if (value.size() <= 23u) {
        out->push_back(static_cast<uint8_t>(0x60u + value.size()));
    } else if (value.size() <= 0xFFu) {
        out->push_back(0x78u);
        out->push_back(static_cast<uint8_t>(value.size()));
    } else {
        FAIL("append_text supports up to 255 bytes in this test helper");
    }
    out->insert(out->end(), value.begin(), value.end());
}

std::vector<uint8_t> make_request_with_args() {
    std::vector<uint8_t> bytes{};
    bytes.push_back(0xA2u);  // {0:path,1:args}
    bytes.push_back(0x00u);
    append_text("/interface/us0/set", &bytes);
    bytes.push_back(0x01u);
    bytes.push_back(0xA2u);  // {"gateway":..., "mtu":...}
    append_text("gateway", &bytes);
    append_u64(3232236289u, &bytes);
    append_text("mtu", &bytes);
    append_u64(1400u, &bytes);
    return bytes;
}

std::vector<uint8_t> make_request_path_only() {
    std::vector<uint8_t> bytes{};
    bytes.push_back(0xA1u);  // {0:path}
    bytes.push_back(0x00u);
    append_text("/system/status", &bytes);
    return bytes;
}

}  // namespace

TEST_CASE("message_decoder.accepts_new_integer_envelope") {
    const std::vector<uint8_t> payload = make_request_with_args();
    std::array<prf::control::RequestArgView, 16> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;

    REQUIRE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
    CHECK(path == "/interface/us0/set");
    REQUIRE(arg_count == 2u);
    CHECK(arg_storage[0].key == "gateway");
    CHECK(arg_storage[1].key == "mtu");
}

TEST_CASE("message_decoder.accepts_path_only_request") {
    const std::vector<uint8_t> payload = make_request_path_only();
    std::array<prf::control::RequestArgView, 4> arg_storage{};
    std::string_view path{};
    size_t arg_count = 77u;

    REQUIRE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
    CHECK(path == "/system/status");
    CHECK(arg_count == 0u);
}

TEST_CASE("message_decoder.accepts_float16_args_in_integer_envelope") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA2u);  // {0:path,1:args}
    payload.push_back(0x00u);
    append_text("/interface/np2/set", &payload);
    payload.push_back(0x01u);
    payload.push_back(0xA1u);  // {"freq_shift_mhz": <float16>}
    append_text("freq_shift_mhz", &payload);
    payload.push_back(0xF9u);  // float16
    payload.push_back(0xC6u);  // -6.0 (half precision)
    payload.push_back(0x00u);

    std::array<prf::control::RequestArgView, 8> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;

    REQUIRE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
    REQUIRE(path == "/interface/np2/set");
    REQUIRE(arg_count == 1u);
    REQUIRE(arg_storage[0].key == "freq_shift_mhz");
    CHECK(arg_storage[0].value.type == prf::control::RequestValueType::Double);
    double value = 0.0;
    REQUIRE(arg_storage[0].value.as_double(&value));
    CHECK(value > -6.001);
    CHECK(value < -5.999);
}

TEST_CASE("message_decoder.accepts_float16_zero_arg_in_integer_envelope") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA2u);  // {0:path,1:args}
    payload.push_back(0x00u);
    append_text("/interface/np2/set", &payload);
    payload.push_back(0x01u);
    payload.push_back(0xA1u);  // {"freq_shift_mhz": <float16>}
    append_text("freq_shift_mhz", &payload);
    payload.push_back(0xF9u);  // float16
    payload.push_back(0x00u);  // +0.0
    payload.push_back(0x00u);

    std::array<prf::control::RequestArgView, 8> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;

    REQUIRE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
    REQUIRE(path == "/interface/np2/set");
    REQUIRE(arg_count == 1u);
    REQUIRE(arg_storage[0].key == "freq_shift_mhz");
    CHECK(arg_storage[0].value.type == prf::control::RequestValueType::Double);
    double value = 1.0;
    REQUIRE(arg_storage[0].value.as_double(&value));
    CHECK(value > -0.001);
    CHECK(value < 0.001);
}

TEST_CASE("message_decoder.rejects_unknown_top_level_key") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA2u);
    payload.push_back(0x00u);
    append_text("/system/status", &payload);
    payload.push_back(0x02u);
    append_text("bad", &payload);

    std::array<prf::control::RequestArgView, 4> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_empty_top_level_map") {
    const std::vector<uint8_t> payload{0xA0u};  // {}
    std::array<prf::control::RequestArgView, 4> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_string_key_envelope") {
    // {"path":"/system/status"}
    const std::vector<uint8_t> payload{
        0xA1u, 0x64u, 'p', 'a', 't', 'h', 0x6Eu, '/', 's', 'y', 's', 't', 'e', 'm', '/', 's', 't', 'a', 't', 'u',
        's'
    };
    std::array<prf::control::RequestArgView, 4> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_duplicate_arg_keys") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA2u);
    payload.push_back(0x00u);
    append_text("/interface/us0/set", &payload);
    payload.push_back(0x01u);
    payload.push_back(0xA2u);
    append_text("mtu", &payload);
    append_u64(1400u, &payload);
    append_text("mtu", &payload);
    append_u64(1500u, &payload);

    std::array<prf::control::RequestArgView, 16> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_non_scalar_arg_values") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA2u);
    payload.push_back(0x00u);
    append_text("/interface/us0/set", &payload);
    payload.push_back(0x01u);
    payload.push_back(0xA1u);
    append_text("mtu", &payload);
    payload.push_back(0x82u);  // [1,2] -> invalid domain value type
    payload.push_back(0x01u);
    payload.push_back(0x02u);

    std::array<prf::control::RequestArgView, 16> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_path_longer_than_limit") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA1u);
    payload.push_back(0x00u);
    const std::string long_path(97u, 'a');
    append_text(long_path, &payload);

    std::array<prf::control::RequestArgView, 4> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_arg_key_longer_than_limit") {
    std::vector<uint8_t> payload{};
    payload.push_back(0xA2u);
    payload.push_back(0x00u);
    append_text("/interface/us0/set", &payload);
    payload.push_back(0x01u);
    payload.push_back(0xA1u);
    const std::string long_key(65u, 'k');
    append_text(long_key, &payload);
    append_u64(1400u, &payload);

    std::array<prf::control::RequestArgView, 16> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(payload, arg_storage, &path, &arg_count));
}

TEST_CASE("message_decoder.rejects_more_than_max_args") {
    std::vector<uint8_t> too_many{};
    too_many.push_back(0xA2u);
    too_many.push_back(0x00u);
    append_text("/interface/us0/set", &too_many);
    too_many.push_back(0x01u);
    too_many.push_back(0xB1u);  // 17-entry map
    for (uint8_t i = 0u; i < 17u; ++i) {
        const std::string key = std::string("k") + static_cast<char>('a' + i);
        append_text(key, &too_many);
        append_u64(static_cast<uint64_t>(i), &too_many);
    }

    std::array<prf::control::RequestArgView, 16> arg_storage{};
    std::string_view path{};
    size_t arg_count = 0u;
    CHECK_FALSE(prf::control::protocol::decode_request_payload(too_many, arg_storage, &path, &arg_count));
}
