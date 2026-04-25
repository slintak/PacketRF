"""NPR L3 baseline tests (link and MikroTik adjacency preconditions)."""

from __future__ import annotations

import ipaddress

import pytest
from mgmt import format_ipv4_u32

from packetrf_hil.l3_test_utils import (
    assert_routeros_ping_success,
    configure_w5500_static,
    ip_u32_from_status,
    mikrotik_ping,
    npr_dual_devices,
)
from l3_reachability_common import (
    assert_ip_in_mikrotik_connected_networks,
    bring_up_default_npr_pair,
    ensure_mikrotik_address_enabled_or_skip,
    require_mikrotik_networks,
    router_cidr_for_host,
)

pytestmark = [pytest.mark.hil]


@pytest.mark.owned
@pytest.mark.npr
def test_npr_l3_baseline_mikrotik_can_reach_w5500_endpoints(bootstrapped_entries, lab_config, mikrotik):  # noqa: ARG001
    """Verify MikroTik reaches static `et1` endpoints for both NPR DUTs."""

    candidates: list[tuple[str, str, object]] = []
    for name, device in npr_dual_devices(bootstrapped_entries, lab_config):
        cfg = lab_config.devices[name]
        if not cfg.capabilities.w5500 or cfg.w5500_network is None:
            continue
        candidates.append((name, cfg.w5500_network.expected_device_ip, device))

    if len(candidates) < 2:
        pytest.skip("NPR L3 baseline requires at least two DUTs with both npr and w5500 configured")

    mikrotik_networks = require_mikrotik_networks(mikrotik)

    for dut_name, device_ip, device in candidates[:2]:
        router_cidr = router_cidr_for_host(device_ip)
        ensure_mikrotik_address_enabled_or_skip(mikrotik, cidr=router_cidr)
        mikrotik_networks = require_mikrotik_networks(mikrotik)
        assert_ip_in_mikrotik_connected_networks(
            ip_text=device_ip,
            label=f"{dut_name} w5500 expected_device_ip",
            networks=mikrotik_networks,
        )
        configure_w5500_static(device, ip=device_ip)
        _ = mikrotik_ping(mikrotik, address=device_ip, count=1)
        output = mikrotik_ping(mikrotik, address=device_ip, count=3)
        assert_routeros_ping_success(output, address=f"{dut_name}({device_ip})")


@pytest.mark.owned
@pytest.mark.npr
def test_npr_l3_link_reports_coherent_np2_network_assignment(bootstrapped_entries, lab_config):  # noqa: ANN001
    """After NPR link-up, both peers report coherent NP2 network fields."""

    _, _, ms, ss = bring_up_default_npr_pair(bootstrapped_entries, lab_config, network_id=30)

    master_subnet = ip_u32_from_status(ms, "network_subnet_mask")
    slave_subnet = ip_u32_from_status(ss, "network_subnet_mask")
    master_modem = ip_u32_from_status(ms, "network_modem_ip")
    slave_modem = ip_u32_from_status(ss, "network_modem_ip")
    master_start = ip_u32_from_status(ms, "network_ip_start")
    slave_start = ip_u32_from_status(ss, "network_ip_start")

    assert master_subnet == slave_subnet, f"np2 subnet mismatch: master={ms}, slave={ss}"

    shared_net = ipaddress.IPv4Network(
        f"{format_ipv4_u32(master_modem)}/{format_ipv4_u32(master_subnet)}",
        strict=False,
    )
    assert ipaddress.IPv4Address(master_modem) in shared_net
    assert ipaddress.IPv4Address(slave_modem) in shared_net
    assert ipaddress.IPv4Address(master_start) in shared_net
    assert ipaddress.IPv4Address(slave_start) in shared_net
