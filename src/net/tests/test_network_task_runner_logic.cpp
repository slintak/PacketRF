#include <array>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "net/network_task_runner_logic.hpp"

TEST_CASE("network_task_runner_logic.select_runtime_config_pairs_named_snapshots") {
    std::array<prf::net::EthernetLikeConfigSnapshot, 3> cfgs{};
    cfgs[0].iface_name = "us0";
    cfgs[0].config.valid = true;
    cfgs[0].config.revision = 1u;
    cfgs[1].iface_name = "et1";
    cfgs[1].config.valid = true;
    cfgs[1].config.revision = 7u;
    cfgs[2].iface_name = "eth2";
    cfgs[2].config.valid = true;
    cfgs[2].config.revision = 9u;

    const auto usb_cfg = prf::net::detail::select_runtime_config(
        "us0",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );
    const auto eth_cfg = prf::net::detail::select_runtime_config(
        "et1",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );
    const auto unknown_cfg = prf::net::detail::select_runtime_config(
        "unknown0",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );

    CHECK(usb_cfg.valid);
    CHECK(usb_cfg.revision == 1u);
    CHECK(eth_cfg.valid);
    CHECK(eth_cfg.revision == 7u);
    CHECK_FALSE(unknown_cfg.valid);
}

TEST_CASE("network_task_runner_logic.should_apply_runtime_config_only_when_changed") {
    prf::net::Ipv4NetifConfig cfg{};
    cfg.valid = true;
    cfg.revision = 10u;
    cfg.ip_start = 0x0A0A0002u;
    cfg.subnet_mask = 0xFFFFFF00u;

    CHECK(prf::net::detail::should_apply_runtime_config(false, prf::net::Ipv4NetifConfig{}, cfg));
    CHECK_FALSE(prf::net::detail::should_apply_runtime_config(true, cfg, cfg));

    auto changed = cfg;
    changed.revision = 11u;
    CHECK(prf::net::detail::should_apply_runtime_config(true, cfg, changed));
}

TEST_CASE("network_task_runner_logic.select_runtime_config_scales_to_all_runtime_instances") {
    std::array<prf::net::EthernetLikeConfigSnapshot, 4> cfgs{};
    cfgs[0].iface_name = "us0";
    cfgs[0].config.revision = 1u;
    cfgs[1].iface_name = "et1";
    cfgs[1].config.revision = 2u;
    cfgs[2].iface_name = "eth2";
    cfgs[2].config.revision = 3u;
    cfgs[3].iface_name = "eth3";
    cfgs[3].config.revision = 4u;

    const auto c0 = prf::net::detail::select_runtime_config(
        "us0",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );
    const auto c1 = prf::net::detail::select_runtime_config(
        "et1",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );
    const auto c2 = prf::net::detail::select_runtime_config(
        "eth2",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );
    const auto c3 = prf::net::detail::select_runtime_config(
        "eth3",
        std::span<const prf::net::EthernetLikeConfigSnapshot>(cfgs.data(), cfgs.size()),
        cfgs.size()
    );

    CHECK(c0.revision == 1u);
    CHECK(c1.revision == 2u);
    CHECK(c2.revision == 3u);
    CHECK(c3.revision == 4u);
}
