#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "tinycbor_test_utils.hpp"

namespace {

const prf::test::TestCborValue* find_string_value(const prf::test::TestTextMap& entries, const std::string& key) {
    return prf::test::find_text_key(entries, key);
}

const prf::test::TestCborValue* find_unsigned_value(const prf::test::TestUnsignedMap& entries, const uint64_t key) {
    return prf::test::find_unsigned_key(entries, key);
}

}  // namespace

TEST_CASE("cbor_helpers.text_map_roundtrip_all_supported_types") {
    const prf::test::TestTextMap input{
        {"b", prf::test::TestCborValue(true)},
        {"i", prf::test::TestCborValue(static_cast<int64_t>(-1234))},
        {"u", prf::test::TestCborValue(static_cast<uint64_t>(123456789u))},
        {"d", prf::test::TestCborValue(12.25)},
        {"s", prf::test::TestCborValue(std::string("hello"))},
        {"x", prf::test::TestCborValue(std::vector<uint8_t>{0x10u, 0x20u, 0x30u})},
    };

    std::vector<uint8_t> encoded{};
    REQUIRE(prf::test::encode_text_keyed_map(input, &encoded));

    prf::test::TestTextMap decoded{};
    REQUIRE(prf::test::decode_text_keyed_map(encoded, &decoded));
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

TEST_CASE("cbor_helpers.decode_text_map_rejects_float32_scalar") {
    const std::vector<uint8_t> payload = {0xA1u, 0x61u, 0x64u, 0xFAu, 0x3Fu, 0xC0u, 0x00u, 0x00u};

    prf::test::TestTextMap decoded{};
    CHECK_FALSE(prf::test::decode_text_keyed_map(payload, &decoded));
}

TEST_CASE("cbor_helpers.decode_text_map_rejects_invalid_payload_shapes") {
    prf::test::TestTextMap decoded{};
    CHECK_FALSE(prf::test::decode_text_keyed_map(std::vector<uint8_t>{0x82u, 0x01u, 0x02u}, &decoded));
    CHECK_FALSE(prf::test::decode_text_keyed_map(std::vector<uint8_t>{0xA1u, 0x61u, 0x6Bu}, &decoded));
    CHECK_FALSE(prf::test::decode_text_keyed_map(std::vector<uint8_t>{0xA1u, 0x61u, 0x6Bu, 0xF6u}, &decoded));
}

TEST_CASE("cbor_helpers.unsigned_map_is_encoded_in_canonical_key_order") {
    const prf::test::TestUnsignedMap input{
        {255u, prf::test::TestCborValue(std::vector<uint8_t>{0xAAu, 0xBBu})},
        {1u, prf::test::TestCborValue(std::string("alpha"))},
        {42u, prf::test::TestCborValue(static_cast<uint64_t>(9u))},
    };

    std::vector<uint8_t> encoded{};
    REQUIRE(prf::test::encode_unsigned_keyed_map_canonical(input, &encoded));
    REQUIRE(encoded.size() >= 2u);
    CHECK(encoded[0] == 0xA3u);
    CHECK(encoded[1] == 0x01u);

    bool has_tail_key = false;
    for (size_t i = 0; i + 1 < encoded.size(); ++i) {
        if (encoded[i] == 0x18u && encoded[i + 1] == 0xFFu) {
            has_tail_key = true;
        }
    }
    CHECK(has_tail_key);

    prf::test::TestUnsignedMap decoded{};
    REQUIRE(prf::test::decode_unsigned_keyed_map(encoded, &decoded));
    REQUIRE(decoded.size() == 3u);

    REQUIRE(find_unsigned_value(decoded, 1u) != nullptr);
    REQUIRE(find_unsigned_value(decoded, 42u) != nullptr);
    REQUIRE(find_unsigned_value(decoded, 255u) != nullptr);
}

TEST_CASE("cbor_helpers.decode_unsigned_map_rejects_invalid_payload_shapes") {
    prf::test::TestUnsignedMap decoded{};
    CHECK_FALSE(prf::test::decode_unsigned_keyed_map(std::vector<uint8_t>{0xA1u, 0x61u, 0x6Bu, 0x01u}, &decoded));
    CHECK_FALSE(prf::test::decode_unsigned_keyed_map(std::vector<uint8_t>{0xA1u, 0x01u, 0x59u}, &decoded));
}
