from __future__ import annotations

import hashlib
from dataclasses import dataclass
from datetime import datetime, timezone
from typing import TYPE_CHECKING, Any, Mapping, Sequence

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from .client import ClientSession
from .cose_codec import CoseCodec
from .constants import DEFAULT_TIMEOUT_S
from .endpoint import parse_device_uri
from .messages import DeviceExchange, DeviceRequest, RequestAuthMode, infer_mutating_path
from .models import TrustedDevice
from . import protocol
from .transport import CoapTransport, SerialTransport

if TYPE_CHECKING:
    from .discovery import SchemaDiscovery


@dataclass(frozen=True)
class InMemoryAdminKey:
    name: str
    public_key: bytes
    key_id: bytes
    private_key: Ed25519PrivateKey


class InMemoryTrustedKeys:
    def __init__(self) -> None:
        self._trusted: dict[bytes, TrustedDevice] = {}

    @staticmethod
    def _derive_key_id(public_key: bytes) -> bytes:
        return hashlib.blake2b(public_key, digest_size=16).digest()

    def add(self, public_key: bytes, *, name: str | None = None, key_id: bytes | None = None, host: str | None = None) -> None:
        actual_key_id = key_id or self._derive_key_id(public_key)
        label = name or actual_key_id.hex()
        self._trusted[actual_key_id] = TrustedDevice(
            name=label,
            public_key=public_key,
            key_id=actual_key_id,
            host=host,
            added_utc=datetime.now(timezone.utc).isoformat(timespec="seconds"),
        )

    def find_trusted_device(self, key_id: bytes) -> TrustedDevice | None:
        return self._trusted.get(key_id)


def _coerce_private_key(value: Ed25519PrivateKey | bytes | str) -> Ed25519PrivateKey:
    if isinstance(value, Ed25519PrivateKey):
        return value
    if isinstance(value, str):
        raw = value.encode("utf-8")
    else:
        raw = value
    if b"BEGIN" in raw:
        loaded = serialization.load_pem_private_key(raw, password=None)
        if not isinstance(loaded, Ed25519PrivateKey):
            raise ValueError("provided PEM is not an Ed25519 private key")
        return loaded
    if len(raw) == 32:
        return Ed25519PrivateKey.from_private_bytes(raw)
    raise ValueError("admin private key must be Ed25519 key object, PEM, or 32 raw bytes")


def _build_admin_key(private_key: Ed25519PrivateKey, *, name: str, key_id: bytes | None = None) -> InMemoryAdminKey:
    public_key = private_key.public_key().public_bytes_raw()
    derived = hashlib.blake2b(public_key, digest_size=16).digest()
    actual_key_id = key_id or derived
    if actual_key_id != derived:
        raise ValueError("provided admin key_id does not match private key public material")
    return InMemoryAdminKey(name=name, public_key=public_key, key_id=actual_key_id, private_key=private_key)


class MgmtClient:
    """High-level PacketRF management client for direct script usage."""

    def __init__(
        self,
        uri: str,
        *,
        timeout_s: float = DEFAULT_TIMEOUT_S,
        auth_mode: RequestAuthMode | str = RequestAuthMode.AUTO,
        admin_private_key: Ed25519PrivateKey | bytes | str | None = None,
        admin_key_id: bytes | None = None,
        admin_key_name: str = "admin",
        trusted_public_keys: Sequence[bytes] | Mapping[str, bytes] | None = None,
        timeout_retries: int = 3,
        transport: Any | None = None,
    ) -> None:
        endpoint = parse_device_uri(uri)
        active_transport = transport
        if active_transport is None:
            if endpoint.transport_name == "serial":
                if endpoint.serial_port is None:
                    raise ValueError("serial endpoint is missing serial port")
                active_transport = SerialTransport(endpoint.serial_port, endpoint.serial_baud)
            else:
                active_transport = CoapTransport(endpoint.host, endpoint.port)

        trusted = InMemoryTrustedKeys()
        if trusted_public_keys is not None:
            if isinstance(trusted_public_keys, Mapping):
                for name, public_key in trusted_public_keys.items():
                    trusted.add(public_key, name=name)
            else:
                for public_key in trusted_public_keys:
                    trusted.add(public_key)

        admin_key = None
        if admin_private_key is not None:
            admin_key = _build_admin_key(_coerce_private_key(admin_private_key), name=admin_key_name, key_id=admin_key_id)

        self._trusted = trusted
        self._session = ClientSession(
            host=endpoint.host,
            port=endpoint.port,
            timeout_s=timeout_s,
            auth_mode=RequestAuthMode(auth_mode),
            transport=active_transport,
            key_store=None,
            cose=CoseCodec(trusted),
            admin_key_name=None,
            admin_key=admin_key,
            timeout_retries=timeout_retries,
        )

    @property
    def host(self) -> str:
        return self._session.host

    @property
    def cose(self) -> CoseCodec:
        return self._session.cose

    def execute(self, request: DeviceRequest) -> DeviceExchange:
        return self._session.execute(request)

    def discovery(self) -> "SchemaDiscovery":
        from .discovery import SchemaDiscovery

        return SchemaDiscovery(self._session)

    def add_trusted_public_key(self, public_key: bytes, *, name: str | None = None, key_id: bytes | None = None, host: str | None = None) -> None:
        self._trusted.add(public_key, name=name, key_id=key_id, host=host)

    def set_admin_private_key(self, private_key: Ed25519PrivateKey | bytes | str, *, key_id: bytes | None = None, name: str = "admin") -> None:
        self._session.admin_key = _build_admin_key(_coerce_private_key(private_key), name=name, key_id=key_id)

    def exchange(self, path: str, /, *, mutating: bool | None = None, **params: Any) -> DeviceExchange:
        request = DeviceRequest(
            command="command",
            path=path,
            args=dict(params),
            mutating=infer_mutating_path(path) if mutating is None else mutating,
        )
        return self.execute(request)

    def command(
        self,
        path: str,
        /,
        *,
        mutating: bool | None = None,
        raw_response: bool = False,
        **params: Any,
    ) -> dict[str, Any]:
        result = self.exchange(path, mutating=mutating, **params)
        raw = {
            "ok": result.ok,
            "status": result.status_text,
            "error": result.error_code,
            "error_text": result.error_text,
            "response_code": result.response_code_name,
            "path": path,
            "remote": result.remote,
            "rtt_ms": result.rtt_ms,
            "payload": result.response_payload,
            "security": {
                "request_signed": result.security.request_signed,
                "response_signed": result.security.response_signed,
                "response_verified": result.security.response_verified,
                "key_id": result.security.key_id.hex() if result.security.key_id is not None else None,
                "trusted_name": result.security.trusted_name,
            },
        }
        if raw_response:
            return raw
        return normalize_command_response(raw, fallback_path=path)

    def close(self) -> None:
        close = getattr(self._session.transport, "close", None)
        if callable(close):
            close()

    def __enter__(self) -> MgmtClient:
        return self

    def __exit__(self, exc_type, exc, tb) -> None:  # noqa: ANN001
        self.close()


def _normalized_error_token(raw_error: Any, payload: dict[str, Any]) -> str | None:
    code: int | None = None
    if isinstance(raw_error, int):
        code = raw_error
    else:
        payload_code = payload.get("error_code")
        if isinstance(payload_code, int):
            code = payload_code
    if code is not None:
        return protocol.error_code_name(code)
    if isinstance(raw_error, str):
        return raw_error
    payload_detail = payload.get("error_detail")
    if isinstance(payload_detail, str):
        return payload_detail
    return None


def _normalized_error_text(raw_error_text: Any, payload: dict[str, Any]) -> str | None:
    if isinstance(raw_error_text, str) and raw_error_text:
        return raw_error_text
    detail = payload.get("error_detail")
    if isinstance(detail, str) and detail:
        return detail
    return None


def _normalized_payload(payload: dict[str, Any]) -> dict[str, Any]:
    values = payload.get("payload")
    kind = payload.get("kind")
    if isinstance(values, dict):
        return dict(values)
    if kind == "list" and isinstance(values, list):
        return {"items": list(values)}
    if isinstance(values, list):
        return {"items": list(values)}
    return dict(payload)


def normalize_command_response(raw: dict[str, Any], *, fallback_path: str = "") -> dict[str, Any]:
    source_payload = raw.get("payload")
    payload_map = source_payload if isinstance(source_payload, dict) else {}
    return {
        "ok": bool(raw.get("ok", False)),
        "status": str(raw.get("status", "error")),
        "error": _normalized_error_token(raw.get("error"), payload_map),
        "error_text": _normalized_error_text(raw.get("error_text"), payload_map),
        "response_code": str(raw.get("response_code", "")),
        "path": str(raw.get("path") or fallback_path),
        "remote": str(raw.get("remote", "")),
        "rtt_ms": float(raw.get("rtt_ms", 0.0)),
        "payload": _normalized_payload(payload_map),
        "security": dict(raw.get("security", {})),
    }
