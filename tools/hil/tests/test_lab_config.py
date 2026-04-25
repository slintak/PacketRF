from __future__ import annotations

from pathlib import Path

import pytest

from packetrf_hil.lab_config import load_lab_config


def test_lab_config_defaults_picotool_selector_to_serial_number(tmp_path: Path) -> None:
    """Verify BOOTSEL flash transport defaults to the DUT serial number and normalizes hex selectors for picotool."""

    cfg = tmp_path / "lab.yaml"
    cfg.write_text(
        """
devices:
  dut1:
    label: pico2-a
    hw_variant: pico2
    serial_number: f9af6a3b8853cf2f
    control:
      transport: serial
      uri: serial:/dev/null:115200
    debug_uart:
      port: /dev/null
      baud: 115200
""",
        encoding="utf-8",
    )

    loaded = load_lab_config(cfg)

    assert loaded.devices["dut1"].flash.transport == "picotool"
    assert loaded.devices["dut1"].flash.selector == "F9AF6A3B8853CF2F"


def test_lab_config_accepts_swd_flash_block(tmp_path: Path) -> None:
    """Verify SWD provisioning config is parsed per DUT, including debug probe identity and OpenOCD overrides."""

    cfg = tmp_path / "lab.yaml"
    cfg.write_text(
        """
devices:
  dut1:
    label: pico2-a
    hw_variant: pico2
    serial_number: f9af6a3b8853cf2f
    flash:
      transport: swd
      debug_probe_serial: E6633861A312812C
      openocd_interface: interface/cmsis-dap.cfg
      openocd_target: target/rp2350.cfg
      openocd_speed_khz: 4000
      openocd_scripts_dir: /opt/openocd/scripts
    control:
      transport: serial
      uri: serial:/dev/null:115200
    debug_uart:
      port: /dev/null
      baud: 115200
""",
        encoding="utf-8",
    )

    loaded = load_lab_config(cfg)
    flash = loaded.devices["dut1"].flash

    assert flash.transport == "swd"
    assert flash.debug_probe_serial == "E6633861A312812C"
    assert flash.openocd_interface == "interface/cmsis-dap.cfg"
    assert flash.openocd_target == "target/rp2350.cfg"
    assert flash.openocd_speed_khz == 4000
    assert flash.openocd_scripts_dir == "/opt/openocd/scripts"


def test_lab_config_range_erase_defaults_to_littlefs_partition_at_flash_end(tmp_path: Path) -> None:
    """Verify range erase defaults to end-of-flash LittleFS partition instead of full flash wipe."""

    cfg = tmp_path / "lab.yaml"
    cfg.write_text(
        """
devices:
  dut1:
    label: rfbb-a
    hw_variant: rfbb-a
    serial_number: f9af6a3b8853cf2f
    control:
      transport: serial
      uri: serial:/dev/null:115200
    debug_uart:
      port: /dev/null
      baud: 115200
firmware:
  erase_mode: range
  flash_size_mb: 16
  lfs_partition_size_bytes: 131072
""",
        encoding="utf-8",
    )

    loaded = load_lab_config(cfg)
    assert loaded.firmware.erase_range_start == "0x10fe0000"
    assert loaded.firmware.erase_range_end == "0x10ffffff"


def test_lab_config_rejects_non_aligned_littlefs_partition_size(tmp_path: Path) -> None:
    """Verify YAML validation rejects LittleFS partition sizes not aligned to 4 KiB erase sectors."""

    cfg = tmp_path / "lab.yaml"
    cfg.write_text(
        """
devices:
  dut1:
    label: rfbb-a
    hw_variant: rfbb-a
    serial_number: f9af6a3b8853cf2f
    control:
      transport: serial
      uri: serial:/dev/null:115200
    debug_uart:
      port: /dev/null
      baud: 115200
firmware:
  erase_mode: range
  flash_size_mb: 16
  lfs_partition_size_bytes: 100000
""",
        encoding="utf-8",
    )

    try:
        _ = load_lab_config(cfg)
    except ValueError as exc:
        assert "multiple of 4096" in str(exc)
        return
    raise AssertionError("expected ValueError for non-aligned lfs_partition_size_bytes")


@pytest.mark.hil
def test_hil_mikrotik_ssh_smoke(mikrotik) -> None:
    """Verify non-interactive SSH command execution against HIL MikroTik."""

    output = mikrotik.exec("/system identity print")
    assert "name:" in output
