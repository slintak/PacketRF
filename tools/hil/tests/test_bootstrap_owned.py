import pytest

pytestmark = [pytest.mark.hil, pytest.mark.owned, pytest.mark.bootstrap_owned, pytest.mark.usefixtures("dut_name")]


def test_owned_system_status(configured_device):
    """Verify that the device responds on owned runtime status endpoint after bootstrap completion."""

    response = configured_device.control.command("/system/status")
    response.expect_ok()


def test_owned_crypto_schema(configured_device):
    """Verify that owned crypto schema endpoint stays available for further admin/security tests."""

    response = configured_device.control.command("/crypto/schema")
    response.expect_ok()
