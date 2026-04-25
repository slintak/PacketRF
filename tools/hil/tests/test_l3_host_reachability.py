"""Host-side local interface L3 reachability tests."""

from __future__ import annotations

import subprocess

import pytest

from packetrf_hil.host_network import (
    ensure_host_interface_address,
    wait_for_interface_ipv4,
    wait_for_route_ipv4,
)

pytestmark = [pytest.mark.hil]


@pytest.mark.owned
@pytest.mark.network
@pytest.mark.usefixtures("dut_name")
@pytest.mark.parametrize(
    ("iface", "cfg_name"),
    [
        ("us0", "usb_network"),
        ("et1", "w5500_network"),
    ],
)
def test_host_can_ping_local_interface_endpoints(bootstrapped_device, ensure_usb_dhcp_ready, iface: str, cfg_name: str):  # noqa: ARG001
    """Verify host-to-DUT ICMP reachability for local interface endpoints."""

    config = bootstrapped_device.config
    network_cfg = getattr(config, cfg_name)
    if network_cfg is None:
        pytest.skip(f"{cfg_name} is not configured")
    if iface == "et1" and not config.capabilities.w5500:
        pytest.skip("W5500 capability is disabled for this DUT")

    iface_config = bootstrapped_device.control.command(f"/interface/{iface}/config")
    if not iface_config.ok:
        pytest.skip(f"{iface} config endpoint is not available")
    if iface_config.payload.get("connected") is False:
        pytest.skip(f"{iface} is not connected")

    if network_cfg.manage_host_ip:
        if network_cfg.host_interface is None or network_cfg.expected_host_ip is None:
            pytest.skip(f"{cfg_name}.manage_host_ip=true requires host_interface and expected_host_ip")
        try:
            ensure_host_interface_address(network_cfg.host_interface, network_cfg.expected_host_ip)
        except RuntimeError as exc:
            pytest.skip(str(exc))

    if network_cfg.host_interface:
        try:
            wait_for_interface_ipv4(
                network_cfg.host_interface,
                expected_ip=network_cfg.expected_host_ip,
                timeout_s=45.0,
            )
            wait_for_route_ipv4(
                network_cfg.expected_device_ip,
                host_interface=network_cfg.host_interface,
                expected_source_ip=network_cfg.expected_host_ip,
                timeout_s=45.0,
            )
        except RuntimeError as exc:
            pytest.skip(str(exc))

    cmd = ["ping", "-c", "2", "-W", "1"]
    if network_cfg.expected_host_ip:
        cmd.extend(["-I", network_cfg.expected_host_ip])
    elif network_cfg.host_interface:
        cmd.extend(["-I", network_cfg.host_interface])
    cmd.append(network_cfg.expected_device_ip)
    completed = subprocess.run(cmd, check=False, capture_output=True, text=True, timeout=20.0)
    assert completed.returncode == 0, f"ping failed\nstdout:\n{completed.stdout}\nstderr:\n{completed.stderr}"
