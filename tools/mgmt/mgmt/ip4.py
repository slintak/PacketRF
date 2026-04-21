"""Shared IPv4 conversion helpers for mgmt and HIL tooling."""

from __future__ import annotations

import ipaddress


def parse_ipv4_text(value: str, *, field_name: str = "value") -> int:
    """Parse dotted IPv4 string into unsigned 32-bit integer."""

    text = value.strip()
    try:
        return int(ipaddress.IPv4Address(text))
    except ipaddress.AddressValueError as exc:
        raise ValueError(f"{field_name} must be valid IPv4 dotted address") from exc


def coerce_ipv4_u32(value: object, *, field_name: str = "value") -> int:
    """Convert supported IPv4 representations to unsigned 32-bit integer."""

    if isinstance(value, int) and not isinstance(value, bool):
        if 0 <= value <= 0xFFFFFFFF:
            return value
        raise ValueError(f"{field_name} must be in range 0..4294967295")
    if isinstance(value, str):
        return parse_ipv4_text(value, field_name=field_name)
    if isinstance(value, bytes):
        if len(value) != 4:
            raise ValueError(f"{field_name} bytes form must be exactly 4 bytes for IPv4")
        return int.from_bytes(value, byteorder="big", signed=False)
    raise ValueError(f"{field_name} must be IPv4 dotted string, 4-byte value, or u32 integer")


def format_ipv4_u32(value: object, *, field_name: str = "value") -> str:
    """Format supported IPv4 representations as dotted IPv4 string."""

    return str(ipaddress.IPv4Address(coerce_ipv4_u32(value, field_name=field_name)))
