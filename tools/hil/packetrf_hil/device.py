from __future__ import annotations

import time
from dataclasses import dataclass
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from .control import HilControlClient
from .flash_backend import FlashBackend
from .lab_config import DeviceConfig, Timeouts


@dataclass
class DeviceHarness:
    config: DeviceConfig
    timeouts: Timeouts
    flash: FlashBackend
    control: HilControlClient
    observed_bootstrap_code: str | None = None
    bootstrap_log_offset: int = 0

    def provision_fresh(self, firmware_image: Path) -> None:
        self.flash.erase_all()
        self.flash.load_execute(firmware_image)

    def wait_for_bootstrap_surface(self) -> None:
        self._wait_for_path("/system/healthcheck")
        self._wait_for_path("/system/nonce")

    def wait_for_owned_surface(self) -> None:
        self._wait_for_path("/system/status")
        self._wait_for_path("/crypto/schema")
        self._wait_for_path("/interface/list")

    def _wait_for_path(self, path: str) -> None:
        deadline = time.monotonic() + self.timeouts.boot_s
        last_error: Exception | None = None
        while time.monotonic() < deadline:
            try:
                response = self.control.command(path)
                if response.ok:
                    return
            except Exception as exc:  # noqa: BLE001
                last_error = exc
            time.sleep(0.4)
        if last_error is not None:
            raise TimeoutError(f"device did not become ready for {path}: {last_error}") from last_error
        raise TimeoutError(f"device did not become ready for {path}")

    def bootstrap(self, bootstrap_code: str) -> None:
        key = Ed25519PrivateKey.generate()
        self.control.set_admin_private_key(key)
        bootstrap_public_key = key.public_key().public_bytes_raw()
        response = self.control.bootstrap_install(bootstrap_code, bootstrap_public_key)
        response.expect_ok()

    def close(self) -> None:
        self.control.close()
