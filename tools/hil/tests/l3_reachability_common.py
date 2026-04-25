"""Shared scenario helpers for NPR L3 HIL tests."""

from __future__ import annotations

import ipaddress
import time
from collections.abc import Callable

import pytest
from mgmt import format_ipv4_u32

from packetrf_hil.l3_test_utils import (
    apply_hil_config,
    assert_routeros_ping_with_loss_budget,
    capture_l3_diag_snapshot,
    configure_master_pool_for_npr,
    configure_np2,
    configure_w5500_static,
    configure_w5500_static_with_gateway,
    ip_u32_from_status,
    mikrotik_add_static_route,
    mikrotik_count_addresses,
    mikrotik_connected_networks,
    mikrotik_interface_counters,
    mikrotik_interface_counters_delta,
    mikrotik_interface_for_address_cidr,
    mikrotik_ping,
    mikrotik_remove_routes_by_comment,
    mikrotik_route_exists,
    mikrotik_set_address_enabled,
    npr_dual_devices,
    numeric_delta,
    reboot_both,
    wait_for_np2_link_up,
)

_DHCPS_PROFILE_DEFAULT = {
    "dhcps1": {"enabled": True, "interface": "us0", "pool": "pool2"},
    "dhcps2": {"enabled": True, "interface": "et1", "pool": "pool1"},
    "dhcps3": {"enabled": False, "interface": "", "pool": ""},
    "dhcps4": {"enabled": False, "interface": "", "pool": ""},
}

_DHCPS_PROFILE_SLAVE_ET1_ONLY = {
    "dhcps1": {"enabled": False, "interface": "us0", "pool": "pool2"},
    "dhcps2": {"enabled": True, "interface": "et1", "pool": "pool1"},
    "dhcps3": {"enabled": False, "interface": "", "pool": ""},
    "dhcps4": {"enabled": False, "interface": "", "pool": ""},
}


def router_cidr_for_host(host_ip: str) -> str:
    """Return RouterOS connected address CIDR (`x.y.z.1/24`) for host IP."""

    network = ipaddress.IPv4Network(f"{host_ip}/24", strict=False)
    return f"{network.network_address + 1}/{network.prefixlen}"


def require_mikrotik_networks(mikrotik) -> list[ipaddress.IPv4Network]:  # noqa: ANN001
    """Load directly-connected MikroTik networks and fail when unavailable."""

    networks = mikrotik_connected_networks(mikrotik)
    if not networks:
        raise AssertionError("could not detect MikroTik connected IPv4 networks from '/ip/address/print detail'")
    return networks


def ensure_mikrotik_address_enabled_or_skip(mikrotik, *, cidr: str) -> None:  # noqa: ANN001
    """Ensure RouterOS has enabled address entry for CIDR or skip the test."""

    if mikrotik_count_addresses(mikrotik, cidr=cidr, enabled=True) > 0:
        return
    if mikrotik_count_addresses(mikrotik, cidr=cidr, enabled=False) > 0:
        mikrotik_set_address_enabled(mikrotik, cidr=cidr, enabled=True)
    if mikrotik_count_addresses(mikrotik, cidr=cidr, enabled=True) == 0:
        pytest.skip(f"MikroTik has no enabled address entry {cidr}")


def assert_ip_in_mikrotik_connected_networks(
    *,
    ip_text: str,
    label: str,
    networks: list[ipaddress.IPv4Network],
) -> None:
    """Assert target host belongs to one directly-connected RouterOS network."""

    host_ip = ipaddress.IPv4Address(ip_text)
    if any(host_ip in net for net in networks):
        return
    raise AssertionError(
        f"{label}={ip_text} is outside MikroTik connected networks "
        f"{', '.join(str(net) for net in networks)}"
    )


def ping_with_npr_diagnostics(
    *,
    mikrotik,  # noqa: ANN001
    master,  # noqa: ANN001
    slave,  # noqa: ANN001
    address: str,
    label: str,
    ingress_cidr: str,
    max_loss_percent: int,
    source_ip: str | None = None,
    interface: str | None = None,
    warmup_count: int = 2,
    probe_count: int = 10,
    interval_s: float = 1.0,
    require_np2_activity: bool = False,
) -> None:
    """Run RouterOS ping and attach per-interface L3 diagnostics on failure."""

    ingress_iface = mikrotik_interface_for_address_cidr(mikrotik, cidr=ingress_cidr)
    mk_before = mikrotik_interface_counters(mikrotik, interface=ingress_iface) if ingress_iface else None
    master_before = capture_l3_diag_snapshot(master)
    slave_before = capture_l3_diag_snapshot(slave)
    _ = mikrotik_ping(
        mikrotik,
        address=address,
        count=warmup_count,
        interval_s=interval_s,
        source_ip=source_ip,
        interface=interface,
    )
    output = mikrotik_ping(
        mikrotik,
        address=address,
        count=probe_count,
        interval_s=interval_s,
        source_ip=source_ip,
        interface=interface,
    )
    master_after = capture_l3_diag_snapshot(master)
    slave_after = capture_l3_diag_snapshot(slave)
    mk_after = mikrotik_interface_counters(mikrotik, interface=ingress_iface) if ingress_iface else None

    try:
        assert_routeros_ping_with_loss_budget(
            output,
            address=label,
            max_loss_percent=max_loss_percent,
        )
    except AssertionError as exc:
        details = {
            "mikrotik_interface": ingress_iface,
            "mikrotik_counter_delta": (
                mikrotik_interface_counters_delta(mk_before, mk_after)
                if mk_before is not None and mk_after is not None
                else None
            ),
            "master_np2_counter_delta": numeric_delta(
                master_before.get("np2_counters", {}),
                master_after.get("np2_counters", {}),
            ),
            "master_et1_counter_delta": numeric_delta(
                master_before.get("et1_counters", {}),
                master_after.get("et1_counters", {}),
            ),
            "master_et1_parp_delta": numeric_delta(
                master_before.get("et1_parp", {}),
                master_after.get("et1_parp", {}),
            ),
            "master_et1_parp_after": master_after.get("et1_parp", {}),
            "slave_np2_counter_delta": numeric_delta(
                slave_before.get("np2_counters", {}),
                slave_after.get("np2_counters", {}),
            ),
            "slave_et1_counter_delta": numeric_delta(
                slave_before.get("et1_counters", {}),
                slave_after.get("et1_counters", {}),
            ),
        }
        raise AssertionError(f"{exc}\nL3 transit diagnostics: {details}") from exc
    if require_np2_activity:
        master_np2_delta = numeric_delta(
            master_before.get("np2_counters", {}),
            master_after.get("np2_counters", {}),
        )
        slave_np2_delta = numeric_delta(
            slave_before.get("np2_counters", {}),
            slave_after.get("np2_counters", {}),
        )
        if not master_np2_delta or not slave_np2_delta:
            raise AssertionError(
                "ping succeeded but NPR activity was not observed on both NP2 interfaces; "
                f"master_np2_delta={master_np2_delta}, slave_np2_delta={slave_np2_delta}"
            )


def bring_up_default_npr_pair(
    bootstrapped_entries,
    lab_config,
    *,
    network_id: int,
    master_config: dict[str, object] | None = None,
    slave_config: dict[str, object] | None = None,
    master_pre_reboot_setup: Callable[[object], None] | None = None,
    slave_pre_reboot_setup: Callable[[object], None] | None = None,
) -> tuple[object, object, dict[str, object], dict[str, object]]:  # noqa: ANN001
    """Bring up one master/slave NPR pair with deterministic lab settings."""

    npr_devices = npr_dual_devices(bootstrapped_entries, lab_config)
    if len(npr_devices) < 2:
        pytest.skip("NPR L3 validation requires at least two DUTs with npr capability")

    _, master = npr_devices[0]
    _, slave = npr_devices[1]

    master_cfg = lab_config.devices[npr_devices[0][0]]
    slave_cfg = lab_config.devices[npr_devices[1][0]]
    if master_cfg.w5500_network is not None:
        configure_w5500_static(master, ip=master_cfg.w5500_network.expected_device_ip)
        configure_master_pool_for_npr(
            master,
            ip_start=master_cfg.w5500_network.expected_device_ip,
            ip_size=64,
        )
    if slave_cfg.w5500_network is not None:
        configure_w5500_static(slave, ip=slave_cfg.w5500_network.expected_device_ip)

    if master_config is not None or slave_config is not None:
        cfg: dict[str, object] = {"devices": {}}
        if master_config is not None:
            cfg["devices"]["master"] = master_config
        if slave_config is not None:
            cfg["devices"]["slave"] = slave_config
        apply_hil_config(
            devices={"master": master, "slave": slave},
            config=cfg,
        )

    if master_pre_reboot_setup is not None:
        master_pre_reboot_setup(master)
    if slave_pre_reboot_setup is not None:
        slave_pre_reboot_setup(slave)

    configure_np2(master, role="master", callsign="HILM01", network_id=network_id, modulation_id=24, tx_power_raw=1)
    configure_np2(slave, role="slave", callsign="HILS01", network_id=network_id, modulation_id=24, tx_power_raw=1)
    reboot_both(master, slave)
    ms, ss = wait_for_np2_link_up(master, slave, timeout_s=120.0)
    return master, slave, ms, ss


def reboot_and_assert_no_boot_loop(
    device: object,  # noqa: ANN401
    *,
    sample_window_s: float = 18.0,
    min_uptime_ms: int = 12_000,
) -> dict[str, object]:
    """Reboot one DUT and assert runtime survives without watchdog reboot loop."""

    def _boot_id_hex() -> str:
        nonce = device.control.command("/system/nonce")
        nonce.expect_ok()
        boot_id = nonce.payload.get("boot_id")
        if isinstance(boot_id, (bytes, bytearray)):
            return bytes(boot_id).hex()
        if isinstance(boot_id, dict):
            hex_value = boot_id.get("hex")
            if isinstance(hex_value, str) and hex_value:
                return hex_value
        raise AssertionError(f"/system/nonce has invalid boot_id shape: {nonce.payload}")

    pre_reboot_boot_id = _boot_id_hex()
    device.control.command("/system/reboot", mutating=True).expect_ok()

    reboot_deadline = time.monotonic() + 40.0
    baseline_boot_id: str | None = None
    while time.monotonic() < reboot_deadline:
        try:
            current_boot_id = _boot_id_hex()
        except Exception:  # noqa: BLE001
            time.sleep(0.5)
            continue
        if current_boot_id != pre_reboot_boot_id:
            baseline_boot_id = current_boot_id
            break
        time.sleep(0.5)
    if baseline_boot_id is None:
        raise AssertionError("reboot command did not produce new boot_id within 40s")

    device.wait_for_owned_surface()
    deadline = time.monotonic() + sample_window_s
    first_uptime: int | None = None
    max_uptime = 0
    boot_id_changes = 0
    last_status: dict[str, object] = {}

    while time.monotonic() < deadline:
        response = device.control.command("/system/status")
        response.expect_ok()
        status = response.payload
        uptime_ms = status.get("uptime_ms")
        if not isinstance(uptime_ms, int):
            raise AssertionError(f"/system/status has invalid uptime_ms: {status}")

        if first_uptime is None:
            first_uptime = uptime_ms
        current_boot_id = _boot_id_hex()
        if current_boot_id != baseline_boot_id:
            boot_id_changes += 1
            baseline_boot_id = current_boot_id
        max_uptime = max(max_uptime, uptime_ms)
        last_status = status
        time.sleep(1.0)

    if boot_id_changes > 0:
        raise AssertionError(
            "device rebooted again during post-reboot sample window; "
            f"boot-loop suspected (boot_id_changes={boot_id_changes}, first_uptime_ms={first_uptime}, "
            f"max_uptime_ms={max_uptime}, last_status={last_status})"
        )
    if max_uptime < min_uptime_ms:
        raise AssertionError(
            f"post-reboot uptime stayed too low (max_uptime_ms={max_uptime}, "
            f"min_expected_ms={min_uptime_ms}, last_status={last_status})"
        )
    return last_status
