from __future__ import annotations

from dataclasses import dataclass
import re
from urllib.parse import urlparse

from .constants import DEFAULT_COAP_PORT

_SERIAL_URI_PATTERN = re.compile(r"^serial:(?P<device>.+?)(?::(?P<baudrate>[0-9]+))?$")


@dataclass(frozen=True)
class DeviceUri:
    transport_name: str
    host: str
    port: int
    serial_port: str | None
    serial_baud: int


def parse_device_uri(uri: str) -> DeviceUri:
    value = uri.strip()
    if not value:
        raise ValueError("device URI must not be empty")

    if value.startswith("coap://"):
        parsed = urlparse(value)
        if parsed.scheme != "coap" or parsed.hostname is None:
            raise ValueError("coap URI must be in form coap://<host>[:port]")
        if parsed.path not in {"", "/"}:
            raise ValueError("coap URI must not contain path")
        if parsed.query or parsed.fragment:
            raise ValueError("coap URI must not contain query or fragment")
        port = parsed.port or DEFAULT_COAP_PORT
        if port < 1 or port > 65535:
            raise ValueError("coap URI port must be in range 1..65535")
        return DeviceUri(
            transport_name="coap",
            host=parsed.hostname,
            port=port,
            serial_port=None,
            serial_baud=115200,
        )

    if value.startswith("serial:"):
        matched = _SERIAL_URI_PATTERN.match(value)
        if matched is None:
            raise ValueError("serial URI must be in form serial:/dev/ttyUSB0[:baud] or serial:COM123[:baud]")
        serial_port = matched.group("device")
        baudrate = matched.group("baudrate")
        serial_baud = int(baudrate) if baudrate else 115200
        if not serial_port:
            raise ValueError("serial URI must be in form serial:/dev/ttyUSB0[:baud] or serial:COM123[:baud]")
        if serial_baud <= 0:
            raise ValueError("serial URI baud must be > 0")
        return DeviceUri(
            transport_name="serial",
            host="serial",
            port=0,
            serial_port=serial_port,
            serial_baud=serial_baud,
        )

    raise ValueError("unsupported URI scheme, expected coap://... or serial:...")
