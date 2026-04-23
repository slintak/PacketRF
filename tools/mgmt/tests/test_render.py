import unittest

from mgmt.messages import DeviceExchange, DeviceRequest, ResponseSecurity
from mgmt.cli.render import Ansi, ConsoleRenderer


class RenderTest(unittest.TestCase):
    def test_renderer_uses_name_field_as_object_array_column_header(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="command", path="/interface/np2/schema"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "kind": "schema_target",
                "path": "/interface/np2/schema",
                "payload": {
                    "targets": ["status", "set"],
                    "fields": [
                        {0: "enabled", 1: 0, 2: 2},
                        {0: "mtu", 1: 2, 2: 2},
                    ],
                },
            },
            content_format=60,
            remote="127.0.0.1:5683",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )
        rendered = renderer.render_exchange(exchange)
        self.assertIn("enabled", rendered)
        self.assertIn("mtu", rendered)
        self.assertNotIn("item0", rendered)
        self.assertNotIn("item1", rendered)

    def test_renderer_formats_schema_catalog_descriptors(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="command", path="/interface/schema"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "kind": "schema_catalog",
                "path": "/interface/schema",
                "payload": {
                    "descriptors": [
                        {0: "list", 1: 0, 2: 0},
                        {0: "<iface>/schema", 1: 0, 2: 1},
                    ]
                },
            },
            content_format=60,
            remote="127.0.0.1:5683",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(exchange)
        self.assertIn("path", rendered)
        self.assertIn("auth", rendered)
        self.assertIn("match", rendered)
        self.assertIn("list", rendered)
        self.assertIn("<iface>/schema", rendered)
        self.assertIn("public_read", rendered)
        self.assertIn("prefix", rendered)

    def test_renderer_formats_ip4_uint64_using_schema_metadata(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="interface", path="/interface/us0/config"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={"gateway": 0xC0A80001, "dns_active": True},
            content_format=60,
            remote="127.0.0.1:5683",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(exchange, value_types={"gateway": "ip4", "dns_active": "bool"})
        self.assertIn("key", rendered)
        self.assertIn("value", rendered)
        self.assertIn("192.168.0.1", rendered)
        self.assertIn("true", rendered)
        self.assertIn(f"{Ansi.BOLD}gateway", rendered)
        self.assertIn(f"{Ansi.BOLD}dns_active", rendered)

    def test_renderer_formats_npr_status_network_ipv4_fields(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="interface", path="/interface/np2/status"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "network_ip_start": 0xC0A82B40,
                "network_modem_ip": 0xC0A82B3F,
                "network_subnet_mask": 0xFFFFFF00,
                "network_default_route": 0xC0A82B01,
                "network_dns_value": 0x08080808,
            },
            content_format=60,
            remote="127.0.0.1:5683",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(
            exchange,
            value_types={
                "network_ip_start": "ip4",
                "network_modem_ip": "ip4",
                "network_subnet_mask": "ip4",
                "network_default_route": "ip4",
                "network_dns_value": "ip4",
            },
        )
        self.assertIn("192.168.43.64", rendered)
        self.assertIn("192.168.43.63", rendered)
        self.assertIn("255.255.255.0", rendered)
        self.assertIn("192.168.43.1", rendered)
        self.assertIn("8.8.8.8", rendered)
        self.assertNotIn("3232246592", rendered)

    def test_renderer_hides_envelope_status_for_config_payloads(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="interface", path="/interface/us0/config"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={"status": "ok", "gateway": 0xC0A80001, "connected": True},
            content_format=60,
            remote="127.0.0.1:5683",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(exchange, value_types={"gateway": "ip4"})
        self.assertIn("key", rendered)
        self.assertIn("value", rendered)
        self.assertIn("192.168.0.1", rendered)
        self.assertIn(f"{Ansi.BOLD}gateway", rendered)
        self.assertNotIn("status=ok", rendered)
        self.assertNotIn("connected=true", rendered)

    def test_renderer_formats_pool_list_as_table(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="ip", path="/ip/pool/list"),
            transport_name="serial",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "module": "pool",
                "pool_count": 2,
                "pool0.id": "pool1",
                "pool0.enabled": True,
                "pool0.type": "dynamic",
                "pool0.active": True,
                "pool1.id": "pool2",
                "pool1.enabled": True,
                "pool1.type": "static",
                "pool1.active": False,
            },
            content_format=60,
            remote="/dev/ttyACM0",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(exchange)
        self.assertIn("key", rendered)
        self.assertIn("pool1", rendered)
        self.assertIn("pool2", rendered)
        self.assertIn("enabled", rendered)
        self.assertNotIn("status=ok", rendered)
        self.assertNotIn("pool0.enabled=true", rendered)
        self.assertIn(Ansi.BOLD, rendered)
        self.assertIn(Ansi.BG_GRAY, rendered)

    def test_renderer_groups_neighbor_entries_into_table(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="interface", path="/interface/np2/neighbors"),
            transport_name="serial",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "iface": "np2",
                "module": "npr",
                "connected": True,
                "active_entries": 2,
                "entry0.id": 0,
                "entry0.callsign": "",
                "entry0.ip_start": 0xC0A80020,
                "entry0.ip_size": 2,
                "entry1.id": 127,
                "entry1.callsign": "OK5VAS-5",
                "entry1.ip_start": 0xC0A80002,
                "entry1.ip_size": 0,
            },
            content_format=60,
            remote="/dev/ttyACM0",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(exchange)
        self.assertIn("iface", rendered)
        self.assertIn("np2", rendered)
        self.assertIn("entry0", rendered)
        self.assertIn("entry1", rendered)
        self.assertIn("ip_start", rendered)
        self.assertNotIn("entry0.ip_start", rendered)

    def test_renderer_formats_ip4_in_list_object_payload(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="ip", path="/ip/pool/pool2/leases"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "kind": "list",
                "path": "/ip/pool/pool2/leases",
                "payload": [
                    {"client_id": "us0", "ip_start": 0xC0A82A01, "state": "committed"},
                    {"client_id": "np2", "ip_start": 0xC0A82A02, "state": "offered"},
                ],
            },
            content_format=60,
            remote="192.168.42.1",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=True,
                response_signed=True,
                response_verified=True,
                key_id=b"\x00" * 16,
                trusted_name="SN-001",
            ),
        )

        rendered = renderer.render_exchange(exchange, value_types={"ip_start": "ip4"})
        self.assertIn("192.168.42.1", rendered)
        self.assertIn("192.168.42.2", rendered)
        self.assertNotIn("3232246273", rendered)

    def test_renderer_formats_ip4_from_list_object_schema_key(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="ip", path="/ip/dhcps/dhcps1/leases"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "kind": "list",
                "path": "/ip/dhcps/dhcps1/leases",
                "payload": [
                    {"ip": 0xC0A82A02, "state": "committed"},
                ],
            },
            content_format=60,
            remote="192.168.42.1",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=True,
                response_signed=True,
                response_verified=True,
                key_id=b"\x00" * 16,
                trusted_name="SN-001",
            ),
        )

        rendered = renderer.render_exchange(exchange, value_types={"ip": "ip4"})
        self.assertIn("192.168.42.2", rendered)
        self.assertNotIn("3232246274", rendered)

    def test_renderer_groups_system_tasks_into_columns_per_task(self) -> None:
        renderer = ConsoleRenderer()
        exchange = DeviceExchange(
            command=DeviceRequest(command="system", path="/system/tasks"),
            transport_name="coap",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={
                "status": "ok",
                "task_count": 3,
                "task_health_all_ok": True,
                "task_health_timeout_ms": 2500,
                "system.state": "ready",
                "system.stack_free_words": 1144,
                "system.age_ms": 55,
                "system.healthy": True,
                "network.state": "run",
                "network.stack_free_words": 1916,
                "network.age_ms": 12,
                "network.healthy": True,
                "control.state": "run",
                "control.stack_free_words": 424,
                "control.age_ms": 31,
                "control.healthy": True,
                "coap.state": "block",
                "coap.stack_free_words": 760,
                "coap.age_ms": 60,
                "coap.healthy": True,
                "radio1.state": "block",
                "radio1.stack_free_words": 4743,
                "radio1.age_ms": 2,
                "radio1.healthy": True,
                "radio2.state": "n/a",
                "radio2.stack_free_words": 0,
                "radio2.age_ms": 0,
                "radio2.healthy": True,
            },
            content_format=60,
            remote="192.168.0.32",
            message_id=1,
            token=b"",
            rtt_ms=1.0,
            security=ResponseSecurity(
                request_signed=False,
                response_signed=False,
                response_verified=False,
                key_id=None,
                trusted_name=None,
            ),
        )

        rendered = renderer.render_exchange(exchange)
        self.assertIn("task_count", rendered)
        self.assertIn("system", rendered)
        self.assertIn("network", rendered)
        self.assertIn("control", rendered)
        self.assertIn("coap", rendered)
        self.assertIn("radio1", rendered)
        self.assertIn("radio2", rendered)
        self.assertIn("stack_free_words", rendered)
        self.assertIn("1144", rendered)
        self.assertIn("1916", rendered)
        self.assertIn("424", rendered)
        self.assertIn("760", rendered)
        self.assertIn("4743", rendered)
        self.assertNotIn("radio1.stack_free_words", rendered)
