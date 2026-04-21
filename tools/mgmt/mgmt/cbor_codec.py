from __future__ import annotations

from typing import Any

import cbor2


Scalar = bool | int | float | str | bytes


def encode_string_map(payload_map: dict[str, object]) -> bytes:
    for key in payload_map:
        if not isinstance(key, str):
            raise ValueError("CBOR string map key must be text")
    return cbor2.dumps(payload_map, canonical=True)


def encode_unsigned_map(payload_map: dict[int, object]) -> bytes:
    for key in payload_map:
        if not isinstance(key, int) or key < 0:
            raise ValueError("CBOR unsigned map key must be non-negative int")
    return cbor2.dumps(payload_map, canonical=True)


def decode_string_map(payload: bytes) -> dict[str, object]:
    obj = cbor2.loads(payload)
    if not isinstance(obj, dict):
        raise ValueError("CBOR payload is not a map")
    out: dict[str, object] = {}
    for key, value in obj.items():
        if not isinstance(key, str):
            raise ValueError("CBOR map key is not text")
        out[key] = value
    return out


def decode_unsigned_map(payload: bytes) -> dict[int, object]:
    obj = cbor2.loads(payload)
    if not isinstance(obj, dict):
        raise ValueError("CBOR payload is not a map")
    out: dict[int, object] = {}
    for key, value in obj.items():
        if not isinstance(key, int) or key < 0:
            raise ValueError("CBOR map key is not unsigned int")
        out[key] = value
    return out


def decode_any(payload: bytes) -> object:
    return cbor2.loads(payload)
