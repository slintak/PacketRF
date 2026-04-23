from mgmt import protocol
from mgmt.discovery import SchemaDiscovery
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
    def execute(self, request: DeviceRequest) -> DeviceExchange:
        if request.path == "/schema":
            payload = {
                "status": "ok",
                "kind": "schema_catalog",
                "path": "/schema",
                "payload": {
                    "groups": ["system", "interface"],
                    "descriptors": [
                        {0: "system/schema"},
                        {0: "interface/list"},
                        {0: "interface/<iface>/schema"},
                    ],
                },
            }
            return _exchange(request, payload)
        if request.path == "/system/schema":
            payload = {
                "status": "ok",
                "kind": "schema_catalog",
                "path": "/system/schema",
                "payload": {
                    "descriptors": [
                        {0: "status"},
                    ]
                },
            }
            return _exchange(request, payload)
        if request.path == "/interface/schema":
            payload = {
                "status": "ok",
                "kind": "schema_catalog",
                "path": "/interface/schema",
                "payload": {
                    "descriptors": [
                        {0: "list"},
                        {0: "<iface>/schema"},
                    ]
                },
            }
            return _exchange(request, payload)
        if request.path == "/interface/np2/schema":
            payload = {
                "status": "ok",
                "kind": "schema_target",
                "path": "/interface/np2/schema",
                "payload": {
                    "targets": ["status", "set"],
                    "fields": [
                        {0: "enabled", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_WRITE},
                        {0: "gateway", 1: protocol.WIRE_TYPE_IP4, 2: protocol.ACCESS_READ_WRITE},
                    ],
                },
            }
            return _exchange(request, payload)
        if request.path == "/interface/list":
            payload = {
                "status": "ok",
                "kind": "list",
                "path": "/interface/list",
                "payload": [{"id": "np2"}],
            }
            return _exchange(request, payload)
        payload = {
            "status": "ok",
            "kind": "schema_target",
            "path": request.path,
            "payload": {
                "targets": ["status", "set"],
                "fields": [{0: "enabled", 1: protocol.WIRE_TYPE_BOOL, 2: protocol.ACCESS_READ_WRITE}],
            },
        }
        return _exchange(request, payload)


def test_schema_discovery_library_api() -> None:
    discovery = SchemaDiscovery(FakeSession())  # type: ignore[arg-type]
    commands = discovery.get_command_paths()
    assert "/interface/<iface>/schema" in commands
    assert discovery.get_roots() == ["system", "interface"]
    assert discovery.get_set_keys_for_path("/interface/np2/set") == ["enabled", "gateway"]
    catalog = discovery.get_schema_catalog("/interface/schema")
    assert "/interface/list" in catalog.descriptors
    schema_for_path = discovery.get_schema_for_path("/interface/np2/set")
    assert schema_for_path["schema_path"] == "/interface/np2/schema"
    assert isinstance(schema_for_path["fields"], list)
    exported = discovery.as_dict()
    assert "commands" in exported
    assert "schema_targets" in exported
    exported_interface = discovery.as_dict(path_prefix="/interface")
    assert all(path.startswith("/interface") for path in exported_interface["commands"])
