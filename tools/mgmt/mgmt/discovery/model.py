from __future__ import annotations

from dataclasses import dataclass, field


@dataclass(frozen=True)
class FieldMeta:
    """Single field metadata from a schema target descriptor."""

    name: str
    wire_type: str | None
    access: str | None

    @property
    def writable(self) -> bool:
        return self.access in {"write_only", "read_write"}


@dataclass(frozen=True)
class SchemaTarget:
    """Decoded schema target node with command targets and field metadata."""

    targets: tuple[str, ...]
    fields: tuple[FieldMeta, ...]

    def writable_key_types(self) -> tuple[list[str], dict[str, str]]:
        """Return writable key names and their wire types."""
        keys: list[str] = []
        key_types: dict[str, str] = {}
        for field in self.fields:
            if not field.writable:
                continue
            keys.append(field.name)
            if field.wire_type is not None:
                key_types[field.name] = field.wire_type
        return keys, key_types

    def field_types(self) -> dict[str, str]:
        """Return all known field wire types, including read-only fields."""
        out: dict[str, str] = {}
        for field in self.fields:
            if field.wire_type is not None:
                out[field.name] = field.wire_type
        return out


@dataclass(frozen=True)
class SchemaCatalog:
    """Decoded schema catalog node with child descriptors and optional groups."""

    path: str
    descriptors: tuple[str, ...]
    groups: tuple[str, ...]


@dataclass
class CommandNode:
    """One segment in the discovered command path tree."""

    segment: str
    terminal: bool = False
    children: dict[str, "CommandNode"] = field(default_factory=dict)


class CommandTree:
    """Minimal path trie used for root and hierarchy derivation."""

    def __init__(self) -> None:
        self.root = CommandNode(segment="")

    def add(self, path: str) -> None:
        node = self.root
        for segment in [part for part in path.split("/") if part]:
            node = node.children.setdefault(segment, CommandNode(segment=segment))
        node.terminal = True

    def top_level_segments(self) -> list[str]:
        return sorted(self.root.children)


@dataclass
class DiscoveryModel:
    """In-memory graph of discovered command paths and schema payloads."""

    tree: CommandTree = field(default_factory=CommandTree)
    paths: set[str] = field(default_factory=set)
    catalogs: dict[str, SchemaCatalog] = field(default_factory=dict)
    schema_targets: dict[str, SchemaTarget] = field(default_factory=dict)

    def add_path(self, path: str) -> None:
        if path in self.paths:
            return
        self.paths.add(path)
        self.tree.add(path)

    def sorted_paths(self) -> list[str]:
        return sorted(self.paths)


@dataclass(frozen=True)
class PrefetchStatus:
    """Background prefetch progress snapshot for interactive UX."""

    state: str
    started_at: float | None
    finished_at: float | None
    discovered_paths: int
    schema_total: int
    schema_done: int
    network_requests: int
    error: str | None = None
