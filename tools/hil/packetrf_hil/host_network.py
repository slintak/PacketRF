from __future__ import annotations

import subprocess
import time
from typing import NamedTuple


def ensure_host_interface_address(host_interface: str, host_ip: str) -> None:
    """Bring host interface up and assign the expected IPv4 address."""

    up = subprocess.run(
        ["ip", "link", "set", host_interface, "up"],
        check=False,
        capture_output=True,
        text=True,
        timeout=10.0,
    )
    if up.returncode != 0:
        raise RuntimeError(f"failed to bring interface up: {up.stderr.strip()}")

    set_ip = subprocess.run(
        ["ip", "-4", "addr", "replace", f"{host_ip}/24", "dev", host_interface],
        check=False,
        capture_output=True,
        text=True,
        timeout=10.0,
    )
    if set_ip.returncode != 0:
        raise RuntimeError(f"failed to configure host ip: {set_ip.stderr.strip()}")


class RouteProbe(NamedTuple):
    source_ip: str | None
    device: str | None
    raw_output: str


class InterfaceIpv4Probe(NamedTuple):
    exists: bool
    ipv4_addresses: tuple[str, ...]
    raw_output: str


def probe_interface_ipv4(host_interface: str) -> InterfaceIpv4Probe:
    """Inspect host interface existence and global IPv4 addresses."""

    addr = subprocess.run(
        ["ip", "-4", "-o", "addr", "show", "dev", host_interface, "scope", "global"],
        check=False,
        capture_output=True,
        text=True,
        timeout=10.0,
    )
    raw = (addr.stdout or addr.stderr or "").strip()
    if addr.returncode != 0:
        if "does not exist" in raw.lower() or "cannot find device" in raw.lower():
            return InterfaceIpv4Probe(exists=False, ipv4_addresses=(), raw_output=raw)
        return InterfaceIpv4Probe(exists=True, ipv4_addresses=(), raw_output=raw)

    addresses: list[str] = []
    for line in addr.stdout.splitlines():
        tokens = line.split()
        for index, token in enumerate(tokens):
            if token == "inet" and index + 1 < len(tokens):
                ip_cidr = tokens[index + 1]
                addresses.append(ip_cidr.split("/", 1)[0])
                break
    return InterfaceIpv4Probe(exists=True, ipv4_addresses=tuple(addresses), raw_output=raw)


def wait_for_interface_ipv4(
    host_interface: str,
    *,
    expected_ip: str | None = None,
    timeout_s: float = 45.0,
) -> InterfaceIpv4Probe:
    """Wait until interface exists and has global IPv4 (optionally specific source IP)."""

    deadline = time.monotonic() + timeout_s
    last = InterfaceIpv4Probe(exists=False, ipv4_addresses=(), raw_output="")
    while time.monotonic() < deadline:
        last = probe_interface_ipv4(host_interface)
        if not last.exists:
            time.sleep(0.25)
            continue
        if not last.ipv4_addresses:
            time.sleep(0.25)
            continue
        if expected_ip is not None and expected_ip not in last.ipv4_addresses:
            time.sleep(0.25)
            continue
        return last
    details = last.raw_output or "no address information"
    if expected_ip is not None:
        raise RuntimeError(
            f"interface {host_interface} is not ready with IPv4 {expected_ip}: {details}"
        )
    raise RuntimeError(f"interface {host_interface} has no global IPv4 address: {details}")


def probe_route_ipv4(target_ip: str, *, host_interface: str | None = None) -> RouteProbe:
    """Inspect host route resolution for IPv4 destination and return source/device details."""

    cmd = ["ip", "-4", "route", "get", target_ip]
    if host_interface:
        cmd.extend(["oif", host_interface])
    route = subprocess.run(
        cmd,
        check=False,
        capture_output=True,
        text=True,
        timeout=10.0,
    )
    raw = (route.stdout or route.stderr or "").strip()
    if route.returncode != 0:
        return RouteProbe(source_ip=None, device=None, raw_output=raw)
    tokens = route.stdout.split()
    source_ip: str | None = None
    device: str | None = None
    for index, token in enumerate(tokens):
        if token == "src" and index + 1 < len(tokens):
            source_ip = tokens[index + 1]
        if token == "dev" and index + 1 < len(tokens):
            device = tokens[index + 1]
    return RouteProbe(source_ip=source_ip, device=device, raw_output=raw)


def wait_for_route_ipv4(
    target_ip: str,
    *,
    host_interface: str | None = None,
    expected_source_ip: str | None = None,
    timeout_s: float = 45.0,
) -> RouteProbe:
    """Wait until host route to target resolves via expected interface/source IPv4."""

    deadline = time.monotonic() + timeout_s
    last = RouteProbe(source_ip=None, device=None, raw_output="")
    while time.monotonic() < deadline:
        last = probe_route_ipv4(target_ip, host_interface=host_interface)
        if last.device is None:
            time.sleep(0.25)
            continue
        if host_interface is not None and last.device != host_interface:
            time.sleep(0.25)
            continue
        if expected_source_ip is not None and last.source_ip != expected_source_ip:
            time.sleep(0.25)
            continue
        return last
    details = last.raw_output or "no route information"
    if host_interface and expected_source_ip:
        raise RuntimeError(
            f"route to {target_ip} is not ready via {host_interface} with source {expected_source_ip}: {details}"
        )
    if host_interface:
        raise RuntimeError(f"route to {target_ip} is not ready via {host_interface}: {details}")
    raise RuntimeError(f"route to {target_ip} is not ready: {details}")
