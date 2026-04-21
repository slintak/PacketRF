from __future__ import annotations

import argparse
import asyncio
from dataclasses import dataclass, field
from typing import Any

import aiocoap
import aiocoap.resource as resource

from . import cbor_codec
from . import protocol
from .constants import CONTENT_FORMAT_CBOR, CONTENT_FORMAT_COSE_SIGN1, DEFAULT_COAP_PORT


@dataclass
class InterfaceState:
    enabled: bool = True
    mtu: int = 1500
    gateway: int = 0xC0A80001


@dataclass
class MockDeviceState:
    serial_number: str = "MOCK-0001"
    schema_id: int = 1
    schema_profile: int = 1
    nonce: bytes = bytes(range(1, 13))
    nonce_valid_for_s: int = 300
    interfaces: dict[str, InterfaceState] = field(
        default_factory=lambda: {
            "np2": InterfaceState(enabled=True, mtu=1500),
            "us0": InterfaceState(enabled=False, mtu=1280),
        }
    )


def _ok_response(path: str, *, kind: int, payload: dict[int, object]) -> dict[int, object]:
    response: dict[int, object] = {
        protocol.RESPONSE_STATUS: protocol.STATUS_OK,
        protocol.RESPONSE_KIND: kind,
        protocol.RESPONSE_PATH: path,
    }
    response.update(payload)
    return response


def _error_response(path: str, detail: str, code: int = 1) -> dict[int, object]:
    return {
        protocol.RESPONSE_STATUS: protocol.STATUS_ERROR,
        protocol.RESPONSE_PATH: path,
        protocol.RESPONSE_ERROR_CODE: code,
        protocol.RESPONSE_ERROR_DETAIL: detail,
    }


def _schema_catalog(path: str, descriptors: list[str], groups: list[str] | None = None) -> dict[int, object]:
    payload: dict[int, object] = {
        protocol.PAYLOAD_DESCRIPTORS: [{protocol.REQUEST_PATH: value} for value in descriptors],
    }
    if groups is not None:
        payload[protocol.PAYLOAD_GROUPS] = groups
    return _ok_response(path, kind=protocol.KIND_SCHEMA_CATALOG, payload=payload)


def _schema_target(path: str, fields: list[dict[int, object]], targets: list[str] | None = None) -> dict[int, object]:
    payload: dict[int, object] = {
        protocol.PAYLOAD_FIELDS: fields,
    }
    if targets is not None:
        payload[protocol.PAYLOAD_TARGETS] = targets
    return _ok_response(path, kind=protocol.KIND_SCHEMA_TARGET, payload=payload)


def _data(path: str, values: dict[str, object]) -> dict[int, object]:
    return _ok_response(path, kind=protocol.KIND_DATA, payload={protocol.PAYLOAD_VALUES: values})


def _list(path: str, items: list[dict[str, object]]) -> dict[int, object]:
    return _ok_response(path, kind=protocol.KIND_LIST, payload={protocol.PAYLOAD_ITEMS: items})


class MockDeviceModel:
    def __init__(self, state: MockDeviceState | None = None) -> None:
        self.state = state or MockDeviceState()

    def handle(self, path: str, args: dict[str, object] | None = None) -> tuple[int, dict[int, object]]:
        if path == "/schema":
            return 69, _schema_catalog(
                path,
                descriptors=["/system/schema", "/interface/schema"],
                groups=["system", "interface"],
            )
        if path == "/system/schema":
            return 69, _schema_catalog(
                path,
                descriptors=["/system/status", "/system/healthcheck", "/system/nonce"],
            )
        if path == "/interface/schema":
            return 69, _schema_catalog(
                path,
                descriptors=["/interface/list", "/interface/<iface>/schema"],
            )
        if path.endswith("/schema") and path.count("/") == 3 and path.startswith("/interface/"):
            return 69, _schema_target(
                path,
                fields=[
                    {0: "enabled", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_WRITE},
                    {0: "mtu", 1: protocol.WIRE_TYPE_UINT64, 2: protocol.ACCESS_READ_WRITE},
                    {0: "gateway", 1: protocol.WIRE_TYPE_IP4, 2: protocol.ACCESS_READ_WRITE},
                ],
                targets=["status", "set"],
            )

        if path == "/system/status":
            return 69, _data(
                path,
                {
                    "status": "ok",
                    "serial_number": self.state.serial_number,
                    "schema_id": self.state.schema_id,
                    "schema_profile": self.state.schema_profile,
                    "uptime_s": 1234,
                },
            )
        if path == "/system/healthcheck":
            return 69, _data(path, {"status": "ok", "checks": 4, "failures": 0})
        if path == "/system/nonce":
            return 69, _data(path, {"nonce": self.state.nonce, "valid_for_s": self.state.nonce_valid_for_s})

        if path == "/interface/list":
            return 69, _list(path, [{"id": iface} for iface in sorted(self.state.interfaces)])

        parts = [segment for segment in path.split("/") if segment]
        if len(parts) == 3 and parts[0] == "interface" and parts[2] == "status":
            iface = parts[1]
            record = self.state.interfaces.get(iface)
            if record is None:
                return 132, _error_response(path, "not_found")
            return 69, _data(path, {"enabled": record.enabled, "mtu": record.mtu, "gateway": record.gateway})

        if len(parts) == 3 and parts[0] == "interface" and parts[2] == "set":
            iface = parts[1]
            record = self.state.interfaces.get(iface)
            if record is None:
                return 132, _error_response(path, "not_found")
            updates = args or {}
            unknown_keys = [key for key in updates if key not in {"enabled", "mtu", "gateway"}]
            if unknown_keys:
                return 128, _error_response(path, "invalid_request")
            enabled = updates.get("enabled")
            mtu = updates.get("mtu")
            gateway = updates.get("gateway")
            if enabled is not None:
                if not isinstance(enabled, bool):
                    return 128, _error_response(path, "invalid_request")
                record.enabled = enabled
            if mtu is not None:
                if not isinstance(mtu, int) or mtu <= 0:
                    return 128, _error_response(path, "invalid_request")
                record.mtu = mtu
            if gateway is not None:
                if not isinstance(gateway, int) or gateway < 0 or gateway > 0xFFFFFFFF:
                    return 128, _error_response(path, "invalid_request")
                record.gateway = gateway
            return 68, _data(path, {"enabled": record.enabled, "mtu": record.mtu, "gateway": record.gateway})

        return 132, _error_response(path, "not_found")


class MgmtResource(resource.Resource):
    def __init__(self, model: MockDeviceModel, *, verbose: bool = False) -> None:
        super().__init__()
        self._model = model
        self._verbose = verbose

    async def render_post(self, request: aiocoap.Message) -> aiocoap.Message:
        if request.opt.content_format == CONTENT_FORMAT_COSE_SIGN1:
            envelope = _error_response("/mgmt", "unauthorized", code=2)
            payload = cbor_codec.encode_unsigned_map(envelope)
            response = aiocoap.Message(code=aiocoap.UNAUTHORIZED, payload=payload)
            response.opt.content_format = CONTENT_FORMAT_CBOR
            return response

        try:
            incoming = cbor_codec.decode_unsigned_map(bytes(request.payload))
        except Exception:
            envelope = _error_response("/mgmt", "invalid_request")
            payload = cbor_codec.encode_unsigned_map(envelope)
            response = aiocoap.Message(code=aiocoap.BAD_REQUEST, payload=payload)
            response.opt.content_format = CONTENT_FORMAT_CBOR
            return response

        path = incoming.get(protocol.REQUEST_PATH)
        raw_args = incoming.get(protocol.REQUEST_ARGS, {})
        args = raw_args if isinstance(raw_args, dict) else {}
        if not isinstance(path, str):
            envelope = _error_response("/mgmt", "invalid_request")
            payload = cbor_codec.encode_unsigned_map(envelope)
            response = aiocoap.Message(code=aiocoap.BAD_REQUEST, payload=payload)
            response.opt.content_format = CONTENT_FORMAT_CBOR
            return response

        code, envelope = self._model.handle(path, args=args)
        if self._verbose:
            print(f"request path={path} args={args} code={code}")
        payload = cbor_codec.encode_unsigned_map(envelope)
        response = aiocoap.Message(code=aiocoap.Code(code), payload=payload)
        response.opt.content_format = CONTENT_FORMAT_CBOR
        return response


async def _serve(host: str, port: int, verbose: bool) -> None:
    site = resource.Site()
    site.add_resource(["mgmt"], MgmtResource(MockDeviceModel(), verbose=verbose))
    await aiocoap.Context.create_server_context(site, bind=(host, port))
    print(f"mock device listening on coap://{host}:{port}/mgmt")
    print("example: uv run prf-mgmt --uri coap://127.0.0.1:5683 --request-auth off shell")
    await asyncio.get_running_loop().create_future()


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="PacketRF mock device (CoAP mgmt endpoint)")
    parser.add_argument("--host", default="127.0.0.1", help="Bind address")
    parser.add_argument("--port", type=int, default=DEFAULT_COAP_PORT, help="Bind UDP port")
    parser.add_argument("--verbose", action="store_true", help="Print incoming requests")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if args.port < 1 or args.port > 65535:
        raise SystemExit("--port must be in range 1..65535")
    try:
        asyncio.run(_serve(args.host, args.port, args.verbose))
    except KeyboardInterrupt:
        return 0
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
