from __future__ import annotations

import re
import subprocess
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence


class PicotoolError(RuntimeError):
    pass


def _normalized_serial(value: str) -> str:
    serial = value.strip()
    if len(serial) == 16 and all(ch in "0123456789abcdefABCDEF" for ch in serial):
        return serial.upper()
    return serial


def _picotool_file_type(path: Path) -> str | None:
    suffix = path.suffix.lower()
    if suffix == ".elf":
        return "elf"
    if suffix == ".uf2":
        return "uf2"
    if suffix == ".bin":
        return "bin"
    return None


@dataclass
class PicotoolRunner:
    log_path: Path | None = None
    timeout_s: float = 120.0

    def ensure_bootsel(self, serial: str) -> list[str]:
        ser = _normalized_serial(serial)
        # Keep device in BOOTSEL mode for deterministic follow-up commands.
        force_cmd = ["picotool", "info", "-F", "--ser", ser]
        last_result: subprocess.CompletedProcess[str] | None = None
        for attempt in range(4):
            force_result = self._run_no_raise(force_cmd)
            last_result = force_result
            if force_result.returncode == 0:
                return ["--ser", ser]
            selector = self._find_bootsel_selector_by_chipid(ser)
            if selector is not None:
                return selector
            if not _looks_like_bootsel_transition_race(force_result):
                break
            time.sleep(0.35 * (attempt + 1))
        assert last_result is not None
        raise PicotoolError(
            f"command failed ({last_result.returncode}): {' '.join(force_cmd)}\n"
            f"stdout:\n{last_result.stdout}\n"
            f"stderr:\n{last_result.stderr}"
        )

    def erase_all(self, serial: str) -> None:
        ser = _normalized_serial(serial)
        selector = self.ensure_bootsel(ser)
        self._run(["picotool", "erase", "--all", *selector])

    def erase_range(self, serial: str, start_addr: str, end_addr: str) -> None:
        ser = _normalized_serial(serial)
        selector = self.ensure_bootsel(ser)
        self._run(["picotool", "erase", "-r", start_addr, end_addr, *selector])

    def load_execute(self, serial: str, firmware_image: Path) -> None:
        ser = _normalized_serial(serial)
        selector = self.ensure_bootsel(ser)
        file_type = _picotool_file_type(firmware_image)
        cmd = [
            "picotool",
            "load",
            "-v",
            "-x",
        ]
        cmd.extend(selector)
        if file_type is not None:
            cmd.extend(["-t", file_type])
        cmd.append(str(firmware_image))
        self._run(cmd)

    def reboot_usb(self, serial: str) -> None:
        ser = _normalized_serial(serial)
        self._run(["picotool", "reboot", "-u", "-f", "--ser", ser])

    def _run(self, cmd: Sequence[str]) -> subprocess.CompletedProcess[str]:
        completed = self._run_no_raise(cmd)
        if completed.returncode != 0:
            raise PicotoolError(
                f"command failed ({completed.returncode}): {' '.join(cmd)}\n"
                f"stdout:\n{completed.stdout}\n"
                f"stderr:\n{completed.stderr}"
            )
        return completed

    def _run_no_raise(self, cmd: Sequence[str]) -> subprocess.CompletedProcess[str]:
        completed = subprocess.run(
            cmd,
            check=False,
            capture_output=True,
            text=True,
            timeout=self.timeout_s,
        )
        self._append_log(cmd, completed.returncode, completed.stdout, completed.stderr)
        return completed

    def _append_log(self, cmd: Sequence[str], code: int, stdout: str, stderr: str) -> None:
        if self.log_path is None:
            return
        self.log_path.parent.mkdir(parents=True, exist_ok=True)
        with self.log_path.open("a", encoding="utf-8") as fp:
            fp.write("$ ")
            fp.write(" ".join(cmd))
            fp.write("\n")
            fp.write(f"exit={code}\n")
            if stdout:
                fp.write(stdout)
                if not stdout.endswith("\n"):
                    fp.write("\n")
            if stderr:
                fp.write("[stderr]\n")
                fp.write(stderr)
                if not stderr.endswith("\n"):
                    fp.write("\n")

    def _find_bootsel_selector_by_chipid(self, chipid: str) -> list[str] | None:
        target = chipid.lower().removeprefix("0x")
        for bus, address in self._list_bootsel_devices():
            probe = self._run_no_raise(["picotool", "info", "-a", "--bus", bus, "--address", address])
            if probe.returncode != 0:
                continue
            matched = re.search(r"chipid:\s*0x([0-9a-fA-F]+)", probe.stdout)
            if matched is None:
                continue
            if matched.group(1).lower() == target:
                return ["--bus", bus, "--address", address]
        return None

    def _list_bootsel_devices(self) -> list[tuple[str, str]]:
        listing = self._run_no_raise(["lsusb"])
        if listing.returncode != 0:
            return []
        devices: list[tuple[str, str]] = []
        for line in listing.stdout.splitlines():
            match = re.search(r"Bus (\d{3}) Device (\d{3}): ID 2e8a:000f", line)
            if match is None:
                continue
            bus = str(int(match.group(1)))
            address = str(int(match.group(2)))
            devices.append((bus, address))
        return devices


def _looks_like_bootsel_transition_race(result: subprocess.CompletedProcess[str]) -> bool:
    text = f"{result.stdout}\n{result.stderr}".lower()
    return (
        "asked to reboot into bootsel mode" in text
        or "communication with rp2350 device failed" in text
        or "no accessible rp-series devices" in text
    )
