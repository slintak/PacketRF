import unittest

import cbor2
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from mgmt.mgmt_client import MgmtClient
from mgmt import protocol
from mgmt.transport import CoapResponse


class FakeTransport:
    transport_name = "coap"

    def __init__(self) -> None:
        self.calls: list[dict[str, object]] = []

    def send(self, **kwargs) -> CoapResponse:  # noqa: ANN003
        self.calls.append(kwargs)
        payload = kwargs.get("payload", b"")
        if b"/system/nonce" in payload:
            return CoapResponse(
                transport_name="coap",
                code=69,
                code_name="2.05 Content",
                success=True,
                message_id=1,
                token=b"\x01",
                payload=cbor2.dumps(
                    {
                        protocol.RESPONSE_STATUS: protocol.STATUS_OK,
                        protocol.RESPONSE_KIND: protocol.KIND_DATA,
                        protocol.RESPONSE_PATH: "/system/nonce",
                        protocol.PAYLOAD_VALUES: {"nonce": bytes(range(1, 13)), "valid_for_s": 300},
                    },
                    canonical=True,
                ),
                content_format=60,
                remote="127.0.0.1:5683",
            )
        return CoapResponse(
            transport_name="coap",
            code=69,
            code_name="2.05 Content",
            success=True,
            message_id=2,
            token=b"\x02",
            payload=cbor2.dumps(
                {
                    protocol.RESPONSE_STATUS: protocol.STATUS_OK,
                    protocol.RESPONSE_KIND: protocol.KIND_DATA,
                    protocol.RESPONSE_PATH: "/system/status",
                    protocol.PAYLOAD_VALUES: {"value": 42},
                },
                canonical=True,
            ),
            content_format=60,
            remote="127.0.0.1:5683",
        )

    def remote_label(self) -> str:
        return "127.0.0.1:5683"

    def close(self) -> None:
        return None


class LibraryApiTest(unittest.TestCase):
    def test_command_returns_response_dict(self) -> None:
        transport = FakeTransport()
        client = MgmtClient("coap://127.0.0.1:5683", transport=transport)
        response = client.command("/system/status")

        self.assertTrue(response["ok"])
        self.assertEqual(response["payload"]["value"], 42)
        self.assertEqual(len(transport.calls), 1)

    def test_command_raw_response_is_available(self) -> None:
        transport = FakeTransport()
        client = MgmtClient("coap://127.0.0.1:5683", transport=transport)
        response = client.command("/system/status", raw_response=True)

        self.assertTrue(response["ok"])
        self.assertEqual(response["payload"]["payload"]["value"], 42)

    def test_mutating_command_signs_with_in_memory_private_key(self) -> None:
        transport = FakeTransport()
        private_key = Ed25519PrivateKey.generate()
        client = MgmtClient(
            "coap://127.0.0.1:5683",
            transport=transport,
            admin_private_key=private_key,
        )
        response = client.command("/interface/np2/set", callsign="OK5VAS")

        self.assertTrue(response["ok"])
        self.assertGreaterEqual(len(transport.calls), 2)
        self.assertEqual(transport.calls[-1]["content_format"], 18)
