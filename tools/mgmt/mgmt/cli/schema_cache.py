from __future__ import annotations

"""CLI schema cache layer.

This module keeps persistent schema cache concerns out of the core library.
It wraps :class:`mgmt.discovery.SchemaDiscovery` with device identity-aware
storage and invalidation strategy used by the CLI UX.
"""

from dataclasses import dataclass, field
import json
import os
import shutil
from pathlib import Path
from typing import Protocol

from ..discovery import PrefetchStatus, SchemaDiscovery
from ..messages import DeviceRequest


class SchemaCacheStore(Protocol):
    """Storage abstraction for persisted schema cache documents."""

    def read(self) -> dict[str, object]:
        ...

    def write(self, doc: dict[str, object]) -> None:
        ...


@dataclass
class InMemorySchemaCacheStore:
    """In-memory cache store used by tests."""

    _doc: dict[str, object] = field(default_factory=lambda: {"version": 1, "entries": {}})

    def read(self) -> dict[str, object]:
        return json.loads(json.dumps(self._doc))

    def write(self, doc: dict[str, object]) -> None:
        self._doc = json.loads(json.dumps(doc))


@dataclass(frozen=True)
class FileSchemaCacheStore:
    """JSON file-backed cache store used by CLI runtime."""

    path: Path

    def read(self) -> dict[str, object]:
        if not self.path.exists():
            return {"version": 1, "entries": {}}
        raw = json.loads(self.path.read_text(encoding="utf-8"))
        if not isinstance(raw, dict):
            return {"version": 1, "entries": {}}
        entries = raw.get("entries")
        if not isinstance(entries, dict):
            entries = {}
        return {"version": 1, "entries": entries}

    def write(self, doc: dict[str, object]) -> None:
        self.path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.path.write_text(json.dumps(doc, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        os.chmod(self.path, 0o600)


@dataclass(frozen=True)
class CacheIdentity:
    """Unique device schema identity used as persistent cache key."""

    serial: str
    schema_id: int
    schema_profile: int

    @property
    def key(self) -> str:
        return f"{self.serial}|{self.schema_id}|{self.schema_profile}"

    @property
    def variant_key(self) -> str:
        return f"{self.schema_id}|{self.schema_profile}"


class DiscoveryCache(SchemaDiscovery):
    """CLI-oriented discovery with identity-aware persistent cache.

    The underlying discovery graph, parsing and traversal are inherited from
    the library's :class:`SchemaDiscovery`. This wrapper adds:
    - persistent cache store integration
    - device identity tracking (`serial/schema_id/schema_profile`)
    - invalidation on schema mismatch-like protocol errors
    """

    def __init__(
        self,
        session,
        cache_store: SchemaCacheStore | None = None,
        cache_path: Path | None = None,
    ) -> None:
        super().__init__(session)
        if cache_store is not None:
            self._cache_store = cache_store
        else:
            resolved_path = cache_path or self._default_cache_path()
            self._migrate_legacy_cache_if_needed(resolved_path)
            self._cache_store = FileSchemaCacheStore(resolved_path)
        self._identity: CacheIdentity | None = None

    @staticmethod
    def _default_cache_path() -> Path:
        xdg = os.environ.get("XDG_CONFIG_HOME")
        if xdg:
            return Path(xdg) / "packetrf" / "cache" / "schema_cache.json"
        return Path.home() / ".config" / "packetrf" / "cache" / "schema_cache.json"

    @staticmethod
    def _legacy_cache_path() -> Path:
        """Return legacy cache path used before config-home migration."""
        xdg = os.environ.get("XDG_CACHE_HOME")
        if xdg:
            return Path(xdg) / "packetrf" / "schema_cache.json"
        return Path.home() / ".cache" / "packetrf" / "schema_cache.json"

    @classmethod
    def _migrate_legacy_cache_if_needed(cls, destination: Path) -> None:
        """Copy legacy schema cache to new location when new file is missing."""
        legacy = cls._legacy_cache_path()
        if destination.exists() or not legacy.exists():
            return
        destination.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        shutil.copy2(legacy, destination)
        os.chmod(destination, 0o600)

    def _status_values(self) -> dict[str, object]:
        payload = self.session.execute(DeviceRequest(command="system", path="/system/status")).response_payload
        if payload.get("status") != "ok" or payload.get("kind") != "data":
            return {}
        values = payload.get("payload")
        if not isinstance(values, dict):
            return {}
        return {key: value for key, value in values.items() if isinstance(key, str)}

    @staticmethod
    def _identity_from_status(values: dict[str, object]) -> CacheIdentity | None:
        serial = values.get("serial_number")
        if not isinstance(serial, str) or not serial:
            serial = values.get("serial")
        schema_id = values.get("schema_id")
        schema_profile = values.get("schema_profile")
        if not isinstance(serial, str) or not serial:
            return None
        if not isinstance(schema_id, int) or schema_id < 0:
            return None
        if not isinstance(schema_profile, int):
            return None
        return CacheIdentity(serial=serial, schema_id=schema_id, schema_profile=schema_profile)

    def _read_cache_doc(self) -> dict[str, object]:
        raw = self._cache_store.read()
        if not isinstance(raw, dict):
            return {"version": 1, "entries": {}}
        entries = raw.get("entries")
        if not isinstance(entries, dict):
            entries = {}
        return {"version": 1, "entries": entries}

    def _write_cache_doc(self, doc: dict[str, object]) -> None:
        self._cache_store.write(doc)

    def _load_cache_entry(self, identity: CacheIdentity) -> dict[str, object] | None:
        entries = self._read_cache_doc().get("entries")
        if not isinstance(entries, dict):
            return None
        # New format: entries[serial].variants["schema_id|schema_profile"].
        by_serial = entries.get(identity.serial)
        if isinstance(by_serial, dict):
            variants = by_serial.get("variants")
            if isinstance(variants, dict):
                value = variants.get(identity.variant_key)
                if isinstance(value, dict):
                    return value
        # Backward compatibility with pre-SN-grouped cache keys.
        legacy = entries.get(identity.key)
        return legacy if isinstance(legacy, dict) else None

    def _hydrate_from_cache(self, entry: dict[str, object]) -> None:
        commands = entry.get("commands")
        if isinstance(commands, list):
            self.commands = [item for item in commands if isinstance(item, str)]
        roots = entry.get("roots")
        if isinstance(roots, list):
            restored_roots = [item for item in roots if isinstance(item, str)]
            self.roots = restored_roots or None
        key_types = entry.get("schema_set_key_types")
        if isinstance(key_types, dict):
            restored: dict[str, dict[str, str]] = {}
            for path, value in key_types.items():
                if not isinstance(path, str) or not isinstance(value, dict):
                    continue
                restored[path] = {k: v for k, v in value.items() if isinstance(k, str) and isinstance(v, str)}
            self.schema_set_key_types = restored
            self.schema_set_keys = {path: sorted(list(values.keys())) for path, values in restored.items()}
        list_ids = entry.get("list_ids_by_path")
        if isinstance(list_ids, dict):
            restored_ids: dict[str, list[str]] = {}
            for path, value in list_ids.items():
                if not isinstance(path, str) or not isinstance(value, list):
                    continue
                restored_ids[path] = [item for item in value if isinstance(item, str)]
            self.list_ids_by_path = restored_ids

    def _save_current_cache_entry(self) -> None:
        if self._identity is None:
            return
        doc = self._read_cache_doc()
        entries = doc.get("entries")
        if not isinstance(entries, dict):
            entries = {}
        by_serial = entries.get(self._identity.serial)
        if not isinstance(by_serial, dict):
            by_serial = {"serial": self._identity.serial, "variants": {}}
        variants = by_serial.get("variants")
        if not isinstance(variants, dict):
            variants = {}
        variants[self._identity.variant_key] = {
            "serial": self._identity.serial,
            "schema_id": self._identity.schema_id,
            "schema_profile": self._identity.schema_profile,
            "commands": self.commands or [],
            "roots": self.roots,
            "schema_set_key_types": self.schema_set_key_types,
            "list_ids_by_path": self.list_ids_by_path,
        }
        by_serial["serial"] = self._identity.serial
        by_serial["variants"] = variants
        entries[self._identity.serial] = by_serial
        # Drop old legacy key if present.
        entries.pop(self._identity.key, None)
        doc["entries"] = entries
        self._write_cache_doc(doc)

    def _delete_cache_entry(self, identity: CacheIdentity) -> None:
        doc = self._read_cache_doc()
        entries = doc.get("entries")
        if not isinstance(entries, dict):
            return
        by_serial = entries.get(identity.serial)
        if isinstance(by_serial, dict):
            variants = by_serial.get("variants")
            if isinstance(variants, dict):
                variants.pop(identity.variant_key, None)
                for variant_key in list(variants.keys()):
                    if not isinstance(variant_key, str):
                        variants.pop(variant_key, None)
                        continue
                    parts = variant_key.split("|", 1)
                    if len(parts) != 2:
                        variants.pop(variant_key, None)
                        continue
                    try:
                        schema_id = int(parts[0])
                    except ValueError:
                        variants.pop(variant_key, None)
                        continue
                    if schema_id != identity.schema_id:
                        variants.pop(variant_key, None)
                if variants:
                    by_serial["variants"] = variants
                    entries[identity.serial] = by_serial
                else:
                    entries.pop(identity.serial, None)
        # Remove legacy keys for this serial too.
        entries.pop(identity.key, None)
        for key in list(entries.keys()):
            if not isinstance(key, str) or "|" not in key:
                continue
            parts = key.split("|", 2)
            if len(parts) != 3:
                continue
            serial, schema_id_text, _profile_text = parts
            if serial != identity.serial:
                continue
            try:
                schema_id = int(schema_id_text)
            except ValueError:
                continue
            if schema_id != identity.schema_id:
                entries.pop(key, None)
        doc["entries"] = entries
        self._write_cache_doc(doc)

    def clear(self, *, clear_persistent_current: bool = True) -> None:
        if clear_persistent_current and self._identity is not None:
            self._delete_cache_entry(self._identity)
        super().clear(clear_persistent_current=clear_persistent_current)
        self._identity = None

    def _bootstrap_cache(self) -> None:
        if self._cache_bootstrapped:
            return
        super()._bootstrap_cache()
        values = self._status_values()
        identity = self._identity_from_status(values)
        if identity is None:
            return
        self._identity = identity
        entry = self._load_cache_entry(identity)
        if entry is not None:
            self._hydrate_from_cache(entry)

    def observe_exchange(self, path: str, response_payload: dict[str, object]) -> None:
        super().observe_exchange(path, response_payload)
        if response_payload.get("status") != "error":
            return
        detail = response_payload.get("error_detail")
        if isinstance(detail, str) and detail in {"not_found", "invalid_request"}:
            self.clear(clear_persistent_current=True)

    # Re-export type name for API compatibility in CLI layer.
    def prefetch_status(self) -> PrefetchStatus:
        return super().prefetch_status()
