#include <catch2/catch_test_macros.hpp>

#include "net/parp/ipv4_subnet.hpp"

namespace {

TEST_CASE("parp.ipv4_is_in_subnet.matches_host_inside_network") {
    CHECK(prf::net::parp::ipv4_is_in_subnet(0xC0A82820u, 0xC0A82801u, 0xFFFFFF00u));
    CHECK(prf::net::parp::ipv4_is_in_subnet(0xC0A82801u, 0xC0A82820u, 0xFFFFFF00u));
}

TEST_CASE("parp.ipv4_is_in_subnet.reports_host_outside_network") {
    CHECK_FALSE(prf::net::parp::ipv4_is_in_subnet(0xC0A82920u, 0xC0A82801u, 0xFFFFFF00u));
    CHECK_FALSE(prf::net::parp::ipv4_is_in_subnet(0xC0A82820u, 0xC0A82901u, 0xFFFFFF00u));
}

TEST_CASE("parp.ipv4_is_in_subnet.supports_non_class_c_masks") {
    CHECK(prf::net::parp::ipv4_is_in_subnet(0x0A020137u, 0x0A020001u, 0xFFFF0000u));
    CHECK_FALSE(prf::net::parp::ipv4_is_in_subnet(0x0A030137u, 0x0A020001u, 0xFFFF0000u));
}

}  // namespace

