"""HIL NPR physical/link-layer behavioral tests.

These tests validate link establishment, neighbor visibility, role behavior,
frequency-shift compatibility, and RSSI observability.
"""

from __future__ import annotations

import math
import time
from statistics import median

import pytest

pytestmark = [pytest.mark.hil, pytest.mark.npr]

_ALL_MODULATION_IDS = (11, 12, 13, 14, 20, 21, 22, 23, 24)
_MAX_TX_POWER_RAW = 5
_RSSI_INVALID_FLOOR_DBM = -136.0
_RSSI_MIN_SAMPLES = 10
_RSSI_COLLECTION_TIMEOUT_S = 60.0
_RSSI_METRIC = "rssi_ul_dbm"
_RSSI_WARMUP_TIMEOUT_S = 90.0


def _active_entries(payload: dict[str, object]) -> int:
    value = payload.get("active_entries")
    if isinstance(value, int):
        return value
    return 0


def _neighbor_callsigns(payload: dict[str, object]) -> set[str]:
    callsigns: set[str] = set()
    for key, value in payload.items():
        if not (isinstance(key, str) and key.endswith(".callsign") and isinstance(value, str)):
            continue
        if value:
            callsigns.add(value)
    return callsigns


def _neighbor_rssi_metric_for_callsign(payload: dict[str, object], callsign: str, metric: str) -> float | None:
    indices: list[str] = []
    for key, value in payload.items():
        if not (isinstance(key, str) and key.endswith(".callsign") and isinstance(value, str)):
            continue
        if value != callsign:
            continue
        indices.append(key[: -len(".callsign")])
    for prefix in indices:
        value = payload.get(f"{prefix}.{metric}")
        if isinstance(value, (int, float)):
            return float(value)
    return None


def _status_connected(payload: dict[str, object]) -> bool:
    return bool(payload.get("connected")) and bool(payload.get("network_valid"))


def _counter_u64(payload: dict[str, object], key: str) -> int:
    value = payload.get(key)
    if isinstance(value, int):
        return value
    return 0


def _safe_tx_power(raw: int) -> int:
    if raw < 0 or raw > _MAX_TX_POWER_RAW:
        raise AssertionError(f"tx_power_raw must be in 0..{_MAX_TX_POWER_RAW}, got {raw}")
    return raw


def _configure_np2(
    device,
    *,
    role: str,
    callsign: str,
    network_id: int,
    modulation_id: int,
    tx_power_raw: int,
    center_frequency_mhz: float | None = None,
    freq_shift_mhz: float | None = None,
) -> None:
    """Apply NP2 runtime settings needed by PHY/link test scenarios."""

    # Apply keys one by one to isolate FW-side invalid_request source precisely.
    updates: list[tuple[str, object]] = [
        ("callsign", callsign),
        ("modulation_id", modulation_id),
        ("network_id", network_id),
        ("tx_power_raw", _safe_tx_power(tx_power_raw)),
    ]
    if center_frequency_mhz is not None:
        updates.append(("center_frequency_mhz", center_frequency_mhz))
    if freq_shift_mhz is not None:
        updates.append(("freq_shift_mhz", freq_shift_mhz))
    updates.extend(
        [
            ("role", role),
            ("radio_enabled", True),
        ]
    )
    for key, value in updates:
        response = device.control.command(
            "/interface/np2/set",
            mutating=True,
            **{key: value},
        )
        if not response.ok:
            raise AssertionError(
                f"/interface/np2/set rejected key '{key}' value '{value}': "
                f"status={response.status} error={response.error} response_code={response.response_code}"
            )


def _reboot_both(master, slave) -> None:
    master.control.command("/system/reboot", mutating=True).expect_ok()
    slave.control.command("/system/reboot", mutating=True).expect_ok()
    master.wait_for_owned_surface()
    slave.wait_for_owned_surface()


def _wait_for_master_connected_state(master, *, expected_connected: bool, timeout_s: float) -> dict[str, object]:
    deadline = time.monotonic() + timeout_s
    last_status: dict[str, object] = {}
    while time.monotonic() < deadline:
        status = master.control.command("/interface/np2/status")
        if not status.ok:
            time.sleep(1.0)
            continue
        last_status = status.payload
        if _status_connected(status.payload) == expected_connected:
            return status.payload
        time.sleep(1.0)
    raise AssertionError(
        f"master connected={expected_connected} not reached within {timeout_s:.1f}s: last_status={last_status}"
    )


def _wait_for_link(
    master,
    slave,
    *,
    master_callsign: str,
    slave_callsign: str,
    expect_connected: bool,
    timeout_s: float,
) -> tuple[dict[str, object], dict[str, object], dict[str, object], dict[str, object]]:
    """Wait for symmetric link-up or full disconnect, depending on expectation."""

    deadline = time.monotonic() + timeout_s
    last_master_status: dict[str, object] = {}
    last_slave_status: dict[str, object] = {}
    last_master_neighbors: dict[str, object] = {}
    last_slave_neighbors: dict[str, object] = {}
    last_master_counters: dict[str, object] = {}
    last_slave_counters: dict[str, object] = {}

    while time.monotonic() < deadline:
        ms = master.control.command("/interface/np2/status")
        ss = slave.control.command("/interface/np2/status")
        mn = master.control.command("/interface/np2/neighbors")
        sn = slave.control.command("/interface/np2/neighbors")
        mc = master.control.command("/interface/np2/counters")
        sc = slave.control.command("/interface/np2/counters")
        # NPR runtime can return transient service_unavailable shortly after reboot.
        if not (ms.ok and ss.ok and mn.ok and sn.ok and mc.ok and sc.ok):
            time.sleep(1.0)
            continue

        last_master_status = ms.payload
        last_slave_status = ss.payload
        last_master_neighbors = mn.payload
        last_slave_neighbors = sn.payload
        last_master_counters = mc.payload
        last_slave_counters = sc.payload

        master_connected = _status_connected(ms.payload)
        slave_connected = _status_connected(ss.payload)
        master_sees_slave = slave_callsign in _neighbor_callsigns(mn.payload)
        slave_sees_master = master_callsign in _neighbor_callsigns(sn.payload)
        # Treat link as truly established only when counters confirm both
        # link negotiation and ongoing downlink signaling on slave side.
        slave_rx_connect_ack = _counter_u64(sc.payload, "signaling_rx_connect_ack")
        slave_rx_who = _counter_u64(sc.payload, "signaling_rx_who")

        if expect_connected:
            if (
                master_connected
                and slave_connected
                and master_sees_slave
                and slave_sees_master
                and slave_rx_connect_ack > 0
                and slave_rx_who > 0
            ):
                return (last_master_status, last_slave_status, last_master_neighbors, last_slave_neighbors)
        else:
            # Master can stay locally "connected" in master role even with no slave attached.
            if (
                (not slave_connected)
                and (not master_sees_slave)
                and (not slave_sees_master)
                and _active_entries(mn.payload) == 0
                and _active_entries(sn.payload) == 0
            ):
                return (last_master_status, last_slave_status, last_master_neighbors, last_slave_neighbors)
        time.sleep(1.0)

    state = (
        f"master_status={last_master_status}, "
        f"slave_status={last_slave_status}, "
        f"master_neighbors={last_master_neighbors}, "
        f"slave_neighbors={last_slave_neighbors}, "
        f"master_counters={last_master_counters}, "
        f"slave_counters={last_slave_counters}"
    )
    if expect_connected:
        raise AssertionError(f"NPR link did not connect within {timeout_s:.1f}s: {state}")
    raise AssertionError(f"NPR link stayed connected or neighbor-visible unexpectedly within {timeout_s:.1f}s: {state}")


def _wait_for_asymmetric_master_downlink_only(
    master,
    slave,
    *,
    master_callsign: str,
    slave_callsign: str,
    timeout_s: float,
) -> tuple[dict[str, object], dict[str, object], dict[str, object], dict[str, object]]:
    """Wait for mismatch-shift asymmetric state.

    Expected behavior:
    - master remains locally connected as network owner,
    - slave stays disconnected,
    - slave can hear master downlink,
    - master does not hear slave uplink.
    """

    deadline = time.monotonic() + timeout_s
    last_master_status: dict[str, object] = {}
    last_slave_status: dict[str, object] = {}
    last_master_neighbors: dict[str, object] = {}
    last_slave_neighbors: dict[str, object] = {}
    last_master_counters: dict[str, object] = {}
    last_slave_counters: dict[str, object] = {}

    while time.monotonic() < deadline:
        ms = master.control.command("/interface/np2/status")
        ss = slave.control.command("/interface/np2/status")
        mn = master.control.command("/interface/np2/neighbors")
        sn = slave.control.command("/interface/np2/neighbors")
        mc = master.control.command("/interface/np2/counters")
        sc = slave.control.command("/interface/np2/counters")
        if not (ms.ok and ss.ok and mn.ok and sn.ok and mc.ok and sc.ok):
            time.sleep(1.0)
            continue

        last_master_status = ms.payload
        last_slave_status = ss.payload
        last_master_neighbors = mn.payload
        last_slave_neighbors = sn.payload
        last_master_counters = mc.payload
        last_slave_counters = sc.payload

        master_connected = _status_connected(ms.payload)
        slave_connected = _status_connected(ss.payload)
        master_sees_slave = slave_callsign in _neighbor_callsigns(mn.payload)
        slave_sees_master = master_callsign in _neighbor_callsigns(sn.payload)
        slave_rx_who = _counter_u64(sc.payload, "signaling_rx_who")
        slave_tx_connect_req = _counter_u64(sc.payload, "tx_connect_req_count")
        master_rx_connect_req = _counter_u64(mc.payload, "signaling_rx_connect_req")

        if (
            master_connected
            and (not slave_connected)
            and (not master_sees_slave)
            and slave_sees_master
            and slave_rx_who > 0
            and slave_tx_connect_req > 0
            and master_rx_connect_req == 0
        ):
            return (last_master_status, last_slave_status, last_master_neighbors, last_slave_neighbors)
        time.sleep(1.0)

    state = (
        f"master_status={last_master_status}, "
        f"slave_status={last_slave_status}, "
        f"master_neighbors={last_master_neighbors}, "
        f"slave_neighbors={last_slave_neighbors}, "
        f"master_counters={last_master_counters}, "
        f"slave_counters={last_slave_counters}"
    )
    raise AssertionError(f"NPR mismatch-shift asymmetric state not reached within {timeout_s:.1f}s: {state}")


def _wait_for_first_valid_master_rssi(
    master,
    slave_callsign: str,
    *,
    metric: str = _RSSI_METRIC,
    interval_s: float = 0.25,
    timeout_s: float = _RSSI_WARMUP_TIMEOUT_S,
) -> tuple[float, list[float | None]]:
    deadline = time.monotonic() + timeout_s
    raw_samples: list[float | None] = []
    while time.monotonic() < deadline:
        neighbors = master.control.command("/interface/np2/neighbors")
        if not neighbors.ok:
            time.sleep(interval_s)
            continue
        value = _neighbor_rssi_metric_for_callsign(neighbors.payload, slave_callsign, metric)
        raw_samples.append(value)
        if value is not None and math.isfinite(value) and value > _RSSI_INVALID_FLOOR_DBM:
            return value, raw_samples
        time.sleep(interval_s)
    raise AssertionError(
        f"no valid {metric} sample observed within {timeout_s:.1f}s: "
        f"raw_first10={raw_samples[:10]}, raw_last10={raw_samples[-10:]}"
    )


def _collect_master_rssi_samples(
    master,
    slave_callsign: str,
    *,
    metric: str = _RSSI_METRIC,
    min_samples: int = _RSSI_MIN_SAMPLES,
    interval_s: float = 0.25,
    timeout_s: float = _RSSI_COLLECTION_TIMEOUT_S,
) -> tuple[list[float], list[float | None]]:
    # Collect metric samples after RSSI has already appeared (warmup is handled outside).
    deadline = time.monotonic() + timeout_s
    valid_samples: list[float] = []
    raw_samples: list[float | None] = []
    while time.monotonic() < deadline and len(valid_samples) < min_samples:
        neighbors = master.control.command("/interface/np2/neighbors")
        if not neighbors.ok:
            time.sleep(interval_s)
            continue
        value = _neighbor_rssi_metric_for_callsign(neighbors.payload, slave_callsign, metric)
        raw_samples.append(value)
        if value is not None and math.isfinite(value) and value > _RSSI_INVALID_FLOOR_DBM:
            valid_samples.append(value)
        time.sleep(interval_s)
    return valid_samples, raw_samples


@pytest.fixture(scope="module")
def npr_dual_devices(bootstrapped_entries, lab_config):  # noqa: ANN001
    npr_names = [name for name, cfg in lab_config.devices.items() if cfg.capabilities.npr]
    if len(npr_names) < 2:
        pytest.skip("NPR dual scenario requires at least two DUTs with npr capability")
    master_name = npr_names[0]
    slave_name = npr_names[1]
    master = bootstrapped_entries[master_name]
    slave = bootstrapped_entries[slave_name]
    # Keep NPR RF output conservative from the very first test action.
    master.control.command("/interface/np2/set", mutating=True, tx_power_raw=1).expect_ok()
    slave.control.command("/interface/np2/set", mutating=True, tx_power_raw=1).expect_ok()

    return {
        "master_name": master_name,
        "slave_name": slave_name,
        "master": master,
        "slave": slave,
    }


def test_npr_dual_connects_and_exchanges_neighbor_visibility(npr_dual_devices):
    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=10,
        modulation_id=24,
        tx_power_raw=1,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=10,
        modulation_id=24,
        tx_power_raw=1,
    )
    _reboot_both(master, slave)

    ms, ss, mn, sn = _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=True,
        timeout_s=90.0,
    )
    assert _active_entries(mn) >= 1
    assert _active_entries(sn) >= 1
    assert _status_connected(ms)
    assert _status_connected(ss)


@pytest.mark.parametrize("modulation_id", _ALL_MODULATION_IDS)
def test_npr_dual_connects_for_all_supported_modulations(npr_dual_devices, modulation_id: int):
    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=9,
        modulation_id=modulation_id,
        tx_power_raw=1,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=9,
        modulation_id=modulation_id,
        tx_power_raw=1,
    )
    _reboot_both(master, slave)

    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=True,
        timeout_s=120.0,
    )


def test_npr_dual_different_network_id_does_not_connect(npr_dual_devices):
    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=3,
        modulation_id=24,
        tx_power_raw=1,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=4,
        modulation_id=24,
        tx_power_raw=1,
    )
    _reboot_both(master, slave)

    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=False,
        timeout_s=45.0,
    )


def test_npr_dual_different_modulation_does_not_connect(npr_dual_devices):
    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=12,
        modulation_id=24,
        tx_power_raw=1,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=12,
        modulation_id=23,
        tx_power_raw=1,
    )
    _reboot_both(master, slave)

    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=False,
        timeout_s=45.0,
    )


def test_npr_dual_connects_with_negative_frequency_shift(npr_dual_devices):
    """Both DUTs share the same negative freq shift, so link should still converge.

    This validates `/interface/np2/set` handling of `freq_shift_mhz` and confirms
    NPR can operate with split RX/TX frequencies (non-zero shift) in dual-DUT HIL.
    """

    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=14,
        modulation_id=24,
        tx_power_raw=1,
        freq_shift_mhz=-6.2,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=14,
        modulation_id=24,
        tx_power_raw=1,
        freq_shift_mhz=-6.2,
    )
    _reboot_both(master, slave)

    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=True,
        timeout_s=120.0,
    )


def test_npr_dual_mismatched_frequency_shift_does_not_connect(npr_dual_devices):
    """Different TX/RX shift settings must isolate links.

    One DUT uses split-frequency NPR (`freq_shift_mhz=-6.2`) and the other
    stays at zero shift. With all other settings equal, peers must not link.
    """

    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=16,
        modulation_id=24,
        tx_power_raw=1,
        freq_shift_mhz=-6.2,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=16,
        modulation_id=24,
        tx_power_raw=1,
        # Force explicit zero shift to avoid inheriting non-zero shift from
        # previous tests in the same module/session.
        freq_shift_mhz=0.0,
    )
    _reboot_both(master, slave)

    ms, ss, mn, sn = _wait_for_asymmetric_master_downlink_only(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        timeout_s=60.0,
    )

    assert _status_connected(ms)
    assert not _status_connected(ss)
    assert "HILS01" not in _neighbor_callsigns(mn)
    assert "HILM01" in _neighbor_callsigns(sn)


def test_npr_dual_different_center_frequency_does_not_connect(npr_dual_devices):
    """Different center frequencies must isolate the links even with same NPR network-id.

    This verifies frequency programming is effective: one side is intentionally moved
    away so peers should not synchronize/appear in neighbor tables.
    """

    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=15,
        modulation_id=24,
        tx_power_raw=1,
        center_frequency_mhz=437.0,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=15,
        modulation_id=24,
        tx_power_raw=1,
        center_frequency_mhz=438.0,
    )
    _reboot_both(master, slave)

    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=False,
        timeout_s=45.0,
    )


def test_npr_master_connected_drops_false_after_idle_sleep_timeout(bootstrapped_entries, lab_config):
    npr_names = [name for name, cfg in lab_config.devices.items() if cfg.capabilities.npr]
    if not npr_names:
        pytest.skip("NPR scenario requires at least one DUT with npr capability")

    master_name = npr_names[0]
    master = bootstrapped_entries[master_name]

    # Keep all other NPR-capable DUTs quiet so master has no peer activity.
    for other_name in npr_names[1:]:
        other = bootstrapped_entries[other_name]
        other.control.command("/interface/np2/set", mutating=True, radio_enabled=False).expect_ok()
        other.control.command("/system/reboot", mutating=True).expect_ok()
        other.wait_for_owned_surface()

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=26,
        modulation_id=24,
        tx_power_raw=1,
        freq_shift_mhz=0.0,
    )
    master.control.command("/system/reboot", mutating=True).expect_ok()
    master.wait_for_owned_surface()

    active_status = _wait_for_master_connected_state(master, expected_connected=True, timeout_s=20.0)
    assert bool(active_status.get("network_valid")), "master network should be valid while active"

    asleep_status = _wait_for_master_connected_state(master, expected_connected=False, timeout_s=90.0)
    assert bool(asleep_status.get("network_valid")), "master network should stay valid in idle rx-only sleep"


@pytest.mark.skip(reason="Temporarily disabled: NPR UL RSSI availability is unstable across full npr-dual-dut runs")
def test_npr_slave_tx_power_change_reflects_in_master_rssi(npr_dual_devices):
    master = npr_dual_devices["master"]
    slave = npr_dual_devices["slave"]

    _configure_np2(
        master,
        role="master",
        callsign="HILM01",
        network_id=13,
        modulation_id=24,
        tx_power_raw=1,
    )
    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=13,
        modulation_id=24,
        tx_power_raw=1,
    )
    _reboot_both(master, slave)
    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=True,
        timeout_s=90.0,
    )
    low_first, low_warmup_raw = _wait_for_first_valid_master_rssi(
        master,
        "HILS01",
        metric=_RSSI_METRIC,
        interval_s=0.25,
        timeout_s=_RSSI_WARMUP_TIMEOUT_S,
    )
    low_samples, low_raw_samples = _collect_master_rssi_samples(
        master,
        "HILS01",
        metric=_RSSI_METRIC,
        min_samples=max(1, _RSSI_MIN_SAMPLES - 1),
        interval_s=0.25,
        timeout_s=_RSSI_COLLECTION_TIMEOUT_S,
    )
    low_samples = [low_first, *low_samples]
    assert len(low_samples) >= _RSSI_MIN_SAMPLES, (
        f"not enough low-power valid {_RSSI_METRIC} samples from master neighbors "
        f"(filtered <= {_RSSI_INVALID_FLOOR_DBM} dBm): "
        f"warmup_first10={low_warmup_raw[:10]}, warmup_last10={low_warmup_raw[-10:]}, "
        f"raw_first10={low_raw_samples[:10]}, raw_last10={low_raw_samples[-10:]}"
    )
    low_median = median(low_samples)

    _configure_np2(
        slave,
        role="slave",
        callsign="HILS01",
        network_id=13,
        modulation_id=24,
        tx_power_raw=3,
    )
    _reboot_both(master, slave)
    _wait_for_link(
        master,
        slave,
        master_callsign="HILM01",
        slave_callsign="HILS01",
        expect_connected=True,
        timeout_s=90.0,
    )
    high_first, high_warmup_raw = _wait_for_first_valid_master_rssi(
        master,
        "HILS01",
        metric=_RSSI_METRIC,
        interval_s=0.25,
        timeout_s=_RSSI_WARMUP_TIMEOUT_S,
    )
    high_samples, high_raw_samples = _collect_master_rssi_samples(
        master,
        "HILS01",
        metric=_RSSI_METRIC,
        min_samples=max(1, _RSSI_MIN_SAMPLES - 1),
        interval_s=0.25,
        timeout_s=_RSSI_COLLECTION_TIMEOUT_S,
    )
    high_samples = [high_first, *high_samples]
    assert len(high_samples) >= _RSSI_MIN_SAMPLES, (
        f"not enough high-power valid {_RSSI_METRIC} samples from master neighbors "
        f"(filtered <= {_RSSI_INVALID_FLOOR_DBM} dBm): "
        f"warmup_first10={high_warmup_raw[:10]}, warmup_last10={high_warmup_raw[-10:]}, "
        f"raw_first10={high_raw_samples[:10]}, raw_last10={high_raw_samples[-10:]}"
    )
    high_median = median(high_samples)

    # Higher TX power from slave (1 -> 3) should clearly shift master UL RSSI up.
    assert high_median > (low_median + 5.0), (
        f"expected higher slave tx_power (1->3) to increase master {_RSSI_METRIC} by >5.0 dB; "
        f"low_median={low_median:.2f}, high_median={high_median:.2f}, "
        f"low_samples={low_samples}, high_samples={high_samples}"
    )
