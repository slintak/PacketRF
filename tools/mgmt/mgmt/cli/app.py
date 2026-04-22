from __future__ import annotations

import argparse
import contextlib
import json
import shlex
import io
import os
import shutil
import sys
import threading
import time
from pathlib import Path
from typing import Any, Callable, Mapping

from ..constants import DEFAULT_COAP_PORT, DEFAULT_TIMEOUT_S
from ..ip4 import parse_ipv4_text
from .schema_cache import DiscoveryCache
from ..endpoint import parse_device_uri
from .keys import KeyStore
from ..mgmt_client import MgmtClient
from ..messages import DeviceRequest, RequestAuthMode, infer_mutating_path
from .render import ConsoleRenderer


SCHEMA_MODE_AUTO = "auto"
SCHEMA_MODE_CACHE_ONLY = "cache-only"
SCHEMA_MODE_OFF = "off"


def _default_config_home() -> Path:
    """Return PacketRF CLI config root according to XDG config semantics."""
    xdg = os.environ.get("XDG_CONFIG_HOME")
    if xdg:
        return Path(xdg) / "packetrf"
    return Path.home() / ".config" / "packetrf"


def _legacy_history_path() -> Path:
    """Return pre-migration history path used by older CLI releases."""
    xdg = os.environ.get("XDG_CACHE_HOME")
    if xdg:
        return Path(xdg) / "packetrf" / "mgmt_history"
    return Path.home() / ".cache" / "packetrf" / "mgmt_history"


def _history_path() -> Path:
    """Return current history path and migrate legacy history file when present."""
    path = _default_config_home() / "mgmt_history"
    legacy = _legacy_history_path()
    if not path.exists() and legacy.exists():
        path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        shutil.copy2(legacy, path)
        os.chmod(path, 0o600)
    return path


def _parse_ip4_arg(key: str, raw_value: str) -> tuple[str, object]:
    return key, parse_ipv4_text(raw_value, field_name=f"key '{key}'")


def _parse_set_arg(item: str, expected_type: str | None = None) -> tuple[str, object]:
    if "=" not in item:
        raise ValueError(f"invalid update '{item}', expected key=value")
    key, raw_value = item.split("=", 1)
    key = key.strip()
    if not key:
        raise ValueError(f"invalid update '{item}', empty key")
    raw_value = raw_value.strip()
    if not raw_value:
        return key, ""

    try:
        parsed: Any = json.loads(raw_value)
    except json.JSONDecodeError:
        parsed = raw_value

    if parsed is None:
        raise ValueError(f"key '{key}' uses null, which is not supported")
    if isinstance(parsed, list):
        if not all(isinstance(value, int) and 0 <= value <= 255 for value in parsed):
            raise ValueError(f"key '{key}' list must contain only byte values 0..255")
        parsed = bytes(parsed)

    if expected_type == "ip4":
        return _parse_ip4_arg(key, raw_value)
    if expected_type == "bool":
        return key, _parse_bool_like(parsed, key)
    if expected_type == "uint64":
        if not isinstance(parsed, int) or isinstance(parsed, bool) or parsed < 0:
            raise ValueError(f"key '{key}' must be uint64")
        return key, parsed
    if expected_type == "int64":
        if not isinstance(parsed, int) or isinstance(parsed, bool):
            raise ValueError(f"key '{key}' must be int64")
        return key, parsed
    if expected_type == "double":
        if not isinstance(parsed, (int, float)) or isinstance(parsed, bool):
            raise ValueError(f"key '{key}' must be double")
        return key, float(parsed)
    if expected_type == "string":
        if not isinstance(parsed, str):
            raise ValueError(f"key '{key}' must be string")
        return key, parsed
    if expected_type == "bytes":
        if isinstance(parsed, bytes):
            return key, parsed
        if isinstance(parsed, str):
            try:
                decoded = bytes.fromhex(parsed[2:] if parsed.startswith("0x") else parsed)
            except ValueError as exc:
                raise ValueError(f"key '{key}' must be bytes (hex or JSON byte list)") from exc
            return key, decoded
        raise ValueError(f"key '{key}' must be bytes")

    if isinstance(parsed, (bool, int, float, str, bytes)):
        return key, parsed
    raise ValueError(f"key '{key}' uses unsupported value type {type(parsed).__name__}")


_parse_device_uri = parse_device_uri


def _parse_hex_bytes(value: str, expected_size: int, field_name: str) -> bytes:
    raw = value.strip().lower()
    if raw.startswith("0x"):
        raw = raw[2:]
    if len(raw) != expected_size * 2:
        raise ValueError(f"{field_name} must be {expected_size} bytes ({expected_size * 2} hex chars)")
    try:
        out = bytes.fromhex(raw)
    except ValueError as exc:
        raise ValueError(f"{field_name} must be valid hex") from exc
    if len(out) != expected_size:
        raise ValueError(f"{field_name} must be {expected_size} bytes")
    return out


def _parse_bool_like(value: object, field_name: str) -> bool:
    if isinstance(value, bool):
        return value
    if isinstance(value, int):
        if value in {0, 1}:
            return bool(value)
        raise ValueError(f"{field_name} must be 0 or 1")
    if isinstance(value, str):
        normalized = value.strip().lower()
        if normalized in {"0", "false", "off", "no"}:
            return False
        if normalized in {"1", "true", "on", "yes"}:
            return True
    raise ValueError(f"{field_name} must be boolean-like")


def _parse_updates(items: list[str], key_types: dict[str, str] | None = None) -> dict[str, object]:
    updates: dict[str, object] = {}
    for item in items:
        key_name = item.split("=", 1)[0].strip() if "=" in item else ""
        if key_types is not None and key_name and key_name not in key_types:
            known = ", ".join(sorted(key_types)) if key_types else ""
            raise ValueError(f"unknown key '{key_name}' for this command path; expected one of: {known}")
        expected_type = key_types.get(key_name) if key_types is not None else None
        key, value = _parse_set_arg(item, expected_type)
        updates[key] = value
    return updates


def _tokenize_command(text: str, *, allow_comments: bool = False) -> list[str]:
    """Tokenize one CLI command line and normalize syntax errors to ValueError."""
    try:
        return shlex.split(text, posix=True, comments=allow_comments)
    except ValueError as exc:
        raise ValueError(f"invalid command syntax: {exc}") from exc


def _parse_shell_path_args(text: str, parser: argparse.ArgumentParser) -> argparse.Namespace:
    parts = _tokenize_command(text)
    if not parts:
        raise ValueError("empty command")

    path = parts[0].strip()
    if not path.startswith("/"):
        raise ValueError("shell path command must start with '/'")
    path = _expand_shell_path_defaults(path)
    updates = parts[1:]

    if path == "/":
        parser.error("empty command path '/' is not supported")
    argv = ["cmd", path, *updates]
    return _normalize_args(parser.parse_args(argv), parser, require_connection=False)


def _expand_shell_path_defaults(path: str) -> str:
    normalized = path.rstrip("/")
    if normalized == "":
        return path
    return normalized


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="PacketRF firmware management client",
        formatter_class=argparse.ArgumentDefaultsHelpFormatter,
    )
    parser.add_argument(
        "--uri",
        default=None,
        help="Target device URI, for example coap://192.168.42.1:5683 or serial:/dev/ttyUSB0:115200",
    )
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_S, help="Response timeout in seconds")
    parser.add_argument("--admin-key", default=None, help="Local admin key name used to sign requests")
    parser.add_argument(
        "--request-auth",
        choices=[mode.value for mode in RequestAuthMode],
        default=RequestAuthMode.AUTO.value,
        help="Request signing mode: auto signs when an admin key is configured, on requires signed traffic, off disables signing",
    )
    parser.add_argument(
        "--schema-mode",
        choices=[SCHEMA_MODE_AUTO, SCHEMA_MODE_CACHE_ONLY, SCHEMA_MODE_OFF],
        default=SCHEMA_MODE_AUTO,
        help="Schema lookup mode: auto uses network and cache, cache-only uses local cache only, off disables schema usage",
    )

    sub = parser.add_subparsers(dest="command", required=False)
    sub.add_parser("shell", help="Interactive management shell")
    bootstrap = sub.add_parser("bootstrap", help="Install first admin key during bootstrap mode")
    bootstrap.add_argument("code", help="4-bit bootstrap code shown by device, for example 0110")
    sub.add_parser("schema-export", help="Export discovered device schema as JSON")
    cmd = sub.add_parser("cmd", help="Send a generic management command path")
    cmd.add_argument("path", help="Inner management path such as /system/status or /interface/np2/set")
    cmd.add_argument("updates", nargs="*", help="Optional key=value updates used for mutating set-style commands")
    script = sub.add_parser("script", help="Execute command lines from file (use '-' for stdin)")
    script.add_argument("file", help="Path to script file, one command per line, '#' comments allowed")

    device_key = sub.add_parser("device-key", help="Manage locally trusted device keys")
    device_key_sub = device_key.add_subparsers(dest="device_key_action", required=False)
    device_key_sub.add_parser("list", help="List locally trusted devices")
    device_key_get = device_key_sub.add_parser("get", help="Fetch device key from target")
    device_key_get.add_argument(
        "--trust",
        nargs="?",
        const=True,
        default=False,
        help="Store fetched device key in local trusted store indexed by device serial_number",
    )

    admin_key = sub.add_parser("admin-key", help="Manage local admin keys")
    admin_key_sub = admin_key.add_subparsers(dest="admin_key_action", required=False)
    admin_key_generate = admin_key_sub.add_parser("generate", help="Generate local admin key")
    admin_key_generate.add_argument("name")
    admin_key_sub.add_parser("list", help="List local admin keys")
    admin_key_show = admin_key_sub.add_parser("show-public", help="Show public material of local admin key")
    admin_key_show.add_argument("name")

    return parser


def _normalize_args(args: argparse.Namespace, parser: argparse.ArgumentParser, *, require_connection: bool = True) -> argparse.Namespace:
    if args.timeout <= 0.0:
        parser.error("--timeout must be > 0")

    if args.uri is None and require_connection:
        parser.error("missing --uri (examples: coap://192.168.42.1:5683, serial:/dev/ttyUSB0:115200)")

    if args.command is None:
        args.command = "shell"

    if args.uri is None:
        args.uri = f"coap://192.168.42.1:{DEFAULT_COAP_PORT}"

    try:
        parsed_uri = _parse_device_uri(args.uri)
    except ValueError as exc:
        parser.error(str(exc))
    args.connection = parsed_uri

    if args.command == "device-key":
        args.action = args.device_key_action if args.device_key_action is not None else "list"
    if args.command == "admin-key":
        args.action = args.admin_key_action if args.admin_key_action is not None else "list"
    if args.command == "bootstrap":
        raw = args.code.strip()
        if len(raw) != 4 or any(ch not in {"0", "1"} for ch in raw):
            parser.error("bootstrap code must be 4 binary digits, for example 0110")
        args.bootstrap_code_value = int(raw, 2)
    if args.command == "cmd":
        if not args.path.startswith("/"):
            parser.error("command path must start with '/'")
        args.action = "set" if args.path.endswith("/set") else "read"
    return args


def parse_args(argv: list[str]) -> argparse.Namespace:
    known_commands = {"shell", "bootstrap", "schema-export", "cmd", "script", "device-key", "admin-key"}
    options_with_values = {
        "--uri",
        "--timeout",
        "--admin-key",
        "--request-auth",
        "--schema-mode",
    }
    first_positional_index: int | None = None
    skip_next = False
    for index, token in enumerate(argv):
        if skip_next:
            skip_next = False
            continue
        if token in options_with_values:
            skip_next = True
            continue
        if token.startswith("-"):
            continue
        first_positional_index = index
        break
    if first_positional_index is not None:
        token = argv[first_positional_index]
        if token.startswith("/"):
            argv = [*argv[:first_positional_index], "cmd", *argv[first_positional_index:]]
        elif token not in known_commands:
            # shell fallback parsing handles plain path-like shortcuts only when it starts with '/'.
            pass
    parser = build_parser()
    return _normalize_args(parser.parse_args(argv), parser, require_connection=True)


def _schema_key_types_for_path(args: argparse.Namespace, cache: DiscoveryCache | None, path: str) -> dict[str, str] | None:
    if cache is None or args.schema_mode == SCHEMA_MODE_OFF:
        return None
    return cache.get_value_types_for_path(path, allow_network=args.schema_mode == SCHEMA_MODE_AUTO)


def _build_command_request(args: argparse.Namespace, cache: DiscoveryCache | None, _key_store: KeyStore | None) -> DeviceRequest:
    key_types = _schema_key_types_for_path(args, cache, args.path) if args.path.endswith("/set") else None
    updates = _parse_updates(args.updates, key_types) if args.updates else {}
    return DeviceRequest(
        command="command",
        path=args.path,
        args=updates,
        mutating=infer_mutating_path(args.path),
    )


def _build_device_key_request(args: argparse.Namespace, _cache: DiscoveryCache | None, _key_store: KeyStore | None) -> DeviceRequest:
    if args.action != "get":
        raise ValueError(f"unsupported device-key action '{args.action}'")
    return DeviceRequest(command="device-key", path="/crypto/device")


def _build_bootstrap_request(args: argparse.Namespace, _cache: DiscoveryCache | None, key_store: KeyStore | None) -> DeviceRequest:
    if args.admin_key is None:
        raise ValueError("bootstrap requires --admin-key")
    admin_key = (key_store or KeyStore()).load_admin_key(args.admin_key)
    return DeviceRequest(
        command="bootstrap",
        path="/crypto/bootstrap/install",
        mutating=True,
        bootstrap_code=args.bootstrap_code_value,
        bootstrap_key=admin_key.public_key,
    )


RequestBuilder = Callable[[argparse.Namespace, DiscoveryCache | None, KeyStore | None], DeviceRequest]


REQUEST_BUILDERS: dict[str, RequestBuilder] = {
    "cmd": _build_command_request,
    "device-key": _build_device_key_request,
    "bootstrap": _build_bootstrap_request,
}


def _build_device_request(
    args: argparse.Namespace,
    cache: DiscoveryCache | None = None,
    key_store: KeyStore | None = None,
) -> DeviceRequest:
    builder = REQUEST_BUILDERS.get(args.command)
    if builder is None:
        raise ValueError(f"unsupported command '{args.command}'")
    return builder(args, cache, key_store)


def _print_local_admin_key_command(args: argparse.Namespace, key_store: KeyStore) -> int:
    if args.action == "generate":
        key = key_store.generate_admin_key(args.name)
        print(f"name={key.name}")
        print(f"key_id={key.key_id.hex()}")
        print(f"public_key={key.public_key.hex()}")
        print(f"pem_path={key.pem_path}")
        return 0
    if args.action == "list":
        for name in key_store.list_admin_key_names():
            key = key_store.load_admin_key(name)
            print(f"{name}  {key.key_id.hex()}")
        return 0
    key = key_store.load_admin_key(args.name)
    print(f"name={key.name}")
    print(f"key_id={key.key_id.hex()}")
    print(f"public_key={key.public_key.hex()}")
    return 0


def _print_local_device_key_command(args: argparse.Namespace, client: MgmtClient, renderer: ConsoleRenderer, key_store: KeyStore) -> int:
    if args.action == "list":
        for record in key_store.list_trusted_devices():
            host = record.host or "n/a"
            print(f"serial={record.name}  key_id={record.key_id.hex()}  last_remote={host}")
        return 0

    request = _build_device_request(args, key_store=key_store)
    exchange = client.execute(request)
    print(renderer.render_exchange(exchange))
    if not exchange.ok:
        return 1
    values = _response_values(exchange.response_payload)
    public_key = values.get("public_key")
    key_id = values.get("key_id")
    if not isinstance(public_key, bytes) or not isinstance(key_id, bytes):
        raise ValueError("device response does not contain public key material")
    client.cose.verify_public_key_matches_key_id(public_key, key_id)
    if args.trust:
        serial_number = _fetch_device_serial_number(client)
        record = key_store.store_trusted_device(serial_number, public_key, key_id, exchange.remote)
        client.add_trusted_public_key(public_key, name=record.name, key_id=record.key_id, host=record.host)
        print(f"trusted_as={record.name}")
    return 0


def _fetch_device_serial_number(client: MgmtClient) -> str:
    status_exchange = client.execute(DeviceRequest(command="system", path="/system/status"))
    if not status_exchange.ok:
        raise ValueError("unable to read /system/status for trusted device identity")
    values = _response_values(status_exchange.response_payload)
    serial_number = values.get("serial_number")
    if not isinstance(serial_number, str):
        raise ValueError("/system/status does not contain serial_number")
    normalized = serial_number.strip()
    if not normalized:
        raise ValueError("/system/status returned an empty serial_number")
    return normalized


def _require_supported_path(cache: DiscoveryCache, path: str, capability: str) -> None:
    if not cache.supports_path(path, allow_network=True):
        raise ValueError(f"{capability} is not supported by this device (missing endpoint {path})")


class MgmtShellCompleter:
    LOCAL_SHELL_COMMANDS = ["help", "refresh", "exit", "quit"]

    def __init__(self, cache: DiscoveryCache, *, allow_network_schema: bool = True) -> None:
        self._cache = cache
        self._allow_network_schema = allow_network_schema
        self._inflight_fetches: set[str] = set()
        self._inflight_lock = threading.Lock()

    @staticmethod
    def _split_input(text: str) -> tuple[list[str], str]:
        words = shlex.split(text, posix=True) if text.strip() else []
        trailing_space = text.endswith(" ")
        current = "" if trailing_space else (words[-1] if words else "")
        context = words if trailing_space else words[:-1]
        return context, current

    def _items(self, text: str, allow_network: bool) -> list[str]:
        if self._is_path_mode(text):
            return self._path_items(text, allow_network)
        context, current = self._split_input(text)
        if context and context[0] == "help":
            return self._nearest_path_choices(current, allow_network)
        items = [item for item in self._choices(context, allow_network=allow_network) if item.startswith(current)]
        if items or text.endswith(" ") or not current:
            return items
        return items

    def complete_candidates(self, text: str) -> tuple[str, list[str]]:
        _, current = self._split_input(text)
        if self._allow_network_schema and self._needs_network(text):
            self._start_background_fetch(text)
            self._wait_for_background_fetch(text, timeout_s=0.25)
        items = self._items(text, allow_network=False)
        deduped: list[str] = []
        for item in items:
            if item not in deduped:
                deduped.append(item)
        return current, deduped

    def _wait_for_background_fetch(self, text: str, timeout_s: float) -> None:
        deadline = time.monotonic() + max(0.0, timeout_s)
        while time.monotonic() < deadline:
            with self._inflight_lock:
                inflight = text in self._inflight_fetches
            if not inflight:
                return
            time.sleep(0.01)

    def _needs_network(self, text: str) -> bool:
        if self._is_path_mode(text):
            return self._path_needs_network(text)
        return self._cache.roots is None or self._cache.commands is None

    def _is_path_mode(self, text: str) -> bool:
        stripped = text.lstrip()
        first_token = stripped.split(" ", 1)[0] if stripped else ""
        if first_token == "help":
            return False
        if stripped.startswith("/"):
            return True
        if "/" in stripped:
            return True
        if " " not in stripped and stripped:
            if stripped in self.LOCAL_SHELL_COMMANDS:
                return False
            return True
        return False

    def get_completions(self, document, complete_event):  # pragma: no cover - exercised through prompt_toolkit integration
        from prompt_toolkit.completion import Completion

        text = document.text_before_cursor
        _, current = self._split_input(text)

        try:
            for item in self._items(text, allow_network=False):
                yield Completion(item, start_position=-len(current))
        except Exception:
            return

    async def get_completions_async(self, document, complete_event):
        from prompt_toolkit.completion import Completion

        text = document.text_before_cursor
        _, current = self._split_input(text)
        try:
            if self._allow_network_schema and self._needs_network(text):
                self._start_background_fetch(text)
                items = self._items(text, False)
            else:
                items = self._items(text, False)
            for item in items:
                yield Completion(item, start_position=-len(current))
        except Exception:
            return

    def _start_background_fetch(self, text: str) -> None:
        with self._inflight_lock:
            if text in self._inflight_fetches:
                return
            self._inflight_fetches.add(text)

        def worker() -> None:
            try:
                self._items(text, True)
            except Exception:
                pass
            finally:
                with self._inflight_lock:
                    self._inflight_fetches.discard(text)

        threading.Thread(target=worker, daemon=True).start()

    def _path_items(self, text: str, allow_network: bool) -> list[str]:
        words = shlex.split(text, posix=True) if text.strip() else []
        trailing_space = text.endswith(" ")
        if not words:
            return self._path_roots(allow_network)

        path = words[0]
        if len(words) == 1 and not trailing_space:
            current = path
            normalized = current if current.startswith("/") else f"/{current}"
            return [item for item in self._path_choices(current, allow_network) if item.startswith(normalized)]

        if path.endswith("/set"):
            current_update = "" if trailing_space else words[-1]
            raw_updates = words[1:] if trailing_space else words[1:-1]
            return [item for item in self._path_update_suggestions(path, raw_updates, allow_network) if item.startswith(current_update)]
        return []

    def _path_needs_network(self, text: str) -> bool:
        return self._cache.commands is None or self._cache.roots is None

    def _path_choices(self, current: str, allow_network: bool) -> list[str]:
        return self._nearest_path_choices(current, allow_network)

    def _path_roots(self, allow_network: bool) -> list[str]:
        roots = self._schema_roots(allow_network)
        return [f"/{root}/" for root in roots]

    def _path_update_suggestions(self, path: str, raw_updates: list[str], allow_network: bool) -> list[str]:
        if not path.endswith("/set"):
            return []
        if not allow_network and self._cache.commands is None:
            return []
        keys = self._cache.get_set_keys_for_path(path, allow_network=allow_network)
        used = {item.split("=", 1)[0] for item in raw_updates if "=" in item}
        return [f"{key}=" for key in keys if key not in used]

    def _path_candidates(self, allow_network: bool) -> list[str]:
        paths: list[str]
        if self._cache.commands is not None:
            paths = list(self._cache.commands)
        elif allow_network:
            try:
                paths = self._cache.get_command_paths()
            except Exception:
                paths = []
        else:
            roots = self._schema_roots(allow_network=False)
            return [f"/{root}/" for root in roots]

        out: set[str] = set()
        expander = getattr(self._cache, "expand_completion_paths", None)
        for path in paths:
            expanded_paths: list[str]
            if callable(expander):
                try:
                    expanded_paths = list(expander(path, allow_network=allow_network))
                except Exception:
                    expanded_paths = [path]
            else:
                expanded_paths = [path]
            for expanded in expanded_paths:
                normalized = expanded if expanded.startswith("/") else f"/{expanded}"
                out.add(normalized)
                segments = [part for part in normalized.split("/") if part]
                prefix = ""
                for segment in segments[:-1]:
                    prefix += f"/{segment}"
                    out.add(f"{prefix}/")
        return sorted(out)

    @staticmethod
    def _simple_path_choices(current: str, candidates: list[str]) -> list[str]:
        if current.endswith("/"):
            return [item for item in candidates if item.startswith(current)]
        exact_dir = f"{current}/"
        out = [item for item in candidates if item.startswith(current)]
        if exact_dir not in out and any(item.startswith(exact_dir) for item in candidates):
            out.insert(0, exact_dir)
        return out

    def _nearest_path_choices(self, current: str, allow_network: bool) -> list[str]:
        normalized = current if current.startswith("/") else f"/{current}" if current else "/"
        if normalized.endswith("/"):
            base = normalized
            partial = ""
        else:
            parent, _, leaf = normalized.rpartition("/")
            base = f"{parent}/" if parent else "/"
            partial = leaf

        out: list[str] = []
        seen: set[str] = set()
        for candidate in self._path_candidates(allow_network):
            if not candidate.startswith(base):
                continue
            remainder = candidate[len(base) :]
            if not remainder:
                continue
            head = remainder.split("/", 1)[0]
            if not head or not head.startswith(partial):
                continue
            is_dir = "/" in remainder or candidate.endswith("/")
            suggestion = f"{base}{head}/" if is_dir else f"{base}{head}"
            if suggestion not in seen:
                seen.add(suggestion)
                out.append(suggestion)
        return out

    def _choices(self, context: list[str], allow_network: bool) -> list[str]:
        if not context:
            roots = [f"/{root}/" for root in self._schema_roots(allow_network)]
            return [*roots, *self.LOCAL_SHELL_COMMANDS]
        if context[0] == "help":
            if len(context) == 1:
                return self._path_candidates(allow_network)
            return []
        return []

    def _schema_roots(self, allow_network: bool) -> list[str]:
        if self._cache.roots is not None:
            return list(self._cache.roots)
        if not allow_network:
            return []
        try:
            return self._cache.get_roots()
        except Exception:
            return []


def _run_shell(client: MgmtClient, renderer: ConsoleRenderer, key_store: KeyStore, schema_mode: str) -> int:
    cache = DiscoveryCache(client)  # type: ignore[arg-type]
    allow_network_schema = schema_mode == SCHEMA_MODE_AUTO
    if allow_network_schema:
        threading.Thread(target=lambda: _safe_prefetch(cache), daemon=True).start()
    parser = build_parser()

    if not sys.stdin.isatty():
        return _run_batch_commands(
            sys.stdin,
            parser,
            client,
            renderer,
            cache,
            key_store,
            schema_mode,
            allow_management_commands=False,
            allow_inline_comments=False,
        )

    try:
        from prompt_toolkit import PromptSession
        from prompt_toolkit.application import run_in_terminal
        from prompt_toolkit.key_binding import KeyBindings
        from prompt_toolkit.history import FileHistory
    except ImportError:
        PromptSession = None

    if PromptSession is None:
        while True:
            try:
                line = input("mgmt> ")
            except KeyboardInterrupt:
                print("^C")
                continue
            except EOFError:
                return 0
            try:
                exit_code = _run_shell_line(line, parser, client, renderer, cache, key_store, schema_mode)
            except Exception as exc:  # noqa: BLE001
                _print_shell_error(str(exc))
                continue
            if exit_code is None:
                return 0
        return 0

    history_path = _history_path()
    history_path.parent.mkdir(parents=True, exist_ok=True)
    shell_completer = MgmtShellCompleter(cache, allow_network_schema=allow_network_schema)
    key_bindings = KeyBindings()

    @key_bindings.add("tab")
    def _tab_handler(event) -> None:  # pragma: no cover - prompt_toolkit integration
        def _longest_common_prefix(values: list[str]) -> str:
            if not values:
                return ""
            prefix = values[0]
            for value in values[1:]:
                limit = min(len(prefix), len(value))
                index = 0
                while index < limit and prefix[index] == value[index]:
                    index += 1
                prefix = prefix[:index]
                if not prefix:
                    break
            return prefix

        def _display_items(current_value: str, values: list[str]) -> list[str]:
            if not current_value:
                return values
            if "/" not in current_value:
                return values
            base = current_value if current_value.endswith("/") else current_value.rsplit("/", 1)[0] + "/"
            items: list[str] = []
            for value in values:
                if value.startswith(base):
                    items.append(value[len(base) :])
                else:
                    items.append(value)
            return items

        current, candidates = shell_completer.complete_candidates(event.current_buffer.text)
        if not candidates:
            return
        if len(candidates) == 1:
            candidate = candidates[0]
            if current:
                event.current_buffer.delete_before_cursor(count=len(current))
            event.current_buffer.insert_text(candidate)
            if candidate and not candidate.endswith(("/", "=", " ")):
                event.current_buffer.insert_text(" ")
            return

        common = _longest_common_prefix(candidates)
        if current and common and len(common) > len(current):
            event.current_buffer.delete_before_cursor(count=len(current))
            event.current_buffer.insert_text(common)
            return

        def _print_candidates() -> None:
            print()
            print("  ".join(_display_items(current, candidates)))

        run_in_terminal(_print_candidates)

    prompt = PromptSession(
        "mgmt> ",
        history=FileHistory(str(history_path)),
        key_bindings=key_bindings,
        complete_while_typing=False,
        reserve_space_for_menu=0,
    )

    while True:
        try:
            line = prompt.prompt()
        except EOFError:
            print()
            return 0
        except KeyboardInterrupt:
            print("^C")
            continue
        try:
            exit_code = _run_shell_line(line, parser, client, renderer, cache, key_store, schema_mode)
        except Exception as exc:  # noqa: BLE001
            _print_shell_error(str(exc))
            continue
        if exit_code is None:
            return 0


def _safe_prefetch(cache: DiscoveryCache) -> None:
    try:
        cache.prefetch_interactive()
    except Exception:
        return


def _print_shell_error(message: str) -> None:
    print(f"\x1b[1m\x1b[31merror: {message}\x1b[0m")


def _print_shell_help(cache: DiscoveryCache, *, allow_network_schema: bool) -> None:
    print("Shell commands:")
    print("  /command/path [key=value ...]  execute device command")
    print("  help                           show command paths from schema cache/discovery")
    print("  help /command/path             show schema details for one command path")
    print("  refresh                        clear discovery cache and restart discovery")
    print("  exit | quit                    leave shell")
    print()

    status = cache.prefetch_status()
    commands = list(cache.commands or [])
    if commands:
        source = "network+cache" if status.network_requests > 0 else "cache"
        print(f"schema: loaded command_paths={len(commands)} source={source}")
        for path in commands:
            print(f"  {path}")
        return

    if not allow_network_schema:
        print("schema: cache is empty (network discovery is disabled by --schema-mode)")
        return

    if status.state == "running":
        print(
            "schema: loading in background "
            f"(commands={status.discovered_paths}, schema={status.schema_done}/{status.schema_total}, "
            f"network_requests={status.network_requests})"
        )
        print("wait and run 'help' again")
        return
    if status.state == "failed":
        print(f"schema: background loading failed: {status.error or 'unknown error'}")
        return
    print("schema: not loaded yet, discovery is running in background")


def _print_shell_path_help(cache: DiscoveryCache, raw_path: str, *, allow_network_schema: bool) -> int:
    path = raw_path.strip()
    if not path.startswith("/"):
        print("help <path>: path must start with '/'")
        return 2

    status = cache.prefetch_status()
    if not cache.supports_path(path, allow_network=False):
        if allow_network_schema and status.state == "running":
            print("schema: command path not discovered yet, background discovery still running")
            print(f"requested_path={path}")
            return 2
        if not allow_network_schema or not cache.supports_path(path, allow_network=True):
            print(f"schema: unknown command path {path}")
            return 2

    schema_path, target = cache.get_schema_target_for_path(path, allow_network=allow_network_schema)
    print(f"path: {path}")
    if schema_path:
        print(f"schema: {schema_path}")

    key_types = cache.get_value_types_for_path(path, allow_network=allow_network_schema)
    writable_keys = sorted(key_types.keys())
    if writable_keys:
        print("writable fields:")
        for key in writable_keys:
            print(f"  {key}: {key_types.get(key, 'unknown')}")
    elif path.endswith("/set"):
        print("writable fields: unknown (schema not loaded for this path)")

    if target is not None:
        if target.targets:
            print("target kinds:")
            for value in target.targets:
                print(f"  {value}")
        if target.fields:
            print("all fields:")
            for field in target.fields:
                wire = field.wire_type or "unknown"
                access = field.access or "unknown"
                print(f"  {field.name}: type={wire}, access={access}")
    return 0


def _run_batch_commands(
    source,
    parser: argparse.ArgumentParser,
    client: MgmtClient,
    renderer: ConsoleRenderer,
    cache: DiscoveryCache,
    key_store: KeyStore,
    schema_mode: str,
    *,
    allow_management_commands: bool,
    allow_inline_comments: bool,
) -> int:
    for line_number, line in enumerate(source, start=1):
        try:
            tokens = _tokenize_command(line, allow_comments=allow_inline_comments)
            if not tokens:
                continue
            text = shlex.join(tokens)
            exit_code = _run_shell_line(
                text,
                parser,
                client,
                renderer,
                cache,
                key_store,
                schema_mode,
                allow_management_commands=allow_management_commands,
            )
            if exit_code is None:
                return 0
            if exit_code != 0:
                print(f"batch_error=line {line_number}", file=sys.stderr)
                return exit_code
        except Exception as exc:  # noqa: BLE001
            print(f"batch_error=line {line_number} error={exc}", file=sys.stderr)
            return 1
    return 0


def _run_shell_line(
    line: str,
    parser: argparse.ArgumentParser,
    client: MgmtClient,
    renderer: ConsoleRenderer,
    cache: DiscoveryCache,
    key_store: KeyStore,
    schema_mode: str,
    *,
    allow_management_commands: bool = False,
) -> int | None:
    def _coerce_shell_text_to_path(raw: str) -> str:
        if raw.startswith("/"):
            return raw
        parts = _tokenize_command(raw)
        if not parts:
            return raw
        path_parts: list[str] = []
        updates: list[str] = []
        parsing_updates = False
        for part in parts:
            if not parsing_updates and "=" not in part:
                path_parts.append(part)
                continue
            parsing_updates = True
            updates.append(part)
        path = "/" + "/".join(path_parts)
        if not updates:
            return path
        return " ".join([path, *updates])

    text = line.strip()
    if not text:
        return 0
    if text in {"exit", "quit"}:
        return None
    split_text = _tokenize_command(text)
    allow_network_schema = schema_mode == SCHEMA_MODE_AUTO
    if text.startswith("help"):
        help_parts = shlex.split(text)
        if len(help_parts) == 1:
            _print_shell_help(cache, allow_network_schema=allow_network_schema)
            return 0
        if len(help_parts) == 2:
            return _print_shell_path_help(cache, help_parts[1], allow_network_schema=allow_network_schema)
        print("usage: help [command_path]")
        return 2
    if text == "refresh":
        cache.clear(clear_persistent_current=True)
        if allow_network_schema:
            threading.Thread(target=lambda: _safe_prefetch(cache), daemon=True).start()
        print("discovery_cache=cleared")
        return 0

    try:
        with contextlib.redirect_stderr(io.StringIO()):
            args = _normalize_args(parser.parse_args(_tokenize_command(text)), parser, require_connection=False)
    except SystemExit:
        try:
            shell_text = _coerce_shell_text_to_path(text)
            args = _parse_shell_path_args(shell_text, parser)
        except SystemExit:
            return 2
    if "--schema-mode" not in split_text:
        # Script/shell-level schema mode must apply to each line unless explicitly overridden.
        args.schema_mode = schema_mode
    first_word = split_text[0] if split_text else ""
    if not allow_management_commands:
        if first_word == "cmd" or args.command in {"admin-key", "device-key", "bootstrap", "schema-export", "script", "shell"}:
            print("interactive shell accepts only device command paths and local commands: help, refresh, exit, quit")
            return 2
    elif args.command == "shell":
        print("script mode does not allow nested shell command")
        return 2
    return _dispatch(args, client, renderer, key_store, cache)


def _response_value_types(path: str, cache: DiscoveryCache | None, schema_mode: str) -> dict[str, str] | None:
    if cache is None:
        return None
    if schema_mode == SCHEMA_MODE_OFF:
        return None
    field_types_getter = getattr(cache, "get_field_types_for_path", None)
    if callable(field_types_getter):
        value_types = field_types_getter(path, allow_network=schema_mode == SCHEMA_MODE_AUTO)
    else:
        value_types = cache.get_value_types_for_path(path, allow_network=schema_mode == SCHEMA_MODE_AUTO)
    return value_types if value_types else None


def _dispatch(
    args: argparse.Namespace,
    client: MgmtClient,
    renderer: ConsoleRenderer,
    key_store: KeyStore,
    cache: DiscoveryCache | None = None,
) -> int:
    if args.command == "shell":
        return _run_shell(client, renderer, key_store, args.schema_mode)
    local_dispatchers: dict[str, Callable[[], int]] = {
        "admin-key": lambda: _print_local_admin_key_command(args, key_store),
    }
    dispatcher = local_dispatchers.get(args.command)
    if dispatcher is not None:
        return dispatcher()

    discovery_cache = cache or DiscoveryCache(client)  # type: ignore[arg-type]
    if args.command == "script":
        parser = build_parser()
        script_file = args.file
        if script_file == "-":
            return _run_batch_commands(
                sys.stdin,
                parser,
                client,
                renderer,
                discovery_cache,
                key_store,
                args.schema_mode,
                allow_management_commands=True,
                allow_inline_comments=True,
            )
        script_path = Path(script_file)
        with script_path.open("r", encoding="utf-8") as handle:
            return _run_batch_commands(
                handle,
                parser,
                client,
                renderer,
                discovery_cache,
                key_store,
                args.schema_mode,
                allow_management_commands=True,
                allow_inline_comments=True,
            )
    if args.command == "schema-export":
        if args.schema_mode == SCHEMA_MODE_OFF:
            raise ValueError("schema export requires --schema-mode auto or cache-only")
        schema_doc = discovery_cache.as_dict(allow_network=args.schema_mode == SCHEMA_MODE_AUTO)
        print(json.dumps(schema_doc, indent=2, sort_keys=True))
        return 0
    if args.command == "device-key":
        if args.action == "get":
            _require_supported_path(discovery_cache, "/crypto/device", "device-key get")
        return _print_local_device_key_command(args, client, renderer, key_store)

    if args.command == "bootstrap":
        _require_supported_path(discovery_cache, "/crypto/bootstrap/install", "bootstrap")
        _require_supported_path(discovery_cache, "/crypto/device", "bootstrap")
        request = _build_device_request(args, key_store=key_store)
        exchange = client.execute(request)
        print(renderer.render_exchange(exchange))
        if not exchange.ok:
            return 1
        device_exchange = client.execute(DeviceRequest(command="device-key", path="/crypto/device"))
        print(renderer.render_exchange(device_exchange))
        if not device_exchange.ok:
            return 1
        values = _response_values(device_exchange.response_payload)
        public_key = values.get("public_key")
        key_id = values.get("key_id")
        if not isinstance(public_key, bytes) or not isinstance(key_id, bytes):
            raise ValueError("device response does not contain public key material")
        client.cose.verify_public_key_matches_key_id(public_key, key_id)
        serial_number = _fetch_device_serial_number(client)
        trusted = key_store.store_trusted_device(serial_number, public_key, key_id, exchange.remote)
        client.add_trusted_public_key(public_key, name=trusted.name, key_id=trusted.key_id, host=trusted.host)
        print(f"trusted_as={trusted.name}")
        return 0

    request = _build_device_request(args, discovery_cache, key_store)
    exchange = client.execute(request)
    discovery_cache.observe_exchange(request.path, exchange.response_payload)
    print(renderer.render_exchange(exchange, value_types=_response_value_types(request.path, discovery_cache, args.schema_mode)))
    return 0 if exchange.ok else 1


def _response_values(payload: Mapping[str, object]) -> Mapping[str, object]:
    values = payload.get("payload")
    if isinstance(values, Mapping):
        return values
    return payload


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    key_store = KeyStore()
    trusted_public_keys = {record.name: record.public_key for record in key_store.list_trusted_devices()}
    admin_private_key = None
    admin_key_id = None
    admin_key_name = "admin"
    if args.admin_key is not None:
        admin_key = key_store.load_admin_key(args.admin_key)
        admin_private_key = admin_key.private_key
        admin_key_id = admin_key.key_id
        admin_key_name = admin_key.name

    client = MgmtClient(
        args.uri,
        timeout_s=args.timeout,
        auth_mode=RequestAuthMode(args.request_auth),
        admin_private_key=admin_private_key,
        admin_key_id=admin_key_id,
        admin_key_name=admin_key_name,
        trusted_public_keys=trusted_public_keys,
    )
    renderer = ConsoleRenderer()

    try:
        return _dispatch(args, client, renderer, key_store)
    except Exception as exc:  # noqa: BLE001
        print(f"error: {exc}", file=sys.stderr)
        return 1
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
