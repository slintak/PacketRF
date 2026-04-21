from __future__ import annotations

import asyncio
import os
import select
import termios
import time
import zlib
from dataclasses import dataclass
from typing import Final

@dataclass(frozen=True)
class TransportResponse:
    transport_name: str
    code: int
    code_name: str
    success: bool
    message_id: int | None
    token: bytes
    payload: bytes
    content_format: int | None
    remote: str
    transport_error: str | None = None


CoapResponse = TransportResponse


class TransportTimeoutError(TimeoutError):
    pass


class TransportProtocolError(RuntimeError):
    pass


def _response_code_name(code: int) -> str:
    names = {
        68: "2.04 Changed",
        69: "2.05 Content",
        128: "4.00 Bad Request",
        129: "4.01 Unauthorized",
        132: "4.04 Not Found",
        163: "5.03 Service Unavailable",
    }
    if code in names:
        return names[code]
    return f"{code >> 5}.{code & 0x1F:02d}"


def _coap_response_ok(code: int) -> bool:
    return (code >> 5) == 2


class CoapTransport:
    _MGMT_URI_PATH: Final[str] = "mgmt"
    transport_name: Final[str] = "coap"

    def __init__(self, host: str, port: int) -> None:
        self._host = host
        self._port = port

    async def _send_once(
        self,
        payload: bytes,
        content_format: int | None,
        timeout_s: float,
    ) -> CoapResponse:
        import aiocoap

        context = await aiocoap.Context.create_client_context()
        request = aiocoap.Message(
            code=aiocoap.POST,
            uri=f"coap://{self._host}:{self._port}/{self._MGMT_URI_PATH}",
            payload=payload,
        )
        if content_format is not None:
            request.opt.content_format = content_format
        try:
            response = await asyncio.wait_for(context.request(request).response, timeout=timeout_s)
        except TimeoutError as exc:
            await context.shutdown()
            raise TransportTimeoutError from exc
        try:
            remote = getattr(response.remote, "hostinfo", None) or self.remote_label()
            code = int(response.code)
            return CoapResponse(
                transport_name="coap",
                code=code,
                code_name=_response_code_name(code),
                success=_coap_response_ok(code),
                message_id=getattr(response, "mid", None),
                token=bytes(response.token),
                payload=bytes(response.payload),
                content_format=int(response.opt.content_format) if response.opt.content_format is not None else None,
                remote=remote,
            )
        finally:
            await context.shutdown()

    def send(
        self,
        payload: bytes,
        content_format: int | None,
        timeout_s: float,
    ) -> CoapResponse:
        return asyncio.run(self._send_once(payload, content_format, timeout_s))

    def remote_label(self) -> str:
        return f"{self._host}:{self._port}"

    def close(self) -> None:
        return None


_SERIAL_PROTOCOL_VERSION: Final[int] = 1
_SERIAL_FRAME_KIND_REQUEST: Final[int] = 1
_SERIAL_FRAME_KIND_RESPONSE: Final[int] = 2
_SERIAL_CONTENT_FORMAT_ABSENT: Final[int] = 0xFFFF
_SERIAL_RESPONSE_CODE_NAMES = {
    0: "ok",
    1: "changed",
    2: "invalid_request",
    3: "unauthorized",
    4: "not_found",
    5: "service_unavailable",
}
_SERIAL_TRANSPORT_STATUS = {
    0: "ok",
    1: "invalid_frame",
    2: "bad_crc",
    3: "bad_length",
    4: "unsupported_version",
    5: "unsupported_kind",
    6: "internal_error",
}


def _serial_response_code_name(code: int) -> str:
    return _SERIAL_RESPONSE_CODE_NAMES.get(code, f"unknown_{code}")


def _serial_response_ok(code: int) -> bool:
    return code in {0, 1}


def _is_valid_serial_transport_status(code: int) -> bool:
    return code in _SERIAL_TRANSPORT_STATUS


def _is_valid_serial_response_code(code: int) -> bool:
    return code in _SERIAL_RESPONSE_CODE_NAMES
_SERIAL_BAUD_MAP: Final[dict[int, int]] = {
    9600: termios.B9600,
    19200: termios.B19200,
    38400: termios.B38400,
    57600: termios.B57600,
    115200: termios.B115200,
    230400: termios.B230400,
    460800: termios.B460800,
    921600: termios.B921600,
}


def _cobs_encode(data: bytes) -> bytes:
    out = bytearray([0])
    code_index = 0
    code = 1
    for byte in data:
        if byte == 0:
            out[code_index] = code
            code_index = len(out)
            out.append(0)
            code = 1
            continue
        out.append(byte)
        code += 1
        if code == 0xFF:
            out[code_index] = code
            code_index = len(out)
            out.append(0)
            code = 1
    out[code_index] = code
    return bytes(out)


def _cobs_decode(data: bytes) -> bytes:
    out = bytearray()
    index = 0
    while index < len(data):
        code = data[index]
        index += 1
        if code == 0:
            raise TransportProtocolError("invalid COBS frame")
        copy_count = code - 1
        if index + copy_count > len(data):
            raise TransportProtocolError("truncated COBS frame")
        out.extend(data[index : index + copy_count])
        index += copy_count
        if code != 0xFF and index < len(data):
            out.append(0)
    return bytes(out)


def _encode_serial_frame(
    sequence: int,
    payload: bytes,
    content_format: int | None,
    *,
    kind: int,
    transport_status: int,
    response_code: int,
) -> bytes:
    if sequence < 0 or sequence > 0xFF:
        raise ValueError("sequence must fit into u8")
    if len(payload) > 0xFFFF:
        raise ValueError("payload too large for serial control frame")

    raw = bytearray()
    raw.append(_SERIAL_PROTOCOL_VERSION)
    raw.append(kind)
    raw.append(sequence)
    raw.append(transport_status)
    raw.append(response_code)
    raw.extend((content_format if content_format is not None else _SERIAL_CONTENT_FORMAT_ABSENT).to_bytes(2, "little"))
    raw.extend(len(payload).to_bytes(2, "little"))
    raw.extend(payload)
    raw.extend((zlib.crc32(raw) & 0xFFFFFFFF).to_bytes(4, "little"))
    return _cobs_encode(bytes(raw)) + b"\x00"


def _decode_serial_frame(frame: bytes) -> tuple[int, int, int, int, int | None, bytes]:
    raw = _cobs_decode(frame)
    if len(raw) < 13:
        raise TransportProtocolError("serial frame too short")
    version = raw[0]
    kind = raw[1]
    sequence = raw[2]
    transport_status = raw[3]
    response_code = raw[4]
    content_format_raw = int.from_bytes(raw[5:7], "little")
    payload_size = int.from_bytes(raw[7:9], "little")
    if version != _SERIAL_PROTOCOL_VERSION:
        raise TransportProtocolError("unsupported serial control protocol version")
    if len(raw) != 9 + payload_size + 4:
        raise TransportProtocolError("serial frame length mismatch")
    expected_crc = int.from_bytes(raw[-4:], "little")
    actual_crc = zlib.crc32(raw[:-4]) & 0xFFFFFFFF
    if expected_crc != actual_crc:
        raise TransportProtocolError("serial frame CRC mismatch")
    if kind not in {_SERIAL_FRAME_KIND_REQUEST, _SERIAL_FRAME_KIND_RESPONSE}:
        raise TransportProtocolError("unsupported serial frame kind")
    if not _is_valid_serial_transport_status(transport_status):
        raise TransportProtocolError("unsupported serial transport status")
    if not _is_valid_serial_response_code(response_code):
        raise TransportProtocolError("unsupported serial response code")
    content_format = None if content_format_raw == _SERIAL_CONTENT_FORMAT_ABSENT else content_format_raw
    payload = bytes(raw[9:-4])
    if kind == _SERIAL_FRAME_KIND_REQUEST:
        if transport_status != 0 or response_code != 0:
            raise TransportProtocolError("non-canonical serial request metadata")
    elif transport_status != 0 and (response_code != 0 or content_format is not None or payload):
        raise TransportProtocolError("non-canonical serial transport error response")
    return kind, sequence, transport_status, response_code, content_format, payload


class _PosixSerialIo:
    def __init__(self) -> None:
        self._fd: int | None = None

    def open(self, port: str, baud: int) -> None:
        if baud not in _SERIAL_BAUD_MAP:
            raise ValueError(f"unsupported serial baud rate {baud}")
        if self._fd is not None:
            return

        fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attrs = termios.tcgetattr(fd)
        attrs[0] = 0
        attrs[1] = 0
        attrs[2] = termios.CLOCAL | termios.CREAD | termios.CS8
        attrs[3] = 0
        attrs[4] = _SERIAL_BAUD_MAP[baud]
        attrs[5] = _SERIAL_BAUD_MAP[baud]
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
        self._fd = fd

    def close(self) -> None:
        if self._fd is not None:
            os.close(self._fd)
            self._fd = None

    def read(self, size: int, timeout_s: float) -> bytes:
        if self._fd is None:
            return b""
        if timeout_s < 0:
            timeout_s = 0.0
        readable, _, _ = select.select([self._fd], [], [], timeout_s)
        if not readable:
            return b""
        return os.read(self._fd, size)

    def write(self, data: bytes, timeout_s: float) -> int:
        if self._fd is None or not data:
            return 0

        written = 0
        deadline = time.monotonic() + timeout_s
        while written < len(data):
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            _, writable, _ = select.select([], [self._fd], [], remaining)
            if not writable:
                continue
            chunk = os.write(self._fd, data[written:])
            if chunk <= 0:
                break
            written += chunk
        return written


class SerialTransport:
    _INTER_BYTE_TIMEOUT_S: Final[float] = 0.25
    transport_name: Final[str] = "serial"

    def __init__(self, port_path: str, baud: int, io_backend: _PosixSerialIo | None = None) -> None:
        self._port_path = port_path
        self._baud = baud
        self._io = io_backend or _PosixSerialIo()
        self._sequence = 0

    def _next_sequence(self) -> int:
        sequence = self._sequence
        self._sequence = (self._sequence + 1) & 0xFF
        return sequence

    def send(
        self,
        payload: bytes,
        content_format: int | None,
        timeout_s: float,
    ) -> TransportResponse:
        self._io.open(self._port_path, self._baud)

        sequence = self._next_sequence()
        request_frame = _encode_serial_frame(
            sequence=sequence,
            payload=payload,
            content_format=content_format,
            kind=_SERIAL_FRAME_KIND_REQUEST,
            transport_status=0,
            response_code=0,
        )
        if self._io.write(request_frame, timeout_s) != len(request_frame):
            raise TransportTimeoutError("serial write timed out")

        deadline = time.monotonic() + timeout_s
        last_rx_at: float | None = None
        encoded = bytearray()
        while True:
            now = time.monotonic()
            if now >= deadline:
                raise TransportTimeoutError("serial response timed out")
            if last_rx_at is not None and (now - last_rx_at) >= self._INTER_BYTE_TIMEOUT_S:
                raise TransportTimeoutError("serial response timed out")

            chunk = self._io.read(256, min(deadline - now, self._INTER_BYTE_TIMEOUT_S))
            if not chunk:
                continue
            last_rx_at = time.monotonic()
            for byte in chunk:
                if byte == 0:
                    if not encoded:
                        continue
                    kind, response_sequence, transport_status, response_code, response_content_format, response_payload = _decode_serial_frame(bytes(encoded))
                    if kind != _SERIAL_FRAME_KIND_RESPONSE:
                        raise TransportProtocolError("unexpected serial frame kind in response")
                    if response_sequence != sequence:
                        raise TransportProtocolError("serial response sequence mismatch")
                    if transport_status != 0:
                        status_name = _SERIAL_TRANSPORT_STATUS.get(transport_status, f"unknown_{transport_status}")
                        return TransportResponse(
                            transport_name="serial",
                            code=0,
                            code_name=f"transport.{status_name}",
                            success=False,
                            message_id=response_sequence,
                            token=b"",
                            payload=b"",
                            content_format=None,
                            remote=self._port_path,
                            transport_error=f"transport {status_name}",
                        )
                    return TransportResponse(
                        transport_name="serial",
                        code=response_code,
                        code_name=_serial_response_code_name(response_code),
                        success=_serial_response_ok(response_code),
                        message_id=response_sequence,
                        token=b"",
                        payload=response_payload,
                        content_format=response_content_format,
                        remote=self._port_path,
                    )
                encoded.append(byte)

    def close(self) -> None:
        self._io.close()

    def remote_label(self) -> str:
        return self._port_path
