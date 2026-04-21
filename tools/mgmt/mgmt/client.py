from __future__ import annotations

import time
from dataclasses import dataclass
from typing import Protocol

from . import cbor_codec
from . import protocol
from .constants import CONTENT_FORMAT_CBOR, CONTENT_FORMAT_COSE_SIGN1
from .cose_codec import CoseCodec, SigningKey, VerifiedCoseMessage
from .messages import DeviceExchange, DeviceRequest, RequestAuthMode, ResponseSecurity
from .transport import CoapTransport, SerialTransport, TransportResponse, TransportTimeoutError


class Transport(Protocol):
    def send(
        self,
        payload: bytes,
        content_format: int | None,
        timeout_s: float,
    ) -> TransportResponse:
        ...

    def remote_label(self) -> str:
        ...


class AdminKeyStore(Protocol):
    def load_admin_key(self, name: str) -> SigningKey:
        ...


@dataclass
class ClientSession:
    host: str
    port: int
    timeout_s: float
    auth_mode: RequestAuthMode
    transport: Transport
    key_store: AdminKeyStore | None
    cose: CoseCodec
    admin_key_name: str | None
    admin_key: SigningKey | None = None
    timeout_retries: int = 3
    cached_nonce: bytes | None = None
    cached_nonce_deadline: float = 0.0

    def _send_with_retry(
        self,
        payload: bytes,
        content_format: int | None,
    ) -> TransportResponse:
        attempts = max(1, self.timeout_retries)
        last_error: TransportTimeoutError | None = None
        for _ in range(attempts):
            try:
                return self.transport.send(
                    payload=payload,
                    content_format=content_format,
                    timeout_s=self.timeout_s,
                )
            except TransportTimeoutError as exc:
                last_error = exc
        if last_error is None:
            raise TransportTimeoutError("request timed out")
        raise last_error

    def _decode_payload_map(self, response: TransportResponse) -> dict[str, object]:
        decoded_payload = response.payload
        if self.cose.is_cose_content_format(response.content_format):
            decoded_payload = self.cose.verify_embedded(response.payload).payload
        if not decoded_payload:
            return {}
        return self._normalize_response(cbor_codec.decode_unsigned_map(decoded_payload))

    def _normalize_response(self, envelope: dict[int, object]) -> dict[str, object]:
        status_raw = envelope.get(protocol.RESPONSE_STATUS)
        path_raw = envelope.get(protocol.RESPONSE_PATH)
        if not isinstance(status_raw, int):
            raise ValueError("response envelope missing status")
        if not isinstance(path_raw, str):
            raise ValueError("response envelope missing path")

        normalized: dict[str, object] = {
            "status": protocol.status_name(status_raw),
            "path": path_raw,
        }

        kind_raw = envelope.get(protocol.RESPONSE_KIND)
        if kind_raw is not None:
            if not isinstance(kind_raw, int):
                raise ValueError("response envelope kind must be int")
            normalized["kind"] = protocol.kind_name(kind_raw)

        if status_raw == protocol.STATUS_ERROR:
            error_code_raw = envelope.get(protocol.RESPONSE_ERROR_CODE)
            if not isinstance(error_code_raw, int) or error_code_raw < 0:
                raise ValueError("error response missing error_code")
            normalized["error_code"] = error_code_raw
            detail_raw = envelope.get(protocol.RESPONSE_ERROR_DETAIL)
            if detail_raw is not None:
                if not isinstance(detail_raw, str):
                    raise ValueError("error_detail must be text")
                normalized["error_detail"] = detail_raw
            return normalized

        if kind_raw == protocol.KIND_SCHEMA_CATALOG:
            payload: dict[str, object] = {}
            descriptors = envelope.get(protocol.PAYLOAD_DESCRIPTORS)
            if descriptors is None:
                raise ValueError("schema_catalog response missing descriptors")
            payload["descriptors"] = descriptors
            groups = envelope.get(protocol.PAYLOAD_GROUPS)
            if groups is not None:
                payload["groups"] = groups
            normalized["payload"] = payload
        elif kind_raw == protocol.KIND_SCHEMA_TARGET:
            payload = {}
            fields = envelope.get(protocol.PAYLOAD_FIELDS)
            if fields is None:
                raise ValueError("schema_target response missing fields")
            payload["fields"] = fields
            targets = envelope.get(protocol.PAYLOAD_TARGETS)
            if targets is not None:
                payload["targets"] = targets
            normalized["payload"] = payload
        elif kind_raw == protocol.KIND_DATA:
            values = envelope.get(protocol.PAYLOAD_VALUES)
            if values is None:
                raise ValueError("data response missing values")
            if not isinstance(values, dict):
                raise ValueError("data response values must be a map")
            normalized["payload"] = values
        elif kind_raw == protocol.KIND_LIST:
            items = envelope.get(protocol.PAYLOAD_ITEMS)
            if items is None:
                raise ValueError("list response missing items")
            if not isinstance(items, list):
                raise ValueError("list response items must be an array")
            normalized["payload"] = items
        elif kind_raw is None:
            # CDDL allows omitted kind in error only.
            raise ValueError("ok response missing kind")
        else:
            raise ValueError(f"unsupported response kind: {kind_raw}")

        return normalized

    def _needs_nonce(self, request: DeviceRequest, request_signed: bool) -> bool:
        return request_signed and request.mutating

    def _load_nonce(self) -> bytes:
        nonce_request = DeviceRequest(command="system", path="/system/nonce")
        response = self._send_with_retry(
            payload=nonce_request.payload_bytes(),
            content_format=CONTENT_FORMAT_CBOR,
        )
        payload_map = self._decode_payload_map(response)
        values = payload_map.get("payload")
        if not isinstance(values, dict):
            raise ValueError("/system/nonce did not return data payload")
        nonce = values.get("nonce")
        valid_for_s = values.get("valid_for_s")
        if not isinstance(nonce, bytes) or len(nonce) != 12:
            raise ValueError("/system/nonce did not return a 12-byte nonce")
        if not isinstance(valid_for_s, int) or valid_for_s < 0:
            raise ValueError("/system/nonce did not return valid_for_s")
        safety_margin_s = 1.0
        self.cached_nonce = nonce
        self.cached_nonce_deadline = time.monotonic() + max(0.0, float(valid_for_s) - safety_margin_s)
        return nonce

    def current_nonce(self, force_refresh: bool = False) -> bytes:
        now = time.monotonic()
        if not force_refresh and self.cached_nonce is not None and now < self.cached_nonce_deadline:
            return self.cached_nonce
        return self._load_nonce()

    def execute(self, request: DeviceRequest) -> DeviceExchange:
        request_signed = request.should_sign(self.auth_mode, self.admin_key is not None or self.admin_key_name is not None)
        payload = request.payload_bytes()
        content_format = CONTENT_FORMAT_CBOR

        if request_signed:
            admin_key = self._resolve_admin_key()
            if admin_key is None:
                raise ValueError("this command requires --admin-key or --request-auth auto/off")
            nonce = self.current_nonce() if self._needs_nonce(request, request_signed) else None
            payload = self.cose.sign1(
                payload,
                admin_key,
                CONTENT_FORMAT_CBOR,
                nonce=nonce,
                bootstrap_code=request.bootstrap_code,
                bootstrap_key=request.bootstrap_key,
            )
            content_format = CONTENT_FORMAT_COSE_SIGN1

        t0 = time.monotonic()
        try:
            response = self._send_with_retry(
                payload=payload,
                content_format=content_format,
            )
        except TransportTimeoutError:
            attempts = max(1, self.timeout_retries)
            timeout_text = "request timed out" if attempts == 1 else f"request timed out after {attempts} attempts"
            return DeviceExchange(
                command=request,
                transport_name=getattr(self.transport, "transport_name", "transport"),
                response_code=0,
                response_code_name="timeout",
                response_ok=False,
                response_payload={},
                content_format=None,
                remote=self.transport.remote_label(),
                message_id=None,
                token=b"",
                rtt_ms=(time.monotonic() - t0) * 1000.0,
                security=ResponseSecurity(
                    request_signed=request_signed,
                    response_signed=False,
                    response_verified=False,
                    key_id=None,
                    trusted_name=None,
                ),
                timed_out=True,
                error_text=timeout_text,
            )

        rtt_ms = (time.monotonic() - t0) * 1000.0
        decoded_payload = response.payload
        decoded_content_format = response.content_format
        verified: VerifiedCoseMessage | None = None

        if self.cose.is_cose_content_format(response.content_format):
            verified = self.cose.verify_embedded(response.payload)
            decoded_payload = verified.payload
            decoded_content_format = verified.content_format

        payload_map: dict[str, object]
        if decoded_payload:
            payload_map = self._normalize_response(cbor_codec.decode_unsigned_map(decoded_payload))
        else:
            payload_map = {}

        auth_error: str | None = response.transport_error
        exchange_error = payload_map.get("error")
        if exchange_error is None:
            exchange_error = payload_map.get("error_detail")
        if isinstance(exchange_error, str):
            if exchange_error == "nonce_stale" and self._needs_nonce(request, request_signed):
                self.current_nonce(force_refresh=True)
                admin_key = self._resolve_admin_key()
                if admin_key is None:
                    raise ValueError("this command requires --admin-key or --request-auth auto/off")
                payload = self.cose.sign1(
                    request.payload_bytes(),
                    admin_key,
                    CONTENT_FORMAT_CBOR,
                    nonce=self.current_nonce(),
                    bootstrap_code=request.bootstrap_code,
                    bootstrap_key=request.bootstrap_key,
                )
                response = self._send_with_retry(payload=payload, content_format=CONTENT_FORMAT_COSE_SIGN1)
                rtt_ms = (time.monotonic() - t0) * 1000.0
                decoded_payload = response.payload
                decoded_content_format = response.content_format
                verified = None
                if self.cose.is_cose_content_format(response.content_format):
                    verified = self.cose.verify_embedded(response.payload)
                    decoded_payload = verified.payload
                    decoded_content_format = verified.content_format
                payload_map = self._normalize_response(cbor_codec.decode_unsigned_map(decoded_payload)) if decoded_payload else {}

        if self.auth_mode is RequestAuthMode.ON:
            if not request_signed:
                auth_error = "request signing is required"
            elif auth_error is not None:
                pass
            elif verified is None:
                auth_error = "response is not signed"
            elif not verified.verified:
                auth_error = "response signature verification failed"

        return DeviceExchange(
            command=request,
            transport_name=response.transport_name,
            response_code=response.code,
            response_code_name=response.code_name,
            response_ok=response.success,
            response_payload=payload_map,
            content_format=decoded_content_format,
            remote=response.remote,
            message_id=response.message_id,
            token=response.token,
            rtt_ms=rtt_ms,
            security=ResponseSecurity(
                request_signed=request_signed,
                response_signed=verified is not None,
                response_verified=bool(verified is not None and verified.verified),
                key_id=verified.key_id if verified is not None else None,
                trusted_name=verified.trusted_device.name if verified is not None and verified.trusted_device is not None else None,
            ),
            error_text=auth_error,
        )

    def _resolve_admin_key(self) -> SigningKey | None:
        if self.admin_key is not None:
            return self.admin_key
        if self.key_store is None or self.admin_key_name is None:
            return None
        return self.key_store.load_admin_key(self.admin_key_name)


def build_default_session(
    host: str,
    port: int,
    timeout_s: float,
    auth_mode: RequestAuthMode,
    admin_key_name: str | None,
    transport_name: str = "coap",
    serial_port: str | None = None,
    serial_baud: int = 115200,
) -> ClientSession:
    from .cli.keys import KeyStore

    key_store = KeyStore()
    transport: Transport
    if transport_name == "serial":
        if serial_port is None:
            raise ValueError("serial transport requires --serial-port")
        transport = SerialTransport(serial_port, serial_baud)
    else:
        transport = CoapTransport(host, port)
    return ClientSession(
        host=host,
        port=port,
        timeout_s=timeout_s,
        auth_mode=auth_mode,
        transport=transport,
        key_store=key_store,
        cose=CoseCodec(key_store),
        admin_key_name=admin_key_name,
    )
