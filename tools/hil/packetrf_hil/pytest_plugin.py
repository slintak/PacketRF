from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor, as_completed
from datetime import datetime, timezone
from dataclasses import dataclass
import re
import subprocess
import uuid
import warnings
from pathlib import Path

import pytest
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from mgmt import coerce_ipv4_u32, format_ipv4_u32

from .artifacts import ArtifactManager, _sanitize_nodeid
from .control import HilControlClient
from .device import DeviceHarness
from .flash_backend import FlashBackendError, create_flash_backend
from .lab_config import LabConfig, erase_range_for_lfs_partition, load_lab_config
from .routeros import parse_routeros_as_value_rows
from .scenario_config import load_lab_config_from_scenario, load_scenario_test_groups
from .uart_logs import UartLogCapture, wait_for_bootstrap_code_in_log

_BOOTSTRAP_UART_RE = re.compile(r"bootstrap code=([01]{4})")
_FINAL_BOOT_REGION_START = 0x10000000
_FINAL_BOOT_REGION_ERASE_BYTES = 0x20000  # 128 KiB is enough to invalidate vectors/image header on RP2xxx.
_ACTIVE_PYTEST_CONFIG: pytest.Config | None = None
_IPV4_PARAM_KEYS = {
    "ip",
    "subnet_mask",
    "gateway",
    "dns_server",
    "ip_start",
    "ntp_server1",
    "ntp_server2",
}


def _sniffer_artifact_basename(nodeid: str, max_len: int = 110) -> str:
    """Stable artifact base name derived from pytest node id."""

    sanitized = _sanitize_nodeid(nodeid) or "test"
    if len(sanitized) <= max_len:
        return sanitized
    suffix = uuid.uuid5(uuid.NAMESPACE_URL, nodeid).hex[:10]
    head_len = max_len - len(suffix) - 1
    return f"{sanitized[:head_len]}-{suffix}"


def _schema_paths(payload: dict[str, object]) -> set[str]:
    paths = {
        value
        for key, value in payload.items()
        if key.endswith(".path") and isinstance(value, str)
    }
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


@dataclass
class _ProvisionedEntry:
    device: DeviceHarness
    uart_capture: UartLogCapture


@dataclass(frozen=True)
class MikrotikSshClient:
    """Minimal RouterOS SSH client for non-interactive command execution in tests."""

    host: str
    user: str = "admin"
    port: int = 22
    password: str = ""
    connect_timeout_s: float = 4.0
    command_timeout_s: float = 20.0

    def _ssh_base_cmd(self) -> list[str]:
        return [
            "ssh",
            "-o",
            "BatchMode=yes",
            "-o",
            "StrictHostKeyChecking=no",
            "-o",
            "UserKnownHostsFile=/dev/null",
            "-o",
            f"ConnectTimeout={max(1, int(self.connect_timeout_s))}",
            "-p",
            str(self.port),
            f"{self.user}@{self.host}",
        ]

    def exec(self, command: str, *, timeout_s: float | None = None) -> str:
        """Run one command over SSH and return stdout text."""

        ssh_target = f"{self.user}@{self.host}"
        effective_timeout = self.command_timeout_s if timeout_s is None else timeout_s
        completed = subprocess.run(
            [*self._ssh_base_cmd(), command],
            capture_output=True,
            text=True,
            timeout=effective_timeout,
            check=False,
        )
        if completed.returncode != 0:
            raise AssertionError(
                f"mikrotik ssh command failed rc={completed.returncode} target={ssh_target} "
                f"cmd={command!r} stdout={completed.stdout.strip()!r} stderr={completed.stderr.strip()!r}"
            )
        return completed.stdout

    def exec_as_value(self, command: str, *, timeout_s: float | None = None) -> list[dict[str, str]]:
        """Run RouterOS command that prints `as-value` rows and parse them."""

        return parse_routeros_as_value_rows(self.exec(command, timeout_s=timeout_s))

    def interface_for_address_cidr(self, cidr: str) -> str | None:
        """Return RouterOS interface for exact `/ip/address` CIDR entry."""

        rows = self.exec_as_value(f'/ip/address/print as-value where address="{cidr}"')
        if rows:
            iface = rows[0].get("interface")
            if iface:
                return iface

        detail = self.exec(f'/ip/address/print detail without-paging where address="{cidr}"')
        match = re.search(r"\binterface=([^\s]+)\b", detail)
        return match.group(1) if match is not None else None

    def interface_counters(self, interface: str) -> dict[str, int]:
        """Return parsed traffic/error counters for one RouterOS interface."""

        rows = self.exec_as_value(f'/interface/print stats as-value where name="{interface}"')
        row: dict[str, str] | None = rows[0] if rows else None
        if row is None:
            detail = self.exec(f'/interface/print stats detail without-paging where name="{interface}"')
            match_row = re.search(
                r"\bname=" + re.escape(interface) + r"\b(?P<body>.*)",
                detail,
                flags=re.DOTALL,
            )
            if match_row is not None:
                body = match_row.group("body")
                row = {key: value for key, value in re.findall(r'([^\s=]+)=(".*?"|[^\s]+)', body)}
        if row is None:
            return {
                "rx_packets": 0,
                "tx_packets": 0,
                "rx_bytes": 0,
                "tx_bytes": 0,
                "rx_drops": 0,
                "tx_drops": 0,
                "rx_errors": 0,
                "tx_errors": 0,
            }

        def _counter(key: str) -> int:
            assert row is not None
            raw = row.get(key, "0")
            match = re.search(r"-?\d+", raw)
            return int(match.group(0)) if match is not None else 0

        return {
            "rx_packets": _counter("rx-packet"),
            "tx_packets": _counter("tx-packet"),
            "rx_bytes": _counter("rx-byte"),
            "tx_bytes": _counter("tx-byte"),
            "rx_drops": _counter("rx-drop"),
            "tx_drops": _counter("tx-drop"),
            "rx_errors": _counter("rx-error"),
            "tx_errors": _counter("tx-error"),
        }

    def sniffer_start(
        self,
        *,
        file_stem: str,
        interface: str | None = None,
        filter_ip: str | None = None,
        file_limit_kib: int = 4096,
    ) -> None:
        """Start RouterOS packet sniffer to local file."""

        commands = [f"/tool/sniffer/set file-name={file_stem} file-limit={file_limit_kib}KiB"]
        if interface:
            commands.append(f"/tool/sniffer/set filter-interface={interface}")
        if filter_ip:
            commands.append(f"/tool/sniffer/set filter-ip-address={filter_ip}/32")
        commands.append("/tool/sniffer/set streaming-enabled=no")
        commands.append("/tool/sniffer/start")
        self.exec("; ".join(commands))

    def sniffer_stop(self) -> None:
        """Stop RouterOS packet sniffer."""

        self.exec("/tool/sniffer/stop")

    def list_files(self, pattern: str | None = None) -> list[str]:
        """List RouterOS file names, optionally filtered by substring pattern."""

        rows = self.exec_as_value("/file/print as-value")
        names: list[str] = []
        for row in rows:
            name = row.get("name")
            if name:
                names.append(name)
        if not names:
            # Some RouterOS builds return empty output for `as-value` in `/file`.
            # Fall back to tabular print and parse NAME column.
            table = self.exec("/file/print without-paging")
            for line in table.splitlines():
                raw = line.strip()
                if not raw or raw.startswith("Flags:") or raw.startswith("#"):
                    continue
                match = re.match(r"^\d+\s+(\S+)\s+", raw)
                if match is not None:
                    names.append(match.group(1))
        if pattern is None:
            return names
        return [name for name in names if pattern in name]

    def download_file(self, remote_name: str, local_path: Path, *, timeout_s: float | None = None) -> None:
        """Download one RouterOS file with SCP."""

        local_path.parent.mkdir(parents=True, exist_ok=True)
        effective_timeout = self.command_timeout_s if timeout_s is None else timeout_s
        attempts = [remote_name]
        if not remote_name.startswith("/"):
            attempts.append(f"/{remote_name}")

        last_error: AssertionError | None = None
        for remote_path in attempts:
            completed = subprocess.run(
                [
                    "scp",
                    "-o",
                    "BatchMode=yes",
                    "-o",
                    "StrictHostKeyChecking=no",
                    "-o",
                    "UserKnownHostsFile=/dev/null",
                    "-P",
                    str(self.port),
                    f"{self.user}@{self.host}:{remote_path}",
                    str(local_path),
                ],
                capture_output=True,
                text=True,
                timeout=effective_timeout,
                check=False,
            )
            if completed.returncode == 0:
                return
            last_error = AssertionError(
                f"mikrotik scp failed rc={completed.returncode} remote={remote_path!r} "
                f"local={str(local_path)!r} stdout={completed.stdout.strip()!r} stderr={completed.stderr.strip()!r}"
            )
        assert last_error is not None
        raise last_error

    def remove_file(self, remote_name: str) -> None:
        """Delete one RouterOS file by exact name."""

        self.exec(f'/file/remove [find where name="{remote_name}"]')


@dataclass
class MikrotikSnifferCapture:
    """One started MikroTik sniffer session tied to pytest artifact paths."""

    client: MikrotikSshClient
    artifact_manager: ArtifactManager
    nodeid: str
    interface: str
    file_stem: str
    enabled: bool = True
    stopped: bool = False

    def stop_and_collect(self) -> Path | None:
        """Stop capture, download pcap to artifacts, and remove remote file."""

        if not self.enabled or not self.file_stem:
            return None
        if not self.stopped:
            try:
                self.client.sniffer_stop()
            finally:
                self.stopped = True
        node_hint = _sniffer_artifact_basename(self.nodeid)
        candidates = self.client.list_files(self.file_stem)
        if not candidates:
            err_path = self.artifact_manager.session_path(f"{node_hint}.error")
            with err_path.open("a", encoding="utf-8") as handle:
                available = ", ".join(self.client.list_files()[:40])
                handle.write(
                    f"capture file for stem '{self.file_stem}' not found on MikroTik; "
                    f"available=[{available}]\n"
                )
            return None
        remote_name = sorted(candidates)[-1]
        local_path = self.artifact_manager.session_path(f"{node_hint}.pcap")
        if local_path.exists():
            local_path = self.artifact_manager.session_path(f"{node_hint}-{self.file_stem}.pcap")
        try:
            self.client.download_file(remote_name, local_path)
        finally:
            # Keep RouterOS storage clean even when local download fails.
            try:
                self.client.remove_file(remote_name)
            except Exception:  # noqa: BLE001
                pass
        return local_path


def pytest_addoption(parser: pytest.Parser) -> None:
    group = parser.getgroup("packetrf-hil")
    group.addoption(
        "--scenario",
        action="store",
        default=None,
        help="Scenario name resolved from <scenario-config-dir>/scenarios/<name>.yaml",
    )
    group.addoption(
        "--scenario-config-dir",
        action="store",
        default=None,
        help="Scenario config directory with devices.yaml, lab.yaml, scenarios/",
    )
    group.addoption("--fw-image", action="store", default=None, help="Path to firmware image for session provisioning")
    group.addoption("--dut", action="store", default=None, help="Device key from lab config, default is first device")
    group.addoption("--bootstrap-code", action="store", default=None, help="Bootstrap code used by /crypto/bootstrap/install")
    group.addoption("--hil-artifacts", action="store", default="/tmp/hil-artifacts", help="Artifact root directory")
    group.addoption(
        "--erase-mode",
        action="store",
        choices=["all", "range", "none"],
        default=None,
        help="Override erase strategy for provisioning",
    )
    group.addoption(
        "--no-final-bootsel",
        action="store_true",
        default=False,
        help="Do not reboot DUT to BOOTSEL mode at session end",
    )


def pytest_configure(config: pytest.Config) -> None:
    config.addinivalue_line("markers", "hil: marks hardware-in-the-loop tests")
    config.addinivalue_line("markers", "bootstrap: tests that require bootstrap-required device state")
    config.addinivalue_line("markers", "owned: tests that require owned device state")
    config.addinivalue_line("markers", "bootstrap_surface: bootstrap surface and bootstrap transition tests")
    config.addinivalue_line("markers", "bootstrap_owned: owned-state smoke tests")
    config.addinivalue_line("markers", "control_read: control interface read matrix tests")
    config.addinivalue_line("markers", "security: control security and negative tests")
    config.addinivalue_line("markers", "network: host network connectivity tests")
    config.addinivalue_line("markers", "npr: NPR configuration/status tests")
    config.addinivalue_line("markers", "artifacts: artifacts sanity tests")


def pytest_collection_modifyitems(items: list[pytest.Item]) -> None:
    def order_key(item: pytest.Item) -> int:
        if item.get_closest_marker("bootstrap") is not None:
            return 0
        if item.get_closest_marker("owned") is not None:
            return 1
        return 2

    items.sort(key=order_key)
    if not items:
        return
    config = items[0].config
    allowed_groups = getattr(config, "_hil_test_groups", None)
    if not allowed_groups:
        return
    allowed = set(allowed_groups)
    kept: list[pytest.Item] = []
    dropped: list[pytest.Item] = []
    for item in items:
        marker_names = {marker.name for marker in item.iter_markers()}
        if marker_names & allowed:
            kept.append(item)
        else:
            dropped.append(item)
    if dropped:
        items[:] = kept
        config.hook.pytest_deselected(items=dropped)


def pytest_generate_tests(metafunc: pytest.Metafunc) -> None:
    if "dut_name" not in metafunc.fixturenames:
        return
    selected = metafunc.config.getoption("--dut")
    if selected:
        metafunc.parametrize("dut_name", [selected], scope="session")
        return
    lab_cfg = _load_active_lab_config(metafunc.config)
    if lab_cfg is None:
        return
    dut_names = list(lab_cfg.devices.keys())
    metafunc.parametrize("dut_name", dut_names, scope="session")


def _resolve_scenario_config_dir(raw: str | None) -> Path:
    if raw is not None:
        return Path(raw)
    return Path(__file__).resolve().parents[1] / "tests" / "config"


def _park_unselected_scenario_devices(config: pytest.Config, selected: LabConfig, artifact_manager: ArtifactManager) -> None:
    scenario_name = config.getoption("--scenario")
    if not scenario_name:
        return
    config_dir = _resolve_scenario_config_dir(config.getoption("--scenario-config-dir"))
    inventory = load_lab_config(config_dir / "devices.yaml")
    selected_serials = {device.serial_number for device in selected.devices.values()}
    for name, device in inventory.devices.items():
        if device.serial_number in selected_serials:
            continue
        try:
            create_flash_backend(device, artifact_manager.session_path("inventory-parking.log")).park()
        except FlashBackendError as exc:
            warnings.warn(
                f"failed to park unselected scenario DUT '{name}' in end-of-session safe state: {exc}",
                stacklevel=1,
            )


def _load_active_lab_config(config: pytest.Config) -> LabConfig | None:
    cached = getattr(config, "_hil_loaded_lab_config", None)
    if isinstance(cached, LabConfig):
        return cached

    scenario_name = config.getoption("--scenario")
    if not scenario_name:
        return None
    config_dir = _resolve_scenario_config_dir(config.getoption("--scenario-config-dir"))
    loaded = load_lab_config_from_scenario(config_dir, scenario_name)
    setattr(config, "_hil_test_groups", load_scenario_test_groups(config_dir, scenario_name))
    setattr(config, "_hil_loaded_lab_config", loaded)
    return loaded


def _artifact_manager_from_config(config: pytest.Config) -> ArtifactManager | None:
    value = getattr(config, "_hil_artifact_manager", None)
    if isinstance(value, ArtifactManager):
        return value
    return None


def _pytest_log_path(config: pytest.Config) -> Path | None:
    value = getattr(config, "_hil_pytest_log_path", None)
    if isinstance(value, Path):
        return value
    return None


def _append_pytest_log(config: pytest.Config, text: str) -> None:
    path = _pytest_log_path(config)
    if path is None:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8") as fp:
        fp.write(text)
        fp.write("\n")


def _append_device_baseline_log(artifact_manager: ArtifactManager, dut_name: str, text: str) -> None:
    path = _dut_session_path(artifact_manager, dut_name, "baseline.log")
    with path.open("a", encoding="utf-8") as fp:
        fp.write(text)
        fp.write("\n")


def _normalize_baseline_params(params: dict[str, object]) -> dict[str, object]:
    normalized: dict[str, object] = {}
    for key, value in params.items():
        if isinstance(value, str) and key in _IPV4_PARAM_KEYS:
            try:
                normalized[key] = coerce_ipv4_u32(value, field_name=key)
                continue
            except ValueError:
                pass
        normalized[key] = value
    return normalized


def _is_transient_serial_error(exc: Exception) -> bool:
    text = str(exc).lower()
    return (
        "input/output error" in text
        or "no such device" in text
        or "errno 19" in text
        or "serial response sequence mismatch" in text
        or "serial response timed out" in text
        or "serial write timed out" in text
        or "/dev/serial/" in text
    )


def _baseline_config_path(set_path: str) -> str | None:
    if not set_path.endswith("/set"):
        return None
    return set_path[: -len("/set")] + "/config"


def _value_matches(actual: object, expected: object) -> bool:
    if actual == expected:
        return True
    if isinstance(expected, int) and isinstance(actual, str):
        try:
            return actual == format_ipv4_u32(expected)
        except ValueError:
            return False
    return False


def _baseline_command_already_applied(device: DeviceHarness, path: str, params: dict[str, object]) -> bool:
    config_path = _baseline_config_path(path)
    if config_path is None:
        return False
    response = device.control.command(config_path)
    if not response.ok:
        return False
    for key, value in params.items():
        if key not in response.payload:
            continue
        if not _value_matches(response.payload.get(key), value):
            return False
    return True


def _first_pool_id(device: DeviceHarness) -> str:
    response = device.control.command("/ip/pool/list")
    response.expect_ok()
    items = response.payload.get("items")
    if not isinstance(items, list) or not items:
        raise ValueError("cannot resolve first pool id from /ip/pool/list")
    first = items[0]
    if not isinstance(first, dict):
        raise ValueError("cannot resolve first pool id from /ip/pool/list")
    pool_id = first.get("id")
    if not isinstance(pool_id, str) or not pool_id:
        raise ValueError("cannot resolve first pool id from /ip/pool/list")
    return pool_id


def _first_dhcps_id(device: DeviceHarness) -> str:
    response = device.control.command("/ip/dhcps/list")
    response.expect_ok()
    items = response.payload.get("items")
    if not isinstance(items, list) or not items:
        raise ValueError("cannot resolve first dhcp server id from /ip/dhcps/list")
    first = items[0]
    if not isinstance(first, dict):
        raise ValueError("cannot resolve first dhcp server id from /ip/dhcps/list")
    server_id = first.get("id")
    if not isinstance(server_id, str) or not server_id:
        raise ValueError("cannot resolve first dhcp server id from /ip/dhcps/list")
    return server_id


def _list_ids(payload: dict[str, object]) -> list[str]:
    items = payload.get("items")
    if not isinstance(items, list):
        return []
    ids: list[str] = []
    for item in items:
        if not isinstance(item, dict):
            continue
        value = item.get("id")
        if isinstance(value, str) and value:
            ids.append(value)
    return ids


def _command_with_recovery_retry(device: DeviceHarness, path: str, /, *, mutating: bool | None = None, **params: object):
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


def _usb_pool_and_server_ids(device: DeviceHarness) -> tuple[str, str]:
    dhcps_list = _command_with_recovery_retry(device, "/ip/dhcps/list")
    dhcps_list.expect_ok()
    server_ids = _list_ids(dhcps_list.payload)
    if not server_ids:
        raise ValueError("cannot resolve DHCP server ids from /ip/dhcps/list")

    selected_server_id = server_ids[0]
    for server_id in server_ids:
        cfg = _command_with_recovery_retry(device, f"/ip/dhcps/{server_id}/config")
        if not cfg.ok:
            continue
        source_interface = cfg.payload.get("source_interface")
        pool_id = cfg.payload.get("pool")
        if source_interface == "us0" and isinstance(pool_id, str) and pool_id:
            return (pool_id, server_id)
        if source_interface == "us0":
            selected_server_id = server_id

    pool_list = _command_with_recovery_retry(device, "/ip/pool/list")
    pool_list.expect_ok()
    pool_ids = _list_ids(pool_list.payload)
    if not pool_ids:
        raise ValueError("cannot resolve pool ids from /ip/pool/list")

    items = pool_list.payload.get("items")
    if not isinstance(items, list):
        items = []
    for item in items:
        if not isinstance(item, dict):
            continue
        pool_id = item.get("id")
        if not isinstance(pool_id, str) or not pool_id:
            continue
        source_interface = item.get("source_interface")
        if source_interface == "us0":
            return (pool_id, selected_server_id)
    return (pool_ids[0], selected_server_id)


def _set_usb_dhcp_enabled(device: DeviceHarness, *, enabled: bool) -> None:
    pool_id, server_id = _usb_pool_and_server_ids(device)
    _command_with_recovery_retry(
        device,
        f"/ip/pool/{pool_id}/set",
        mutating=True,
        enabled=enabled,
    ).expect_ok()
    _command_with_recovery_retry(
        device,
        f"/ip/dhcps/{server_id}/set",
        mutating=True,
        enabled=enabled,
    ).expect_ok()


def _resolve_dynamic_baseline(
    device: DeviceHarness,
    path: str,
    params: dict[str, object],
    cache: dict[str, str],
) -> tuple[str, dict[str, object]]:
    if "first_pool" not in cache and ("{first_pool}" in path or "{first_pool}" in map(str, params.values())):
        cache["first_pool"] = _first_pool_id(device)
    if "first_dhcps" not in cache and ("{first_dhcps}" in path or "{first_dhcps}" in map(str, params.values())):
        cache["first_dhcps"] = _first_dhcps_id(device)

    resolved_path = path
    resolved_params: dict[str, object] = {}
    for token, value in cache.items():
        resolved_path = resolved_path.replace(f"{{{token}}}", value)
    for key, value in params.items():
        if isinstance(value, str):
            resolved = value
            for token, token_value in cache.items():
                resolved = resolved.replace(f"{{{token}}}", token_value)
            resolved_params[key] = resolved
        else:
            resolved_params[key] = value
    return resolved_path, resolved_params


def _dut_session_path(artifact_manager: ArtifactManager, dut_name: str, relative: str) -> Path:
    path = artifact_manager.root / "duts" / dut_name / "session" / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    return path


def _latest_bootstrap_code(
    *,
    artifact_manager: ArtifactManager,
    dut_name: str,
    timeout_s: float,
    since_offset: int,
) -> str:
    return wait_for_bootstrap_code_in_log(
        log_path=_dut_session_path(artifact_manager, dut_name, "uart-session.log"),
        timeout_s=timeout_s,
        since_offset=since_offset,
    )


def _bootstrap_install_with_retry(
    *,
    device: DeviceHarness,
    dut_name: str,
    artifact_manager: ArtifactManager,
    timeout_s: float,
    initial_code: str | None,
    bootstrap_public_key: bytes,
) -> str:
    tried_codes: list[str] = []
    code = initial_code
    attempts = 3
    for _ in range(attempts):
        if code is None:
            code = _latest_bootstrap_code(
                artifact_manager=artifact_manager,
                dut_name=dut_name,
                timeout_s=timeout_s,
                since_offset=device.bootstrap_log_offset,
            )
        tried_codes.append(code)
        response = device.control.bootstrap_install(code, bootstrap_public_key)
        if response.ok:
            return code
        if response.error != "invalid_bootstrap_code":
            response.expect_ok()
        try:
            device.wait_for_bootstrap_surface()
        except Exception:  # noqa: BLE001
            pass
        code = _latest_bootstrap_code(
            artifact_manager=artifact_manager,
            dut_name=dut_name,
            timeout_s=timeout_s,
            since_offset=0,
        )
    raise AssertionError(
        f"bootstrap/install failed after {attempts} attempts for {dut_name}; "
        f"tried_codes={tried_codes}"
    )


def _bootstrap_entry_once(
    *,
    request: pytest.FixtureRequest,
    lab_config: LabConfig,
    artifact_manager: ArtifactManager,
    dut_name: str,
    device: DeviceHarness,
) -> DeviceHarness:
    schema = device.control.command("/crypto/schema")
    schema.expect_ok()
    bootstrap_supported = "bootstrap/install" in _schema_paths(schema.payload)

    bootstrap_code = request.config.getoption("--bootstrap-code")
    if not bootstrap_supported:
        # Bootstrap may already be completed by earlier bootstrap-marked tests.
        device.wait_for_owned_surface()
        return device

    if bootstrap_code is None:
        bootstrap_code = device.observed_bootstrap_code

    admin_key = Ed25519PrivateKey.generate()
    private_pem = admin_key.private_bytes(
        encoding=serialization.Encoding.PEM,
        format=serialization.PrivateFormat.PKCS8,
        encryption_algorithm=serialization.NoEncryption(),
    )
    admin_key_path = _dut_session_path(artifact_manager, dut_name, "bootstrap-admin-key.pem")
    admin_key_path.write_bytes(private_pem)

    device.control.set_admin_private_key(admin_key)
    bootstrap_public_key = admin_key.public_key().public_bytes_raw()
    _bootstrap_install_with_retry(
        device=device,
        dut_name=dut_name,
        artifact_manager=artifact_manager,
        timeout_s=lab_config.timeouts.boot_s,
        initial_code=bootstrap_code,
        bootstrap_public_key=bootstrap_public_key,
    )

    device.wait_for_owned_surface()
    device_info = device.control.command("/crypto/device")
    device_info.expect_ok()
    key_id_value = device_info.payload.get("key_id")
    key_id_hex = key_id_value.hex() if isinstance(key_id_value, (bytes, bytearray)) else ""
    device_info_path = _dut_session_path(artifact_manager, dut_name, "bootstrap-device-identity.json")
    device_info_path.write_text(
        "{\n"
        f'  "status": "{device_info.status}",\n'
        f'  "key_id_hex": "{key_id_hex}"\n'
        "}\n",
        encoding="utf-8",
    )
    return device


def pytest_sessionstart(session: pytest.Session) -> None:
    global _ACTIVE_PYTEST_CONFIG
    config = session.config
    _ACTIVE_PYTEST_CONFIG = config
    lab_cfg = _load_active_lab_config(config)
    if lab_cfg is None:
        return
    root_option = config.getoption("--hil-artifacts")
    if root_option == "/tmp/hil-artifacts":
        root_option = lab_cfg.artifacts.root
    manager = ArtifactManager.create(root_option)
    setattr(config, "_hil_artifact_manager", manager)
    _park_unselected_scenario_devices(config, lab_cfg, manager)
    log_path = manager.session_path("pytest-output.log")
    setattr(config, "_hil_pytest_log_path", log_path)
    started = datetime.now(timezone.utc).isoformat(timespec="seconds")
    _append_pytest_log(config, f"pytest session start: {started}")


def pytest_runtest_logreport(report: pytest.TestReport) -> None:
    config = _ACTIVE_PYTEST_CONFIG
    if config is None:
        return
    if report.when not in {"setup", "call"}:
        return
    line = f"{report.nodeid} [{report.when}] {report.outcome}"
    _append_pytest_log(config, line)
    if report.outcome == "skipped":
        reason = str(report.longrepr)
        _append_pytest_log(config, f"  reason: {reason}")
    if report.outcome == "failed":
        _append_pytest_log(config, f"  failure: {report.longreprtext}")


def pytest_terminal_summary(terminalreporter: pytest.TerminalReporter, exitstatus: int, config: pytest.Config) -> None:
    _append_pytest_log(config, f"exit status: {exitstatus}")
    for key in ["passed", "failed", "skipped", "error"]:
        reports = terminalreporter.stats.get(key, [])
        if reports:
            _append_pytest_log(config, f"{key}: {len(reports)}")


@pytest.fixture(scope="session")
def lab_config(request: pytest.FixtureRequest) -> LabConfig:
    loaded = _load_active_lab_config(request.config)
    if loaded is None:
        pytest.skip("HIL disabled: pass --scenario to enable hardware tests")
    return loaded


@pytest.fixture(scope="session")
def artifact_manager(request: pytest.FixtureRequest, lab_config: LabConfig) -> ArtifactManager:
    existing = _artifact_manager_from_config(request.config)
    if existing is not None:
        return existing
    root = request.config.getoption("--hil-artifacts")
    if root == "/tmp/hil-artifacts":
        root = lab_config.artifacts.root
    manager = ArtifactManager.create(root)
    setattr(request.config, "_hil_artifact_manager", manager)
    return manager


@pytest.fixture(scope="session")
def dut_name(request: pytest.FixtureRequest, lab_config: LabConfig) -> str:
    parametrized = getattr(request, "param", None)
    if isinstance(parametrized, str) and parametrized:
        return parametrized
    selected = request.config.getoption("--dut")
    if selected:
        return selected
    return lab_config.first_device_name()


def _resolve_firmware_image(config: pytest.Config, lab_config: LabConfig, dut: str) -> Path:
    override = config.getoption("--fw-image")
    if override is not None:
        path = Path(override)
    else:
        device_cfg = lab_config.get_device(dut)
        candidate = device_cfg.firmware_image or lab_config.firmware.default_image
        if candidate is None:
            raise ValueError(
                f"firmware image required for '{dut}': pass --fw-image, set devices.{dut}.firmware_image, "
                "or set firmware.default_image"
            )
        path = Path(candidate)
    if not path.exists():
        raise FileNotFoundError(f"firmware image '{path}' does not exist")
    return path


def _preflight_flash_backends(
    lab_config: LabConfig,
    artifact_manager: ArtifactManager,
    dut_names: list[str],
) -> None:
    failures: list[str] = []
    workers = max(1, len(dut_names))
    with ThreadPoolExecutor(max_workers=workers, thread_name_prefix="hil-preflight") as executor:
        by_future = {}
        for dut_name in dut_names:
            device_cfg = lab_config.get_device(dut_name)
            backend = create_flash_backend(
                device_cfg,
                _dut_session_path(artifact_manager, dut_name, "flash-preflight.log"),
            )
            by_future[executor.submit(backend.preflight)] = dut_name
        for future in as_completed(by_future):
            dut_name = by_future[future]
            try:
                future.result()
            except FlashBackendError as exc:
                failures.append(f"{dut_name}: {exc}")
            except Exception as exc:  # noqa: BLE001
                failures.append(f"{dut_name}: {exc}")
    if failures:
        pytest.exit(
            "Provisioning preflight failed; aborting before erase/flash.\n" + "\n".join(failures),
            returncode=2,
        )


def _erase_for_mode(device: DeviceHarness, lab_config: LabConfig, erase_mode: str) -> None:
    if erase_mode == "all":
        device.flash.erase_all()
        return
    if erase_mode == "range":
        start = lab_config.firmware.erase_range_start
        end = lab_config.firmware.erase_range_end
        if start is None or end is None:
            flash_size_mb = device.config.flash_size_mb or lab_config.firmware.flash_size_mb
            lfs_partition_size_bytes = (
                device.config.lfs_partition_size_bytes
                or lab_config.firmware.lfs_partition_size_bytes
                or 131072
            )
            if flash_size_mb is not None:
                start, end = erase_range_for_lfs_partition(flash_size_mb, lfs_partition_size_bytes)
        if start is None or end is None:
            raise ValueError(
                "erase_mode=range requires firmware.erase_range_start+end "
                "or flash_size_mb (device/firmware) to derive LittleFS partition erase range"
            )
        device.flash.erase_range(start, end)
        return
    if erase_mode == "none":
        return
    raise ValueError(f"unsupported erase mode: {erase_mode}")


def _finalize_entry_state(
    dut_name: str,
    entry: _ProvisionedEntry,
    lab_config: LabConfig,
    erase_mode: str,
    leave_in_bootsel: bool,
    *,
    context: str,
) -> None:
    try:
        boot_start = f"0x{_FINAL_BOOT_REGION_START:08x}"
        boot_end = f"0x{(_FINAL_BOOT_REGION_START + _FINAL_BOOT_REGION_ERASE_BYTES - 1):08x}"
        # Always sanitize flash head so power-cycle cannot boot stale firmware
        # from a previous HIL run.
        entry.device.flash.erase_range(boot_start, boot_end)
    except Exception as exc:  # noqa: BLE001
        warnings.warn(
            f"failed final boot-region erase for {dut_name} ({context}): {exc}",
            stacklevel=1,
        )
    try:
        _erase_for_mode(entry.device, lab_config, erase_mode)
    except Exception as exc:  # noqa: BLE001
        warnings.warn(
            f"failed final erase for {dut_name} ({context}): {exc}",
            stacklevel=1,
        )
    if leave_in_bootsel:
        try:
            entry.device.flash.park()
        except FlashBackendError as exc:
            warnings.warn(
                f"failed to leave device in safe end-of-session state for {dut_name} ({context}): {exc}",
                stacklevel=1,
            )


def _provision_single_entry(
    *,
    dut_name: str,
    request_config: pytest.Config,
    lab_config: LabConfig,
    artifact_manager: ArtifactManager,
    erase_mode: str,
) -> _ProvisionedEntry:
    config = lab_config.get_device(dut_name)
    firmware_image = _resolve_firmware_image(request_config, lab_config, dut_name)
    flash = create_flash_backend(config, _dut_session_path(artifact_manager, dut_name, "flash.log"))
    control = HilControlClient(
        config.control.uri,
        timeout_s=lab_config.timeouts.request_s,
        reconnect_timeout_s=max(lab_config.timeouts.reboot_s, 30.0),
        transcript_path=_dut_session_path(artifact_manager, dut_name, "control.json"),
    )
    session_uart_log = _dut_session_path(artifact_manager, dut_name, "uart-session.log")
    session_uart_capture = UartLogCapture(
        port=config.debug_uart.port,
        baud=config.debug_uart.baud,
        output_path=session_uart_log,
    )
    session_uart_capture.start()
    device = DeviceHarness(config=config, timeouts=lab_config.timeouts, flash=flash, control=control)
    entry = _ProvisionedEntry(device=device, uart_capture=session_uart_capture)

    try:
        _erase_for_mode(device, lab_config, erase_mode)

        try:
            device.bootstrap_log_offset = session_uart_log.stat().st_size
        except FileNotFoundError:
            device.bootstrap_log_offset = 0
        flash.load_execute(firmware_image)
        device.wait_for_bootstrap_surface()
        try:
            device.observed_bootstrap_code = wait_for_bootstrap_code_in_log(
                log_path=session_uart_log,
                timeout_s=lab_config.timeouts.boot_s,
                since_offset=device.bootstrap_log_offset,
            )
        except TimeoutError:
            device.observed_bootstrap_code = None

        schema = device.control.command("/crypto/schema")
        schema.expect_ok()
        schema_has_bootstrap = "bootstrap/install" in _schema_paths(schema.payload)
        uart_text = session_uart_log.read_text(encoding="utf-8", errors="ignore")
        uart_has_bootstrap_code = _BOOTSTRAP_UART_RE.search(uart_text) is not None
        if not schema_has_bootstrap or not uart_has_bootstrap_code:
            raise AssertionError(
                "Device is not in bootstrap mode after erase+flash.\n"
                f"control check (/crypto/schema has bootstrap/install): {schema_has_bootstrap}\n"
                f"uart check (contains 'bootstrap code=XXXX'): {uart_has_bootstrap_code}\n"
                f"UART bootstrap log: {session_uart_log}"
            )
        return entry
    except Exception:  # noqa: BLE001
        session_uart_capture.stop()
        device.close()
        raise


@pytest.fixture(scope="session")
def _provisioned_entries(
    request: pytest.FixtureRequest,
    lab_config: LabConfig,
    artifact_manager: ArtifactManager,
) -> dict[str, _ProvisionedEntry]:
    entries: dict[str, _ProvisionedEntry] = {}
    erase_mode = request.config.getoption("--erase-mode") or lab_config.firmware.erase_mode
    selected_dut = request.config.getoption("--dut")
    dut_names = [selected_dut] if selected_dut else list(lab_config.devices.keys())
    _preflight_flash_backends(lab_config, artifact_manager, dut_names)

    try:
        workers = max(1, len(dut_names))
        failures: list[str] = []
        with ThreadPoolExecutor(max_workers=workers, thread_name_prefix="hil-provision") as executor:
            by_future = {
                executor.submit(
                    _provision_single_entry,
                    dut_name=dut_name,
                    request_config=request.config,
                    lab_config=lab_config,
                    artifact_manager=artifact_manager,
                    erase_mode=erase_mode,
                ): dut_name
                for dut_name in dut_names
            }
            for future in as_completed(by_future):
                dut_name = by_future[future]
                try:
                    entries[dut_name] = future.result()
                except Exception as exc:  # noqa: BLE001
                    failures.append(f"{dut_name}: {exc}")
        if failures:
            raise RuntimeError("\n".join(failures))
    except Exception as exc:  # noqa: BLE001
        leave_in_bootsel = not request.config.getoption("--no-final-bootsel")
        for dut_name, entry in entries.items():
            try:
                _finalize_entry_state(
                    dut_name,
                    entry,
                    lab_config,
                    erase_mode,
                    leave_in_bootsel,
                    context="after provisioning failure",
                )
            finally:
                entry.uart_capture.stop()
                entry.device.close()
        pytest.exit(
            "Provisioning failed; aborting session to avoid repeated flash attempts.\n"
            f"{exc}",
            returncode=2,
        )

    yield entries

    leave_in_bootsel = not request.config.getoption("--no-final-bootsel")
    for dut_name, entry in entries.items():
        try:
            _finalize_entry_state(
                dut_name,
                entry,
                lab_config,
                erase_mode,
                leave_in_bootsel,
                context="session end",
            )
        finally:
            entry.uart_capture.stop()
            entry.device.close()


@pytest.fixture(scope="session")
def provisioned_device(dut_name: str, _provisioned_entries: dict[str, _ProvisionedEntry]) -> DeviceHarness:
    return _provisioned_entries[dut_name].device


@pytest.fixture(scope="session")
def bootstrapped_entries(
    request: pytest.FixtureRequest,
    lab_config: LabConfig,
    artifact_manager: ArtifactManager,
    _provisioned_entries: dict[str, _ProvisionedEntry],
) -> dict[str, DeviceHarness]:
    bootstrapped: dict[str, DeviceHarness] = {}
    for dut_name, entry in _provisioned_entries.items():
        bootstrapped[dut_name] = _bootstrap_entry_once(
            request=request,
            lab_config=lab_config,
            artifact_manager=artifact_manager,
            dut_name=dut_name,
            device=entry.device,
        )
    return bootstrapped


@pytest.fixture(scope="session")
def bootstrapped_device(dut_name: str, bootstrapped_entries: dict[str, DeviceHarness]) -> DeviceHarness:
    return bootstrapped_entries[dut_name]


@pytest.fixture(scope="session")
def configured_device(
    lab_config: LabConfig,
    artifact_manager: ArtifactManager,
    dut_name: str,
    bootstrapped_device: DeviceHarness,
) -> DeviceHarness:
    config = lab_config.get_device(dut_name)
    if not config.baseline_commands:
        _append_device_baseline_log(artifact_manager, dut_name, "no baseline commands configured")
        return bootstrapped_device

    _append_device_baseline_log(
        artifact_manager,
        dut_name,
        f"applying {len(config.baseline_commands)} baseline commands",
    )
    dynamic_cache: dict[str, str] = {}
    for index, command in enumerate(config.baseline_commands, start=1):
        resolved_path, resolved_raw_params = _resolve_dynamic_baseline(
            bootstrapped_device,
            command.path,
            command.params,
            dynamic_cache,
        )
        normalized_params = _normalize_baseline_params(resolved_raw_params)
        _append_device_baseline_log(
            artifact_manager,
            dut_name,
            f"{index}. {resolved_path} params={normalized_params}",
        )
        try:
            response = bootstrapped_device.control.command(resolved_path, mutating=True, **normalized_params)
        except Exception as exc:  # noqa: BLE001
            if not _is_transient_serial_error(exc):
                raise
            _append_device_baseline_log(
                artifact_manager,
                dut_name,
                f"{index}. transient serial error, retrying after owned-surface wait: {exc}",
            )
            bootstrapped_device.wait_for_owned_surface()
            if _baseline_command_already_applied(bootstrapped_device, resolved_path, normalized_params):
                _append_device_baseline_log(
                    artifact_manager,
                    dut_name,
                    f"{index}. command appears already applied after reconnect",
                )
                continue
            response = bootstrapped_device.control.command(resolved_path, mutating=True, **normalized_params)
        response.expect_ok()
        bootstrapped_device.wait_for_owned_surface()

    _append_device_baseline_log(artifact_manager, dut_name, "baseline applied, rebooting device")
    reboot = bootstrapped_device.control.command("/system/reboot", mutating=True)
    reboot.expect_ok()
    bootstrapped_device.wait_for_owned_surface()
    _append_device_baseline_log(artifact_manager, dut_name, "baseline reboot complete, device owned surface ready")
    return bootstrapped_device


@pytest.fixture()
def ensure_usb_dhcp_ready(configured_device: DeviceHarness) -> DeviceHarness:
    """Ensure USB DHCP service state is enabled before and after each dependent test."""

    config = configured_device.config
    if not config.capabilities.usb_eth or config.usb_network is None:
        yield configured_device
        return

    try:
        _set_usb_dhcp_enabled(configured_device, enabled=True)
        configured_device.wait_for_owned_surface()
    except Exception as exc:  # noqa: BLE001
        pytest.skip(f"failed to prepare USB DHCP state: {exc}")

    yield configured_device

    try:
        _set_usb_dhcp_enabled(configured_device, enabled=True)
        configured_device.wait_for_owned_surface()
    except Exception as exc:  # noqa: BLE001
        warnings.warn(f"failed to restore USB DHCP state after test: {exc}", stacklevel=1)


@pytest.fixture(autouse=True)
def _ensure_owned_device_configured(request: pytest.FixtureRequest) -> None:
    if request.node.get_closest_marker("owned") is None:
        return
    request.getfixturevalue("configured_device")


@pytest.fixture()
def uart_log_capture(
    request: pytest.FixtureRequest,
    artifact_manager: ArtifactManager,
    dut_name: str,
) -> Path:
    return _dut_session_path(artifact_manager, dut_name, "uart-session.log")


@pytest.fixture(scope="session")
def mikrotik(lab_config: LabConfig) -> MikrotikSshClient:
    """RouterOS SSH helper for HIL network-layer probes."""

    cfg = lab_config.mikrotik
    if cfg is None:
        raise ValueError("missing required 'mikrotik' section in lab.yaml for tests using the mikrotik fixture")
    return MikrotikSshClient(
        host=cfg.host,
        user=cfg.user,
        port=cfg.port,
        password=cfg.password,
        connect_timeout_s=cfg.connect_timeout_s,
        command_timeout_s=cfg.command_timeout_s,
    )


@pytest.fixture()
def mikrotik_sniffer(
    request: pytest.FixtureRequest,
    mikrotik: MikrotikSshClient,
    artifact_manager: ArtifactManager,
):
    """Factory fixture to start RouterOS sniffer and collect pcap artifacts.

    Usage:
      capture = mikrotik_sniffer(interface=\"ether3\", filter_ip=\"192.168.40.32\")
      ...
      pcap_path = capture.stop_and_collect()
    """

    active: list[MikrotikSnifferCapture] = []

    def _start(*, interface: str | None = None, filter_ip: str | None = None, file_limit_kib: int = 4096) -> MikrotikSnifferCapture:
        stem = f"hil-{uuid.uuid4().hex[:10]}"
        iface_name = interface if interface else "all"
        enabled = True
        try:
            mikrotik.sniffer_start(
                file_stem=stem,
                interface=interface,
                filter_ip=filter_ip,
                file_limit_kib=file_limit_kib,
            )
        except Exception as exc:  # noqa: BLE001
            warnings.warn(f"failed to start MikroTik sniffer capture: {exc}", stacklevel=1)
            enabled = False
        capture = MikrotikSnifferCapture(
            client=mikrotik,
            artifact_manager=artifact_manager,
            nodeid=request.node.nodeid,
            interface=iface_name,
            file_stem=stem if enabled else "",
            enabled=enabled,
        )
        active.append(capture)
        return capture

    yield _start

    for capture in active:
        try:
            capture.stop_and_collect()
        except Exception as exc:  # noqa: BLE001
            try:
                node_hint = _sniffer_artifact_basename(request.node.nodeid)
                err_path = artifact_manager.session_path(f"{node_hint}.error")
                with err_path.open("a", encoding="utf-8") as handle:
                    handle.write(f"failed to stop/collect capture: {exc}\n")
            except Exception:  # noqa: BLE001
                pass
            warnings.warn(f"failed to stop/collect MikroTik sniffer capture: {exc}", stacklevel=1)
