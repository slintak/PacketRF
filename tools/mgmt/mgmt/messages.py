from __future__ import annotations

from dataclasses import dataclass, field
from enum import Enum
from typing import Any

from . import cbor_codec
from . import protocol


Scalar = bool | int | float | str | bytes
Value = Scalar | dict[str, Any] | list[Any]


def infer_mutating_path(path: str) -> bool:
    segments = [segment for segment in path.split("/") if segment]
    if not segments:
        return False
    action = segments[-1]
    return action in {"set", "add", "remove", "reboot", "install", "set-flags"}


class RequestAuthMode(str, Enum):
    AUTO = "auto"
    ON = "on"
    OFF = "off"


@dataclass(frozen=True)
class DeviceRequest:
    command: str
    path: str
    args: dict[str, Scalar] = field(default_factory=dict)
    mutating: bool = False
    bootstrap_code: int | None = None
    bootstrap_key: bytes | None = None

    def should_sign(self, auth_mode: RequestAuthMode, have_admin_key: bool) -> bool:
        if auth_mode is RequestAuthMode.ON:
            return True
        if auth_mode is RequestAuthMode.OFF:
            return False
        return have_admin_key

    def payload_bytes(self) -> bytes:
        payload: dict[int, object] = {
            protocol.REQUEST_PATH: self.path,
        }
        if self.args:
            payload[protocol.REQUEST_ARGS] = dict(self.args)
        return cbor_codec.encode_unsigned_map(payload)


@dataclass(frozen=True)
class ResponseSecurity:
    request_signed: bool
    response_signed: bool
    response_verified: bool
    key_id: bytes | None
    trusted_name: str | None


@dataclass(frozen=True)
class DeviceExchange:
    command: DeviceRequest
    transport_name: str
    response_code: int
    response_code_name: str
    response_ok: bool
    response_payload: dict[str, Value]
    content_format: int | None
    remote: str
    message_id: int | None
    token: bytes
    rtt_ms: float
    security: ResponseSecurity
    timed_out: bool = False
    error_text: str | None = None

    @property
    def ok(self) -> bool:
        if self.error_text is not None:
            return False
        if self.timed_out:
            return False
        if not self.response_ok:
            return False
        status = self.response_payload.get("status")
        return status == "ok" or status is None

    @property
    def status_text(self) -> str:
        if self.timed_out:
            return "timeout"
        if self.error_text is not None:
            return "error"
        status = self.response_payload.get("status")
        if isinstance(status, str):
            return status
        return "ok" if self.response_ok else "error"

    @property
    def error_code(self) -> int | None:
        value = self.response_payload.get("error_code")
        return value if isinstance(value, int) and value >= 0 else None
