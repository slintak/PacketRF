#include <catch2/catch_test_macros.hpp>

#include "npr/uplink_buffer_state.hpp"

TEST_CASE("uplink_buffer_state.clamp") {
    REQUIRE(npr::rf::clamp_uplink_buffer_state(0u) == 0u);
    REQUIRE(npr::rf::clamp_uplink_buffer_state(12u) == 12u);
    REQUIRE(npr::rf::clamp_uplink_buffer_state(30u) == 30u);
    REQUIRE(npr::rf::clamp_uplink_buffer_state(31u) == 30u);
    REQUIRE(npr::rf::clamp_uplink_buffer_state(200u) == 30u);
}

TEST_CASE("uplink_buffer_state.compute") {
    REQUIRE(npr::rf::compute_uplink_buffer_state(false, false, 0u) == 0u);
    REQUIRE(npr::rf::compute_uplink_buffer_state(true, false, 0u) == 1u);
    REQUIRE(npr::rf::compute_uplink_buffer_state(false, true, 0u) == 1u);
    REQUIRE(npr::rf::compute_uplink_buffer_state(true, true, 0u) == 2u);
    REQUIRE(npr::rf::compute_uplink_buffer_state(true, true, 29u) == 30u);
    REQUIRE(npr::rf::compute_uplink_buffer_state(true, true, 30u) == 30u);
}

