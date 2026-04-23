import unittest

from mgmt import protocol


class ProtocolContractTest(unittest.TestCase):
    def test_request_and_response_keys_are_stable(self) -> None:
        self.assertEqual(protocol.REQUEST_PATH, 0)
        self.assertEqual(protocol.REQUEST_ARGS, 1)

        self.assertEqual(protocol.RESPONSE_STATUS, 0)
        self.assertEqual(protocol.RESPONSE_KIND, 1)
        self.assertEqual(protocol.RESPONSE_PATH, 2)
        self.assertEqual(protocol.RESPONSE_ERROR_CODE, 3)
        self.assertEqual(protocol.RESPONSE_ERROR_DETAIL, 4)

    def test_kind_enum_text_mapping(self) -> None:
        self.assertEqual(protocol.kind_name(protocol.KIND_SCHEMA_CATALOG), "schema_catalog")
        self.assertEqual(protocol.kind_name(protocol.KIND_SCHEMA_TARGET), "schema_target")
        self.assertEqual(protocol.kind_name(protocol.KIND_DATA), "data")
        self.assertEqual(protocol.kind_name(protocol.KIND_LIST), "list")

    def test_status_enum_text_mapping(self) -> None:
        self.assertEqual(protocol.status_name(protocol.STATUS_OK), "ok")
        self.assertEqual(protocol.status_name(protocol.STATUS_ERROR), "error")
