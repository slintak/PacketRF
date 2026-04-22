from __future__ import annotations

import re
from typing import Any

from ..client import ClientSession
from .decoder import _SchemaPayloadDecoder
from .model import DiscoveryModel, PrefetchStatus, SchemaCatalog, SchemaTarget
from .progress import _PrefetchProgress
from .resolver import _SchemaPathResolver
from .transport import _SchemaTransport


class SchemaDiscovery:
    """Schema discovery service for PacketRF management protocols.

    This class is intentionally cache-store agnostic. CLI code can subclass it
    and persist selected fields (`commands`, `roots`, key types, list ids).
    """

    def __init__(self, session: ClientSession) -> None:
        self.session = session
        self.commands: list[str] | None = None
        self.roots: list[str] | None = None
        self.schema_set_keys: dict[str, list[str]] = {}
        self.schema_set_key_types: dict[str, dict[str, str]] = {}
        self.list_ids_by_path: dict[str, list[str]] = {}
        self._model: DiscoveryModel | None = None
        self._cache_bootstrapped = False
        self._model_complete = False

        self._progress = _PrefetchProgress()
        self._transport = _SchemaTransport(session, self._progress.on_network_request)
        self._decoder = _SchemaPayloadDecoder()
        self._resolver = _SchemaPathResolver()

    def clear(self, *, clear_persistent_current: bool = True) -> None:
        """Clear in-memory discovery state.

        `clear_persistent_current` is accepted for API compatibility with CLI
        subclasses that also invalidate on-disk cache.
        """

        _ = clear_persistent_current
        self.commands = None
        self.roots = None
        self.schema_set_keys.clear()
        self.schema_set_key_types.clear()
        self.list_ids_by_path.clear()
        self._model = None
        self._cache_bootstrapped = False
        self._model_complete = False
        self._progress.reset()

    def _save_current_cache_entry(self) -> None:
        """Hook for CLI wrappers that persist cache to disk."""
        return None

    def _execute(self, path: str) -> dict[str, Any]:
        return self._transport.execute_schema(path)

    def _fetch_catalog(self, schema_path: str) -> SchemaCatalog:
        return self._decoder.decode_catalog(schema_path, self._execute(schema_path))

    def _fetch_schema_target(self, schema_path: str) -> SchemaTarget:
        return self._decoder.decode_target(self._execute(schema_path))

    def _bootstrap_cache(self) -> None:
        """Load root catalog once so graph traversal can proceed."""

        if self._cache_bootstrapped:
            return
        root_catalog = self._fetch_catalog("/schema")
        model = self._model or DiscoveryModel()
        model.catalogs["/schema"] = root_catalog
        for path in root_catalog.descriptors:
            model.add_path(path)
        self._model = model
        self._cache_bootstrapped = True

    def _ensure_model(self) -> DiscoveryModel:
        self._bootstrap_cache()
        if self._model is not None and self._model_complete:
            return self._model

        model = self._model or DiscoveryModel()
        queue: list[str] = []
        visited: set[str] = set(model.catalogs.keys())
        if "/schema" not in visited:
            queue.append("/schema")
        for path in model.paths:
            if path.endswith("/schema") and path not in visited:
                queue.append(path)

        while queue:
            schema_path = queue.pop(0)
            if schema_path in visited:
                continue
            visited.add(schema_path)
            catalog = self._fetch_catalog(schema_path)
            model.catalogs[schema_path] = catalog
            for path in catalog.descriptors:
                model.add_path(path)
                if path.endswith("/schema"):
                    queue.append(path)

        self._model = model
        self._model_complete = True
        return model

    def _get_schema_target(self, schema_path: str) -> SchemaTarget:
        model = self._ensure_model()
        cached = model.schema_targets.get(schema_path)
        if cached is not None:
            return cached
        target = self._fetch_schema_target(schema_path)
        model.schema_targets[schema_path] = target
        return target

    def get_roots(self) -> list[str]:
        if self.roots is not None:
            return list(self.roots)
        model = self._ensure_model()
        root_catalog = model.catalogs.get("/schema")
        if root_catalog is not None and root_catalog.groups:
            self.roots = list(root_catalog.groups)
        else:
            self.roots = model.tree.top_level_segments()
        self._save_current_cache_entry()
        return list(self.roots)

    def get_command_paths(self) -> list[str]:
        if self.commands is not None:
            return list(self.commands)
        self.commands = self._ensure_model().sorted_paths()
        self._save_current_cache_entry()
        return list(self.commands)

    def get_schema_catalog(self, schema_path: str = "/schema") -> SchemaCatalog:
        model = self._ensure_model()
        cached = model.catalogs.get(schema_path)
        if cached is not None:
            return cached
        catalog = self._fetch_catalog(schema_path)
        model.catalogs[schema_path] = catalog
        for path in catalog.descriptors:
            model.add_path(path)
        self.commands = None
        self.roots = None
        return catalog

    def get_schema_target(self, schema_path: str) -> SchemaTarget:
        return self._get_schema_target(schema_path)

    def supports_path(self, path: str, *, allow_network: bool = True) -> bool:
        candidates = self.get_command_paths() if allow_network else (self.commands or [])
        normalized = path if path.startswith("/") else f"/{path}"
        return any(self._resolver.path_matches(candidate, normalized) for candidate in candidates)

    def match_schema_path(self, path: str) -> str | None:
        model = self._ensure_model()
        candidate = path
        if not candidate.endswith("/schema"):
            parts = [part for part in candidate.split("/") if part]
            if not parts:
                return None
            parts[-1] = "schema"
            candidate = "/" + "/".join(parts)
        if candidate in model.paths:
            return candidate

        candidate_segments = [part for part in candidate.split("/") if part]
        for discovered in model.paths:
            if not discovered.endswith("/schema"):
                continue
            discovered_segments = [part for part in discovered.split("/") if part]
            if len(candidate_segments) != len(discovered_segments):
                continue
            matched = True
            for left, right in zip(candidate_segments, discovered_segments, strict=False):
                if re.fullmatch(r"(<[^/]+>|\{[^/]+\})", right):
                    continue
                if left != right:
                    matched = False
                    break
            if matched:
                return candidate
        return None

    def _match_cached_schema_path(self, path: str) -> str | None:
        candidate = path
        if not candidate.endswith("/schema"):
            parts = [part for part in candidate.split("/") if part]
            if not parts:
                return None
            parts[-1] = "schema"
            candidate = "/" + "/".join(parts)
        if candidate in self.schema_set_key_types:
            return candidate
        return None

    def get_set_keys_for_schema_path(self, schema_path: str) -> list[str]:
        cached = self.schema_set_keys.get(schema_path)
        if cached is not None:
            return list(cached)
        target = self._get_schema_target(schema_path)
        keys, key_types = target.writable_key_types()
        self.schema_set_keys[schema_path] = keys
        self.schema_set_key_types[schema_path] = key_types
        self._save_current_cache_entry()
        return list(keys)

    def get_set_key_types_for_schema_path(self, schema_path: str) -> dict[str, str]:
        cached = self.schema_set_key_types.get(schema_path)
        if cached is not None:
            return dict(cached)
        self.get_set_keys_for_schema_path(schema_path)
        return dict(self.schema_set_key_types.get(schema_path, {}))

    def get_value_types_for_path(self, path: str, *, allow_network: bool = True) -> dict[str, str]:
        schema_path = self.match_schema_path(path) if allow_network else self._match_cached_schema_path(path)
        if schema_path is None:
            return {}
        if allow_network:
            return self.get_set_key_types_for_schema_path(schema_path)
        return dict(self.schema_set_key_types.get(schema_path, {}))

    def get_field_types_for_path(self, path: str, *, allow_network: bool = True) -> dict[str, str]:
        schema_path = self.match_schema_path(path) if allow_network else self._match_cached_schema_path(path)
        if schema_path is None:
            return {}
        _matched, target = self.get_schema_target_for_path(path, allow_network=allow_network)
        if target is None:
            return dict(self.schema_set_key_types.get(schema_path, {}))
        out = target.field_types()
        if out:
            return out
        return dict(self.schema_set_key_types.get(schema_path, {}))

    def get_set_keys_for_path(self, path: str, *, allow_network: bool = True) -> list[str]:
        schema_path = self.match_schema_path(path) if allow_network else self._match_cached_schema_path(path)
        if schema_path is None:
            return []
        if allow_network:
            return self.get_set_keys_for_schema_path(schema_path)
        return list(self.schema_set_keys.get(schema_path, []))

    def get_schema_target_for_path(self, path: str, *, allow_network: bool = True) -> tuple[str, SchemaTarget | None]:
        schema_path = self.match_schema_path(path) if allow_network else self._match_cached_schema_path(path)
        if schema_path is None:
            return "", None
        if allow_network:
            return schema_path, self._get_schema_target(schema_path)
        model = self._model
        if model is None:
            return schema_path, None
        return schema_path, model.schema_targets.get(schema_path)

    def get_schema_for_path(self, path: str, *, allow_network: bool = True) -> dict[str, object]:
        schema_path, target = self.get_schema_target_for_path(path, allow_network=allow_network)
        if not schema_path or target is None:
            return {}
        return {
            "schema_path": schema_path,
            "targets": list(target.targets),
            "fields": [
                {"name": field.name, "wire_type": field.wire_type, "access": field.access}
                for field in target.fields
            ],
        }

    def observe_exchange(self, path: str, response_payload: dict[str, object]) -> None:
        _ = path
        ids = self._decoder.decode_list_ids(response_payload)
        if not ids:
            return
        response_path = response_payload.get("path")
        if isinstance(response_path, str):
            self.list_ids_by_path[response_path] = ids
        self._save_current_cache_entry()

    def _list_ids(self, list_path: str) -> list[str]:
        cached = self.list_ids_by_path.get(list_path)
        if cached is not None:
            return list(cached)
        ids = self._decoder.decode_list_ids(self._execute(list_path))
        if ids:
            self.list_ids_by_path[list_path] = list(ids)
            self._save_current_cache_entry()
        return ids

    def get_list_ids(self, list_path: str, *, allow_network: bool = True) -> list[str]:
        cached = self.list_ids_by_path.get(list_path)
        if cached is not None:
            return list(cached)
        if not allow_network:
            return []
        return self._list_ids(list_path)

    def expand_completion_paths(self, path: str, *, allow_network: bool = True) -> list[str]:
        if not self._resolver.is_template_path(path) or not path.endswith("/schema"):
            return [path]
        list_path = self._resolver.template_list_path(path)
        if list_path is None:
            return [path]
        entity_ids = self.get_list_ids(list_path, allow_network=allow_network)
        if not entity_ids:
            return [path]

        expanded: set[str] = set()
        for entity_id in entity_ids:
            concrete_schema = self._resolver.replace_template(path, entity_id)
            expanded.add(concrete_schema)
            base = concrete_schema[: -len("/schema")] if concrete_schema.endswith("/schema") else concrete_schema.rstrip("/")
            if base:
                expanded.add(f"{base}/")
            schema_path, target = self.get_schema_target_for_path(concrete_schema, allow_network=allow_network)
            if not schema_path or target is None:
                continue
            for target_name in target.targets:
                expanded.add(f"{base}/{target_name}")
        return sorted(expanded)

    def prefetch_status(self) -> PrefetchStatus:
        return self._progress.snapshot(discovered_paths=len(self.commands or []))

    def prefetch_interactive(self) -> None:
        self._progress.start()
        try:
            commands = self.get_command_paths()
            schema_paths = [path for path in commands if path.endswith("/schema")]
            self._progress.set_total(len(schema_paths))
            for schema_path in schema_paths:
                if not self._resolver.is_template_path(schema_path):
                    _ = self.get_set_keys_for_schema_path(schema_path)
                    self._progress.step_done()
                    continue
                list_path = self._resolver.template_list_path(schema_path)
                if list_path is None:
                    self._progress.step_done()
                    continue
                for entity_id in self._list_ids(list_path):
                    concrete = self._resolver.replace_template(schema_path, entity_id)
                    _ = self.get_set_keys_for_schema_path(concrete)
                self._progress.step_done()
            self._progress.finish_done()
        except Exception as exc:
            self._progress.finish_failed(str(exc))
            raise

    def as_dict(self, *, path_prefix: str | None = None, allow_network: bool = True) -> dict[str, object]:
        commands = self.get_command_paths()
        if path_prefix is not None:
            normalized_prefix = path_prefix if path_prefix.startswith("/") else f"/{path_prefix}"
            commands = [path for path in commands if path.startswith(normalized_prefix)]
        schema_paths = [path for path in commands if path.endswith("/schema")]
        targets: dict[str, object] = {}
        catalogs: dict[str, object] = {}
        model = self._model
        export_schema_paths = self._schema_export_candidates(schema_paths, allow_network=allow_network)
        for schema_path in export_schema_paths:
            target: SchemaTarget | None = None
            catalog: SchemaCatalog | None = None
            if allow_network:
                payload = self._execute(schema_path)
                kind = payload.get("kind")
                if kind == "schema_target":
                    target = self._decoder.decode_target(payload)
                    if model is not None:
                        model.schema_targets[schema_path] = target
                elif kind == "schema_catalog":
                    catalog = self._decoder.decode_catalog(schema_path, payload)
                    if model is not None:
                        model.catalogs[schema_path] = catalog
                        for path in catalog.descriptors:
                            model.add_path(path)
            elif model is not None:
                target = model.schema_targets.get(schema_path)
                if target is None:
                    catalog = model.catalogs.get(schema_path)

            if target is not None:
                targets[schema_path] = {
                    "targets": list(target.targets),
                    "fields": [
                        {"name": field.name, "wire_type": field.wire_type, "access": field.access}
                        for field in target.fields
                    ],
                }
                continue

            if catalog is not None:
                catalogs[schema_path] = {
                    "groups": list(catalog.groups),
                    "descriptors": list(catalog.descriptors),
                }
                continue

            cached_types = self.schema_set_key_types.get(schema_path, {})
            targets[schema_path] = {
                "targets": [],
                "fields": [
                    {"name": field_name, "wire_type": wire_type, "access": None}
                    for field_name, wire_type in sorted(cached_types.items())
                ],
            }
        return {
            "roots": self.get_roots(),
            "commands": commands,
            "schema_targets": targets,
            "schema_catalogs": catalogs,
            "list_ids_by_path": dict(self.list_ids_by_path),
        }

    def _schema_export_candidates(self, schema_paths: list[str], *, allow_network: bool) -> list[str]:
        """Build concrete schema paths suitable for `schema-export` output."""

        candidates: set[str] = set()
        for schema_path in schema_paths:
            expanded_paths = self.expand_completion_paths(schema_path, allow_network=allow_network)
            for expanded in expanded_paths:
                if not expanded.endswith("/schema"):
                    continue
                if self._resolver.is_template_path(expanded):
                    continue
                candidates.add(expanded)
        if not candidates:
            return sorted(
                path
                for path in schema_paths
                if path.endswith("/schema") and not self._resolver.is_template_path(path)
            )
        return sorted(candidates)
