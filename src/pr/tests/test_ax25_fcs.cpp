#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "pr/ax25/fcs.hpp"
#include "pr/tests/vector_test_utils.hpp"

namespace {

using prf::pr::tests::vector_utils::from_hex;

}  // namespace

TEST_CASE("AX25 FCS known vectors", "[pr][ax25][fcs]") {
    REQUIRE(
        prf::pr::ax25::compute_fcs(from_hex("a2a6a8404040609e966aac82a66303f048656c6c6f20776f726c64")) == 0x42C6U);

    REQUIRE(prf::pr::ax25::validate_fcs(
        from_hex("a2a6a8404040609e966aac82a66303f048656c6c6f20776f726c64c642")));
    REQUIRE(prf::pr::ax25::validate_fcs(from_hex("a2a6a8404040609e966aac82a66303f0d805")));
    REQUIRE_FALSE(prf::pr::ax25::validate_fcs(
        from_hex("a2a6a8404040609e966aac82a66303f048656c6c6f20776f726c64c743")));
}

TEST_CASE("AX25 FCS validation edge sizes", "[pr][ax25][fcs]") {
    REQUIRE_FALSE(prf::pr::ax25::validate_fcs(std::vector<std::uint8_t>{}));
    REQUIRE_FALSE(prf::pr::ax25::validate_fcs(std::vector<std::uint8_t>{0x00U}));
}
