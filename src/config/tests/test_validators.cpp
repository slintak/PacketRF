#include <string>

#include <catch2/catch_test_macros.hpp>

#include "config/config_value.hpp"
#include "config/validators.hpp"

TEST_CASE("validators.u64_mask_normalizes_value") {
    prf::config::ConfigValue value(static_cast<uint64_t>(0xFFu));
    REQUIRE(prf::config::validator_u64_mask<0x7Fu>(&value));
    uint64_t out = 0u;
    REQUIRE(value.as_uint64(&out));
    CHECK(out == 0x7Fu);
}

TEST_CASE("validators.u64_range_rejects_out_of_range") {
    prf::config::ConfigValue value(static_cast<uint64_t>(42u));
    CHECK(prf::config::validator_u64_range<0u, 100u>(&value));
    CHECK_FALSE(prf::config::validator_u64_range<50u, 100u>(&value));
}

TEST_CASE("validators.string_max_len_enforces_limit") {
    prf::config::ConfigValue short_value(std::string("abcd"));
    prf::config::ConfigValue long_value(std::string("abcdefghijklmnop"));
    CHECK(prf::config::validator_string_max_len<8u>(&short_value));
    CHECK_FALSE(prf::config::validator_string_max_len<8u>(&long_value));
}
