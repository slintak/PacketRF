from __future__ import annotations

import shutil
import subprocess
from abc import ABC, abstractmethod
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

from .lab_config import DeviceConfig, FlashConfig
from .picotool import PicotoolError, PicotoolRunner


class FlashBackendError(RuntimeError):
    pass


class FlashBackend(ABC):
    @abstractmethod
    def preflight(self) -> None:
        """Validate that the DUT is reachable through the configured flash transport."""

    @abstractmethod
    def erase_all(self) -> None:
        """Erase the whole device flash."""

    @abstractmethod
    def erase_range(self, start_addr: str, end_addr: str) -> None:
        """Erase a deterministic flash region."""

    @abstractmethod
    def load_execute(self, firmware_image: Path) -> None:
        """Program firmware and start the application."""

    @abstractmethod
    def park(self) -> None:
        """Leave the DUT in a safe end-of-session state."""


@dataclass
class PicotoolFlashBackend(FlashBackend):
    device: DeviceConfig
    runner: PicotoolRunner

    @property
    def selector(self) -> str:
        selector = self.device.flash.selector
        if selector is None:
            raise FlashBackendError(f"device '{self.device.name}' has no picotool selector configured")
        return selector

    def preflight(self) -> None:
        try:
            self.runner.ensure_bootsel(self.selector)
        except PicotoolError as exc:
            raise FlashBackendError(
                f"picotool preflight failed for DUT '{self.device.name}' using selector '{self.selector}': {exc}"
            ) from exc

    def erase_all(self) -> None:
        self.runner.erase_all(self.selector)

    def erase_range(self, start_addr: str, end_addr: str) -> None:
        self.runner.erase_range(self.selector, start_addr, end_addr)

    def load_execute(self, firmware_image: Path) -> None:
        self.runner.load_execute(self.selector, firmware_image)

    def park(self) -> None:
        try:
            self.runner.ensure_bootsel(self.selector)
        except PicotoolError as exc:
            raise FlashBackendError(
                f"failed to leave DUT '{self.device.name}' in BOOTSEL mode via picotool selector '{self.selector}': {exc}"
            ) from exc


@dataclass
class OpenOcdSwdBackend(FlashBackend):
    device: DeviceConfig
    flash: FlashConfig
    log_path: Path | None = None
    timeout_s: float = 120.0
    openocd_bin: str = "openocd"

    def preflight(self) -> None:
        if shutil.which(self.openocd_bin) is None:
            raise FlashBackendError(f"openocd binary '{self.openocd_bin}' is not available on PATH")
        self._require_script(self.flash.openocd_interface, kind="interface")
        self._run(self._base_openocd_cmd(include_target=False, commands=["shutdown"]))
        self._require_script(self.flash.openocd_target, kind="target")
        self._run(self._base_openocd_cmd(include_target=True, commands=["init", "targets", "shutdown"]))

    def erase_all(self) -> None:
        if self.device.flash_size_mb is None:
            raise FlashBackendError(
                f"devices.{self.device.name}.flash_size_mb is required for SWD erase_all "
                "(set it in devices.yaml, e.g. 16)"
            )
        start = 0x10000000
        length = self.device.flash_size_mb * 1024 * 1024
        self._erase_by_length(start, length)

    def erase_range(self, start_addr: str, end_addr: str) -> None:
        start = int(start_addr, 0)
        end = int(end_addr, 0)
        if end < start:
            raise FlashBackendError(
                f"invalid SWD erase range for DUT '{self.device.name}': {start_addr}..{end_addr}"
            )
        length = (end - start) + 1
        self._erase_by_length(start, length)

    def load_execute(self, firmware_image: Path) -> None:
        if not firmware_image.exists():
            raise FlashBackendError(f"firmware image '{firmware_image}' does not exist")
        firmware = str(firmware_image.resolve())
        self._run(
            self._base_openocd_cmd(
                include_target=True,
                commands=[
                    "init",
                    "reset halt",
                    f"program {{{firmware}}} verify",
                    "reset run",
                    "shutdown",
                ],
            )
        )

    def park(self) -> None:
        self._run(
            self._base_openocd_cmd(
                include_target=True,
                commands=[
                    "init",
                    "reset halt",
                    "shutdown",
                ],
            )
        )

    def _probe_serial(self) -> str:
        serial = self.flash.debug_probe_serial
        if serial is None:
            raise FlashBackendError(f"device '{self.device.name}' has no debug_probe_serial configured")
        return serial

    def _script_args(self) -> list[str]:
        if self.flash.openocd_scripts_dir is None:
            return []
        return ["-s", self.flash.openocd_scripts_dir]

    def _require_script(self, script: str, kind: str) -> None:
        if self._resolve_script_path(script) is None:
            location = self.flash.openocd_scripts_dir or "/usr/share/openocd/scripts"
            raise FlashBackendError(
                f"openocd {kind} script '{script}' was not found under '{location}' for DUT '{self.device.name}'"
            )

    def _resolve_script_path(self, script: str) -> Path | None:
        candidate = Path(script)
        if candidate.is_absolute():
            return candidate if candidate.exists() else None
        search_roots: list[Path] = []
        if self.flash.openocd_scripts_dir is not None:
            search_roots.append(Path(self.flash.openocd_scripts_dir))
        search_roots.append(Path("/usr/share/openocd/scripts"))
        for root in search_roots:
            resolved = root / script
            if resolved.exists():
                return resolved
        return None

    def _base_openocd_cmd(self, *, include_target: bool, commands: Sequence[str]) -> list[str]:
        cmd: list[str] = [
            self.openocd_bin,
            *self._script_args(),
            "-f",
            self.flash.openocd_interface,
        ]
        if include_target:
            cmd.extend(["-f", self.flash.openocd_target])
        cmd.extend(
            [
                "-c",
                "gdb_port disabled",
                "-c",
                "tcl_port disabled",
                "-c",
                "telnet_port disabled",
                "-c",
                f"adapter serial {self._probe_serial()}",
                "-c",
                "transport select swd",
                "-c",
                f"adapter speed {self.flash.openocd_speed_khz}",
            ]
        )
        for command in commands:
            cmd.extend(["-c", command])
        return cmd

    def _erase_by_length(self, start_addr: int, length_bytes: int) -> None:
        self._run(
            self._base_openocd_cmd(
                include_target=True,
                commands=[
                    "init",
                    "reset halt",
                    f"flash erase_address 0x{start_addr:08x} 0x{length_bytes:x}",
                    "reset run",
                    "shutdown",
                ],
            )
        )

    def _run(self, cmd: Sequence[str]) -> subprocess.CompletedProcess[str]:
        completed = subprocess.run(
            list(cmd),
            check=False,
            capture_output=True,
            text=True,
            timeout=self.timeout_s,
        )
        self._append_log(cmd, completed.returncode, completed.stdout, completed.stderr)
        if completed.returncode != 0:
            raise FlashBackendError(
                f"command failed ({completed.returncode}): {' '.join(cmd)}\n"
                f"stdout:\n{completed.stdout}\n"
                f"stderr:\n{completed.stderr}"
            )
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


def create_flash_backend(device: DeviceConfig, log_path: Path) -> FlashBackend:
    transport = device.flash.transport
    if transport == "picotool":
        return PicotoolFlashBackend(device=device, runner=PicotoolRunner(log_path=log_path))
    if transport == "swd":
        return OpenOcdSwdBackend(
            device=device,
            flash=device.flash,
            log_path=log_path,
            openocd_bin=device.flash.openocd_bin,
        )
    raise FlashBackendError(f"unsupported flash transport '{transport}' for DUT '{device.name}'")
