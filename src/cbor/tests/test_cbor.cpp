#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cbor/cbor.hpp"
#include "cbor/value.hpp"

namespace {

using prf::cbor::StringKeyValueMap;
using prf::cbor::UnsignedKeyValueMap;
using prf::cbor::Value;
using prf::cbor::ValueType;

const Value* find_string_value(const StringKeyValueMap& entries, const std::string& key) {
    for (const auto& entry : entries) {
        if (entry.first == key) {
            return &entry.second;
        }
    }
    return nullptr;
}

const Value* find_unsigned_value(const UnsignedKeyValueMap& entries, const uint64_t key) {
    for (const auto& entry : entries) {
        if (entry.first == key) {
            return &entry.second;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("cbor.string_map_roundtrip_all_supported_types") {
    StringKeyValueMap input{};
    input.emplace_back("b", Value(true));
    input.emplace_back("i", Value(static_cast<int64_t>(-1234)));
    input.emplace_back("u", Value(static_cast<uint64_t>(123456789u)));
    input.emplace_back("d", Value(12.25));
    input.emplace_back("s", Value(std::string("hello")));
    input.emplace_back("x", Value(std::vector<uint8_t>{0x10u, 0x20u, 0x30u}));

    std::vector<uint8_t> encoded{};
    REQUIRE(prf::cbor::encode_string_map(input, &encoded));

    StringKeyValueMap decoded{};
    REQUIRE(prf::cbor::decode_string_map(encoded, &decoded));
    REQUIRE(decoded.size() == input.size());

    const auto* b = find_string_value(decoded, "b");
    const auto* i = find_string_value(decoded, "i");
    const auto* u = find_string_value(decoded, "u");
    const auto* d = find_string_value(decoded, "d");
    const auto* s = find_string_value(decoded, "s");
    const auto* x = find_string_value(decoded, "x");

    REQUIRE(b != nullptr);
    REQUIRE(i != nullptr);
    REQUIRE(u != nullptr);
    REQUIRE(d != nullptr);
    REQUIRE(s != nullptr);
    REQUIRE(x != nullptr);

    bool vb = false;
    int64_t vi = 0;
    uint64_t vu = 0;
    double vd = 0.0;
    std::string vs{};
    std::vector<uint8_t> vx{};

    REQUIRE(b->as_bool(&vb));
    REQUIRE(i->as_int64(&vi));
    REQUIRE(u->as_uint64(&vu));
    REQUIRE(d->as_double(&vd));
    REQUIRE(s->as_string(&vs));
    REQUIRE(x->as_bytes(&vx));

    CHECK(vb);
    CHECK(vi == -1234);
    CHECK(vu == 123456789u);
    CHECK(vd == 12.25);
    CHECK(vs == "hello");
    CHECK(vx == std::vector<uint8_t>{0x10u, 0x20u, 0x30u});
}

TEST_CASE("cbor.string_map_roundtrip_handles_int64_min_boundary") {
    StringKeyValueMap input{};
    input.emplace_back("min_i64", Value(std::numeric_limits<int64_t>::min()));

    std::vector<uint8_t> encoded{};
    REQUIRE(prf::cbor::encode_string_map(input, &encoded));

    StringKeyValueMap decoded{};
    REQUIRE(prf::cbor::decode_string_map(encoded, &decoded));
    REQUIRE(decoded.size() == 1u);

    const auto* value = find_string_value(decoded, "min_i64");
    REQUIRE(value != nullptr);
    REQUIRE(value->type() == ValueType::Int64);
    int64_t vi = 0;
    REQUIRE(value->as_int64(&vi));
    CHECK(vi == std::numeric_limits<int64_t>::min());
}

TEST_CASE("cbor.string_map_decode_accepts_float32_payload_as_double") {
    // A1           map(1)
    // 61 64        text(1) "d"
    // FA 3F C0 00 00  float32(1.5)
    const std::vector<uint8_t> payload = {0xA1u, 0x61u, 0x64u, 0xFAu, 0x3Fu, 0xC0u, 0x00u, 0x00u};

    StringKeyValueMap decoded{};
    REQUIRE(prf::cbor::decode_string_map(payload, &decoded));
    REQUIRE(decoded.size() == 1u);

    const auto* value = find_string_value(decoded, "d");
    REQUIRE(value != nullptr);
    REQUIRE(value->type() == ValueType::Double);

    double vd = 0.0;
    REQUIRE(value->as_double(&vd));
    CHECK(std::fabs(vd - 1.5) < 1e-6);
}

TEST_CASE("cbor.string_map_decode_rejects_non_map_payload") {
    const std::vector<uint8_t> payload = {0x82u, 0x01u, 0x02u};
    StringKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_string_map(payload, &decoded));
}

TEST_CASE("cbor.string_map_decode_rejects_truncated_payload") {
    const std::vector<uint8_t> payload = {0xA1u, 0x61u, 0x6Bu};
    StringKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_string_map(payload, &decoded));
}

TEST_CASE("cbor.string_map_decode_rejects_payload_with_trailing_bytes") {
    const std::vector<uint8_t> payload = {0xA1u, 0x61u, 0x6Bu, 0xF5u, 0xFFu};
    StringKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_string_map(payload, &decoded));
}

TEST_CASE("cbor.string_map_decode_rejects_indefinite_length_map") {
    const std::vector<uint8_t> payload = {0xBFu, 0xFFu};
    StringKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_string_map(payload, &decoded));
}

TEST_CASE("cbor.unsigned_map_is_encoded_in_canonical_key_order") {
    UnsignedKeyValueMap input{};
    input.emplace_back(255u, Value(std::vector<uint8_t>{0xAAu, 0xBBu}));
    input.emplace_back(1u, Value(std::string("alpha")));
    input.emplace_back(42u, Value(static_cast<uint64_t>(9u)));

    std::vector<uint8_t> encoded{};
    REQUIRE(prf::cbor::encode_unsigned_map_canonical(input, &encoded));
    REQUIRE(encoded.size() >= 2u);

    // A3 = map(3), 01 = key 1 should be first.
    CHECK(encoded[0] == 0xA3u);
    CHECK(encoded[1] == 0x01u);

    // Key 255 should be encoded last as 18 FF.
    bool has_tail_key = false;
    for (size_t i = 0; i + 1 < encoded.size(); ++i) {
        if (encoded[i] == 0x18u && encoded[i + 1] == 0xFFu) {
            has_tail_key = true;
        }
    }
    CHECK(has_tail_key);

    UnsignedKeyValueMap decoded{};
    REQUIRE(prf::cbor::decode_unsigned_map(encoded, &decoded));
    REQUIRE(decoded.size() == 3u);

    const Value* v1 = find_unsigned_value(decoded, 1u);
    const Value* v42 = find_unsigned_value(decoded, 42u);
    const Value* v255 = find_unsigned_value(decoded, 255u);
    REQUIRE(v1 != nullptr);
    REQUIRE(v42 != nullptr);
    REQUIRE(v255 != nullptr);
}

TEST_CASE("cbor.unsigned_map_decode_rejects_non_unsigned_keys") {
    // A1 = map(1), 61 6B = "k" key, 01 value
    const std::vector<uint8_t> payload = {0xA1u, 0x61u, 0x6Bu, 0x01u};

    UnsignedKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_unsigned_map(payload, &decoded));
}

TEST_CASE("cbor.unsigned_map_decode_rejects_indefinite_length_map") {
    const std::vector<uint8_t> payload = {0xBFu, 0xFFu};

    UnsignedKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_unsigned_map(payload, &decoded));
}

TEST_CASE("cbor.unsigned_map_decode_rejects_truncated_payload") {
    const std::vector<uint8_t> payload = {0xA1u, 0x01u, 0x59u};

    UnsignedKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_unsigned_map(payload, &decoded));
}

TEST_CASE("cbor.string_map_decode_rejects_null_value_payload") {
    const std::vector<uint8_t> payload = {0xA1u, 0x61u, 0x6Bu, 0xF6u};

    StringKeyValueMap decoded{};
    CHECK_FALSE(prf::cbor::decode_string_map(payload, &decoded));
}
