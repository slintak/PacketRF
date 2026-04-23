import unittest

import cbor2

from mgmt.client import ClientSession
from mgmt import protocol
from mgmt.messages import DeviceRequest, RequestAuthMode
from mgmt.transport import CoapResponse, TransportTimeoutError


def _ok_data_payload(path: str, values: dict[str, object] | None = None) -> bytes:
    return cbor2.dumps(
        {
            protocol.RESPONSE_STATUS: protocol.STATUS_OK,
            protocol.RESPONSE_KIND: protocol.KIND_DATA,
            protocol.RESPONSE_PATH: path,
            protocol.PAYLOAD_VALUES: values or {},
        },
        canonical=True,
    )


class FakeTransport:
    transport_name = "coap"

    def __init__(self, response: CoapResponse | None = None, timeout: bool = False, remote: str = "192.168.0.65:5683") -> None:
        self.response = response
        self.timeout = timeout
        self.remote = remote
        self.calls = 0

    def send(self, **_kwargs) -> CoapResponse:
        self.calls += 1
        if self.timeout:
            raise TransportTimeoutError()
        payload = _kwargs.get("payload", b"")
        if b"/system/nonce" in payload:
            return CoapResponse(
                transport_name=self.transport_name,
                code=69,
                code_name="2.05 Content",
                success=True,
                message_id=0x1235,
                token=b"\x02",
                payload=_ok_data_payload(
                    "/system/nonce",
                    {
                        "nonce": bytes(range(1, 13)),
                        "valid_for_s": 300,
                        "rotation_period_s": 300,
                    },
                ),
                content_format=60,
                remote=self.remote,
            )
        assert self.response is not None
        return self.response

    def remote_label(self) -> str:
        return self.remote


class FakeAdminKey:
    key_id = b"\x01" * 16


class FakeKeyStore:
    def load_admin_key(self, _name: str) -> FakeAdminKey:
        return FakeAdminKey()


class FakeTrustedDevice:
    def __init__(self) -> None:
        self.name = "lab-node"


class FakeVerified:
    def __init__(self) -> None:
        self.payload = b'{"bad":"not cbor"}'
        self.content_format = 60
        self.key_id = b"\x02" * 16
        self.verified = True
        self.trusted_device = FakeTrustedDevice()


class FakeCose:
    def __init__(self) -> None:
        self.sign_calls = 0

    def sign1(self, payload: bytes, _admin_key, _content_format: int | None, **_kwargs) -> bytes:
        self.sign_calls += 1
        return payload

    def is_cose_content_format(self, content_format: int | None) -> bool:
        return False

    def verify_embedded(self, payload: bytes):
        raise AssertionError(f"unexpected verify_embedded call with {payload!r}")


class FakeCoseSignedNonce(FakeCose):
    def is_cose_content_format(self, content_format: int | None) -> bool:
        return content_format == 18

    def verify_embedded(self, payload: bytes):
        return FakeVerifiedNonce(payload)


class FakeVerifiedNonce:
    def __init__(self, _payload: bytes) -> None:
        self.payload = _ok_data_payload(
            "/system/nonce",
            {
                "nonce": bytes(range(1, 13)),
                "valid_for_s": 300,
                "rotation_period_s": 300,
            },
        )
        self.content_format = 60
        self.key_id = b"\x03" * 16
        self.verified = False
        self.trusted_device = None


class ClientSessionTest(unittest.TestCase):
    def test_execute_returns_timeout_exchange(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=FakeTransport(timeout=True),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name=None,
        )
        exchange = session.execute(DeviceRequest(command="healthcheck", path="/system/healthcheck"))
        self.assertTrue(exchange.timed_out)
        self.assertEqual(exchange.status_text, "timeout")
        self.assertEqual(session.transport.calls, 3)

    def test_execute_serial_timeout_uses_serial_remote_label(self) -> None:
        transport = FakeTransport(timeout=True, remote="/dev/ttyACM0")
        transport.transport_name = "serial"
        session = ClientSession(
            host="ignored",
            port=0,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=transport,
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name=None,
        )
        exchange = session.execute(DeviceRequest(command="healthcheck", path="/system/healthcheck"))
        self.assertEqual(exchange.remote, "/dev/ttyACM0")
        self.assertEqual(exchange.transport_name, "serial")

    def test_execute_signs_mutating_request_in_auto_mode(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="coap",
                    code=69,
                    code_name="2.05 Content",
                    success=True,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=_ok_data_payload("/system/reboot"),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name="default",
        )
        exchange = session.execute(DeviceRequest(command="system", path="/system/reboot", mutating=True))
        self.assertTrue(exchange.security.request_signed)
        self.assertTrue(exchange.ok)

    def test_execute_loads_nonce_from_signed_response(self) -> None:
        class SignedNonceTransport(FakeTransport):
            def send(self, **_kwargs) -> CoapResponse:
                self.calls += 1
                payload = _kwargs.get("payload", b"")
                if b"/system/nonce" in payload:
                    return CoapResponse(
                        transport_name=self.transport_name,
                        code=69,
                        code_name="2.05 Content",
                        success=True,
                        message_id=0x1235,
                        token=b"\x02",
                        payload=b"not-a-real-cose-needed-for-fake",
                        content_format=18,
                        remote=self.remote,
                    )
                assert self.response is not None
                return self.response

        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=SignedNonceTransport(
                CoapResponse(
                    transport_name="coap",
                    code=69,
                    code_name="2.05 Content",
                    success=True,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=_ok_data_payload("/system/reboot"),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCoseSignedNonce(),
            admin_key_name="default",
        )
        exchange = session.execute(DeviceRequest(command="system", path="/system/reboot", mutating=True))
        self.assertTrue(exchange.ok)
        self.assertEqual(session.cached_nonce, bytes(range(1, 13)))

    def test_execute_signs_read_request_in_auto_mode_when_key_is_configured(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="coap",
                    code=69,
                    code_name="2.05 Content",
                    success=True,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=_ok_data_payload("/system/status"),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name="default",
        )
        exchange = session.execute(DeviceRequest(command="system", path="/system/status"))
        self.assertTrue(exchange.security.request_signed)

    def test_execute_does_not_sign_in_auto_mode_without_key(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="coap",
                    code=69,
                    code_name="2.05 Content",
                    success=True,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=_ok_data_payload("/system/status"),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name=None,
        )
        exchange = session.execute(DeviceRequest(command="system", path="/system/status"))
        self.assertFalse(exchange.security.request_signed)

    def test_execute_requires_signed_response_in_on_mode(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.ON,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="coap",
                    code=69,
                    code_name="2.05 Content",
                    success=True,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=_ok_data_payload("/system/status"),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name="default",
        )
        exchange = session.execute(DeviceRequest(command="system", path="/system/status"))
        self.assertFalse(exchange.ok)
        self.assertEqual(exchange.error_text, "response is not signed")

    def test_execute_decodes_error_envelope_fields(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="coap",
                    code=128,
                    code_name="4.00 Bad Request",
                    success=False,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=cbor2.dumps(
                        {
                            protocol.RESPONSE_STATUS: protocol.STATUS_ERROR,
                            protocol.RESPONSE_KIND: protocol.KIND_DATA,
                            protocol.RESPONSE_PATH: "/interface/us0/set",
                            protocol.RESPONSE_ERROR_CODE: 1000,
                            protocol.RESPONSE_ERROR_DETAIL: "mtu out of allowed range",
                        },
                        canonical=True,
                    ),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name=None,
        )
        exchange = session.execute(DeviceRequest(command="if", path="/interface/us0/set", mutating=True))
        self.assertEqual(exchange.response_payload.get("status"), "error")
        self.assertEqual(exchange.response_payload.get("error_code"), 1000)
        self.assertEqual(exchange.response_payload.get("error_detail"), "mtu out of allowed range")

    def test_execute_rejects_non_map_payload(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.AUTO,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="coap",
                    code=69,
                    code_name="2.05 Content",
                    success=True,
                    message_id=0x1234,
                    token=b"\x01",
                    payload=cbor2.dumps([1, 2, 3], canonical=True),
                    content_format=60,
                    remote="192.168.0.65:5683",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name=None,
        )
        with self.assertRaises(ValueError):
            session.execute(DeviceRequest(command="system", path="/system/status"))

    def test_execute_preserves_transport_error_when_signed_response_is_missing(self) -> None:
        session = ClientSession(
            host="192.168.0.65",
            port=5683,
            timeout_s=1.0,
            auth_mode=RequestAuthMode.ON,
            transport=FakeTransport(
                CoapResponse(
                    transport_name="serial",
                    code=0,
                    code_name="transport.bad_crc",
                    success=False,
                    message_id=7,
                    token=b"",
                    payload=b"",
                    content_format=None,
                    remote="/dev/ttyACM0",
                    transport_error="transport bad_crc",
                )
            ),
            key_store=FakeKeyStore(),
            cose=FakeCose(),
            admin_key_name="default",
        )
        exchange = session.execute(DeviceRequest(command="system", path="/system/status"))
        self.assertEqual(exchange.error_text, "transport bad_crc")
