from __future__ import annotations

from pathlib import Path

from packetrf_hil.uart_logs import wait_for_bootstrap_code_in_log


def test_wait_for_bootstrap_code_in_log_respects_since_offset(tmp_path: Path) -> None:
    """Ensure bootstrap code lookup can ignore stale pre-flash lines in the same UART log."""

    log = tmp_path / "uart.log"
    old = "[0 ms] [ERROR] device not provisioned, bootstrap code=0011\n".encode("utf-8")
    new = "[0 ms] [ERROR] device not provisioned, bootstrap code=1101\n".encode("utf-8")
    log.write_bytes(old + new)

    code = wait_for_bootstrap_code_in_log(log_path=log, timeout_s=0.2, since_offset=len(old))
    assert code == "1101"

