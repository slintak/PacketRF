"""Shared HIL L3/NPR test helpers.

This module keeps low-level helper functions used by multiple L3 test cases so
test files can stay focused on scenario intent and assertions.
"""

from __future__ import annotations

import ipaddress
import re
import time
from collections.abc import Mapping
from dataclasses import dataclass
from typing import TYPE_CHECKING

from mgmt import coerce_ipv4_u32
from packetrf_hil.routeros import parse_routeros_as_value_rows

if TYPE_CHECKING:
    from packetrf_hil.device import DeviceHarness
    from packetrf_hil.lab_config import LabConfig
    from packetrf_hil.pytest_plugin import MikrotikSshClient

_MAX_TX_POWER_RAW = 5


@dataclass(frozen=True)
class MikrotikInterfaceCounters:
    """Subset of RouterOS interface traffic/error counters."""

    name: str
    rx_packets: int
    tx_packets: int
    rx_bytes: int
    tx_bytes: int
    rx_drops: int
    tx_drops: int
    rx_errors: int
    tx_errors: int


def npr_dual_devices(bootstrapped_entries, lab_config: "LabConfig") -> list[tuple[str, "DeviceHarness"]]:  # noqa: ANN001
    """Return NPR-capable DUTs selected for the current scenario.

    The returned order follows `lab_config.devices` to keep deterministic
    master/slave selection in tests.
    """

    selected: list[tuple[str, "DeviceHarness"]] = []
    for name, cfg in lab_config.devices.items():
        if cfg.capabilities.npr:
            selected.append((name, bootstrapped_entries[name]))
    return selected


def status_connected(payload: dict[str, object]) -> bool:
    """Interpret NPR status payload as connected only when network is valid."""

    return bool(payload.get("connected")) and bool(payload.get("network_valid"))


def safe_tx_power(raw: int) -> int:
    """Validate tx power value against HIL-safe NPR range."""

    if raw < 0 or raw > _MAX_TX_POWER_RAW:
        raise AssertionError(f"tx_power_raw must be in 0..{_MAX_TX_POWER_RAW}, got {raw}")
    return raw


def configure_np2(
    device: "DeviceHarness",
    *,
    role: str,
    callsign: str,
    network_id: int,
    modulation_id: int,
    master_pool: str = "pool1",
    tx_power_raw: int = 1,
    center_frequency_mhz: float = 437.0,
) -> None:
    """Apply deterministic NP2 settings required for L3 link tests.

    Keys are written one by one to make failure diagnostics explicit.
    """

    updates: list[tuple[str, object]] = [
        ("callsign", callsign),
        ("modulation_id", modulation_id),
        ("network_id", network_id),
        ("tx_power_raw", safe_tx_power(tx_power_raw)),
        ("center_frequency_mhz", center_frequency_mhz),
    ]
    if role == "master":
        updates.append(("master_pool", master_pool))
    updates.extend([
        ("role", role),
        ("radio_enabled", True),
    ])
    for key, value in updates:
        response = device.control.command("/interface/np2/set", mutating=True, **{key: value})
        if not response.ok:
            raise AssertionError(
                f"/interface/np2/set rejected key '{key}' value '{value}': "
                f"status={response.status} error={response.error} response_code={response.response_code}"
            )


def reboot_both(master: "DeviceHarness", slave: "DeviceHarness") -> None:
    """Reboot both peers and wait until owned control surface is ready."""

    master.control.command("/system/reboot", mutating=True).expect_ok()
    slave.control.command("/system/reboot", mutating=True).expect_ok()
    master.wait_for_owned_surface()
    slave.wait_for_owned_surface()


def wait_for_np2_link_up(
    master: "DeviceHarness",
    slave: "DeviceHarness",
    *,
    timeout_s: float,
) -> tuple[dict[str, object], dict[str, object]]:
    """Wait until both NP2 peers report connected+network_valid."""

    deadline = time.monotonic() + timeout_s
    last_master: dict[str, object] = {}
    last_slave: dict[str, object] = {}
    while time.monotonic() < deadline:
        ms = master.control.command("/interface/np2/status")
        ss = slave.control.command("/interface/np2/status")
        if not (ms.ok and ss.ok):
            time.sleep(1.0)
            continue
        last_master = ms.payload
        last_slave = ss.payload
        if status_connected(last_master) and status_connected(last_slave):
            return last_master, last_slave
        time.sleep(1.0)
    raise AssertionError(f"NPR link did not reach connected state: master={last_master}, slave={last_slave}")


def mikrotik_ping(
    mikrotik: "MikrotikSshClient",
    *,
    address: str,
    count: int = 3,
    interval_s: float | None = None,
    source_ip: str | None = None,
    interface: str | None = None,
) -> str:
    """Run RouterOS ping with optional interval override and return raw output."""

    parts = [f"/ping address={address}", f"count={count}"]
    if source_ip is not None:
        parts.append(f"src-address={source_ip}")
    if interface is not None:
        parts.append(f"interface={interface}")
    if interval_s is not None:
        # RouterOS accepts values such as 1s, 500ms.
        if interval_s >= 1.0:
            parts.append(f"interval={int(interval_s)}s")
        else:
            parts.append(f"interval={max(1, int(interval_s * 1000))}ms")
    return mikrotik.exec(" ".join(parts))


def mikrotik_set_address_enabled(mikrotik: "MikrotikSshClient", *, cidr: str, enabled: bool) -> None:
    """Enable or disable one RouterOS IPv4 address entry matched by exact CIDR."""

    state = "no" if enabled else "yes"
    mikrotik.exec(f'/ip/address/set [find where address="{cidr}"] disabled={state}')


def mikrotik_count_addresses(mikrotik: "MikrotikSshClient", *, cidr: str, enabled: bool | None = None) -> int:
    """Return count of RouterOS IP address entries matching exact CIDR."""

    where = f'address="{cidr}"'
    if enabled is True:
        where += " and disabled=no"
    elif enabled is False:
        where += " and disabled=yes"
    output = mikrotik.exec(f"/ip/address/print count-only where {where}").strip()
    match = re.search(r"(\d+)", output)
    if match is None:
        raise AssertionError(f"unexpected RouterOS count output for {cidr!r}: {output!r}")
    return int(match.group(1))


def mikrotik_remove_routes_by_comment(mikrotik: "MikrotikSshClient", *, comment: str) -> None:
    """Remove all RouterOS routes with the provided comment tag."""

    mikrotik.exec(f'/ip/route/remove [find where comment="{comment}"]')


def mikrotik_add_static_route(
    mikrotik: "MikrotikSshClient",
    *,
    dst_cidr: str,
    gateway: str,
    comment: str,
    distance: int = 1,
) -> None:
    """Create one RouterOS static route used by NPR transit probes."""

    mikrotik.exec(
        f'/ip/route/add dst-address={dst_cidr} gateway={gateway} '
        f'distance={distance} comment="{comment}"'
    )


def mikrotik_route_exists(mikrotik: "MikrotikSshClient", *, comment: str) -> bool:
    """Return true when at least one route with comment exists."""

    output = mikrotik.exec(f'/ip/route/print count-only where comment="{comment}"').strip()
    match = re.search(r"(\d+)", output)
    if match is None:
        raise AssertionError(f"unexpected RouterOS route count output for comment {comment!r}: {output!r}")
    return int(match.group(1)) > 0


def mikrotik_connected_networks(mikrotik: "MikrotikSshClient") -> list[ipaddress.IPv4Network]:
    """Parse enabled directly-connected MikroTik interface networks from RouterOS."""

    output = mikrotik.exec("/ip/address/print detail without-paging")
    networks: list[ipaddress.IPv4Network] = []
    for line in output.splitlines():
        if "address=" not in line:
            continue
        if "disabled=yes" in line:
            continue
        match = re.search(r"\baddress=(\d+\.\d+\.\d+\.\d+/\d+)\b", line)
        if match is None:
            continue
        cidr = match.group(1)
        iface = ipaddress.IPv4Interface(cidr)
        network = iface.network
        if network not in networks:
            networks.append(network)
    return networks


def mikrotik_interface_for_address_cidr(mikrotik: "MikrotikSshClient", *, cidr: str) -> str | None:
    """Resolve RouterOS interface name owning exact IPv4 address CIDR entry."""

    output = mikrotik.exec(f'/ip/address/print as-value where address="{cidr}"')
    rows = parse_routeros_as_value_rows(output)
    if rows:
        iface = rows[0].get("interface")
        if iface is not None and iface != "":
            return iface

    # Fallback for RouterOS variants that do not emit parse-friendly `as-value`
    # rows for this query shape.
    detail_output = mikrotik.exec(f'/ip/address/print detail without-paging where address="{cidr}"')
    match = re.search(r"\binterface=([^\s]+)\b", detail_output)
    if match is None:
        return None
    return match.group(1)


def mikrotik_interface_counters(mikrotik: "MikrotikSshClient", *, interface: str) -> MikrotikInterfaceCounters:
    """Read RouterOS counters for one interface by name."""

    output = mikrotik.exec(f'/interface/print stats as-value where name="{interface}"')
    rows = parse_routeros_as_value_rows(output)
    row: dict[str, str] | None = rows[0] if rows else None
    if row is None:
        # Fallback for RouterOS variants that print stats in detail form only.
        detail_output = mikrotik.exec(f'/interface/print stats detail without-paging where name="{interface}"')
        match_row = re.search(
            r"\bname=" + re.escape(interface) + r"\b(?P<body>.*)",
            detail_output,
            flags=re.DOTALL,
        )
        if match_row is not None:
            body = match_row.group("body")
            row = {key: value for key, value in re.findall(r'([^\s=]+)=(".*?"|[^\s]+)', body)}
    if row is None:
        # Diagnostics should not fail the parent test when RouterOS counters
        # are unavailable; return zero snapshot and continue.
        return MikrotikInterfaceCounters(
            name=interface,
            rx_packets=0,
            tx_packets=0,
            rx_bytes=0,
            tx_bytes=0,
            rx_drops=0,
            tx_drops=0,
            rx_errors=0,
            tx_errors=0,
        )

    def _counter(key: str) -> int:
        assert row is not None
        raw = row.get(key, "0")
        match = re.search(r"-?\d+", raw)
        return int(match.group(0)) if match is not None else 0

    return MikrotikInterfaceCounters(
        name=interface,
        rx_packets=_counter("rx-packet"),
        tx_packets=_counter("tx-packet"),
        rx_bytes=_counter("rx-byte"),
        tx_bytes=_counter("tx-byte"),
        rx_drops=_counter("rx-drop"),
        tx_drops=_counter("tx-drop"),
        rx_errors=_counter("rx-error"),
        tx_errors=_counter("tx-error"),
    )


def mikrotik_interface_counters_delta(
    before: MikrotikInterfaceCounters,
    after: MikrotikInterfaceCounters,
) -> dict[str, int]:
    """Return packet/byte/error deltas between two snapshots."""

    if before.name != after.name:
        raise AssertionError(f"cannot diff counters for different interfaces: {before.name!r} vs {after.name!r}")
    return {
        "rx_packets": after.rx_packets - before.rx_packets,
        "tx_packets": after.tx_packets - before.tx_packets,
        "rx_bytes": after.rx_bytes - before.rx_bytes,
        "tx_bytes": after.tx_bytes - before.tx_bytes,
        "rx_drops": after.rx_drops - before.rx_drops,
        "tx_drops": after.tx_drops - before.tx_drops,
        "rx_errors": after.rx_errors - before.rx_errors,
        "tx_errors": after.tx_errors - before.tx_errors,
    }


def assert_routeros_ping_success(output: str, *, address: str) -> None:
    """Assert RouterOS ping summary exists and reports acceptable loss."""
    return assert_routeros_ping_with_loss_budget(output, address=address, max_loss_percent=0)


def assert_routeros_ping_with_loss_budget(
    output: str,
    *,
    address: str,
    max_loss_percent: int,
) -> None:
    """Assert RouterOS ping summary exists and packet loss stays within budget."""

    sent_match = re.search(r"\bsent\s*=\s*(\d+)\b", output)
    received_match = re.search(r"\breceived\s*=\s*(\d+)\b", output)
    loss_match = re.search(r"packet-loss\s*=\s*(\d+)%", output)
    if sent_match is None or received_match is None or loss_match is None:
        raise AssertionError(f"missing RouterOS ping summary for {address}\noutput:\n{output}")

    sent = int(sent_match.group(1))
    received = int(received_match.group(1))
    loss = int(loss_match.group(1))
    assert sent > 0, f"invalid RouterOS ping summary for {address}: sent={sent}\noutput:\n{output}"
    assert loss <= max_loss_percent, (
        f"ping to {address} exceeded loss budget: loss={loss}% max={max_loss_percent}% "
        f"(sent={sent}, received={received})\noutput:\n{output}"
    )


def gateway_for_device_ip(device_ip: str) -> str:
    """Return standard /24 gateway (`x.y.z.1`) for provided host address."""

    host = ipaddress.IPv4Address(device_ip)
    network = ipaddress.IPv4Network(f"{host}/24", strict=False)
    return str(network.network_address + 1)


def configure_w5500_static(device: "DeviceHarness", *, ip: str) -> None:
    """Apply baseline et1 static IPv4 config suitable for MikroTik probes."""

    configure_w5500_static_with_gateway(device, ip=ip, gateway=gateway_for_device_ip(ip))


def configure_w5500_static_with_gateway(
    device: "DeviceHarness",
    *,
    ip: str,
    gateway: str,
) -> None:
    """Apply et1 static IPv4 config with explicit gateway value.

    `gateway` may be set to `0.0.0.0` for scenarios that intentionally disable
    et1 default-route usage (for example forced NPR transit return path tests).
    """

    response = device.control.command(
        "/interface/et1/set",
        mutating=True,
        mode="static",
        ip=coerce_ipv4_u32(ip, field_name="et1.ip"),
        subnet_mask=coerce_ipv4_u32("255.255.255.0", field_name="et1.subnet_mask"),
        gateway=coerce_ipv4_u32(gateway, field_name="et1.gateway"),
        dns_active=False,
        # L3 baseline reachability should use standard ARP behavior on et1.
        parp_mode="standard",
    )
    response.expect_ok()


def configure_et1_parp_proxy_route(
    device: "DeviceHarness",
    *,
    parp_pool: str,
    parp_match: str = "out-of-range",
    target_interface: str = "np2",
) -> None:
    """Enable PARP proxy route policy on et1 to steer selected traffic to NPR.

    This is used by NPR L3 transit tests that need explicit et1->np2 routing
    behavior for destination subnets outside master et1 local subnet.
    """

    response = device.control.command(
        "/interface/et1/set",
        mutating=True,
        parp_mode="proxy",
        parp_pool=parp_pool,
        parp_match=parp_match,
        parp_target_interface=target_interface,
    )
    response.expect_ok()


def configure_master_pool_for_npr(
    device: "DeviceHarness",
    *,
    ip_start: str,
    ip_size: int = 64,
) -> None:
    """Configure first IP pool for deterministic NPR master network origin.

    NPR master `network_modem_ip` derives from pool network configuration.
    This helper aligns pool subnet with lab-routable et1 subnet.
    """

    pool_list = device.control.command("/ip/pool/list")
    pool_id = "pool1"
    if pool_list.ok:
        ids: list[str] = []
        for key, value in pool_list.payload.items():
            if isinstance(key, str) and key.endswith(".id") and isinstance(value, str) and value:
                ids.append(value)
        if ids:
            pool_id = sorted(ids)[0]

    subnet_mask = "255.255.255.0"
    gateway = gateway_for_device_ip(ip_start)
    response = device.control.command(
        f"/ip/pool/{pool_id}/set",
        mutating=True,
        enabled=True,
        type="static",
        source_interface="",
        ip_start=coerce_ipv4_u32(ip_start, field_name="pool.ip_start"),
        ip_size=ip_size,
        subnet_mask=coerce_ipv4_u32(subnet_mask, field_name="pool.subnet_mask"),
        gateway_active=True,
        gateway=coerce_ipv4_u32(gateway, field_name="pool.gateway"),
        dns_active=False,
    )
    if not response.ok:
        raise AssertionError(
            f"failed to configure NPR master pool via /ip/pool/{pool_id}/set: "
            f"status={response.status} error={response.error} response_code={response.response_code}"
        )


def configure_static_pool(
    device: "DeviceHarness",
    *,
    pool_id: str,
    ip_start: str,
    ip_size: int,
    subnet_mask: str = "255.255.255.0",
    gateway_active: bool = False,
    gateway: str | None = None,
    dns_active: bool = False,
) -> None:
    """Configure one static pool with deterministic IPv4 parameters."""

    params: dict[str, object] = {
        "enabled": True,
        "type": "static",
        "source_interface": "",
        "ip_start": coerce_ipv4_u32(ip_start, field_name=f"{pool_id}.ip_start"),
        "ip_size": ip_size,
        "subnet_mask": coerce_ipv4_u32(subnet_mask, field_name=f"{pool_id}.subnet_mask"),
        "gateway_active": gateway_active,
        "dns_active": dns_active,
    }
    if gateway is not None:
        params["gateway"] = coerce_ipv4_u32(gateway, field_name=f"{pool_id}.gateway")

    response = device.control.command(f"/ip/pool/{pool_id}/set", mutating=True, **params)
    response.expect_ok()


def apply_device_config(
    device: "DeviceHarness",
    *,
    config: Mapping[str, object],
) -> None:
    """Apply declarative control config to one DUT.

    Supported top-level keys:
    - `interfaces`: mapping `{iface_name: {set-params...}}`
    - `pools`: mapping `{pool_id: {set-params...}}`
    - `dhcps`: mapping `{dhcps_id: {set-params...}}`

    Any command failure raises `AssertionError` with path+params context.
    """

    interfaces_cfg = config.get("interfaces")
    if interfaces_cfg is not None:
        if not isinstance(interfaces_cfg, Mapping):
            raise AssertionError(f"device config 'interfaces' must be mapping, got {type(interfaces_cfg)}")
        for iface_name in sorted(interfaces_cfg):
            params = interfaces_cfg[iface_name]
            if not isinstance(iface_name, str) or not isinstance(params, Mapping):
                raise AssertionError(f"invalid interface config entry: {iface_name!r} -> {params!r}")
            response = device.control.command(
                f"/interface/{iface_name}/set",
                mutating=True,
                **dict(params),
            )
            if not response.ok:
                raise AssertionError(
                    f"failed to apply interface config /interface/{iface_name}/set params={dict(params)}: "
                    f"status={response.status} error={response.error} response_code={response.response_code}"
                )

    pools_cfg = config.get("pools")
    if pools_cfg is not None:
        if not isinstance(pools_cfg, Mapping):
            raise AssertionError(f"device config 'pools' must be mapping, got {type(pools_cfg)}")
        for pool_id in sorted(pools_cfg):
            params = pools_cfg[pool_id]
            if not isinstance(pool_id, str) or not isinstance(params, Mapping):
                raise AssertionError(f"invalid pool config entry: {pool_id!r} -> {params!r}")
            response = device.control.command(
                f"/ip/pool/{pool_id}/set",
                mutating=True,
                **dict(params),
            )
            if not response.ok:
                raise AssertionError(
                    f"failed to apply pool config /ip/pool/{pool_id}/set params={dict(params)}: "
                    f"status={response.status} error={response.error} response_code={response.response_code}"
                )

    dhcps_cfg = config.get("dhcps")
    if dhcps_cfg is not None:
        if not isinstance(dhcps_cfg, Mapping):
            raise AssertionError(f"device config 'dhcps' must be mapping, got {type(dhcps_cfg)}")
        for dhcps_id in sorted(dhcps_cfg):
            params = dhcps_cfg[dhcps_id]
            if not isinstance(dhcps_id, str) or not isinstance(params, Mapping):
                raise AssertionError(f"invalid dhcps config entry: {dhcps_id!r} -> {params!r}")
            response = device.control.command(
                f"/ip/dhcps/{dhcps_id}/set",
                mutating=True,
                **dict(params),
            )
            if not response.ok:
                raise AssertionError(
                    f"failed to apply dhcps config /ip/dhcps/{dhcps_id}/set params={dict(params)}: "
                    f"status={response.status} error={response.error} response_code={response.response_code}"
                )


def apply_mikrotik_config(
    mikrotik: "MikrotikSshClient",
    *,
    config: Mapping[str, object],
) -> None:
    """Apply declarative RouterOS config for HIL tests.

    Supported keys:
    - `addresses`: mapping `{cidr: {"enabled": bool}}`
    - `dhcp_clients`: mapping `{interface: {"enabled": bool, "add_default_route": bool, "use_peer_dns": bool}}`
    - `routes`: mapping with optional `remove_comments: [str]` and
      `add: [{"dst_cidr": str, "gateway": str, "comment": str, "distance": int}]`
    """

    addresses_cfg = config.get("addresses")
    if addresses_cfg is not None:
        if not isinstance(addresses_cfg, Mapping):
            raise AssertionError(f"mikrotik config 'addresses' must be mapping, got {type(addresses_cfg)}")
        for cidr in sorted(addresses_cfg):
            entry = addresses_cfg[cidr]
            if not isinstance(cidr, str) or not isinstance(entry, Mapping):
                raise AssertionError(f"invalid mikrotik address config entry: {cidr!r} -> {entry!r}")
            if "enabled" not in entry or not isinstance(entry["enabled"], bool):
                raise AssertionError(f"mikrotik address entry {cidr!r} requires boolean 'enabled'")
            mikrotik_set_address_enabled(mikrotik, cidr=cidr, enabled=entry["enabled"])

    dhcp_cfg = config.get("dhcp_clients")
    if dhcp_cfg is not None:
        if not isinstance(dhcp_cfg, Mapping):
            raise AssertionError(f"mikrotik config 'dhcp_clients' must be mapping, got {type(dhcp_cfg)}")
        for interface in sorted(dhcp_cfg):
            entry = dhcp_cfg[interface]
            if not isinstance(interface, str) or not isinstance(entry, Mapping):
                raise AssertionError(f"invalid mikrotik dhcp-client config entry: {interface!r} -> {entry!r}")
            enabled = entry.get("enabled")
            if not isinstance(enabled, bool):
                raise AssertionError(f"mikrotik dhcp-client {interface!r} requires boolean 'enabled'")
            add_default_route = entry.get("add_default_route", False)
            use_peer_dns = entry.get("use_peer_dns", False)
            if not isinstance(add_default_route, bool) or not isinstance(use_peer_dns, bool):
                raise AssertionError(
                    f"mikrotik dhcp-client {interface!r} optional keys 'add_default_route'/'use_peer_dns' must be bool"
                )
            mikrotik_set_dhcp_client_enabled(
                mikrotik,
                interface=interface,
                enabled=enabled,
                add_default_route=add_default_route,
                use_peer_dns=use_peer_dns,
            )

    routes_cfg = config.get("routes")
    if routes_cfg is not None:
        if not isinstance(routes_cfg, Mapping):
            raise AssertionError(f"mikrotik config 'routes' must be mapping, got {type(routes_cfg)}")
        remove_comments = routes_cfg.get("remove_comments", [])
        if not isinstance(remove_comments, list):
            raise AssertionError("mikrotik routes.remove_comments must be a list[str]")
        for comment in remove_comments:
            if not isinstance(comment, str) or not comment:
                raise AssertionError(f"invalid route comment in remove_comments: {comment!r}")
            mikrotik_remove_routes_by_comment(mikrotik, comment=comment)

        add_entries = routes_cfg.get("add", [])
        if not isinstance(add_entries, list):
            raise AssertionError("mikrotik routes.add must be a list[dict]")
        for entry in add_entries:
            if not isinstance(entry, Mapping):
                raise AssertionError(f"invalid route add entry: {entry!r}")
            dst_cidr = entry.get("dst_cidr")
            gateway = entry.get("gateway")
            comment = entry.get("comment")
            distance = entry.get("distance", 1)
            if not isinstance(dst_cidr, str) or not isinstance(gateway, str) or not isinstance(comment, str):
                raise AssertionError(f"invalid route add entry fields: {entry!r}")
            if not isinstance(distance, int):
                raise AssertionError(f"invalid route distance type in entry: {entry!r}")
            mikrotik_add_static_route(
                mikrotik,
                dst_cidr=dst_cidr,
                gateway=gateway,
                comment=comment,
                distance=distance,
            )


def apply_hil_config(
    *,
    devices: Mapping[str, "DeviceHarness"] | None = None,
    config: Mapping[str, object],
    mikrotik: "MikrotikSshClient" | None = None,
) -> None:
    """Apply one declarative test state to DUTs and MikroTik.

    Expected shape:
    - `devices`: mapping `{alias: <device-config>}`
    - `mikrotik`: `<mikrotik-config>`
    """

    devices = {} if devices is None else devices
    device_cfg = config.get("devices")
    if device_cfg is not None:
        if not isinstance(device_cfg, Mapping):
            raise AssertionError(f"hil config 'devices' must be mapping, got {type(device_cfg)}")
        for alias in sorted(device_cfg):
            per_device_cfg = device_cfg[alias]
            if not isinstance(alias, str) or not isinstance(per_device_cfg, Mapping):
                raise AssertionError(f"invalid device state entry: {alias!r} -> {per_device_cfg!r}")
            if alias not in devices:
                raise AssertionError(f"hil config references unknown device alias {alias!r}")
            apply_device_config(devices[alias], config=per_device_cfg)

    mikrotik_cfg = config.get("mikrotik")
    if mikrotik_cfg is not None:
        if mikrotik is None:
            raise AssertionError("hil config contains 'mikrotik' section but mikrotik client is not provided")
        if not isinstance(mikrotik_cfg, Mapping):
            raise AssertionError(f"hil config 'mikrotik' must be mapping, got {type(mikrotik_cfg)}")
        apply_mikrotik_config(mikrotik, config=mikrotik_cfg)


def mikrotik_interface_primary_ipv4(mikrotik: "MikrotikSshClient", *, interface: str) -> str | None:
    """Return first enabled IPv4 host address configured on given RouterOS interface."""

    output = mikrotik.exec(f'/ip/address/print detail without-paging where interface="{interface}" and disabled=no')
    for line in output.splitlines():
        match = re.search(r"\baddress=(\d+\.\d+\.\d+\.\d+/\d+)\b", line)
        if match is None:
            continue
        return str(ipaddress.IPv4Interface(match.group(1)).ip)
    return None


def mikrotik_set_dhcp_client_enabled(
    mikrotik: "MikrotikSshClient",
    *,
    interface: str,
    enabled: bool,
    add_default_route: bool = False,
    use_peer_dns: bool = False,
) -> None:
    """Ensure RouterOS DHCP client exists on interface and set enabled state."""

    disabled_value = "no" if enabled else "yes"
    add_default_route_value = "yes" if add_default_route else "no"
    use_peer_dns_value = "yes" if use_peer_dns else "no"
    mikrotik.exec(
        f'/ip/dhcp-client/set [find where interface="{interface}"] '
        f'disabled={disabled_value} add-default-route={add_default_route_value} '
        f'use-peer-dns={use_peer_dns_value}'
    )
    count_output = mikrotik.exec(
        f'/ip/dhcp-client/print count-only where interface="{interface}"'
    ).strip()
    count_match = re.search(r"(\d+)", count_output)
    count = int(count_match.group(1)) if count_match is not None else 0
    if count > 0:
        return
    mikrotik.exec(
        f'/ip/dhcp-client/add interface={interface} disabled={disabled_value} '
        f'add-default-route={add_default_route_value} '
        f'use-peer-dns={use_peer_dns_value}'
    )


def mikrotik_wait_dhcp_client_ip(
    mikrotik: "MikrotikSshClient",
    *,
    interface: str,
    timeout_s: float = 40.0,
) -> str:
    """Wait until RouterOS DHCP client on interface is bound and has IPv4 address."""

    deadline = time.monotonic() + timeout_s
    last_output = ""
    while time.monotonic() < deadline:
        output = mikrotik.exec(f'/ip/dhcp-client/print detail without-paging where interface="{interface}"')
        last_output = output
        bound = ("status=bound" in output) or ("bound=yes" in output)
        address_match = re.search(r"\baddress=(\d+\.\d+\.\d+\.\d+)\b", output)
        if bound and address_match is not None:
            return address_match.group(1)
        # trigger renew if client exists but is not yet bound
        mikrotik.exec(f'/ip/dhcp-client/renew [find where interface="{interface}"]')
        time.sleep(1.0)
    raise AssertionError(
        f"RouterOS DHCP client on {interface} did not bind within {timeout_s}s; "
        f"last output:\n{last_output}"
    )


def ip_u32_from_status(status: dict[str, object], key: str) -> int:
    """Read required IPv4-u32 field from status payload with strict validation."""

    value = status.get(key)
    if not isinstance(value, int) or value <= 0:
        raise AssertionError(f"missing/invalid {key} in np2 status: {status}")
    return value


def capture_l3_diag_snapshot(device: "DeviceHarness") -> dict[str, dict[str, object]]:
    """Capture best-effort L3-relevant diagnostics from one DUT."""

    targets = {
        "et1_status": "/interface/et1/status",
        "et1_counters": "/interface/et1/counters",
        "et1_parp": "/interface/et1/parp",
        "np2_status": "/interface/np2/status",
        "np2_counters": "/interface/np2/counters",
        "np2_neighbors": "/interface/np2/neighbors",
    }
    snapshot: dict[str, dict[str, object]] = {}
    for key, path in targets.items():
        response = device.control.command(path)
        if response.ok and isinstance(response.payload, dict):
            snapshot[key] = response.payload
        else:
            snapshot[key] = {
                "_status": response.status,
                "_error": response.error,
                "_response_code": response.response_code,
            }
    return snapshot


def numeric_delta(before: dict[str, object], after: dict[str, object]) -> dict[str, int]:
    """Compute top-level deltas for numeric keys present in both dicts."""

    delta: dict[str, int] = {}
    for key, before_value in before.items():
        after_value = after.get(key)
        if isinstance(before_value, (int, float)) and isinstance(after_value, (int, float)):
            value = int(after_value - before_value)
            if value != 0:
                delta[key] = value
    return delta
