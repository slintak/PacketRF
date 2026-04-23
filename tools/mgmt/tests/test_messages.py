import unittest

import cbor2

from mgmt import protocol
from mgmt.messages import DeviceExchange, DeviceRequest, RequestAuthMode, ResponseSecurity, infer_mutating_path


class MessageModelTest(unittest.TestCase):
    def test_request_signing_policy(self) -> None:
        read = DeviceRequest(command="system", path="/system/status")
        write = DeviceRequest(command="system", path="/system/reboot", mutating=True)
        self.assertFalse(read.should_sign(RequestAuthMode.AUTO, have_admin_key=False))
        self.assertTrue(write.should_sign(RequestAuthMode.AUTO, have_admin_key=True))
        self.assertTrue(read.should_sign(RequestAuthMode.ON, have_admin_key=False))
        self.assertFalse(write.should_sign(RequestAuthMode.OFF, have_admin_key=True))

    def test_request_payload_uses_new_wire_envelope_without_args(self) -> None:
        request = DeviceRequest(command="system", path="/system/status")
        payload = cbor2.loads(request.payload_bytes())
        self.assertEqual(payload, {protocol.REQUEST_PATH: "/system/status"})

    def test_request_payload_uses_new_wire_envelope_with_args(self) -> None:
        request = DeviceRequest(command="if", path="/interface/us0/set", args={"enabled": True, "mtu": 1400})
        payload = cbor2.loads(request.payload_bytes())
        self.assertEqual(
            payload,
            {
                protocol.REQUEST_PATH: "/interface/us0/set",
                protocol.REQUEST_ARGS: {"enabled": True, "mtu": 1400},
            },
        )

    def test_infer_mutating_path_marks_reboot_and_set(self) -> None:
        self.assertTrue(infer_mutating_path("/system/reboot"))
        self.assertTrue(infer_mutating_path("/interface/np2/set"))
        self.assertFalse(infer_mutating_path("/system/status"))

    def test_exchange_ok_uses_device_status_field(self) -> None:
        exchange = DeviceExchange(
            command=DeviceRequest(command="healthcheck", path="/system/healthcheck"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={"status": "ok"},
            content_format=60,
            remote="127.0.0.1:5683",
            message_id=1,
            token=b"",
            rtt_ms=10.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )
        self.assertTrue(exchange.ok)
