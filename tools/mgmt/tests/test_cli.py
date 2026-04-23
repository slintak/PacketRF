import unittest
from contextlib import redirect_stdout
from dataclasses import dataclass
from io import StringIO

from mgmt.cli.main import (
    _build_device_request,
    _parse_device_uri,
    _parse_shell_path_args,
    _response_values,
    _response_value_types,
    _run_shell_line,
    build_parser,
    parse_args,
)
from mgmt.cli.keys import KeyStore
from mgmt.cli.render import ConsoleRenderer


class FakeDiscoveryCache:
    commands: list[str] | None = None
    roots: list[str] | None = None

    def get_value_types_for_path(self, path: str, *, allow_network: bool = True) -> dict[str, str]:
        if path in {"/interface/np2/set", "/interface/np2/config"}:
            return {"enabled": "bool", "mtu": "uint64"}
        if path in {"/interface/us0/set", "/interface/us0/config"}:
            return {"gateway": "ip4"}
        if path in {"/ip/pool/pool2/set", "/ip/pool/pool2/config"}:
            return {"gateway": "ip4"}
        _ = allow_network
        return {}

    def get_set_keys_for_path(self, path: str, *, allow_network: bool = True) -> list[str]:
        _ = allow_network
        if path == "/interface/us0/set":
            return ["gateway"]
        return []

    def get_command_paths(self) -> list[str]:
        return self.commands or []

    def get_roots(self) -> list[str]:
        return self.roots or ["system", "interface", "ip", "crypto"]

    def supports_path(self, path: str, *, allow_network: bool = True) -> bool:
        _ = allow_network
        return path in {"/crypto/device", "/crypto/bootstrap/install"}

    def observe_exchange(self, path: str, response_payload: dict[str, object]) -> None:
        _ = path, response_payload

    def clear(self, *, clear_persistent_current: bool = True) -> None:
        _ = clear_persistent_current

    def as_dict(self, *, path_prefix: str | None = None, allow_network: bool = True) -> dict[str, object]:
        _ = path_prefix, allow_network
        return {"roots": ["system"], "commands": ["/system/status"], "schema_targets": {}, "list_ids_by_path": {}}

    @dataclass(frozen=True)
    class _Status:
        state: str = "done"
        started_at: float | None = None
        finished_at: float | None = None
        discovered_paths: int = 1
        schema_total: int = 1
        schema_done: int = 1
        network_requests: int = 0
        error: str | None = None

    def prefetch_status(self) -> _Status:
        return self._Status(discovered_paths=len(self.commands or ["/system/healthcheck"]))

    def get_schema_target_for_path(self, path: str, *, allow_network: bool = True) -> tuple[str, None]:
        _ = allow_network
        if path.startswith("/"):
            return (path.rsplit("/", 1)[0] + "/schema", None)
        return ("", None)


class FakeShellSession:
    def __init__(self) -> None:
        self.transport = object()
        self.key_store = object()
        self.calls: list[str] = []

    def execute(self, request):  # noqa: ANN001
        from mgmt.messages import DeviceExchange, ResponseSecurity

        self.calls.append(request.path)
        return DeviceExchange(
            command=request,
            transport_name="serial",
            response_code=69,
            response_code_name="2.05 Content",
            response_ok=True,
            response_payload={"status": "ok"},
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


class CliParseTest(unittest.TestCase):
    def test_default_command_is_shell_when_uri_is_set(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683"])
        self.assertEqual(args.command, "shell")
        self.assertEqual(args.schema_mode, "auto")

    def test_uri_is_required_for_external_cli(self) -> None:
        with self.assertRaises(SystemExit):
            parse_args([])

    def test_direct_path_without_cmd_keyword_is_supported(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "/system/status"])
        request = _build_device_request(args)
        self.assertEqual(args.command, "cmd")
        self.assertEqual(request.path, "/system/status")

    def test_cmd_set_maps_updates_to_payload(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "cmd", "/interface/np2/set", "enabled=true", "mtu=1400"])
        request = _build_device_request(args)
        self.assertTrue(request.mutating)
        self.assertEqual(request.args, {"enabled": True, "mtu": 1400})

    def test_cmd_set_rejects_unknown_key_when_schema_is_available(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "cmd", "/interface/us0/set", "enable=sdvcdsc"])
        with self.assertRaises(ValueError):
            _ = _build_device_request(args, FakeDiscoveryCache())  # type: ignore[arg-type]

    def test_cmd_set_rejects_bool_type_mismatch(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "cmd", "/interface/np2/set", "enabled=sdvcdsc"])
        with self.assertRaises(ValueError):
            _ = _build_device_request(args, FakeDiscoveryCache())  # type: ignore[arg-type]

    def test_cmd_set_uses_ip4_schema_type(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "cmd", "/interface/us0/set", "gateway=192.168.0.1"])
        request = _build_device_request(args, FakeDiscoveryCache())  # type: ignore[arg-type]
        self.assertEqual(request.args, {"gateway": 0xC0A80001})

    def test_cache_only_mode_disables_network_schema_fetch(self) -> None:
        class StrictCache(FakeDiscoveryCache):
            def get_value_types_for_path(self, path: str, *, allow_network: bool = True) -> dict[str, str]:
                if allow_network:
                    raise AssertionError("network schema lookup must be disabled in cache-only mode")
                return super().get_value_types_for_path(path, allow_network=allow_network)

        args = parse_args(["--uri", "coap://192.168.42.1:5683", "--schema-mode", "cache-only", "cmd", "/interface/us0/set", "gateway=192.168.0.1"])
        request = _build_device_request(args, StrictCache())  # type: ignore[arg-type]
        self.assertEqual(request.args, {"gateway": 0xC0A80001})

    def test_schema_off_mode_skips_schema_typing(self) -> None:
        class StrictCache(FakeDiscoveryCache):
            def get_value_types_for_path(self, path: str, *, allow_network: bool = True) -> dict[str, str]:
                raise AssertionError("schema lookup must be disabled in off mode")

        args = parse_args(["--uri", "coap://192.168.42.1:5683", "--schema-mode", "off", "cmd", "/interface/us0/set", "gateway=192.168.0.1"])
        request = _build_device_request(args, StrictCache())  # type: ignore[arg-type]
        self.assertEqual(request.args, {"gateway": "192.168.0.1"})

    def test_request_auth_mode_is_parsed(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "--request-auth", "on", "cmd", "/system/status"])
        self.assertEqual(args.request_auth, "on")

    def test_schema_export_command_is_parsed(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "schema-export"])
        self.assertEqual(args.command, "schema-export")

    def test_script_command_is_parsed(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "script", "scenarios/dump.txt"])
        self.assertEqual(args.command, "script")
        self.assertEqual(args.file, "scenarios/dump.txt")

    def test_device_key_get_trust_flag_is_parsed(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "device-key", "get", "--trust"])
        self.assertEqual(args.command, "device-key")
        self.assertEqual(args.action, "get")
        self.assertTrue(args.trust)

    def test_device_key_get_trust_legacy_value_is_accepted(self) -> None:
        args = parse_args(["--uri", "coap://192.168.42.1:5683", "device-key", "get", "--trust", "legacy-name"])
        self.assertEqual(args.command, "device-key")
        self.assertEqual(args.action, "get")
        self.assertEqual(args.trust, "legacy-name")

    def test_coap_uri_is_parsed(self) -> None:
        parsed = _parse_device_uri("coap://192.168.42.1:1234")
        self.assertEqual(parsed.transport_name, "coap")
        self.assertEqual(parsed.host, "192.168.42.1")
        self.assertEqual(parsed.port, 1234)

    def test_serial_uri_is_parsed(self) -> None:
        parsed = _parse_device_uri("serial:/dev/ttyUSB0:57600")
        self.assertEqual(parsed.transport_name, "serial")
        self.assertEqual(parsed.serial_port, "/dev/ttyUSB0")
        self.assertEqual(parsed.serial_baud, 57600)

    def test_serial_uri_by_id_path_is_parsed(self) -> None:
        parsed = _parse_device_uri("serial:/dev/serial/by-id/usb-PacketRF_PacketRF_B7E49529413AFBC3-if00")
        self.assertEqual(parsed.transport_name, "serial")
        self.assertEqual(parsed.serial_port, "/dev/serial/by-id/usb-PacketRF_PacketRF_B7E49529413AFBC3-if00")
        self.assertEqual(parsed.serial_baud, 115200)

    def test_serial_uri_by_id_path_with_baud_is_parsed(self) -> None:
        parsed = _parse_device_uri("serial:/dev/serial/by-id/usb-PacketRF_PacketRF_B7E49529413AFBC3-if00:230400")
        self.assertEqual(parsed.transport_name, "serial")
        self.assertEqual(parsed.serial_port, "/dev/serial/by-id/usb-PacketRF_PacketRF_B7E49529413AFBC3-if00")
        self.assertEqual(parsed.serial_baud, 230400)

    def test_serial_uri_argument_is_parsed(self) -> None:
        args = parse_args(["--uri", "serial:/dev/ttyUSB0:57600", "cmd", "/system/status"])
        self.assertEqual(args.connection.transport_name, "serial")
        self.assertEqual(args.connection.serial_port, "/dev/ttyUSB0")
        self.assertEqual(args.connection.serial_baud, 57600)

    def test_bootstrap_command_maps_to_bootstrap_path(self) -> None:
        import tempfile
        from pathlib import Path

        with tempfile.TemporaryDirectory() as tmpdir:
            store = KeyStore(Path(tmpdir))
            store.generate_admin_key("default")
            args = parse_args(["--uri", "coap://192.168.42.1:5683", "--admin-key", "default", "bootstrap", "0110"])
            request = _build_device_request(args, key_store=store)
            self.assertEqual(request.path, "/crypto/bootstrap/install")
            self.assertTrue(request.mutating)
            self.assertEqual(request.bootstrap_code, 0b0110)
            self.assertEqual(len(request.bootstrap_key or b""), 32)

    def test_trusted_device_store_uses_serial_number_identity(self) -> None:
        import tempfile
        from pathlib import Path

        with tempfile.TemporaryDirectory() as tmpdir:
            store = KeyStore(Path(tmpdir))
            public_key = bytes([1] * 32)
            key_id = store.derive_key_id(public_key)
            record = store.store_trusted_device("SN-ABC-123", public_key, key_id, "serial:/dev/ttyACM0")
            self.assertEqual(record.name, "SN-ABC-123")
            listed = store.list_trusted_devices()
            self.assertEqual(len(listed), 1)
            self.assertEqual(listed[0].name, "SN-ABC-123")

    def test_trusted_device_store_reads_legacy_name_only_metadata(self) -> None:
        import json
        import tempfile
        from datetime import datetime, timezone
        from pathlib import Path

        with tempfile.TemporaryDirectory() as tmpdir:
            store = KeyStore(Path(tmpdir))
            store.ensure_trusted_device_dir()
            public_key = bytes([2] * 32)
            key_id = store.derive_key_id(public_key)
            legacy_doc = {
                "name": "legacy-host-name",
                "algorithm": "Ed25519",
                "public_key_hex": public_key.hex(),
                "key_id_hex": key_id.hex(),
                "host": "coap://192.168.42.1:5683",
                "added_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            }
            path = store.trusted_device_dir / "legacy-host-name.json"
            path.write_text(json.dumps(legacy_doc), encoding="utf-8")
            listed = store.list_trusted_devices()
            self.assertEqual(len(listed), 1)
            self.assertEqual(listed[0].name, "legacy-host-name")

    def test_response_value_types_use_schema_mode(self) -> None:
        cache = FakeDiscoveryCache()
        self.assertEqual(_response_value_types("/interface/us0/config", cache, "auto"), {"gateway": "ip4"})  # type: ignore[arg-type]
        self.assertIsNone(_response_value_types("/interface/us0/config", cache, "off"))  # type: ignore[arg-type]

    def test_response_values_prefers_data_payload_map(self) -> None:
        payload = {
            "status": "ok",
            "kind": "data",
            "path": "/crypto/device",
            "payload": {
                "public_key": b"\x01" * 32,
                "key_id": b"\x02" * 16,
            },
        }
        values = _response_values(payload)
        self.assertEqual(values["public_key"], b"\x01" * 32)
        self.assertEqual(values["key_id"], b"\x02" * 16)

    def test_shell_line_dispatches_generic_path_command(self) -> None:
        parser = build_parser()
        session = FakeShellSession()
        out = StringIO()
        with redirect_stdout(out):
            exit_code = _run_shell_line(
                "/system/healthcheck",
                parser,
                session,
                ConsoleRenderer(),
                FakeDiscoveryCache(),
                object(),
                "auto",
            )  # type: ignore[arg-type]
        self.assertEqual(exit_code, 0)
        self.assertEqual(session.calls, ["/system/healthcheck"])
        self.assertIn("command /system/healthcheck", out.getvalue())

    def test_shell_rejects_non_path_management_commands(self) -> None:
        parser = build_parser()
        session = FakeShellSession()
        out = StringIO()
        with redirect_stdout(out):
            exit_code = _run_shell_line(
                "bootstrap 0110",
                parser,
                session,
                ConsoleRenderer(),
                FakeDiscoveryCache(),
                object(),
                "auto",
            )  # type: ignore[arg-type]
        self.assertEqual(exit_code, 2)
        self.assertIn("interactive shell accepts only device command paths", out.getvalue())

    def test_shell_line_inherits_schema_mode_off_for_set_validation(self) -> None:
        parser = build_parser()
        session = FakeShellSession()
        out = StringIO()
        with redirect_stdout(out):
            exit_code = _run_shell_line(
                "/interface/us0/set unknown=1",
                parser,
                session,
                ConsoleRenderer(),
                FakeDiscoveryCache(),
                object(),
                "off",
            )  # type: ignore[arg-type]
        self.assertEqual(exit_code, 0)
        self.assertEqual(session.calls, ["/interface/us0/set"])

    def test_dispatch_schema_export_prints_json(self) -> None:
        from mgmt.cli.main import _dispatch

        args = parse_args(["--uri", "coap://192.168.42.1:5683", "schema-export"])
        out = StringIO()
        with redirect_stdout(out):
            exit_code = _dispatch(args, FakeShellSession(), ConsoleRenderer(), object(), FakeDiscoveryCache())  # type: ignore[arg-type]
        self.assertEqual(exit_code, 0)
        self.assertIn('"commands"', out.getvalue())

    def test_dispatch_schema_export_fails_when_schema_mode_off(self) -> None:
        from mgmt.cli.main import _dispatch

        args = parse_args(["--uri", "coap://192.168.42.1:5683", "--schema-mode", "off", "schema-export"])
        with self.assertRaises(ValueError):
            _dispatch(args, FakeShellSession(), ConsoleRenderer(), object(), FakeDiscoveryCache())  # type: ignore[arg-type]

    def test_dispatch_script_executes_lines_with_comments(self) -> None:
        import tempfile
        from pathlib import Path
        from mgmt.cli.main import _dispatch

        script_text = """\
# comment line
/system/healthcheck   # trailing comment
/system/status
"""
        with tempfile.TemporaryDirectory() as tmpdir:
            script_path = Path(tmpdir) / "commands.txt"
            script_path.write_text(script_text, encoding="utf-8")
            args = parse_args(["--uri", "coap://192.168.42.1:5683", "script", str(script_path)])
            session = FakeShellSession()
            exit_code = _dispatch(args, session, ConsoleRenderer(), object(), FakeDiscoveryCache())  # type: ignore[arg-type]
            self.assertEqual(exit_code, 0)
            self.assertEqual(session.calls, ["/system/healthcheck", "/system/status"])

    def test_dispatch_script_stops_on_first_parse_error(self) -> None:
        import tempfile
        from pathlib import Path
        from mgmt.cli.main import _dispatch

        script_text = """\
/system/healthcheck
/system/status \"unterminated
/system/nonce
"""
        with tempfile.TemporaryDirectory() as tmpdir:
            script_path = Path(tmpdir) / "commands.txt"
            script_path.write_text(script_text, encoding="utf-8")
            args = parse_args(["--uri", "coap://192.168.42.1:5683", "script", str(script_path)])
            session = FakeShellSession()
            exit_code = _dispatch(args, session, ConsoleRenderer(), object(), FakeDiscoveryCache())  # type: ignore[arg-type]
            self.assertEqual(exit_code, 1)
            self.assertEqual(session.calls, ["/system/healthcheck"])

    def test_shell_path_parser_keeps_literal_path(self) -> None:
        parser = build_parser()
        args = _parse_shell_path_args("/system/nonce", parser)
        request = _build_device_request(args)
        self.assertEqual(request.path, "/system/nonce")


if __name__ == "__main__":
    unittest.main()
