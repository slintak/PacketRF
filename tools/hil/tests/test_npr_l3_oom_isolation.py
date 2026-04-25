"""NPR L3 OOM/reboot-loop isolation tests for suspicious PARP pool transitions."""

from __future__ import annotations

import pytest

from l3_reachability_common import reboot_and_assert_no_boot_loop
from packetrf_hil.l3_test_utils import (
    configure_et1_parp_proxy_route,
    configure_master_pool_for_npr,
    configure_np2,
    configure_static_pool,
    configure_w5500_static,
    npr_dual_devices,
)

pytestmark = [pytest.mark.hil]


@pytest.mark.owned
@pytest.mark.npr
@pytest.mark.parametrize(
    ("variant", "apply_pool4", "apply_et1_proxy"),
    [
        ("pool4_only", True, False),
        ("et1_proxy_only", False, True),
        ("pool4_plus_et1_proxy", True, True),
    ],
)
def test_npr_l3_oom_isolation_parp_pool4_reboot_behavior(
    bootstrapped_entries,
    lab_config,
    variant: str,
    apply_pool4: bool,
    apply_et1_proxy: bool,
):  # noqa: ANN001
    """Isolate whether pool4/PARP proxy config causes reboot-loop on master."""

    npr_devices = npr_dual_devices(bootstrapped_entries, lab_config)
    if len(npr_devices) < 2:
        pytest.skip("OOM isolation requires npr-dual setup with at least two NPR DUTs")

    master_name, master = npr_devices[0]
    master_cfg = lab_config.devices[master_name]
    if master_cfg.w5500_network is None:
        pytest.skip("master DUT has no w5500_network configured")

    configure_w5500_static(master, ip=master_cfg.w5500_network.expected_device_ip)
    configure_master_pool_for_npr(
        master,
        ip_start=master_cfg.w5500_network.expected_device_ip,
        ip_size=64,
    )
    configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=41,
        modulation_id=24,
        tx_power_raw=1,
        master_pool="pool1",
    )
    reboot_and_assert_no_boot_loop(master)

    if apply_pool4:
        configure_static_pool(
            master,
            pool_id="pool4",
            ip_start="192.168.41.1",
            ip_size=1,
            gateway_active=False,
            dns_active=False,
        )
    if apply_et1_proxy:
        configure_et1_parp_proxy_route(
            master,
            parp_pool="pool4",
            target_interface="np2",
        )

    try:
        reboot_and_assert_no_boot_loop(master)
    except AssertionError as exc:
        raise AssertionError(f"{variant} triggered unstable reboot behavior: {exc}") from exc
