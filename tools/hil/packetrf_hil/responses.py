from __future__ import annotations

from dataclasses import dataclass
from typing import Any


@dataclass(frozen=True)
class HilResponse:
    ok: bool
    status: str
    error: str | None
    error_text: str | None
    response_code: str
    path: str
    remote: str
    rtt_ms: float
    payload: dict[str, Any]
    security: dict[str, Any]

    @classmethod
    def from_dict(cls, raw: dict[str, Any]) -> "HilResponse":
        return cls(
            ok=bool(raw.get("ok", False)),
            status=str(raw.get("status", "error")),
            error=raw.get("error"),
            error_text=raw.get("error_text"),
            response_code=str(raw.get("response_code", "")),
            path=str(raw.get("path", "")),
            remote=str(raw.get("remote", "")),
            rtt_ms=float(raw.get("rtt_ms", 0.0)),
            payload=dict(raw.get("payload", {})),
            security=dict(raw.get("security", {})),
        )

    def expect_ok(self) -> None:
        if self.ok:
            return
        raise AssertionError(
            f"command {self.path} failed: status={self.status} error={self.error} "
            f"error_text={self.error_text} response_code={self.response_code}"
        )
