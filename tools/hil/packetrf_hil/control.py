from __future__ import annotations

import json
import time
from pathlib import Path
from typing import Any

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from mgmt import MgmtClient, normalize_command_response
from mgmt.messages import DeviceRequest

from .responses import HilResponse


class HilControlClient:
    def __init__(
        self,
        uri: str,
        *,
        timeout_s: float,
        reconnect_timeout_s: float = 20.0,
        transcript_path: Path | None = None,
        admin_private_key: bytes | str | None = None,
        trusted_public_keys: dict[str, bytes] | None = None,
    ) -> None:
        self._transcript_path = transcript_path
        self._uri = uri
        self._timeout_s = timeout_s
        self._reconnect_timeout_s = reconnect_timeout_s
        self._admin_private_key = admin_private_key
        self._trusted_public_keys = trusted_public_keys
        self._client = self._build_client()

    def command(self, path: str, /, *, mutating: bool | None = None, **params: Any) -> HilResponse:
        raw = self._execute_with_reconnect_retry(
            lambda: self._client.command(path, mutating=mutating, **params)
        )
        response = HilResponse.from_dict(raw)
        self._write_transcript(
            response,
            request={
                "path": path,
                "mutating": mutating,
                "params": dict(params),
            },
        )
        return response

    def set_admin_private_key(self, private_key: Ed25519PrivateKey) -> None:
        self._admin_private_key = private_key
        self._client.set_admin_private_key(private_key)

    def bootstrap_install(self, bootstrap_code_bits: str, bootstrap_public_key: bytes) -> HilResponse:
        if len(bootstrap_code_bits) != 4 or any(ch not in {"0", "1"} for ch in bootstrap_code_bits):
            raise ValueError(f"bootstrap code must be exactly 4 bits, got '{bootstrap_code_bits}'")
        request = DeviceRequest(
            command="bootstrap",
            path="/crypto/bootstrap/install",
            mutating=True,
            bootstrap_code=int(bootstrap_code_bits, 2),
            bootstrap_key=bootstrap_public_key,
        )
        exchange = self._execute_with_reconnect_retry(
            lambda: self._client.execute(request)
        )
        response = _exchange_to_response(exchange)
        self._write_transcript(
            response,
            request={
                "path": "/crypto/bootstrap/install",
                "mutating": True,
                "params": {
                    "bootstrap_code": bootstrap_code_bits,
                    "bootstrap_key": bootstrap_public_key,
                },
            },
        )
        return response

    def _write_transcript(self, response: HilResponse, request: dict[str, Any] | None = None) -> None:
        if self._transcript_path is None:
            return
        self._transcript_path.parent.mkdir(parents=True, exist_ok=True)
        try:
            entry = {
                "request": _json_safe(request) if request is not None else None,
                "path": response.path,
                "ok": response.ok,
                "status": response.status,
                "error": response.error,
                "error_text": response.error_text,
                "response_code": response.response_code,
                "remote": response.remote,
                "rtt_ms": response.rtt_ms,
                "payload": _json_safe(response.payload),
                "security": _json_safe(response.security),
            }
            with self._transcript_path.open("a", encoding="utf-8") as fp:
                fp.write(json.dumps(entry, sort_keys=True, indent=2))
                fp.write("\n\n")
        except Exception:  # noqa: BLE001
            # Logging failures must not alter command execution behavior.
            return

    def close(self) -> None:
        self._client.close()

    def __enter__(self) -> "HilControlClient":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:  # noqa: ANN001
        self.close()

    def _build_client(self) -> MgmtClient:
        return MgmtClient(
            self._uri,
            timeout_s=self._timeout_s,
            admin_private_key=self._admin_private_key,
            trusted_public_keys=self._trusted_public_keys,
        )

    def _reopen_client(self) -> None:
        try:
            self._client.close()
        except Exception:  # noqa: BLE001
            pass
        self._client = self._build_client()

    def _execute_with_reconnect_retry(self, fn: Any) -> Any:
        deadline = time.monotonic() + self._reconnect_timeout_s
        while True:
            try:
                return fn()
            except Exception as exc:  # noqa: BLE001
                if not _is_reopenable_serial_error(exc):
                    raise
                if time.monotonic() >= deadline:
                    raise
                self._reopen_client()
                time.sleep(0.25)


def _json_safe(value: Any) -> Any:
    if isinstance(value, bytes):
        return {"_type": "bytes", "hex": value.hex()}
    if isinstance(value, dict):
        return {str(key): _json_safe(item) for key, item in value.items()}
    if isinstance(value, list):
        return [_json_safe(item) for item in value]
    if isinstance(value, tuple):
        return [_json_safe(item) for item in value]
    return value


def _exchange_to_response(exchange: Any) -> HilResponse:
    payload = getattr(exchange, "response_payload", {}) or {}
    security = getattr(exchange, "security", None)
    key_id = getattr(security, "key_id", None)
    key_id_text: str | None
    if isinstance(key_id, (bytes, bytearray)):
        key_id_text = bytes(key_id).hex()
    else:
        key_id_text = None
    raw = {
        "ok": bool(getattr(exchange, "ok", False)),
        "status": getattr(exchange, "status_text", "error"),
        "error": getattr(exchange, "error_code", None),
        "error_text": getattr(exchange, "error_text", None),
        "response_code": getattr(exchange, "response_code_name", ""),
        "path": getattr(getattr(exchange, "command", None), "path", ""),
        "remote": getattr(exchange, "remote", ""),
        "rtt_ms": float(getattr(exchange, "rtt_ms", 0.0)),
        "payload": payload,
        "security": {
            "request_signed": bool(getattr(security, "request_signed", False)),
            "response_signed": bool(getattr(security, "response_signed", False)),
            "response_verified": bool(getattr(security, "response_verified", False)),
            "key_id": key_id_text,
            "trusted_name": getattr(security, "trusted_name", None),
        },
    }
    return HilResponse.from_dict(normalize_command_response(raw, fallback_path=raw["path"]))


def _is_reopenable_serial_error(exc: Exception) -> bool:
    if isinstance(exc, FileNotFoundError) and "/dev/serial/" in str(exc):
        return True
    if isinstance(exc, OSError) and exc.errno in {5, 19}:
        return True
    text = str(exc).lower()
    if "input/output error" in text:
        return True
    if "no such device" in text:
        return True
    if "serial write timed out" in text:
        return True
    if "serial response timed out" in text:
        return True
    if "serial response sequence mismatch" in text:
        return True
    if "unexpected serial frame kind in response" in text:
        return True
    return False
