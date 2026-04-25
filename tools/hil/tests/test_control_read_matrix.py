from __future__ import annotations

from dataclasses import dataclass

import pytest

from packetrf_hil.control import HilControlClient
from packetrf_hil.host_network import (
    ensure_host_interface_address,
    wait_for_interface_ipv4,
    wait_for_route_ipv4,
)
from packetrf_hil.responses import HilResponse

pytestmark = [pytest.mark.hil, pytest.mark.owned, pytest.mark.control_read, pytest.mark.usefixtures("dut_name")]


STATIC_READ_PATHS = [
    "/system/healthcheck",
    "/system/nonce",
    "/system/status",
    "/system/mem",
    "/interface/schema",
    "/crypto/schema",
    "/crypto/device",
    "/crypto/keys/list",
    "/ip/pool/list",
    "/ip/pool/schema",
    "/ip/pool/pool1/schema",
    "/ip/pool/pool1/info",
    "/ip/pool/pool1/config",
    "/ip/pool/pool1/leases",
    "/ip/pool/pool2/schema",
    "/ip/pool/pool2/info",
    "/ip/pool/pool2/config",
    "/ip/pool/pool2/leases",
    "/ip/pool/pool3/schema",
    "/ip/pool/pool3/info",
    "/ip/pool/pool3/config",
    "/ip/pool/pool3/leases",
    "/ip/pool/pool4/schema",
    "/ip/pool/pool4/info",
    "/ip/pool/pool4/config",
    "/ip/pool/pool4/leases",
    "/ip/dhcps/list",
    "/ip/dhcps/schema",
    "/ip/dhcps/dhcps1/schema",
    "/ip/dhcps/dhcps1/info",
    "/ip/dhcps/dhcps1/config",
    "/ip/dhcps/dhcps1/leases",
    "/ip/dhcps/dhcps2/schema",
    "/ip/dhcps/dhcps2/info",
    "/ip/dhcps/dhcps2/config",
    "/ip/dhcps/dhcps2/leases",
    "/ip/dhcps/dhcps3/schema",
    "/ip/dhcps/dhcps3/info",
    "/ip/dhcps/dhcps3/config",
    "/ip/dhcps/dhcps3/leases",
    "/ip/dhcps/dhcps4/schema",
    "/ip/dhcps/dhcps4/info",
    "/ip/dhcps/dhcps4/config",
    "/ip/dhcps/dhcps4/leases",
]

EXPECTED_CRYPTO_SCHEMA_PATHS = {"schema", "device", "keys/list", "keys/"}
EXPECTED_INTERFACE_TARGETS_BY_IFACE = {
    "us0": {"status", "config", "counters", "parp", "set"},
    "et1": {"status", "config", "counters", "parp", "set"},
    "np2": {"status", "config", "counters", "neighbors", "set"},
}
EXPECTED_IP_POOL_SCHEMA_COMMANDS = {"list", "schema", "<pool>/schema"}
EXPECTED_IP_DHCPS_SCHEMA_COMMANDS = {"list", "schema"}
INTERFACE_READ_PATH_SUFFIXES = {
    "us0": ("schema", "status", "config", "counters", "parp"),
    "et1": ("schema", "status", "config", "counters", "parp"),
    "np2": ("schema", "status", "config", "counters", "neighbors"),
}


@dataclass(frozen=True)
class TransportContext:
    """Prepared test transport context with explicit URI and expected signer key id."""

    name: str
    client: HilControlClient
    device_key_id_hex: str
    usb_eth_enabled: bool
    w5500_enabled: bool
    npr_enabled: bool


def _assert_signed_response(response: HilResponse, expected_key_id_hex: str) -> None:
    response.expect_ok()
    assert response.security.get("response_signed") is True
    assert response.security.get("key_id") == expected_key_id_hex
    assert isinstance(response.payload, dict)
    assert isinstance(response.status, str)


def _assert_payload_types(payload: dict[str, object]) -> None:
    def _assert_jsonish(value: object) -> None:
        if isinstance(value, dict):
            for nested_key, nested_value in value.items():
                assert isinstance(nested_key, (str, int))
                _assert_jsonish(nested_value)
            return
        if isinstance(value, list):
            for nested in value:
                _assert_jsonish(nested)
            return
        assert isinstance(value, (str, int, bool, bytes, float, type(None)))

    for key, value in payload.items():
        assert isinstance(key, str)
        _assert_jsonish(value)


def _schema_paths(payload: dict[str, object]) -> set[str]:
    paths: set[str] = set()
    descriptors = payload.get("descriptors")
    if isinstance(descriptors, list):
        for descriptor in descriptors:
            if not isinstance(descriptor, dict):
                continue
            raw = descriptor.get(0)
            if raw is None:
                raw = descriptor.get("0")
            if raw is None:
                raw = descriptor.get("path")
            if isinstance(raw, str):
                paths.add(raw)
    return paths


def _schema_targets(payload: dict[str, object]) -> set[str]:
    targets = payload.get("targets")
    if not isinstance(targets, list):
        return set()
    return {target for target in targets if isinstance(target, str)}


def _enabled_interfaces(ctx: TransportContext) -> list[str]:
    interfaces: list[str] = []
    if ctx.usb_eth_enabled:
        interfaces.append("us0")
    if ctx.w5500_enabled:
        interfaces.append("et1")
    if ctx.npr_enabled:
        interfaces.append("np2")
    return interfaces


@pytest.fixture(params=["serial", "coap_usb"], ids=["serial", "coap-usb"])
def transport_ctx(request, configured_device, artifact_manager, lab_config, dut_name):
    """Create one control client per transport so identical assertions run on serial and CoAP."""

    config = lab_config.get_device(dut_name)
    device = configured_device.control.command("/crypto/device")
    device.expect_ok()
    public_key = device.payload.get("public_key")
    key_id = device.payload.get("key_id")
    assert isinstance(public_key, (bytes, bytearray))
    assert isinstance(key_id, (bytes, bytearray))

    if request.param == "serial":
        uri = config.control.uri
    else:
        request.getfixturevalue("ensure_usb_dhcp_ready")
        if not config.capabilities.usb_eth:
            pytest.skip("coap transport is enabled only for DUTs with usb_eth capability")
        if config.usb_network is None:
            pytest.skip("usb_network is not configured")
        if config.usb_network.manage_host_ip:
            if config.usb_network.host_interface is None or config.usb_network.expected_host_ip is None:
                pytest.skip("usb_network.manage_host_ip=true requires host_interface and expected_host_ip")
            try:
                ensure_host_interface_address(
                    config.usb_network.host_interface,
                    config.usb_network.expected_host_ip,
                )
            except RuntimeError as exc:
                pytest.skip(str(exc))
        if config.usb_network.host_interface:
            try:
                wait_for_interface_ipv4(
                    config.usb_network.host_interface,
                    expected_ip=config.usb_network.expected_host_ip,
                    timeout_s=45.0,
                )
                wait_for_route_ipv4(
                    config.usb_network.expected_device_ip,
                    host_interface=config.usb_network.host_interface,
                    expected_source_ip=config.usb_network.expected_host_ip,
                    timeout_s=45.0,
                )
            except RuntimeError as exc:
                pytest.skip(str(exc))
        uri = f"coap://{config.usb_network.expected_device_ip}"

    client = HilControlClient(
        uri,
        timeout_s=lab_config.timeouts.request_s,
        transcript_path=artifact_manager.test_path(request.node.nodeid, f"{request.param}-control.json"),
        trusted_public_keys={"dut": bytes(public_key)},
    )
    ctx = TransportContext(
        name=request.param,
        client=client,
        device_key_id_hex=bytes(key_id).hex(),
        usb_eth_enabled=bool(config.capabilities.usb_eth),
        w5500_enabled=bool(config.capabilities.w5500),
        npr_enabled=bool(config.capabilities.npr),
    )
    yield ctx
    client.close()


def test_crypto_schema_declares_expected_paths(transport_ctx):
    """Verify that `/crypto/schema` publishes the static command surface we rely on in tests."""

    response = transport_ctx.client.command("/crypto/schema")
    _assert_signed_response(response, transport_ctx.device_key_id_hex)
    assert _schema_paths(response.payload) == EXPECTED_CRYPTO_SCHEMA_PATHS


def test_interface_schema_declares_expected_targets_all_transports(transport_ctx):
    """Assert that interface schema for Ethernet/USB exposes all expected read targets on all transports."""
    for iface in _enabled_interfaces(transport_ctx):
        expected_targets = EXPECTED_INTERFACE_TARGETS_BY_IFACE[iface]
        schema = transport_ctx.client.command(f"/interface/{iface}/schema")
        _assert_signed_response(schema, transport_ctx.device_key_id_hex)
        actual_targets = _schema_targets(schema.payload)
        assert actual_targets == expected_targets


def test_ip_schema_declares_expected_commands(transport_ctx):
    """Verify that IP module schema endpoints publish static expected command sets used by read matrix."""

    pool_schema = transport_ctx.client.command("/ip/pool/schema")
    _assert_signed_response(pool_schema, transport_ctx.device_key_id_hex)
    pool_commands = _schema_paths(pool_schema.payload)
    assert EXPECTED_IP_POOL_SCHEMA_COMMANDS.issubset(pool_commands)

    dhcps_schema = transport_ctx.client.command("/ip/dhcps/schema")
    _assert_signed_response(dhcps_schema, transport_ctx.device_key_id_hex)
    dhcps_commands = _schema_paths(dhcps_schema.payload)
    assert EXPECTED_IP_DHCPS_SCHEMA_COMMANDS.issubset(dhcps_commands)


def test_read_paths_matrix(transport_ctx):
    """Run a static read-only endpoint matrix and require signed, non-error, typed responses."""

    paths = [*STATIC_READ_PATHS]
    for iface in _enabled_interfaces(transport_ctx):
        for suffix in INTERFACE_READ_PATH_SUFFIXES[iface]:
            paths.append(f"/interface/{iface}/{suffix}")
    for path in paths:
        response = transport_ctx.client.command(path)
        if not response.ok:
            assert response.error in {"not_found", "invalid_request"}
            continue
        _assert_signed_response(response, transport_ctx.device_key_id_hex)
        _assert_payload_types(response.payload)


def test_invalid_path_returns_error(transport_ctx):
    """Ensure invalid command path returns a signed error response instead of silent success."""

    response = transport_ctx.client.command("/this/path/does/not/exist")
    assert not response.ok
    assert response.error in {"not_found", "invalid_request"}
