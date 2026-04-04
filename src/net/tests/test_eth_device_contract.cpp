#include <catch2/catch_test_macros.hpp>

#include "net/eth/device_contract.hpp"

TEST_CASE("eth_device_contract.computes_lwip_mtu_from_frame_without_fcs") {
    CHECK(prf::net::eth::kDefaultFrameBytesNoFcs == 1514u);
    CHECK(prf::net::eth::kDefaultIpv4MtuBytes == 1500u);

    // USB backend contract value.
    CHECK(prf::net::eth::lwip_mtu_from_frame_bytes_no_fcs(1514u) == 1500u);
    // W5500 backend must use the same frame contract value.
    CHECK(prf::net::eth::lwip_mtu_from_frame_bytes_no_fcs(prf::net::eth::kDefaultFrameBytesNoFcs) == 1500u);

    // Invalid backend report falls back to safe default.
    CHECK(prf::net::eth::lwip_mtu_from_frame_bytes_no_fcs(0u) == 1500u);
}
