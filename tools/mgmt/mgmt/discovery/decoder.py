from __future__ import annotations

from typing import Any

from .. import protocol
from .model import FieldMeta, SchemaCatalog, SchemaTarget


class _SchemaPayloadDecoder:
    """Static decoding helpers for schema protocol payloads."""

    @staticmethod
    def _as_string_list(value: object) -> list[str]:
        if not isinstance(value, list):
            return []
        return [item for item in value if isinstance(item, str)]

    @staticmethod
    def _map_get(entry: object, int_key: int, str_key: str) -> object | None:
        if not isinstance(entry, dict):
            return None
        if int_key in entry:
            return entry[int_key]
        return entry.get(str_key)

    @classmethod
    def _descriptor_paths(cls, descriptors: object) -> list[str]:
        if not isinstance(descriptors, list):
            return []
        paths: list[str] = []
        for descriptor in descriptors:
            path = cls._map_get(descriptor, 0, "path")
            if isinstance(path, str):
                paths.append(path)
        return paths

    @staticmethod
    def normalize_descriptor_path(base_schema_path: str, descriptor_path: str) -> str:
        if descriptor_path.startswith("/"):
            return descriptor_path
        base = base_schema_path
        if base.endswith("/schema"):
            base = base[: -len("/schema")]
        base = base.rstrip("/")
        if base:
            return f"{base}/{descriptor_path}"
        return f"/{descriptor_path}".replace("//", "/")

    @classmethod
    def decode_catalog(cls, schema_path: str, payload: dict[str, Any]) -> SchemaCatalog:
        if payload.get("kind") != "schema_catalog":
            return SchemaCatalog(path=schema_path, descriptors=(), groups=())
        body = payload.get("payload")
        if not isinstance(body, dict):
            return SchemaCatalog(path=schema_path, descriptors=(), groups=())
        descriptors = tuple(
            cls.normalize_descriptor_path(schema_path, item)
            for item in cls._descriptor_paths(body.get("descriptors"))
        )
        groups = tuple(cls._as_string_list(body.get("groups")))
        return SchemaCatalog(path=schema_path, descriptors=descriptors, groups=groups)

    @classmethod
    def decode_target(cls, payload: dict[str, Any]) -> SchemaTarget:
        if payload.get("kind") != "schema_target":
            return SchemaTarget(targets=(), fields=())
        body = payload.get("payload")
        if not isinstance(body, dict):
            return SchemaTarget(targets=(), fields=())
        targets = tuple(cls._as_string_list(body.get("targets")))
        fields = cls._decode_fields(body.get("fields"))
        return SchemaTarget(targets=targets, fields=fields)

    @classmethod
    def decode_list_ids(cls, payload: dict[str, Any]) -> list[str]:
        if payload.get("kind") != "list":
            return []
        body = payload.get("payload")
        if not isinstance(body, list):
            return []
        ids: list[str] = []
        for item in body:
            if not isinstance(item, dict):
                continue
            value = item.get("id")
            if isinstance(value, str):
                ids.append(value)
        return ids

    @classmethod
    def _decode_fields(cls, fields: object) -> tuple[FieldMeta, ...]:
        if not isinstance(fields, list):
            return ()
        parsed: list[FieldMeta] = []
        for field in fields:
            name = cls._map_get(field, 0, "name")
            field_type = cls._map_get(field, 1, "type")
            access = cls._map_get(field, 2, "access")
            if not isinstance(name, str):
                continue

            wire_type_name: str | None = None
            if isinstance(field_type, int):
                try:
                    wire_type_name = protocol.wire_type_name(field_type)
                except ValueError:
                    wire_type_name = None
            elif isinstance(field_type, str):
                wire_type_name = field_type

            access_name: str | None = None
            if isinstance(access, int):
                try:
                    access_name = protocol.access_name(access)
                except ValueError:
                    access_name = None
            elif isinstance(access, str):
                access_name = access

            parsed.append(FieldMeta(name=name, wire_type=wire_type_name, access=access_name))
        return tuple(parsed)
