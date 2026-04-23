import unittest

from mgmt.transport import (
    SerialTransport,
    TransportProtocolError,
    _decode_serial_frame,
    _encode_serial_frame,
)


class FakeSerialIo:
    def __init__(self, response_chunks: list[bytes] | None = None) -> None:
        self.response_chunks = list(response_chunks or [])
        self.open_calls: list[tuple[str, int]] = []
        self.writes: list[bytes] = []
        self.closed = False

    def open(self, port: str, baud: int) -> None:
        self.open_calls.append((port, baud))

    def close(self) -> None:
        self.closed = True

    def read(self, size: int, timeout_s: float) -> bytes:
        del size, timeout_s
        if not self.response_chunks:
            return b""
        return self.response_chunks.pop(0)

    def write(self, data: bytes, timeout_s: float) -> int:
        del timeout_s
        self.writes.append(data)
        return len(data)


class SerialTransportCodecTest(unittest.TestCase):
    def test_encode_decode_roundtrip(self) -> None:
        encoded = _encode_serial_frame(
            sequence=0x12,
            payload=b"\xa1fstatusbok",
            content_format=60,
            kind=1,
            transport_status=0,
            response_code=0,
        )
        self.assertEqual(encoded[-1], 0)
        kind, sequence, transport_status, response_code, content_format, payload = _decode_serial_frame(encoded[:-1])
        self.assertEqual(kind, 1)
        self.assertEqual(sequence, 0x12)
        self.assertEqual(transport_status, 0)
        self.assertEqual(response_code, 0)
        self.assertEqual(content_format, 60)
        self.assertEqual(payload, b"\xa1fstatusbok")

    def test_decode_rejects_corrupted_crc(self) -> None:
        encoded = bytearray(
            _encode_serial_frame(
                sequence=1,
                payload=b"\x01\x02",
                content_format=60,
                kind=1,
                transport_status=0,
                response_code=0,
            )
        )
        encoded[-2] ^= 0x55
        with self.assertRaises(TransportProtocolError):
            _decode_serial_frame(bytes(encoded[:-1]))

    def test_decode_rejects_noncanonical_request_metadata(self) -> None:
        encoded = _encode_serial_frame(
            sequence=1,
            payload=b"\x01\x02",
            content_format=60,
            kind=1,
            transport_status=0,
            response_code=1,
        )
        with self.assertRaises(TransportProtocolError):
            _decode_serial_frame(encoded[:-1])

    def test_decode_rejects_unknown_response_code(self) -> None:
        encoded = _encode_serial_frame(
            sequence=1,
            payload=b"",
            content_format=None,
            kind=2,
            transport_status=0,
            response_code=0x7F,
        )
        with self.assertRaises(TransportProtocolError):
            _decode_serial_frame(encoded[:-1])

    def test_decode_rejects_unknown_transport_status(self) -> None:
        encoded = _encode_serial_frame(
            sequence=1,
            payload=b"",
            content_format=None,
            kind=2,
            transport_status=0x7F,
            response_code=0,
        )
        with self.assertRaises(TransportProtocolError):
            _decode_serial_frame(encoded[:-1])


class SerialTransportTest(unittest.TestCase):
    def test_send_decodes_successful_response(self) -> None:
        response = _encode_serial_frame(
            sequence=0,
            payload=b"\xa1fstatusbok",
            content_format=60,
            kind=2,
            transport_status=0,
            response_code=0,
        )
        backend = FakeSerialIo(response_chunks=[response])
        transport = SerialTransport("/dev/ttyACM0", 115200, io_backend=backend)

        result = transport.send(
            payload=b"\xa1dpathq/system/healthcheck",
            content_format=60,
            timeout_s=0.1,
        )

        self.assertEqual(backend.open_calls, [("/dev/ttyACM0", 115200)])
        self.assertEqual(result.transport_name, "serial")
        self.assertEqual(result.code, 0)
        self.assertEqual(result.code_name, "ok")
        self.assertTrue(result.success)
        self.assertEqual(result.content_format, 60)
        self.assertEqual(result.payload, b"\xa1fstatusbok")
        self.assertEqual(result.remote, "/dev/ttyACM0")

    def test_send_surfaces_transport_error_response(self) -> None:
        response = _encode_serial_frame(
            sequence=0,
            payload=b"",
            content_format=None,
            kind=2,
            transport_status=2,
            response_code=0,
        )
        backend = FakeSerialIo(response_chunks=[response])
        transport = SerialTransport("/dev/ttyACM0", 115200, io_backend=backend)

        result = transport.send(
            payload=b"\x00",
            content_format=60,
            timeout_s=0.1,
        )

        self.assertEqual(result.code, 0)
        self.assertFalse(result.success)
        self.assertEqual(result.transport_error, "transport bad_crc")

    def test_timeout_reports_serial_port_as_remote(self) -> None:
        transport = SerialTransport("/dev/ttyACM0", 115200, io_backend=FakeSerialIo())

        with self.assertRaisesRegex(TimeoutError, "serial response timed out"):
            transport.send(
                payload=b"\xa1dpathq/system/healthcheck",
                content_format=60,
                timeout_s=0.0,
            )
