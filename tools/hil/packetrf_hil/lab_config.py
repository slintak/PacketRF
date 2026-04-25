"""YAML-backed lab configuration model for HIL provisioning and tests."""

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
import re
from typing import Any

import yaml


@dataclass(frozen=True)
class ControlConfig:
    transport: str
    uri: str


@dataclass(frozen=True)
class DebugUartConfig:
    port: str
    baud: int = 115200


@dataclass(frozen=True)
class UsbNetworkConfig:
    host_interface: str | None
    expected_device_ip: str
    expected_host_ip: str | None
    manage_host_ip: bool = True


@dataclass(frozen=True)
class Capabilities:
    usb_eth: bool = False
    w5500: bool = False
    npr: bool = False


@dataclass(frozen=True)
class BaselineCommand:
    path: str
    params: dict[str, Any] = field(default_factory=dict)


@dataclass(frozen=True)
class FlashConfig:
    transport: str = "picotool"
    selector: str | None = None
    debug_probe_serial: str | None = None
    openocd_bin: str = "openocd"
    openocd_interface: str = "interface/cmsis-dap.cfg"
    openocd_target: str = "target/rp2350.cfg"
    openocd_speed_khz: int = 5000
    openocd_scripts_dir: str | None = None


@dataclass(frozen=True)
class DeviceConfig:
    name: str
    label: str
    hw_variant: str
    serial_number: str
    flash: FlashConfig
    control: ControlConfig
    debug_uart: DebugUartConfig
    usb_network: UsbNetworkConfig | None
    w5500_network: UsbNetworkConfig | None
    capabilities: Capabilities
    baseline_commands: tuple[BaselineCommand, ...] = ()
    firmware_image: str | None = None
    flash_size_mb: int | None = None
    lfs_partition_size_bytes: int | None = None


@dataclass(frozen=True)
class Timeouts:
    boot_s: float = 20.0
    request_s: float = 3.0
    reboot_s: float = 20.0


@dataclass(frozen=True)
class FirmwareConfig:
    default_image: str | None = None
    erase_mode: str = "all"
    flash_size_mb: int | None = None
    lfs_partition_size_bytes: int | None = None
    erase_range_start: str | None = None
    erase_range_end: str | None = None


@dataclass(frozen=True)
class ArtifactsConfig:
    root: str = "/tmp/hil-artifacts"


@dataclass(frozen=True)
class MikrotikConfig:
    """RouterOS SSH access parameters used by network-layer HIL probes."""

    host: str
    port: int = 22
    user: str = "admin"
    password: str = ""
    connect_timeout_s: float = 4.0
    command_timeout_s: float = 20.0


@dataclass(frozen=True)
class LabConfig:
    devices: dict[str, DeviceConfig]
    timeouts: Timeouts
    firmware: FirmwareConfig
    artifacts: ArtifactsConfig
    mikrotik: MikrotikConfig | None = None

    def get_device(self, name: str) -> DeviceConfig:
        try:
            return self.devices[name]
        except KeyError as exc:
            raise KeyError(f"device '{name}' not found in lab config") from exc

    def first_device_name(self) -> str:
        if not self.devices:
            raise ValueError("lab config has no devices")
        return next(iter(self.devices.keys()))


def _expect_map(value: Any, field_name: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise ValueError(f"{field_name} must be a mapping")
    return value


def _expect_str(value: Any, field_name: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{field_name} must be a non-empty string")
    return value.strip()


def _expect_int(value: Any, field_name: str, default: int | None = None) -> int:
    if value is None:
        if default is None:
            raise ValueError(f"{field_name} must be an integer")
        return default
    if not isinstance(value, int):
        raise ValueError(f"{field_name} must be an integer")
    return value


def _expect_float(value: Any, field_name: str, default: float) -> float:
    if value is None:
        return default
    if isinstance(value, int):
        return float(value)
    if isinstance(value, float):
        return value
    raise ValueError(f"{field_name} must be numeric")


def _expect_hex_addr(value: Any, field_name: str) -> str:
    if isinstance(value, int):
        if value < 0:
            raise ValueError(f"{field_name} must be non-negative")
        return f"0x{value:08x}"
    if isinstance(value, str):
        text = value.strip()
        if not text:
            raise ValueError(f"{field_name} must be a non-empty string")
        return text
    raise ValueError(f"{field_name} must be a hex string or integer")


def _normalize_picotool_serial(value: str) -> str:
    text = value.strip()
    # Picotool serial matching is case-sensitive for hex-like IDs on some setups.
    if re.fullmatch(r"[0-9a-fA-F]+", text):
        return text.upper()
    return text


def _flash_size_bytes_from_mb(flash_size_mb: int) -> int:
    if flash_size_mb <= 0:
        raise ValueError("firmware.flash_size_mb must be positive")
    return flash_size_mb * 1024 * 1024


def _resolve_lfs_partition_size_bytes(raw_value: Any, field_name: str) -> int:
    if raw_value is None:
        return 131072
    value = _expect_int(raw_value, field_name)
    if value <= 0:
        raise ValueError(f"{field_name} must be positive")
    if value % 4096 != 0:
        raise ValueError(f"{field_name} must be a multiple of 4096")
    return value


def erase_range_for_lfs_partition(
    flash_size_mb: int,
    lfs_partition_size_bytes: int,
) -> tuple[str, str]:
    flash_size_bytes = _flash_size_bytes_from_mb(flash_size_mb)
    if lfs_partition_size_bytes <= 0:
        raise ValueError("lfs_partition_size_bytes must be positive")
    if lfs_partition_size_bytes > flash_size_bytes:
        raise ValueError("lfs_partition_size_bytes must be <= flash size")
    flash_base = 0x10000000
    start_offset = flash_size_bytes - lfs_partition_size_bytes
    start = flash_base + start_offset
    end = start + lfs_partition_size_bytes - 1
    return (f"0x{start:08x}", f"0x{end:08x}")


def _to_capabilities(raw: dict[str, Any] | None) -> Capabilities:
    source = raw or {}
    return Capabilities(
        usb_eth=bool(source.get("usb_eth", False)),
        w5500=bool(source.get("w5500", False)),
        npr=bool(source.get("npr", False)),
    )


def _to_network(raw: dict[str, Any] | None, field_prefix: str) -> UsbNetworkConfig | None:
    if raw is None:
        return None
    host_interface_raw = raw.get("host_interface")
    host_interface: str | None = None
    if host_interface_raw is not None:
        host_interface = _expect_str(host_interface_raw, f"{field_prefix}.host_interface")
    host_ip_raw = raw.get("expected_host_ip")
    expected_host_ip: str | None = None
    if host_ip_raw is not None:
        expected_host_ip = _expect_str(host_ip_raw, f"{field_prefix}.expected_host_ip")
    return UsbNetworkConfig(
        host_interface=host_interface,
        expected_device_ip=_expect_str(raw.get("expected_device_ip"), f"{field_prefix}.expected_device_ip"),
        expected_host_ip=expected_host_ip,
        manage_host_ip=bool(raw.get("manage_host_ip", True)),
    )


def _expect_scalar(value: Any, field_name: str) -> Any:
    if isinstance(value, (str, int, float, bool)) or value is None:
        return value
    raise ValueError(f"{field_name} must be a scalar (str/int/float/bool/null)")


def _to_baseline_commands(raw: dict[str, Any] | None, field_prefix: str) -> tuple[BaselineCommand, ...]:
    if raw is None:
        return ()
    commands_raw = raw.get("commands", [])
    if not isinstance(commands_raw, list):
        raise ValueError(f"{field_prefix}.commands must be a list")
    commands: list[BaselineCommand] = []
    for index, item in enumerate(commands_raw):
        if not isinstance(item, dict):
            raise ValueError(f"{field_prefix}.commands[{index}] must be a mapping")
        path = _expect_str(item.get("path"), f"{field_prefix}.commands[{index}].path")
        params_raw = item.get("params", {})
        if not isinstance(params_raw, dict):
            raise ValueError(f"{field_prefix}.commands[{index}].params must be a mapping")
        params: dict[str, Any] = {}
        for key, value in params_raw.items():
            key_name = _expect_str(key, f"{field_prefix}.commands[{index}].params key")
            params[key_name] = _expect_scalar(value, f"{field_prefix}.commands[{index}].params.{key_name}")
        commands.append(BaselineCommand(path=path, params=params))
    return tuple(commands)


def _to_device(name: str, raw: dict[str, Any]) -> DeviceConfig:
    control_raw = _expect_map(raw.get("control"), f"devices.{name}.control")
    debug_raw = _expect_map(raw.get("debug_uart"), f"devices.{name}.debug_uart")
    usb_raw = raw.get("usb_network")
    if usb_raw is not None:
        usb_raw = _expect_map(usb_raw, f"devices.{name}.usb_network")
    w5500_raw = raw.get("w5500_network")
    if w5500_raw is not None:
        w5500_raw = _expect_map(w5500_raw, f"devices.{name}.w5500_network")
    caps_raw = raw.get("capabilities")
    if caps_raw is not None:
        caps_raw = _expect_map(caps_raw, f"devices.{name}.capabilities")
    baseline_raw = raw.get("baseline")
    if baseline_raw is not None:
        baseline_raw = _expect_map(baseline_raw, f"devices.{name}.baseline")
    flash_raw = raw.get("flash")
    if flash_raw is not None:
        flash_raw = _expect_map(flash_raw, f"devices.{name}.flash")
    serial_number = _expect_str(raw.get("serial_number"), f"devices.{name}.serial_number")
    if flash_raw is None:
        flash = FlashConfig(
            transport="picotool",
            selector=_normalize_picotool_serial(serial_number),
        )
    else:
        transport = _expect_str(flash_raw.get("transport", "picotool"), f"devices.{name}.flash.transport").lower()
        if transport not in {"picotool", "swd"}:
            raise ValueError(f"devices.{name}.flash.transport must be one of: picotool, swd")
        selector_raw = flash_raw.get("selector")
        selector = None
        if selector_raw is not None:
            selector = _expect_str(selector_raw, f"devices.{name}.flash.selector")
        if transport == "picotool":
            flash = FlashConfig(
                transport=transport,
                selector=_normalize_picotool_serial(selector or serial_number),
            )
        else:
            debug_probe_serial_raw = flash_raw.get("debug_probe_serial")
            if debug_probe_serial_raw is None:
                raise ValueError(f"devices.{name}.flash.debug_probe_serial is required for transport=swd")
            flash = FlashConfig(
                transport=transport,
                selector=selector,
                debug_probe_serial=_expect_str(
                    debug_probe_serial_raw,
                    f"devices.{name}.flash.debug_probe_serial",
                ),
                openocd_bin=_expect_str(
                    flash_raw.get("openocd_bin", "openocd"),
                    f"devices.{name}.flash.openocd_bin",
                ),
                openocd_interface=_expect_str(
                    flash_raw.get("openocd_interface", "interface/cmsis-dap.cfg"),
                    f"devices.{name}.flash.openocd_interface",
                ),
                openocd_target=_expect_str(
                    flash_raw.get("openocd_target", "target/rp2350.cfg"),
                    f"devices.{name}.flash.openocd_target",
                ),
                openocd_speed_khz=_expect_int(
                    flash_raw.get("openocd_speed_khz"),
                    f"devices.{name}.flash.openocd_speed_khz",
                    default=5000,
                ),
                openocd_scripts_dir=(
                    _expect_str(flash_raw.get("openocd_scripts_dir"), f"devices.{name}.flash.openocd_scripts_dir")
                    if flash_raw.get("openocd_scripts_dir") is not None
                    else None
                ),
            )
    firmware_image_raw = raw.get("firmware_image")
    firmware_image = None
    if firmware_image_raw is not None:
        firmware_image = _expect_str(firmware_image_raw, f"devices.{name}.firmware_image")
    flash_size_mb_raw = raw.get("flash_size_mb")
    flash_size_mb = None
    if flash_size_mb_raw is not None:
        flash_size_mb = _expect_int(flash_size_mb_raw, f"devices.{name}.flash_size_mb")
    lfs_partition_size_bytes = None
    if raw.get("lfs_partition_size_bytes") is not None:
        lfs_partition_size_bytes = _resolve_lfs_partition_size_bytes(
            raw.get("lfs_partition_size_bytes"),
            f"devices.{name}.lfs_partition_size_bytes",
        )
    return DeviceConfig(
        name=name,
        label=_expect_str(raw.get("label", name), f"devices.{name}.label"),
        hw_variant=_expect_str(raw.get("hw_variant", "unknown"), f"devices.{name}.hw_variant"),
        serial_number=serial_number,
        flash=flash,
        control=ControlConfig(
            transport=_expect_str(control_raw.get("transport"), f"devices.{name}.control.transport"),
            uri=_expect_str(control_raw.get("uri"), f"devices.{name}.control.uri"),
        ),
        debug_uart=DebugUartConfig(
            port=_expect_str(debug_raw.get("port"), f"devices.{name}.debug_uart.port"),
            baud=_expect_int(debug_raw.get("baud"), f"devices.{name}.debug_uart.baud", default=115200),
        ),
        usb_network=_to_network(usb_raw, f"devices.{name}.usb_network"),
        w5500_network=_to_network(w5500_raw, f"devices.{name}.w5500_network"),
        capabilities=_to_capabilities(caps_raw),
        baseline_commands=_to_baseline_commands(baseline_raw, f"devices.{name}.baseline"),
        firmware_image=firmware_image,
        flash_size_mb=flash_size_mb,
        lfs_partition_size_bytes=lfs_partition_size_bytes,
    )


def load_lab_config(path: str | Path) -> LabConfig:
    cfg_path = Path(path)
    if not cfg_path.exists():
        raise FileNotFoundError(f"lab config '{cfg_path}' does not exist")
    data = yaml.safe_load(cfg_path.read_text(encoding="utf-8"))
    root = _expect_map(data, "root")
    devices_raw = _expect_map(root.get("devices"), "devices")
    devices: dict[str, DeviceConfig] = {}
    for name, raw in devices_raw.items():
        if not isinstance(name, str):
            raise ValueError("device names must be strings")
        devices[name] = _to_device(name, _expect_map(raw, f"devices.{name}"))

    timeouts_raw = root.get("timeouts")
    if timeouts_raw is None:
        timeouts = Timeouts()
    else:
        timeout_map = _expect_map(timeouts_raw, "timeouts")
        timeouts = Timeouts(
            boot_s=_expect_float(timeout_map.get("boot_s"), "timeouts.boot_s", default=20.0),
            request_s=_expect_float(timeout_map.get("request_s"), "timeouts.request_s", default=3.0),
            reboot_s=_expect_float(timeout_map.get("reboot_s"), "timeouts.reboot_s", default=20.0),
        )
    firmware_raw = root.get("firmware")
    if firmware_raw is None:
        firmware = FirmwareConfig()
    else:
        firmware_map = _expect_map(firmware_raw, "firmware")
        image = firmware_map.get("default_image")
        if image is not None:
            image = _expect_str(image, "firmware.default_image")
        erase_mode_raw = firmware_map.get("erase_mode", "all")
        erase_mode = _expect_str(erase_mode_raw, "firmware.erase_mode").lower()
        if erase_mode not in {"all", "range", "none"}:
            raise ValueError("firmware.erase_mode must be one of: all, range, none")
        flash_size_mb_raw = firmware_map.get("flash_size_mb")
        flash_size_mb: int | None = None
        if flash_size_mb_raw is not None:
            flash_size_mb = _expect_int(flash_size_mb_raw, "firmware.flash_size_mb")
        lfs_partition_size_bytes = _resolve_lfs_partition_size_bytes(
            firmware_map.get("lfs_partition_size_bytes"),
            "firmware.lfs_partition_size_bytes",
        )
        start = firmware_map.get("erase_range_start")
        end = firmware_map.get("erase_range_end")
        if flash_size_mb is not None and start is None and end is None and erase_mode == "range":
            start, end = erase_range_for_lfs_partition(flash_size_mb, lfs_partition_size_bytes)
        if start is not None:
            start = _expect_hex_addr(start, "firmware.erase_range_start")
        if end is not None:
            end = _expect_hex_addr(end, "firmware.erase_range_end")
        firmware = FirmwareConfig(
            default_image=image,
            erase_mode=erase_mode,
            flash_size_mb=flash_size_mb,
            lfs_partition_size_bytes=lfs_partition_size_bytes,
            erase_range_start=start,
            erase_range_end=end,
        )
    artifacts_raw = root.get("artifacts")
    if artifacts_raw is None:
        artifacts = ArtifactsConfig()
    else:
        artifacts_map = _expect_map(artifacts_raw, "artifacts")
        artifacts = ArtifactsConfig(
            root=_expect_str(artifacts_map.get("root", "/tmp/hil-artifacts"), "artifacts.root"),
        )
    mikrotik_raw = root.get("mikrotik")
    mikrotik: MikrotikConfig | None = None
    if mikrotik_raw is not None:
        mikrotik_map = _expect_map(mikrotik_raw, "mikrotik")
        host = _expect_str(mikrotik_map.get("host"), "mikrotik.host")
        port = _expect_int(mikrotik_map.get("port"), "mikrotik.port", default=22)
        if port <= 0:
            raise ValueError("mikrotik.port must be positive")
        user = _expect_str(mikrotik_map.get("user", "admin"), "mikrotik.user")
        password = str(mikrotik_map.get("password", ""))
        connect_timeout_s = _expect_float(
            mikrotik_map.get("connect_timeout_s"),
            "mikrotik.connect_timeout_s",
            default=4.0,
        )
        command_timeout_s = _expect_float(
            mikrotik_map.get("command_timeout_s"),
            "mikrotik.command_timeout_s",
            default=20.0,
        )
        mikrotik = MikrotikConfig(
            host=host,
            port=port,
            user=user,
            password=password,
            connect_timeout_s=connect_timeout_s,
            command_timeout_s=command_timeout_s,
        )
    return LabConfig(devices=devices, timeouts=timeouts, firmware=firmware, artifacts=artifacts, mikrotik=mikrotik)
