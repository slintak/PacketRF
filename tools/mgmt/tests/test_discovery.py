import unittest

from mgmt import protocol
from mgmt.cli.schema_cache import DiscoveryCache, InMemorySchemaCacheStore
from mgmt.messages import DeviceExchange, DeviceRequest, ResponseSecurity


def _exchange(request: DeviceRequest, payload: dict[str, object]) -> DeviceExchange:
    return DeviceExchange(
        command=request,
        transport_name="coap",
        response_code=69,
        response_code_name="2.05 Content",
        response_ok=True,
        response_payload=payload,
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


class FakeSession:
    def __init__(self) -> None:
        self.calls: list[str] = []

    def execute(self, request: DeviceRequest) -> DeviceExchange:
        self.calls.append(request.path)
        if request.path == "/schema":
            payload = {
                "status": "ok",
                "kind": "schema_catalog",
                "path": "/schema",
                "payload": {
                    "groups": ["schema", "tools", "system", "interface", "ip"],
                    "descriptors": [
                        {0: "schema", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                        {0: "interface/list", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                        {0: "interface/<iface>/schema", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_PREFIX},
                        {0: "ip/pool/list", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                        {0: "ip/pool/<pool>/schema", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_PREFIX},
                        {0: "ip/dhcps/list", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                        {0: "ip/dhcps/<server>/schema", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_PREFIX},
                        {0: "crypto/schema", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                    ],
                },
            }
        elif request.path == "/crypto/schema":
            payload = {
                "status": "ok",
                "kind": "schema_catalog",
                "path": "/crypto/schema",
                "payload": {
                    "descriptors": [
                        {0: "device", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                        {0: "keys/list", 1: protocol.AUTH_PUBLIC_READ, 2: protocol.MATCH_EXACT},
                        {0: "keys/", 1: protocol.AUTH_SIGNED, 2: protocol.MATCH_PREFIX},
                    ]
                },
            }
        elif request.path == "/ip/pool/pool1/schema":
            payload = {
                "status": "ok",
                "kind": "schema_target",
                "path": "/ip/pool/pool1/schema",
                "payload": {
                    "fields": [
                        {0: "enabled", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_WRITE},
                        {0: "max_allocations", 1: protocol.WIRE_TYPE_UINT64, 2: protocol.ACCESS_READ_WRITE},
                        {0: "gateway", 1: protocol.WIRE_TYPE_IP4, 2: protocol.ACCESS_READ_WRITE},
                        {0: "active", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_ONLY},
                    ]
                },
            }
        elif request.path == "/ip/dhcps/dhcps2/schema":
            payload = {
                "status": "ok",
                "kind": "schema_target",
                "path": "/ip/dhcps/dhcps2/schema",
                "payload": {
                    "fields": [
                        {0: "enabled", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_WRITE},
                        {0: "ntp_server1", 1: protocol.WIRE_TYPE_IP4, 2: protocol.ACCESS_READ_WRITE},
                    ]
                },
            }
        elif request.path == "/interface/list":
            payload = {
                "status": "ok",
                "kind": "list",
                "path": "/interface/list",
                "payload": [{"id": "np2"}, {"id": "us0"}],
            }
        elif request.path == "/ip/pool/list":
            payload = {
                "status": "ok",
                "kind": "list",
                "path": "/ip/pool/list",
                "payload": [{"id": "pool1"}],
            }
        elif request.path == "/ip/dhcps/list":
            payload = {
                "status": "ok",
                "kind": "list",
                "path": "/ip/dhcps/list",
                "payload": [{"id": "dhcps2"}],
            }
        elif request.path == "/system/status":
            payload = {
                "status": "ok",
                "kind": "data",
                "path": "/system/status",
                "payload": {
                    "serial_number": "NODE-001",
                    "schema_id": 1001,
                    "schema_profile": 0,
                },
            }
        else:
            payload = {
                "status": "ok",
                "kind": "schema_target",
                "path": request.path,
                "payload": {
                    "targets": ["status", "config", "counters", "set"],
                    "fields": [
                        {0: "enabled", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_WRITE},
                        {0: "mtu", 1: protocol.WIRE_TYPE_UINT64, 2: protocol.ACCESS_READ_WRITE},
                        {0: "rx_packets", 1: protocol.WIRE_TYPE_UINT64, 2: protocol.ACCESS_READ_ONLY},
                    ],
                },
            }
        return _exchange(request, payload)


class MissingStatusMetaSession(FakeSession):
    def execute(self, request: DeviceRequest) -> DeviceExchange:
        if request.path == "/system/status":
            payload = {
                "status": "ok",
                "kind": "data",
                "path": "/system/status",
                "payload": {"uptime_s": 10},
            }
            return _exchange(request, payload)
        return super().execute(request)


class DiscoveryCacheTest(unittest.TestCase):
    def setUp(self) -> None:
        self.cache_store = InMemorySchemaCacheStore()

    def test_roots_are_cached(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(cache.get_roots(), ["schema", "tools", "system", "interface", "ip"])
        self.assertEqual(cache.get_roots(), ["schema", "tools", "system", "interface", "ip"])
        self.assertEqual(session.calls.count("/schema"), 1)

    def test_command_paths_are_tree_discovered(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        commands = cache.get_command_paths()
        self.assertIn("/interface/list", commands)
        self.assertIn("/interface/<iface>/schema", commands)
        self.assertIn("/ip/pool/<pool>/schema", commands)
        self.assertIn("/crypto/keys/list", commands)
        self.assertIn("/crypto/keys/", commands)

    def test_set_keys_are_derived_from_schema_for_concrete_path(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(cache.get_set_keys_for_path("/interface/np2/set"), ["enabled", "mtu"])
        self.assertEqual(cache.get_set_keys_for_path("/interface/np2/set"), ["enabled", "mtu"])
        self.assertIn("/interface/np2/schema", session.calls)

    def test_value_types_are_derived_from_pool_schema(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(
            cache.get_value_types_for_path("/ip/pool/pool1/set"),
            {"enabled": "bool", "max_allocations": "uint64", "gateway": "ip4"},
        )

    def test_value_types_are_derived_from_dhcps_schema(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(cache.get_value_types_for_path("/ip/dhcps/dhcps2/set"), {"enabled": "bool", "ntp_server1": "ip4"})

    def test_unknown_path_has_empty_types(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(cache.get_value_types_for_path("/missing/module/set"), {})

    def test_persistent_cache_reuses_schema_key_types_for_same_identity(self) -> None:
        first_session = FakeSession()
        first_cache = DiscoveryCache(first_session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(first_cache.get_value_types_for_path("/interface/np2/set"), {"enabled": "bool", "mtu": "uint64"})
        self.assertIn("/interface/np2/schema", first_session.calls)

        second_session = FakeSession()
        second_cache = DiscoveryCache(second_session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(second_cache.get_value_types_for_path("/interface/np2/set"), {"enabled": "bool", "mtu": "uint64"})
        self.assertNotIn("/interface/np2/schema", second_session.calls)

    def test_not_found_error_invalidates_current_cached_identity(self) -> None:
        first_session = FakeSession()
        first_cache = DiscoveryCache(first_session, cache_store=self.cache_store)  # type: ignore[arg-type]
        _ = first_cache.get_value_types_for_path("/interface/np2/set")
        first_cache.observe_exchange("/interface/np2/set", {"status": "error", "error_detail": "not_found"})

        second_session = FakeSession()
        second_cache = DiscoveryCache(second_session, cache_store=self.cache_store)  # type: ignore[arg-type]
        _ = second_cache.get_value_types_for_path("/interface/np2/set")
        self.assertIn("/interface/np2/schema", second_session.calls)

    def test_missing_status_metadata_runs_without_persistent_cache(self) -> None:
        session = MissingStatusMetaSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        self.assertEqual(cache.get_value_types_for_path("/interface/np2/set"), {"enabled": "bool", "mtu": "uint64"})
        entries = self.cache_store.read().get("entries")
        self.assertTrue(isinstance(entries, dict) and len(entries) == 0)

    def test_prefetch_interactive_walks_templates_via_list_paths(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        cache.prefetch_interactive()
        self.assertIn("/interface/list", session.calls)
        self.assertIn("/interface/np2/schema", session.calls)
        self.assertIn("/ip/pool/pool1/schema", session.calls)

    def test_completion_template_expansion_uses_list_ids_and_schema_targets(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        expanded = cache.expand_completion_paths("/interface/<iface>/schema", allow_network=True)
        self.assertIn("/interface/np2/schema", expanded)
        self.assertIn("/interface/np2/status", expanded)
        self.assertIn("/interface/np2/set", expanded)

    def test_schema_export_includes_concrete_template_targets_and_catalogs(self) -> None:
        session = FakeSession()
        cache = DiscoveryCache(session, cache_store=self.cache_store)  # type: ignore[arg-type]
        exported = cache.as_dict(allow_network=True)
        schema_targets = exported.get("schema_targets", {})
        schema_catalogs = exported.get("schema_catalogs", {})
        self.assertIn("/ip/dhcps/dhcps2/schema", schema_targets)
        self.assertIn("/ip/pool/pool1/schema", schema_targets)
        self.assertIn("/crypto/schema", schema_catalogs)
        list_ids = exported.get("list_ids_by_path", {})
        self.assertIn("/ip/dhcps/list", list_ids)
