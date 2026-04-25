from __future__ import annotations

import re
import threading
import time
from dataclasses import dataclass
from pathlib import Path

import serial
from serial import SerialException


@dataclass
class UartLogCapture:
    port: str
    baud: int
    output_path: Path

    def __post_init__(self) -> None:
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self._serial: serial.Serial | None = None

    def start(self) -> None:
        self.output_path.parent.mkdir(parents=True, exist_ok=True)
        self._thread = threading.Thread(target=self._run, name=f"uart-capture-{self.port}", daemon=True)
        self._thread.start()

    def stop(self, join_timeout_s: float = 1.5) -> None:
        self._stop.set()
        thread = self._thread
        if thread is not None:
            thread.join(timeout=join_timeout_s)
        if self._serial is not None:
            try:
                self._serial.close()
            finally:
                self._serial = None

    def _run(self) -> None:
        with self.output_path.open("ab") as fp:
            while not self._stop.is_set():
                if self._serial is None:
                    try:
                        self._serial = serial.Serial(self.port, self.baud, timeout=0.2)
                    except (SerialException, OSError):
                        time.sleep(0.2)
                        continue
                try:
                    chunk = self._serial.read(256)
                except (SerialException, OSError):
                    try:
                        self._serial.close()
                    except Exception:  # noqa: BLE001
                        pass
                    self._serial = None
                    time.sleep(0.2)
                    continue
                if chunk:
                    fp.write(chunk)
                    fp.flush()
                else:
                    time.sleep(0.02)


_BOOTSTRAP_CODE_RE = re.compile(r"bootstrap code=([01]{4})")


def wait_for_bootstrap_code(
    *,
    port: str,
    baud: int,
    timeout_s: float,
    output_path: Path,
) -> str:
    output_path.parent.mkdir(parents=True, exist_ok=True)
    deadline = time.monotonic() + timeout_s
    recent_text = ""
    with serial.Serial(port, baud, timeout=0.2) as ser, output_path.open("ab") as fp:
        while time.monotonic() < deadline:
            chunk = ser.read(256)
            if not chunk:
                time.sleep(0.02)
                continue
            fp.write(chunk)
            fp.flush()
            text = chunk.decode("utf-8", errors="ignore")
            if text:
                recent_text = (recent_text + text)[-4096:]
                match = _BOOTSTRAP_CODE_RE.search(recent_text)
                if match is not None:
                    return match.group(1)
    raise TimeoutError(f"bootstrap code was not observed on UART {port} within {timeout_s:.1f}s")


def wait_for_bootstrap_code_in_log(*, log_path: Path, timeout_s: float, since_offset: int = 0) -> str:
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if log_path.exists():
            raw = log_path.read_bytes()
            start = max(0, min(since_offset, len(raw)))
            text = raw[start:].decode("utf-8", errors="ignore")
            matches = list(_BOOTSTRAP_CODE_RE.finditer(text))
            if matches:
                return matches[-1].group(1)
        time.sleep(0.1)
    raise TimeoutError(f"bootstrap code was not observed in UART log {log_path} within {timeout_s:.1f}s")
