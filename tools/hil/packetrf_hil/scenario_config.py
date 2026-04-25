"""Scenario-driven HIL configuration loader.

This module combines hardware inventory (`devices.yaml`) with shared lab
catalog (`lab.yaml`) and scenario slot selection (`scenarios/*.yaml`).
"""

from __future__ import annotations

from dataclasses import dataclass, replace
from pathlib import Path
from typing import Any

import yaml

from .lab_config import ArtifactsConfig, BaselineCommand, Capabilities, FirmwareConfig, LabConfig, MikrotikConfig, load_lab_config


@dataclass(frozen=True)
class ScenarioSlot:
    alias: str
    capabilities: dict[str, bool]
    hw_variants: tuple[str, ...]
    has_baseline_override: bool
    baseline_commands: tuple[BaselineCommand, ...]


@dataclass(frozen=True)
class ScenarioConfig:
    name: str
    build_type: str
    test_groups: tuple[str, ...]
    slots: tuple[ScenarioSlot, ...]


@dataclass(frozen=True)
class LabCatalog:
    root: Path
    default_build_type: str
    images: dict[str, dict[str, str]]
    flash_size_mb_by_variant: dict[str, int]
    lfs_partition_size_bytes_by_variant: dict[str, int]
    artifacts_root: str | None
    mikrotik: MikrotikConfig | None
    firmware_overrides: FirmwareConfig | None

    def resolve(self, hw_variant: str, build_type: str) -> Path:
        by_variant = self.images.get(hw_variant)
        if by_variant is None:
            raise ValueError(f"firmware catalog has no entry for hw_variant '{hw_variant}'")
        relative = by_variant.get(build_type)
        if relative is None:
            raise ValueError(f"firmware catalog for '{hw_variant}' has no build_type '{build_type}'")
        return (self.root / relative).resolve()


def load_lab_config_from_scenario(config_dir: str | Path, scenario_name: str) -> LabConfig:
    """Resolve one runnable LabConfig from scenario and lab catalog files."""

    base = Path(config_dir)
    devices_path = base / "devices.yaml"
    lab_path = _resolve_lab_catalog_path(base)
    scenario_path = base / "scenarios" / f"{scenario_name}.yaml"
    if not scenario_path.exists():
        raise FileNotFoundError(f"scenario '{scenario_name}' not found at {scenario_path}")

    inventory = load_lab_config(devices_path)
    scenario = _load_scenario_config(scenario_path)
    catalog = _load_lab_catalog(lab_path)
    build_type = scenario.build_type or catalog.default_build_type

    selected = _select_devices(inventory, scenario)
    selected_with_fw = {
        alias: replace(
            item["device"],
            firmware_image=str(catalog.resolve(device.hw_variant, build_type)),
            flash_size_mb=catalog.flash_size_mb_by_variant.get(device.hw_variant, device.flash_size_mb),
            lfs_partition_size_bytes=catalog.lfs_partition_size_bytes_by_variant.get(
                device.hw_variant,
                device.lfs_partition_size_bytes,
            ),
            baseline_commands=(
                item["slot"].baseline_commands if item["slot"].has_baseline_override else device.baseline_commands
            ),
            capabilities=_apply_capability_overrides(device.capabilities, item["slot"].capabilities),
        )
        for alias, item in selected.items()
        for device in [item["device"]]
    }
    result = replace(inventory, devices=selected_with_fw)
    if catalog.artifacts_root is not None:
        result = replace(result, artifacts=ArtifactsConfig(root=catalog.artifacts_root))
    if catalog.mikrotik is not None:
        result = replace(result, mikrotik=catalog.mikrotik)
    if catalog.firmware_overrides is not None:
        merged_fw = _merge_firmware_overrides(result.firmware, catalog.firmware_overrides)
        result = replace(result, firmware=merged_fw)
    return result


def load_scenario_test_groups(config_dir: str | Path, scenario_name: str) -> tuple[str, ...]:
    """Return test-group labels enabled by a scenario file."""

    base = Path(config_dir)
    scenario_path = base / "scenarios" / f"{scenario_name}.yaml"
    if not scenario_path.exists():
        raise FileNotFoundError(f"scenario '{scenario_name}' not found at {scenario_path}")
    scenario = _load_scenario_config(scenario_path)
    return scenario.test_groups


def _load_scenario_config(path: Path) -> ScenarioConfig:
    raw = _expect_map(yaml.safe_load(path.read_text(encoding="utf-8")), "scenario")
    name = _expect_str(raw.get("name") or path.stem, "scenario.name")
    build_type = _expect_str(raw.get("build_type", "debug"), "scenario.build_type")
    test_groups_raw = raw.get("test_groups", [])
    if not isinstance(test_groups_raw, list):
        raise ValueError("scenario.test_groups must be a list")
    test_groups = tuple(_expect_str(value, "scenario.test_groups[]") for value in test_groups_raw)
    slots_raw = raw.get("slots")
    if not isinstance(slots_raw, list) or not slots_raw:
        raise ValueError("scenario.slots must be a non-empty list")
    slots: list[ScenarioSlot] = []
    for index, item in enumerate(slots_raw):
        entry = _expect_map(item, f"scenario.slots[{index}]")
        alias = _expect_str(entry.get("alias"), f"scenario.slots[{index}].alias")
        caps_map = _expect_map(entry.get("capabilities", {}), f"scenario.slots[{index}].capabilities")
        capabilities = {str(key): bool(value) for key, value in caps_map.items()}
        variants_raw = entry.get("hw_variants", [])
        if variants_raw is None:
            variants_raw = []
        if not isinstance(variants_raw, list):
            raise ValueError(f"scenario.slots[{index}].hw_variants must be a list")
        hw_variants = tuple(_expect_str(value, f"scenario.slots[{index}].hw_variants[]") for value in variants_raw)
        baseline_raw = entry.get("baseline")
        baseline_commands = _to_baseline_commands(
            baseline_raw,
            f"scenario.slots[{index}].baseline",
        )
        slots.append(
            ScenarioSlot(
                alias=alias,
                capabilities=capabilities,
                hw_variants=hw_variants,
                has_baseline_override="baseline" in entry,
                baseline_commands=baseline_commands,
            )
        )
    return ScenarioConfig(name=name, build_type=build_type, test_groups=test_groups, slots=tuple(slots))


def _resolve_lab_catalog_path(base: Path) -> Path:
    """Return required lab catalog path for scenario loader."""

    path = base / "lab.yaml"
    if path.exists():
        return path
    raise FileNotFoundError(f"missing lab catalog in {base}: expected 'lab.yaml'")


def _load_lab_catalog(path: Path) -> LabCatalog:
    """Parse `lab.yaml` firmware image catalog and optional lab-level overrides."""

    raw = _expect_map(yaml.safe_load(path.read_text(encoding="utf-8")), "lab catalog")
    root = Path(_expect_str(raw.get("root"), "firmware.root"))
    default_build_type = _expect_str(raw.get("default_build_type", "debug"), "firmware.default_build_type")
    images_raw = _expect_map(raw.get("images"), "firmware.images")
    images: dict[str, dict[str, str]] = {}
    flash_size_mb_by_variant: dict[str, int] = {}
    lfs_partition_size_bytes_by_variant: dict[str, int] = {}
    for hw_variant, by_build_raw in images_raw.items():
        variant_name = _expect_str(hw_variant, "firmware.images.<hw_variant>")
        by_build = _expect_map(by_build_raw, f"firmware.images.{variant_name}")
        builds_raw = by_build.get("builds")
        if builds_raw is None:
            builds_map = by_build
        else:
            builds_map = _expect_map(builds_raw, f"firmware.images.{variant_name}.builds")
        images[variant_name] = {
            _expect_str(build_type, f"firmware.images.{variant_name}.<build_type>"): _expect_str(
                relative, f"firmware.images.{variant_name}.{build_type}"
            )
            for build_type, relative in builds_map.items()
        }
        flash_size_mb_raw = by_build.get("flash_size_mb")
        if flash_size_mb_raw is not None:
            if not isinstance(flash_size_mb_raw, int) or flash_size_mb_raw <= 0:
                raise ValueError(f"firmware.images.{variant_name}.flash_size_mb must be a positive integer")
            flash_size_mb_by_variant[variant_name] = flash_size_mb_raw
        lfs_partition_size_raw = by_build.get("lfs_partition_size_bytes")
        if lfs_partition_size_raw is not None:
            if not isinstance(lfs_partition_size_raw, int) or lfs_partition_size_raw <= 0:
                raise ValueError(f"firmware.images.{variant_name}.lfs_partition_size_bytes must be a positive integer")
            if lfs_partition_size_raw % 4096 != 0:
                raise ValueError(f"firmware.images.{variant_name}.lfs_partition_size_bytes must be a multiple of 4096")
            lfs_partition_size_bytes_by_variant[variant_name] = lfs_partition_size_raw
    artifacts_root: str | None = None
    artifacts_raw = raw.get("artifacts")
    if artifacts_raw is not None:
        artifacts_map = _expect_map(artifacts_raw, "artifacts")
        artifacts_root = _expect_str(artifacts_map.get("root"), "artifacts.root")

    mikrotik: MikrotikConfig | None = None
    mikrotik_raw = raw.get("mikrotik")
    if mikrotik_raw is not None:
        mikrotik_map = _expect_map(mikrotik_raw, "mikrotik")
        host = _expect_str(mikrotik_map.get("host"), "mikrotik.host")
        user = _expect_str(mikrotik_map.get("user", "admin"), "mikrotik.user")
        port_raw = mikrotik_map.get("port", 22)
        if not isinstance(port_raw, int) or port_raw <= 0:
            raise ValueError("mikrotik.port must be a positive integer")
        connect_timeout_raw = mikrotik_map.get("connect_timeout_s", 4.0)
        if isinstance(connect_timeout_raw, int):
            connect_timeout = float(connect_timeout_raw)
        elif isinstance(connect_timeout_raw, float):
            connect_timeout = connect_timeout_raw
        else:
            raise ValueError("mikrotik.connect_timeout_s must be numeric")
        command_timeout_raw = mikrotik_map.get("command_timeout_s", 20.0)
        if isinstance(command_timeout_raw, int):
            command_timeout = float(command_timeout_raw)
        elif isinstance(command_timeout_raw, float):
            command_timeout = command_timeout_raw
        else:
            raise ValueError("mikrotik.command_timeout_s must be numeric")
        mikrotik = MikrotikConfig(
            host=host,
            port=port_raw,
            user=user,
            password=str(mikrotik_map.get("password", "")),
            connect_timeout_s=connect_timeout,
            command_timeout_s=command_timeout,
        )

    firmware_overrides: FirmwareConfig | None = None
    firmware_raw = raw.get("firmware")
    if firmware_raw is not None:
        firmware_map = _expect_map(firmware_raw, "firmware")
        erase_mode_raw = firmware_map.get("erase_mode")
        erase_mode = ""
        if erase_mode_raw is not None:
            erase_mode = _expect_str(erase_mode_raw, "firmware.erase_mode").lower()
            if erase_mode not in {"all", "range", "none"}:
                raise ValueError("firmware.erase_mode must be one of: all, range, none")
        flash_size_mb = firmware_map.get("flash_size_mb")
        if flash_size_mb is not None and (not isinstance(flash_size_mb, int) or flash_size_mb <= 0):
            raise ValueError("firmware.flash_size_mb must be a positive integer")
        lfs_partition_size_bytes = firmware_map.get("lfs_partition_size_bytes")
        if lfs_partition_size_bytes is not None:
            if not isinstance(lfs_partition_size_bytes, int) or lfs_partition_size_bytes <= 0:
                raise ValueError("firmware.lfs_partition_size_bytes must be a positive integer")
            if lfs_partition_size_bytes % 4096 != 0:
                raise ValueError("firmware.lfs_partition_size_bytes must be a multiple of 4096")
        default_image = firmware_map.get("default_image")
        if default_image is not None:
            default_image = _expect_str(default_image, "firmware.default_image")
        erase_range_start = firmware_map.get("erase_range_start")
        if erase_range_start is not None:
            erase_range_start = _expect_str(erase_range_start, "firmware.erase_range_start")
        erase_range_end = firmware_map.get("erase_range_end")
        if erase_range_end is not None:
            erase_range_end = _expect_str(erase_range_end, "firmware.erase_range_end")
        firmware_overrides = FirmwareConfig(
            default_image=default_image,
            erase_mode=erase_mode,
            flash_size_mb=flash_size_mb,
            lfs_partition_size_bytes=lfs_partition_size_bytes,
            erase_range_start=erase_range_start,
            erase_range_end=erase_range_end,
        )

    return LabCatalog(
        root=root,
        default_build_type=default_build_type,
        images=images,
        flash_size_mb_by_variant=flash_size_mb_by_variant,
        lfs_partition_size_bytes_by_variant=lfs_partition_size_bytes_by_variant,
        artifacts_root=artifacts_root,
        mikrotik=mikrotik,
        firmware_overrides=firmware_overrides,
    )


def _merge_firmware_overrides(base: FirmwareConfig, override: FirmwareConfig) -> FirmwareConfig:
    """Merge optional firmware fields from lab catalog onto inventory defaults."""

    return FirmwareConfig(
        default_image=override.default_image if override.default_image is not None else base.default_image,
        erase_mode=override.erase_mode if override.erase_mode in {"all", "range", "none"} else base.erase_mode,
        flash_size_mb=override.flash_size_mb if override.flash_size_mb is not None else base.flash_size_mb,
        lfs_partition_size_bytes=(
            override.lfs_partition_size_bytes
            if override.lfs_partition_size_bytes is not None
            else base.lfs_partition_size_bytes
        ),
        erase_range_start=override.erase_range_start if override.erase_range_start is not None else base.erase_range_start,
        erase_range_end=override.erase_range_end if override.erase_range_end is not None else base.erase_range_end,
    )


def _select_devices(inventory: LabConfig, scenario: ScenarioConfig) -> dict[str, dict[str, Any]]:
    available = list(inventory.devices.values())
    selected: dict[str, dict[str, Any]] = {}
    used_serials: set[str] = set()
    for slot in scenario.slots:
        candidate = _pick_candidate(slot, available, used_serials)
        if candidate is None:
            raise ValueError(f"no DUT matches scenario slot '{slot.alias}'")
        selected[slot.alias] = {"device": candidate, "slot": slot}
        used_serials.add(candidate.serial_number)
    return selected


def _pick_candidate(slot: ScenarioSlot, candidates: list[Any], used_serials: set[str]) -> Any | None:
    for candidate in candidates:
        if candidate.serial_number in used_serials:
            continue
        if slot.hw_variants and candidate.hw_variant not in slot.hw_variants:
            continue
        if not _capabilities_match(candidate.capabilities, slot.capabilities):
            continue
        return candidate
    return None


def _capabilities_match(device_caps: Any, required_caps: dict[str, bool]) -> bool:
    for name, required in required_caps.items():
        if not required:
            continue
        if not bool(getattr(device_caps, name, False)):
            return False
    return True


def _to_baseline_commands(raw: Any, field_prefix: str) -> tuple[BaselineCommand, ...]:
    if raw is None:
        return ()
    baseline = _expect_map(raw, field_prefix)
    commands_raw = baseline.get("commands", [])
    if not isinstance(commands_raw, list):
        raise ValueError(f"{field_prefix}.commands must be a list")
    commands: list[BaselineCommand] = []
    for index, item in enumerate(commands_raw):
        entry = _expect_map(item, f"{field_prefix}.commands[{index}]")
        path = _expect_str(entry.get("path"), f"{field_prefix}.commands[{index}].path")
        params_raw = _expect_map(entry.get("params", {}), f"{field_prefix}.commands[{index}].params")
        params: dict[str, Any] = {}
        for key, value in params_raw.items():
            key_name = _expect_str(key, f"{field_prefix}.commands[{index}].params key")
            if not isinstance(value, (str, int, float, bool)) and value is not None:
                raise ValueError(f"{field_prefix}.commands[{index}].params.{key_name} must be a scalar")
            params[key_name] = value
        commands.append(BaselineCommand(path=path, params=params))
    return tuple(commands)


def _apply_capability_overrides(base: Capabilities, overrides: dict[str, bool]) -> Capabilities:
    return Capabilities(
        usb_eth=overrides.get("usb_eth", base.usb_eth),
        w5500=overrides.get("w5500", base.w5500),
        npr=overrides.get("npr", base.npr),
    )


def _expect_map(value: Any, field_name: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise ValueError(f"{field_name} must be a mapping")
    return value


def _expect_str(value: Any, field_name: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{field_name} must be a non-empty string")
    return value.strip()
