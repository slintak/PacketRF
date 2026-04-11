#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "npr/network_config.hpp"

namespace {

void write_u32_be(uint8_t* const out, const uint32_t value) {
    out[0] = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    out[1] = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    out[2] = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    out[3] = static_cast<uint8_t>(value & 0xFFu);
}

}  // namespace

TEST_CASE("network_config.clear") {
    npr::rf::NprNetworkConfig cfg{};
    cfg.valid = true;
    cfg.client_id = 3u;
    cfg.ip_start = 0xC0A80041u;
    cfg.clear();
    REQUIRE_FALSE(cfg.valid);
    REQUIRE(cfg.client_id == npr::protocol::kDiscoveryClientId);
    REQUIRE(cfg.ip_start == 0u);
}

TEST_CASE("network_config.apply_connect_ack_payload") {
    std::array<uint8_t, 59u> ack{};
    ack[0] = 0x03u;
    write_u32_be(ack.data() + 17u, 0xC0A80041u);
    write_u32_be(ack.data() + 21u, 0x00000003u);
    ack[25u] = 0x12u;
    ack[26u] = 0x34u;
    ack[27u] = 'M';
    ack[28u] = 'S';
    write_u32_be(ack.data() + 41u, 0xC0A80001u);
    write_u32_be(ack.data() + 45u, 0xFFFFFF00u);
    ack[49u] = 1u;
    write_u32_be(ack.data() + 50u, 0xC0A80001u);
    ack[54u] = 1u;
    write_u32_be(ack.data() + 55u, 0x08080808u);

    npr::rf::NprNetworkConfig cfg{};
    const auto update = cfg.apply_connect_ack_payload(ack.data(), ack.size(), 123456u);
    REQUIRE(update.parsed);
    REQUIRE(update.changed);
    REQUIRE(cfg.valid);
    REQUIRE(cfg.client_id == 0x03u);
    REQUIRE(cfg.ip_start == 0xC0A80041u);
    REQUIRE(cfg.ip_size == 0x00000003u);
    REQUIRE(cfg.modem_ip == 0xC0A80001u);
    REQUIRE(cfg.subnet_mask == 0xFFFFFF00u);
    REQUIRE(cfg.default_route_active);
    REQUIRE(cfg.default_route == 0xC0A80001u);
    REQUIRE(cfg.dns_active);
    REQUIRE(cfg.dns_value == 0x08080808u);
    REQUIRE(cfg.updated_at_us == 123456u);
    REQUIRE(cfg.revision == 1u);

    const auto same = cfg.apply_connect_ack_payload(ack.data(), ack.size(), 999999u);
    REQUIRE(same.parsed);
    REQUIRE_FALSE(same.changed);
    REQUIRE(cfg.revision == 1u);
}

TEST_CASE("network_config.master_callsign_display") {
    npr::rf::NprNetworkConfig cfg{};
    cfg.master_callsign_field[0] = 0xAAu;
    cfg.master_callsign_field[1] = 0xBBu;
    cfg.master_callsign_field[2] = 'O';
    cfg.master_callsign_field[3] = static_cast<uint8_t>(0x01u);
    cfg.master_callsign_field[4] = 'K';

    char display[17]{};
    REQUIRE(cfg.master_callsign_display(display, sizeof(display)));
    REQUIRE(std::string_view(display) == "O?K");
}

