from __future__ import annotations

import pytest

from mgmt import coerce_ipv4_u32, format_ipv4_u32, parse_ipv4_text


def test_parse_ipv4_text_converts_dotted_string_to_u32() -> None:
    assert parse_ipv4_text("192.168.40.31") == 0xC0A8281F


def test_coerce_ipv4_u32_accepts_string_int_and_bytes() -> None:
    assert coerce_ipv4_u32("192.168.41.31") == 0xC0A8291F
    assert coerce_ipv4_u32(0xC0A8291F) == 0xC0A8291F
    assert coerce_ipv4_u32(bytes([192, 168, 41, 31])) == 0xC0A8291F


def test_coerce_ipv4_u32_rejects_invalid_value() -> None:
    with pytest.raises(ValueError, match="must be valid IPv4 dotted address"):
        coerce_ipv4_u32("192.168.500.1", field_name="ip")


def test_format_ipv4_u32_formats_supported_input_types() -> None:
    assert format_ipv4_u32(0xC0A8281F) == "192.168.40.31"
    assert format_ipv4_u32(bytes([192, 168, 41, 31])) == "192.168.41.31"
