"""NPR L3 transit tests through master/slave path."""

from __future__ import annotations

import ipaddress

import pytest
from mgmt import format_ipv4_u32

from l3_reachability_common import (
    _DHCPS_PROFILE_DEFAULT,
    _DHCPS_PROFILE_SLAVE_ET1_ONLY,
    assert_ip_in_mikrotik_connected_networks,
    bring_up_default_npr_pair,
    ensure_mikrotik_address_enabled_or_skip,
    ping_with_npr_diagnostics,
    require_mikrotik_networks,
    router_cidr_for_host,
)
from packetrf_hil.l3_test_utils import (
    apply_hil_config,
    configure_w5500_static,
    configure_w5500_static_with_gateway,
    ip_u32_from_status,
    mikrotik_add_static_route,
    mikrotik_count_addresses,
    mikrotik_remove_routes_by_comment,
    mikrotik_route_exists,
    mikrotik_set_address_enabled,
    mikrotik_wait_dhcp_client_ip,
    npr_dual_devices,
)

pytestmark = [pytest.mark.hil]


@pytest.mark.owned
@pytest.mark.npr
def test_npr_l3_transit_mikrotik_can_reach_master_and_slave_np2_addresses(
    bootstrapped_entries,
    lab_config,
    mikrotik,
    mikrotik_sniffer,
):  # noqa: ANN001
    """After link-up, MikroTik reaches both master and slave NP2 addresses."""

    master, slave, ms, ss = bring_up_default_npr_pair(
        bootstrapped_entries,
        lab_config,
        network_id=31,
        master_config={
            "interfaces": {
                "et1": {
                    "parp_mode": "proxy",
                    "parp_pool": "pool1",
                    "parp_match": "in-range",
                    "parp_target_interface": "np2",
                },
            },
        },
    )

    master_modem = ip_u32_from_status(ms, "network_modem_ip")
    slave_modem = ip_u32_from_status(ss, "network_modem_ip")
    master_subnet = ip_u32_from_status(ms, "network_subnet_mask")
    slave_subnet = ip_u32_from_status(ss, "network_subnet_mask")
    assert master_subnet == slave_subnet, f"np2 subnet mismatch: master={ms}, slave={ss}"

    master_ip = format_ipv4_u32(master_modem)
    slave_ip = format_ipv4_u32(slave_modem)
    _ = mikrotik_sniffer(interface=None, filter_ip=slave_ip, file_limit_kib=16384)

    mikrotik_networks = require_mikrotik_networks(mikrotik)

    for label, ip_text in (("master_modem", master_ip), ("slave_modem", slave_ip)):
        assert_ip_in_mikrotik_connected_networks(ip_text=ip_text, label=label, networks=mikrotik_networks)
        ping_with_npr_diagnostics(
            mikrotik=mikrotik,
            master=master,
            slave=slave,
            address=ip_text,
            label=f"{label}({ip_text})",
            ingress_cidr=router_cidr_for_host(ip_text),
            max_loss_percent=10,
        )


@pytest.mark.owned
@pytest.mark.npr
@pytest.mark.skip(reason=(
    "Cross-subnet NPR transit to slave et1 (192.168.41.0/24 via master) is "
    "not implemented yet without explicit L3 route policy for behind-slave subnets."
))
def test_npr_l3_transit_cross_subnet_to_slave_w5500_via_master(
    bootstrapped_entries,
    lab_config,
    mikrotik,
    mikrotik_sniffer,
):  # noqa: ANN001
    """Verify RouterOS reaches slave `et1` subnet only through NPR master route."""

    npr_devices = npr_dual_devices(bootstrapped_entries, lab_config)
    if len(npr_devices) < 2:
        pytest.skip("NPR L3 transit validation requires at least two DUTs with npr capability")

    slave_name = npr_devices[1][0]
    slave_cfg = lab_config.devices[slave_name]
    if slave_cfg.w5500_network is None:
        pytest.skip("slave DUT has no w5500_network configured")

    slave_w5500_ip = slave_cfg.w5500_network.expected_device_ip
    _ = mikrotik_sniffer(interface=None, filter_ip=slave_w5500_ip, file_limit_kib=16384)
    slave_w5500_net = ipaddress.IPv4Network(f"{slave_w5500_ip}/24", strict=False)
    router_slave_cidr = router_cidr_for_host(slave_w5500_ip)
    route_comment = "hil-npr-l3-transit-slave-et1"

    _, slave_device, ms, _ = bring_up_default_npr_pair(
        bootstrapped_entries,
        lab_config,
        network_id=32,
    )
    master_ip = format_ipv4_u32(ip_u32_from_status(ms, "network_modem_ip"))
    configure_w5500_static_with_gateway(
        slave_device,
        ip=slave_w5500_ip,
        gateway="0.0.0.0",
    )
    mikrotik_networks = require_mikrotik_networks(mikrotik)
    if slave_w5500_net not in mikrotik_networks:
        pytest.skip(
            f"slave et1 subnet {slave_w5500_net} is not directly configured on MikroTik; "
            "transit enforcement scenario cannot be applied"
        )
    ensure_mikrotik_address_enabled_or_skip(mikrotik, cidr=router_slave_cidr)

    mikrotik_remove_routes_by_comment(mikrotik, comment=route_comment)
    try:
        mikrotik_set_address_enabled(mikrotik, cidr=router_slave_cidr, enabled=False)
        if mikrotik_count_addresses(mikrotik, cidr=router_slave_cidr, enabled=True) != 0:
            raise AssertionError(f"failed to disable RouterOS direct address {router_slave_cidr}")
        mikrotik_add_static_route(
            mikrotik,
            dst_cidr=str(slave_w5500_net),
            gateway=master_ip,
            comment=route_comment,
            distance=1,
        )
        if not mikrotik_route_exists(mikrotik, comment=route_comment):
            raise AssertionError(f"MikroTik transit route '{route_comment}' was not created")
        ping_with_npr_diagnostics(
            mikrotik=mikrotik,
            master=npr_devices[0][1],
            slave=slave_device,
            address=slave_w5500_ip,
            label=f"slave_w5500_via_master({slave_w5500_ip})",
            ingress_cidr=router_cidr_for_host(master_ip),
            max_loss_percent=10,
        )
    finally:
        mikrotik_set_address_enabled(mikrotik, cidr=router_slave_cidr, enabled=True)
        mikrotik_remove_routes_by_comment(mikrotik, comment=route_comment)


@pytest.mark.owned
@pytest.mark.npr
def test_npr_l3_transit_slave_ether4_dhcp_client_reaches_master_modem(
    bootstrapped_entries,
    lab_config,
    mikrotik,
    mikrotik_sniffer,
):  # noqa: ANN001
    """Validate DHCP client behind slave reaches master modem through NPR path."""

    npr_devices = npr_dual_devices(bootstrapped_entries, lab_config)
    if len(npr_devices) < 2:
        pytest.skip("NPR L3 slave-client transit requires at least two NPR DUTs")

    slave_name, slave = npr_devices[1]
    _, master = npr_devices[0]
    slave_cfg = lab_config.devices[slave_name]
    if slave_cfg.w5500_network is None:
        pytest.skip("slave DUT has no w5500_network configured")

    slave_w5500_net = ipaddress.IPv4Network(f"{slave_cfg.w5500_network.expected_device_ip}/24", strict=False)
    router_slave_cidr = f"{slave_w5500_net.network_address + 1}/{slave_w5500_net.prefixlen}"

    try:
        _, _, master_status, slave_status = bring_up_default_npr_pair(
            bootstrapped_entries,
            lab_config,
            network_id=33,
            slave_config={
                "interfaces": {
                    "et1": {
                        "mode": "dhcp",
                        "pool": "pool1",
                        "dns_active": False,
                        "parp_mode": "proxy",
                        "parp_pool": "pool1",
                        "parp_match": "out-of-range",
                        "parp_target_interface": "np2",
                    },
                },
                "dhcps": _DHCPS_PROFILE_SLAVE_ET1_ONLY,
            },
        )

        apply_hil_config(
            config={
                "mikrotik": {
                    "addresses": {
                        router_slave_cidr: {"enabled": False},
                    },
                    "dhcp_clients": {
                        "ether4": {
                            "enabled": True,
                            "add_default_route": False,
                            "use_peer_dns": False,
                        },
                    },
                },
            },
            mikrotik=mikrotik,
        )
        lease_ip = mikrotik_wait_dhcp_client_ip(mikrotik, interface="ether4", timeout_s=45.0)

        master_modem_ip = format_ipv4_u32(ip_u32_from_status(master_status, "network_modem_ip"))
        subnet_mask = format_ipv4_u32(ip_u32_from_status(slave_status, "network_subnet_mask"))
        shared_net = ipaddress.IPv4Network(f"{lease_ip}/{subnet_mask}", strict=False)
        if ipaddress.IPv4Address(master_modem_ip) not in shared_net:
            raise AssertionError(
                f"dhcp lease {lease_ip} and master modem {master_modem_ip} are not in shared NPR subnet {shared_net}"
            )

        _ = mikrotik_sniffer(interface=None, filter_ip=master_modem_ip, file_limit_kib=16384)
        ping_with_npr_diagnostics(
            mikrotik=mikrotik,
            master=master,
            slave=slave,
            address=master_modem_ip,
            label=f"master_modem_via_slave_client({master_modem_ip})",
            ingress_cidr=router_cidr_for_host(master_modem_ip),
            max_loss_percent=10,
            source_ip=lease_ip,
            interface="ether4",
            require_np2_activity=True,
        )
    finally:
        apply_hil_config(
            devices={"slave": slave},
            config={
                "devices": {
                    "slave": {
                        "dhcps": _DHCPS_PROFILE_DEFAULT,
                    },
                },
                "mikrotik": {
                    "addresses": {
                        router_slave_cidr: {"enabled": True},
                    },
                    "dhcp_clients": {
                        "ether4": {
                            "enabled": False,
                            "add_default_route": False,
                            "use_peer_dns": False,
                        },
                    },
                },
            },
            mikrotik=mikrotik,
        )
        configure_w5500_static(slave, ip=slave_cfg.w5500_network.expected_device_ip)
