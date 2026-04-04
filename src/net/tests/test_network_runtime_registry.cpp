#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "net/network_runtime_registry.hpp"

namespace {
auto* runtime_a() {
    return reinterpret_cast<prf::net::eth::EthNetifRuntime*>(static_cast<uintptr_t>(0x1u));
}
auto* runtime_b() {
    return reinterpret_cast<prf::net::eth::EthNetifRuntime*>(static_cast<uintptr_t>(0x2u));
}

}  // namespace

TEST_CASE("network_runtime_registry.copies_interface_names_to_owned_storage") {
    std::string dynamic_name = "uplink0";
    std::array<prf::net::EthernetLikeRuntimeBinding, 2> bindings{{
        {"us0", runtime_a()},
        {std::string_view(dynamic_name), runtime_b()},
    }};
    std::array<prf::net::EthernetLikeRuntimeRecord, 4> records{};
    size_t count = 0u;

    REQUIRE(prf::net::build_ethernet_like_runtime_registry(
        std::span<const prf::net::EthernetLikeRuntimeBinding>(bindings.data(), bindings.size()),
        std::span<prf::net::EthernetLikeRuntimeRecord>(records.data(), records.size()),
        &count
    ));
    REQUIRE(count == 2u);
    CHECK(std::string_view(records[0].iface_name.data(), records[0].iface_name_len) == "us0");
    CHECK(std::string_view(records[1].iface_name.data(), records[1].iface_name_len) == "uplink0");

    dynamic_name = "changed";
    CHECK(std::string_view(records[1].iface_name.data(), records[1].iface_name_len) == "uplink0");
}

TEST_CASE("network_runtime_registry.rejects_overflow_and_invalid_names") {
    std::array<prf::net::EthernetLikeRuntimeBinding, 5> too_many{{
        {"a0", runtime_a()},
        {"a1", runtime_a()},
        {"a2", runtime_a()},
        {"a3", runtime_a()},
        {"a4", runtime_a()},
    }};
    std::array<prf::net::EthernetLikeRuntimeRecord, 4> records{};
    size_t count = 123u;
    CHECK_FALSE(prf::net::build_ethernet_like_runtime_registry(
        std::span<const prf::net::EthernetLikeRuntimeBinding>(too_many.data(), too_many.size()),
        std::span<prf::net::EthernetLikeRuntimeRecord>(records.data(), records.size()),
        &count
    ));
    CHECK(count == 0u);

    std::array<prf::net::EthernetLikeRuntimeBinding, 1> empty_name{{{"", runtime_a()}}};
    CHECK_FALSE(prf::net::build_ethernet_like_runtime_registry(
        std::span<const prf::net::EthernetLikeRuntimeBinding>(empty_name.data(), empty_name.size()),
        std::span<prf::net::EthernetLikeRuntimeRecord>(records.data(), records.size()),
        &count
    ));

    std::array<prf::net::EthernetLikeRuntimeBinding, 1> too_long{{
        {"interface-name-16", runtime_a()},
    }};
    CHECK_FALSE(prf::net::build_ethernet_like_runtime_registry(
        std::span<const prf::net::EthernetLikeRuntimeBinding>(too_long.data(), too_long.size()),
        std::span<prf::net::EthernetLikeRuntimeRecord>(records.data(), records.size()),
        &count
    ));

    std::array<prf::net::EthernetLikeRuntimeBinding, 1> null_runtime{{{"et1", nullptr}}};
    CHECK_FALSE(prf::net::build_ethernet_like_runtime_registry(
        std::span<const prf::net::EthernetLikeRuntimeBinding>(null_runtime.data(), null_runtime.size()),
        std::span<prf::net::EthernetLikeRuntimeRecord>(records.data(), records.size()),
        &count
    ));

    std::array<prf::net::EthernetLikeRuntimeBinding, 2> duplicates{{
        {"et1", runtime_a()},
        {"et1", runtime_b()},
    }};
    CHECK_FALSE(prf::net::build_ethernet_like_runtime_registry(
        std::span<const prf::net::EthernetLikeRuntimeBinding>(duplicates.data(), duplicates.size()),
        std::span<prf::net::EthernetLikeRuntimeRecord>(records.data(), records.size()),
        &count
    ));
}
