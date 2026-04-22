from __future__ import annotations

from dataclasses import dataclass
import re
from typing import Mapping

from ..ip4 import format_ipv4_u32
from .. import protocol
from ..messages import DeviceExchange


class Ansi:
    RESET = "\x1b[0m"
    BOLD = "\x1b[1m"
    DIM = "\x1b[2m"
    RED = "\x1b[31m"
    GREEN = "\x1b[32m"
    YELLOW = "\x1b[33m"
    BLUE = "\x1b[34m"
    WHITE = "\x1b[37m"
    BG_RED = "\x1b[41m"
    BG_GREEN = "\x1b[42m"
    BG_YELLOW = "\x1b[43m"
    BG_GRAY = "\x1b[100m"


@dataclass(frozen=True)
class RenderOptions:
    color: bool = True


class ConsoleRenderer:
    _INDEXED_KEY_RE = re.compile(r"^([A-Za-z_][A-Za-z0-9_-]*)(\d+)\.(.+)$")

    def __init__(self, options: RenderOptions | None = None) -> None:
        self._options = options or RenderOptions()

    def _style(self, text: str, *codes: str) -> str:
        if not self._options.color or not codes:
            return text
        return "".join(codes) + text + Ansi.RESET

    def _security_badge(self, exchange: DeviceExchange) -> str:
        if exchange.timed_out:
            return self._style(" ! timeout ", Ansi.BG_RED, Ansi.WHITE)
        if exchange.security.response_signed and exchange.security.response_verified:
            return self._style(" ✓ signed ", Ansi.BG_GREEN, Ansi.WHITE)
        if exchange.security.response_signed:
            return self._style(" ? signed ", Ansi.BG_YELLOW, Ansi.WHITE)
        return self._style(" - unsigned ", Ansi.DIM)

    def render_exchange(self, exchange: DeviceExchange, value_types: Mapping[str, str] | None = None) -> str:
        lines: list[str] = []
        headline = (
            f"{exchange.command.command} {exchange.command.path} "
            f"[rtt {exchange.rtt_ms:.1f} ms] "
            f"{self._security_badge(exchange)}"
        )
        lines.append(headline)

        tx_sig = "yes" if exchange.security.request_signed else "no"
        rx_sig = "yes" if exchange.security.response_signed else "no"
        rx_ver = "yes" if exchange.security.response_verified else "no"
        lines.append(
            self._style(
                f"{exchange.transport_name} {exchange.response_code_name} from {exchange.remote}  tx-signed={tx_sig} rx-signed={rx_sig} rx-verified={rx_ver}",
                Ansi.DIM,
            )
        )

        if exchange.security.key_id is not None:
            trusted = exchange.security.trusted_name or "unknown"
            lines.append(self._style(f"kid={exchange.security.key_id.hex()} trusted={trusted}", Ansi.DIM))

        if exchange.timed_out:
            lines.append(self._style(exchange.error_text or "request timed out", Ansi.RED))
            return "\n".join(lines)

        if exchange.error_text is not None:
            lines.append(self._style(exchange.error_text, Ansi.RED))

        if exchange.error_code is not None:
            lines.append(self._style(f"device_error={exchange.error_code}", Ansi.RED))

        lines.extend(self._render_payload(exchange, value_types))
        return "\n".join(lines)

    def _render_payload(self, exchange: DeviceExchange, value_types: Mapping[str, str] | None) -> list[str]:
        payload = dict(exchange.response_payload)
        if payload.get("status") == "ok":
            payload.pop("status", None)
        kind = payload.pop("kind", None)
        payload.pop("path", None)
        envelope_payload = payload.pop("payload", None)

        if kind == "data" and isinstance(envelope_payload, dict):
            payload = {**payload, **envelope_payload}
        elif kind == "list" and isinstance(envelope_payload, list):
            return self._render_list_payload(envelope_payload, value_types=value_types)
        elif kind == "schema_target" and isinstance(envelope_payload, dict):
            return self._render_schema_target_payload(envelope_payload)
        elif kind == "schema_catalog" and isinstance(envelope_payload, dict):
            return self._render_schema_catalog_payload(envelope_payload)
        elif envelope_payload is not None:
            payload["payload"] = envelope_payload

        if exchange.command.path == "/system/tasks":
            return self._render_system_tasks(payload, value_types)

        if value_types is not None and exchange.command.path.endswith(("/config", "/set")):
            keys = sorted(key for key in value_types if key in payload)
            if keys:
                return self._render_key_value_table(
                    [(key, self._format_value(payload[key], value_types.get(key))) for key in keys]
                )

        grouped = self._group_indexed_records(payload)
        if grouped:
            consumed_keys: set[str] = set()
            lines: list[str] = []
            for prefix, records in grouped.values():
                for index, record in records.items():
                    for field in record:
                        consumed_keys.add(f"{prefix}{index}.{field}")

            metadata_rows = [
                (key, self._format_value(payload[key], self._value_type_for_key(key, value_types)))
                for key in sorted(payload)
                if key not in consumed_keys
            ]
            if metadata_rows:
                lines.extend(self._render_key_value_table(metadata_rows))

            for index, (prefix, records) in enumerate(grouped.values()):
                if lines:
                    lines.append("")
                lines.extend(self._render_record_table(records, prefix, value_types=value_types))
                if index != len(grouped) - 1:
                    lines.append("")
            return lines

        named_groups = self._group_named_records(payload)
        if named_groups:
            consumed_keys = {
                key
                for key in payload
                if "." in key and key.split(".", 1)[0] in named_groups
            }
            metadata_rows = [
                (key, self._format_value(payload[key], self._value_type_for_key(key, value_types)))
                for key in sorted(payload)
                if key not in consumed_keys
            ]
            lines: list[str] = []
            if metadata_rows:
                lines.extend(self._render_key_value_table(metadata_rows))
                lines.append("")
            lines.extend(self._render_named_record_table(named_groups))
            return lines

        return self._render_key_value_table([
            (key, self._format_value(payload[key], self._value_type_for_key(key, value_types)))
            for key in sorted(payload)
        ])

    def _render_list_payload(
        self,
        items: list[object],
        *,
        value_types: Mapping[str, str] | None = None,
    ) -> list[str]:
        if not items:
            return self._render_key_value_table([("items", "0")])
        if all(isinstance(item, dict) and "id" in item for item in items):
            rows = [(f"id[{index}]", self._format_value(item.get("id"))) for index, item in enumerate(items)]
            return self._render_key_value_table(rows)
        if all(isinstance(item, dict) for item in items):
            return self._render_object_array(items, value_types=value_types)  # type: ignore[arg-type]
        rows = [(f"item[{index}]", self._format_value(item)) for index, item in enumerate(items)]
        return self._render_key_value_table(rows)

    def _render_schema_catalog_payload(self, payload: Mapping[str, object]) -> list[str]:
        lines: list[str] = []
        groups = payload.get("groups")
        if isinstance(groups, list) and groups:
            lines.extend(self._render_key_value_table([("groups", ", ".join(str(item) for item in groups))]))
        descriptors = payload.get("descriptors")
        if isinstance(descriptors, list) and descriptors and all(isinstance(item, dict) for item in descriptors):
            normalized_descriptors: list[dict[str, object]] = []
            for item in descriptors:
                if not isinstance(item, dict):
                    continue
                path = item.get(0, item.get("path"))
                auth = item.get(1, item.get("auth"))
                match = item.get(2, item.get("match"))
                if isinstance(auth, int):
                    auth_key = auth
                    try:
                        auth = protocol.auth_name(auth_key)
                    except ValueError:
                        auth = auth_key
                if isinstance(match, int):
                    match_key = match
                    try:
                        match = protocol.match_name(match_key)
                    except ValueError:
                        match = match_key
                normalized_descriptors.append({
                    "path": path if isinstance(path, str) else "",
                    "auth": auth,
                    "match": match,
                })
            if lines:
                lines.append("")
            lines.extend(self._render_object_array(normalized_descriptors))
        return lines or self._render_key_value_table([("schema_catalog", "empty")])

    def _render_schema_target_payload(self, payload: Mapping[str, object]) -> list[str]:
        lines: list[str] = []
        targets = payload.get("targets")
        if isinstance(targets, list) and targets:
            lines.extend(self._render_key_value_table([("targets", ", ".join(str(item) for item in targets))]))
        fields = payload.get("fields")
        if isinstance(fields, list) and fields:
            normalized_fields: list[dict[str, object]] = []
            for item in fields:
                if not isinstance(item, dict):
                    continue
                name = item.get(0, item.get("name"))
                wire_type = item.get(1, item.get("type"))
                access = item.get(2, item.get("access"))
                if isinstance(wire_type, int):
                    with_key = wire_type
                    try:
                        wire_type = protocol.wire_type_name(with_key)
                    except ValueError:
                        wire_type = with_key
                if isinstance(access, int):
                    with_key = access
                    try:
                        access = protocol.access_name(with_key)
                    except ValueError:
                        access = with_key
                normalized_fields.append({
                    "name": name if isinstance(name, str) else "",
                    "type": wire_type,
                    "access": access,
                })
            if normalized_fields:
                if lines:
                    lines.append("")
                lines.extend(self._render_object_array(normalized_fields))
        return lines or self._render_key_value_table([("schema_target", "empty")])

    def _render_object_array(
        self,
        items: list[Mapping[str, object]],
        *,
        value_types: Mapping[str, str] | None = None,
    ) -> list[str]:
        if not items:
            return []
        fields = sorted({str(field) for item in items for field in item.keys()})
        if not fields:
            return []
        labels = self._object_array_labels(items)
        records: dict[str, dict[str, object]] = {}
        for index, item in enumerate(items):
            column = labels[index]
            records[column] = {field: item.get(field) for field in fields}
        return self._render_named_record_table(records, value_types=value_types)

    @staticmethod
    def _object_array_labels(items: list[Mapping[str, object]]) -> list[str]:
        for candidate in ("name", "id", "path"):
            labels: list[str] = []
            ok = True
            for index, item in enumerate(items):
                value = item.get(candidate)
                if not isinstance(value, str) or not value.strip():
                    ok = False
                    break
                labels.append(value.strip())
            if ok and len(set(labels)) == len(labels):
                return labels
        return [f"item{index}" for index in range(len(items))]

    def _render_system_tasks(self, payload: Mapping[str, object], value_types: Mapping[str, str] | None) -> list[str]:
        task_groups: dict[str, dict[str, object]] = {}
        task_names = {
            "system",
            "network",
            "control",
            "coap",
            "radio1",
            "radio2",
            "pppos",
        }
        for key, value in payload.items():
            head, dot, tail = key.partition(".")
            if dot == "" or head not in task_names or not tail:
                continue
            task_groups.setdefault(head, {})[tail] = value

        lines: list[str] = []
        consumed = {
            f"{task_name}.{field}"
            for task_name, record in task_groups.items()
            for field in record
        }
        metadata_rows = [
            (key, self._format_value(payload[key], self._value_type_for_key(key, value_types)))
            for key in sorted(payload)
            if key not in consumed
        ]
        if metadata_rows:
            lines.extend(self._render_key_value_table(metadata_rows))
        if task_groups:
            if lines:
                lines.append("")
            ordered_task_groups = {
                task_name: task_groups[task_name]
                for task_name in ("system", "network", "control", "coap", "radio1", "radio2", "pppos")
                if task_name in task_groups
            }
            lines.extend(self._render_named_record_table(ordered_task_groups))
        return lines

    def _group_indexed_records(self, payload: Mapping[str, object]) -> dict[str, tuple[str, dict[int, dict[str, object]]]]:
        groups: dict[str, tuple[str, dict[int, dict[str, object]]]] = {}
        for key, value in payload.items():
            match = self._INDEXED_KEY_RE.match(key)
            if match is None:
                continue
            prefix = match.group(1)
            index = int(match.group(2))
            field = match.group(3)
            group_key = prefix
            existing = groups.get(group_key)
            if existing is None:
                groups[group_key] = (prefix, {index: {field: value}})
                continue
            _, records = existing
            records.setdefault(index, {})[field] = value

        out: dict[str, tuple[str, dict[int, dict[str, object]]]] = {}
        for group_key, (prefix, records) in sorted(groups.items()):
            if len(records) < 2:
                continue
            out[group_key] = (prefix, records)
        return out

    def _group_named_records(self, payload: Mapping[str, object]) -> dict[str, dict[str, object]]:
        groups: dict[str, dict[str, object]] = {}
        for key, value in payload.items():
            head, dot, tail = key.partition(".")
            if dot == "" or not head or not tail:
                continue
            if self._INDEXED_KEY_RE.match(key) is not None:
                continue
            groups.setdefault(head, {})[tail] = value
        if len(groups) < 2:
            return {}
        return groups

    def _render_indexed_table(self, payload: Mapping[str, object], prefix: str, id_field: str) -> list[str]:
        records: dict[int, dict[str, object]] = {}
        for key, value in payload.items():
            if not key.startswith(prefix):
                continue
            suffix = key[len(prefix) :]
            index_text, dot, field = suffix.partition(".")
            if not dot or not index_text.isdigit() or not field:
                continue
            records.setdefault(int(index_text), {})[field] = value

        if not records:
            return []

        ordered_indexes = sorted(records)
        headers = [str(records[index].get(id_field, f"{prefix}{index}")) for index in ordered_indexes]
        preferred_fields = ["enabled", "type", "source_interface", "config_valid", "runtime_ok", "active", "lease_count"]
        fields = {
            field
            for record in records.values()
            for field in record
            if field != id_field
        }
        row_fields = [field for field in preferred_fields if field in fields]
        row_fields.extend(sorted(field for field in fields if field not in row_fields))

        first_col_width = max(len("key"), *(len(field) for field in row_fields))
        column_widths: list[int] = []
        for header, index in zip(headers, ordered_indexes, strict=False):
            width = len(header)
            record = records[index]
            for field in row_fields:
                width = max(width, len(self._format_value(record.get(field, ""))))
            column_widths.append(width)

        lines: list[str] = []
        header_row = "key".ljust(first_col_width)
        for header, width in zip(headers, column_widths, strict=False):
            header_row += f"  {header.ljust(width)}"
        lines.append(self._style(header_row, Ansi.BOLD, Ansi.BG_GRAY))

        for field in row_fields:
            row = self._style(field.ljust(first_col_width), Ansi.BOLD)
            for index, width in zip(ordered_indexes, column_widths, strict=False):
                row += f"  {self._format_value(records[index].get(field, '')).ljust(width)}"
            lines.append(row)
        return lines

    def _render_record_table(
        self,
        records: Mapping[int, Mapping[str, object]],
        prefix: str,
        *,
        value_types: Mapping[str, str] | None = None,
    ) -> list[str]:
        ordered_indexes = sorted(records)
        headers = [f"{prefix}{index}" for index in ordered_indexes]
        fields = sorted({field for record in records.values() for field in record})
        first_col_width = max(len("key"), *(len(field) for field in fields))
        column_widths: list[int] = []
        for header, index in zip(headers, ordered_indexes, strict=False):
            width = len(header)
            record = records[index]
            for field in fields:
                width = max(width, len(self._format_value(record.get(field, ""), self._value_type_for_key(field, value_types))))
            column_widths.append(width)

        lines: list[str] = []
        header_row = "key".ljust(first_col_width)
        for header, width in zip(headers, column_widths, strict=False):
            header_row += f"  {header.ljust(width)}"
        lines.append(self._style(header_row, Ansi.BOLD, Ansi.BG_GRAY))

        for field in fields:
            row = self._style(field.ljust(first_col_width), Ansi.BOLD)
            for index, width in zip(ordered_indexes, column_widths, strict=False):
                row += (
                    f"  {self._format_value(records[index].get(field, ''), self._value_type_for_key(field, value_types)).ljust(width)}"
                )
            lines.append(row)
        return lines

    def _render_named_record_table(
        self,
        records: Mapping[str, Mapping[str, object]],
        *,
        value_types: Mapping[str, str] | None = None,
    ) -> list[str]:
        ordered_names = sorted(records)
        fields = sorted({field for record in records.values() for field in record})
        first_col_width = max(len("key"), *(len(field) for field in fields))
        column_widths: list[int] = []
        for name in ordered_names:
            width = len(name)
            record = records[name]
            for field in fields:
                width = max(width, len(self._format_value(record.get(field, ""), self._value_type_for_key(field, value_types))))
            column_widths.append(width)

        lines: list[str] = []
        header_row = "key".ljust(first_col_width)
        for name, width in zip(ordered_names, column_widths, strict=False):
            header_row += f"  {name.ljust(width)}"
        lines.append(self._style(header_row, Ansi.BOLD, Ansi.BG_GRAY))

        for field in fields:
            row = self._style(field.ljust(first_col_width), Ansi.BOLD)
            for name, width in zip(ordered_names, column_widths, strict=False):
                row += (
                    f"  {self._format_value(records[name].get(field, ''), self._value_type_for_key(field, value_types)).ljust(width)}"
                )
            lines.append(row)
        return lines

    def _render_key_value_table(self, rows: list[tuple[str, str]]) -> list[str]:
        if not rows:
            return []

        key_width = max(len("key"), *(len(key) for key, _ in rows))
        value_width = max(len("value"), *(len(value) for _, value in rows))

        lines = []
        header = f"{'key'.ljust(key_width)}  {'value'.ljust(value_width)}"
        lines.append(self._style(header, Ansi.BOLD, Ansi.BG_GRAY))
        for key, value in rows:
            lines.append(f"{self._style(key.ljust(key_width), Ansi.BOLD)}  {value}")
        return lines

    @staticmethod
    def _value_type_for_key(key: str, value_types: Mapping[str, str] | None) -> str | None:
        if value_types is None:
            return None
        if key in value_types:
            return value_types[key]
        if "." in key:
            suffix = key.rsplit(".", 1)[1]
            if suffix in value_types:
                return value_types[suffix]
        return None

    @staticmethod
    def _format_value(value: object, schema_type: str | None = None) -> str:
        if schema_type == "ip4":
            try:
                return format_ipv4_u32(value)
            except ValueError:
                pass
        if isinstance(value, bytes):
            return value.hex()
        if isinstance(value, bool):
            return "true" if value else "false"
        return str(value)
