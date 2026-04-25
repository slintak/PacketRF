from __future__ import annotations

import pytest
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from mgmt import cbor_codec
from mgmt import protocol
from mgmt.constants import CONTENT_FORMAT_CBOR, CONTENT_FORMAT_COSE_SIGN1
from mgmt.messages import DeviceRequest

from packetrf_hil.control import HilControlClient

pytestmark = [pytest.mark.hil, pytest.mark.owned, pytest.mark.security, pytest.mark.usefixtures("dut_name")]


@pytest.fixture()
def unauth_control(lab_config, dut_name, artifact_manager, request):
    config = lab_config.get_device(dut_name)
    client = HilControlClient(
        config.control.uri,
        timeout_s=lab_config.timeouts.request_s,
        transcript_path=artifact_manager.test_path(request.node.nodeid, "serial-unauth.json"),
    )
    yield client
    client.close()


def _first_pool_id(control_client) -> str:
    response = control_client.command("/ip/pool/list")
    response.expect_ok()
    items = response.payload.get("items")
    assert isinstance(items, list)
    assert items
    first = items[0]
    assert isinstance(first, dict)
    pool_id = first.get("id")
    assert isinstance(pool_id, str)
    return pool_id


def _first_dhcps_id(control_client) -> str:
    response = control_client.command("/ip/dhcps/list")
    response.expect_ok()
    items = response.payload.get("items")
    assert isinstance(items, list)
    assert items
    first = items[0]
    assert isinstance(first, dict)
    server_id = first.get("id")
    assert isinstance(server_id, str)
    return server_id


def _restore_usb_dhcp_defaults(device) -> None:
    """Restore shared USB DHCP state so later tests do not inherit disabled pool/server."""

    pool_id = _first_pool_id(device.control)
    server_id = _first_dhcps_id(device.control)
    _command_with_recovery_retry(
        device,
        f"/ip/pool/{pool_id}/set",
        mutating=True,
        enabled=True,
    ).expect_ok()
    _command_with_recovery_retry(
        device,
        f"/ip/dhcps/{server_id}/set",
        mutating=True,
        enabled=True,
    ).expect_ok()


def _is_transient_serial_error(exc: Exception) -> bool:
    text = str(exc).lower()
    return (
        "input/output error" in text
        or "no such device" in text
        or "errno 19" in text
        or "/dev/serial/" in text
        or "serial response timed out" in text
        or "serial write timed out" in text
        or "sequence mismatch" in text
    )


def _command_with_recovery_retry(device, path: str, /, *, mutating: bool | None = None, **params):
    last_error: Exception | None = None
    for _ in range(3):
        try:
            return device.control.command(path, mutating=mutating, **params)
        except Exception as exc:  # noqa: BLE001
            if not _is_transient_serial_error(exc):
                raise
            last_error = exc
            device.wait_for_owned_surface()
    if last_error is not None:
        raise last_error
    raise RuntimeError("retry helper reached unexpected state")


def _decode_wire_error(session, raw_response) -> str | None:
    payload = raw_response.payload
    if session.cose.is_cose_content_format(raw_response.content_format):
        payload = session.cose.verify_embedded(raw_response.payload).payload
    decoded = cbor_codec.decode_unsigned_map(payload) if payload else {}
    error_code = decoded.get(protocol.RESPONSE_ERROR_CODE)
    if isinstance(error_code, int):
        return protocol.error_code_name(error_code)
    error_detail = decoded.get(protocol.RESPONSE_ERROR_DETAIL)
    if isinstance(error_detail, str):
        return error_detail
    return None


def test_write_requires_admin_key(bootstrapped_device, unauth_control):
    """Verify mutating config write is rejected without a valid admin signing key."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    denied = unauth_control.command(f"/ip/pool/{pool_id}/set", mutating=True, enabled=False)
    assert not denied.ok
    assert denied.error in {"unauthorized", "invalid_request"}


def test_write_config_with_admin_key(bootstrapped_device):
    """Verify happy-path admin writes for pool and DHCP server config and read back typed values."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    server_id = _first_dhcps_id(bootstrapped_device.control)

    try:
        set_pool = _command_with_recovery_retry(
            bootstrapped_device,
            f"/ip/pool/{pool_id}/set",
            mutating=True,
            enabled=False,
            max_allocations=16,
        )
        set_pool.expect_ok()

        set_dhcps = _command_with_recovery_retry(
            bootstrapped_device,
            f"/ip/dhcps/{server_id}/set",
            mutating=True,
            enabled=False,
            lease_time_s=120,
        )
        set_dhcps.expect_ok()

        pool_cfg = bootstrapped_device.control.command(f"/ip/pool/{pool_id}/config")
        pool_cfg.expect_ok()
        assert isinstance(pool_cfg.payload.get("enabled"), bool)
        assert isinstance(pool_cfg.payload.get("max_allocations"), int)

        dhcps_cfg = bootstrapped_device.control.command(f"/ip/dhcps/{server_id}/config")
        dhcps_cfg.expect_ok()
        assert isinstance(dhcps_cfg.payload.get("enabled"), bool)
        assert isinstance(dhcps_cfg.payload.get("lease_time_s"), int)
    finally:
        _restore_usb_dhcp_defaults(bootstrapped_device)


def test_config_persists_after_reboot(bootstrapped_device):
    """Verify config written in owned mode survives reboot and remains readable with same typed values."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    try:
        set_pool = _command_with_recovery_retry(
            bootstrapped_device,
            f"/ip/pool/{pool_id}/set",
            mutating=True,
            enabled=False,
        )
        set_pool.expect_ok()

        before = bootstrapped_device.control.command(f"/ip/pool/{pool_id}/config")
        before.expect_ok()
        assert before.payload.get("enabled") is False

        reboot = bootstrapped_device.control.command("/system/reboot", mutating=True)
        reboot.expect_ok()
        bootstrapped_device.wait_for_owned_surface()

        after = bootstrapped_device.control.command(f"/ip/pool/{pool_id}/config")
        after.expect_ok()
        assert after.payload.get("enabled") is False
    finally:
        _restore_usb_dhcp_defaults(bootstrapped_device)


def test_write_invalid_key_rejected(bootstrapped_device):
    """Verify write request with unknown config key returns invalid-request style error."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    response = bootstrapped_device.control.command(
        f"/ip/pool/{pool_id}/set",
        mutating=True,
        key_that_does_not_exist=1,
    )
    assert not response.ok
    assert response.error == "invalid_request"


def test_write_to_read_only_endpoint_rejected(bootstrapped_device):
    """Verify mutating write attempt against read-only endpoint is rejected."""

    response = bootstrapped_device.control.command("/system/status", mutating=True, force=True)
    assert not response.ok
    assert response.error == "invalid_request"


def test_write_invalid_type_rejected(bootstrapped_device):
    """Verify type mismatch in mutating payload is rejected by firmware validation."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    response = bootstrapped_device.control.command(
        f"/ip/pool/{pool_id}/set",
        mutating=True,
        max_allocations="not-an-int",
    )
    assert not response.ok
    assert response.error == "invalid_request"


def test_too_large_mutating_request_rejected(bootstrapped_device):
    """Verify oversized mutating request does not pass silently (must fail transport or firmware validation)."""

    server_id = _first_dhcps_id(bootstrapped_device.control)
    too_long = "x" * 5000
    try:
        response = bootstrapped_device.control.command(
            f"/ip/dhcps/{server_id}/set",
            mutating=True,
            domain_name=too_long,
        )
    except Exception:  # noqa: BLE001
        return
    assert not response.ok


def test_stale_nonce_write_rejected(bootstrapped_device):
    """Verify replay protection by sending signed write with stale nonce and expecting nonce_stale error."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    request = DeviceRequest(
        command="ip",
        path=f"/ip/pool/{pool_id}/set",
        args={"enabled": False},
        mutating=True,
    )
    session = bootstrapped_device.control._client._session  # noqa: SLF001
    admin_key = session._resolve_admin_key()  # noqa: SLF001
    assert admin_key is not None
    signed = session.cose.sign1(
        request.payload_bytes(),
        admin_key,
        CONTENT_FORMAT_CBOR,
        nonce=b"\x00" * 12,
    )
    raw = session.transport.send(
        payload=signed,
        content_format=CONTENT_FORMAT_COSE_SIGN1,
        timeout_s=session.timeout_s,
    )
    assert _decode_wire_error(session, raw) == "nonce_stale"


def test_unknown_kid_write_rejected(bootstrapped_device, lab_config, dut_name, artifact_manager, request):
    """Verify signed write with non-enrolled key id is rejected as unauthorized/invalid request."""

    config = lab_config.get_device(dut_name)
    unknown_key = Ed25519PrivateKey.generate()
    client = HilControlClient(
        config.control.uri,
        timeout_s=lab_config.timeouts.request_s,
        transcript_path=artifact_manager.test_path(request.node.nodeid, "serial-unknown-kid.json"),
        admin_private_key=unknown_key,
    )
    try:
        pool_id = _first_pool_id(bootstrapped_device.control)
        denied = client.command(f"/ip/pool/{pool_id}/set", mutating=True, enabled=False)
        assert not denied.ok
        assert denied.error in {"unauthorized", "invalid_request"}
    finally:
        client.close()


def test_bad_signature_write_rejected(bootstrapped_device):
    """Verify tampered signed mutating request is rejected by signature validation."""

    pool_id = _first_pool_id(bootstrapped_device.control)
    request = DeviceRequest(
        command="ip",
        path=f"/ip/pool/{pool_id}/set",
        args={"enabled": False},
        mutating=True,
    )
    session = bootstrapped_device.control._client._session  # noqa: SLF001
    admin_key = session._resolve_admin_key()  # noqa: SLF001
    assert admin_key is not None
    signed = bytearray(
        session.cose.sign1(
            request.payload_bytes(),
            admin_key,
            CONTENT_FORMAT_CBOR,
            nonce=None,
        )
    )
    assert len(signed) > 16
    signed[-8] ^= 0x01
    raw = session.transport.send(
        payload=bytes(signed),
        content_format=CONTENT_FORMAT_COSE_SIGN1,
        timeout_s=session.timeout_s,
    )
    assert _decode_wire_error(session, raw) in {"unauthorized", "invalid_request"}


def test_npr_key_cannot_write_admin_config(bootstrapped_device, lab_config, dut_name, artifact_manager, request):
    """Verify trusted NPR peer key without admin flag cannot perform admin-only config writes."""

    user_key = Ed25519PrivateKey.generate()
    user_public = user_key.public_key().public_bytes_raw()
    add = bootstrapped_device.control.command(
        "/crypto/keys/add",
        mutating=True,
        public_key=user_public,
        trusted=True,
        admin=False,
        npr_peer=True,
    )
    add.expect_ok()
    key_id = add.payload.get("key_id")
    assert isinstance(key_id, (bytes, bytearray))

    config = lab_config.get_device(dut_name)
    npr_client = HilControlClient(
        config.control.uri,
        timeout_s=lab_config.timeouts.request_s,
        transcript_path=artifact_manager.test_path(request.node.nodeid, "serial-npr-key.json"),
        admin_private_key=user_key,
    )
    try:
        pool_id = _first_pool_id(bootstrapped_device.control)
        denied = npr_client.command(f"/ip/pool/{pool_id}/set", mutating=True, enabled=False)
        assert not denied.ok
        assert denied.error in {"unauthorized", "invalid_request"}
    finally:
        npr_client.close()
        remove = bootstrapped_device.control.command("/crypto/keys/remove", mutating=True, key_id=bytes(key_id))
        remove.expect_ok()


def test_reboot_command_restarts_device(bootstrapped_device):
    """Verify signed reboot command is accepted and device returns back to owned-ready surface."""

    reboot = bootstrapped_device.control.command("/system/reboot", mutating=True)
    reboot.expect_ok()
    bootstrapped_device.wait_for_owned_surface()
