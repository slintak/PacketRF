import pytest
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

pytestmark = [pytest.mark.hil, pytest.mark.bootstrap, pytest.mark.bootstrap_surface, pytest.mark.usefixtures("dut_name")]


def test_bootstrap_surface_healthcheck(provisioned_device, uart_log_capture):
    """Check that fresh provisioned device answers healthcheck before bootstrap ownership is installed."""

    response = provisioned_device.control.command("/system/healthcheck")
    response.expect_ok()


def test_bootstrap_surface_nonce(provisioned_device):
    """Check bootstrap-mode nonce endpoint presence and minimal payload shape."""

    response = provisioned_device.control.command("/system/nonce")
    response.expect_ok()
    assert "nonce" in response.payload


def test_bootstrap_surface_crypto_schema_has_bootstrap_install(provisioned_device):
    """Ensure bootstrap schema advertises `/crypto/bootstrap/install` while device is unowned."""

    response = provisioned_device.control.command("/crypto/schema")
    response.expect_ok()
    schema_paths = {
        value
        for key, value in response.payload.items()
        if key.endswith(".path") and isinstance(value, str)
    }
    descriptors = response.payload.get("descriptors")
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
                schema_paths.add(raw)
    assert "bootstrap/install" in schema_paths


def test_bootstrap_install_rejects_wrong_code_then_accepts_correct_code(provisioned_device):
    """Validate bootstrap edge case flow: wrong 4-bit code fails, correct code succeeds and transitions to owned."""

    observed_code = provisioned_device.observed_bootstrap_code
    if observed_code is None:
        pytest.fail("bootstrap code was not captured from UART")

    admin_key = Ed25519PrivateKey.generate()
    provisioned_device.control.set_admin_private_key(admin_key)
    bootstrap_public_key = admin_key.public_key().public_bytes_raw()

    wrong_code = ("1" if observed_code[0] == "0" else "0") + observed_code[1:]
    bad = provisioned_device.control.bootstrap_install(wrong_code, bootstrap_public_key)
    assert not bad.ok

    good = provisioned_device.control.bootstrap_install(observed_code, bootstrap_public_key)
    good.expect_ok()
    provisioned_device.wait_for_owned_surface()
