from __future__ import annotations

import re


class _SchemaPathResolver:
    """Template/path matching and expansion helpers."""

    _TEMPLATE_RE = re.compile(r"(<[^/]+>|\{[^/]+\})")

    @classmethod
    def is_template_path(cls, path: str) -> bool:
        return cls._TEMPLATE_RE.search(path) is not None

    @staticmethod
    def template_list_path(path: str) -> str | None:
        parts = [part for part in path.split("/") if part]
        if len(parts) < 3 or parts[-1] != "schema":
            return None
        if not re.fullmatch(r"(<[^/]+>|\{[^/]+\})", parts[-2]):
            return None
        return "/" + "/".join([*parts[:-2], "list"])

    @staticmethod
    def replace_template(path: str, value: str) -> str:
        out = re.sub(r"<[^/]+>", value, path)
        out = re.sub(r"\{[^/]+\}", value, out)
        return out

    @staticmethod
    def path_matches(pattern_path: str, concrete_path: str) -> bool:
        pattern_parts = [part for part in pattern_path.split("/") if part]
        concrete_parts = [part for part in concrete_path.split("/") if part]
        if len(pattern_parts) != len(concrete_parts):
            return False
        for pattern, concrete in zip(pattern_parts, concrete_parts, strict=False):
            if re.fullmatch(r"(<[^/]+>|\{[^/]+\})", pattern):
                continue
            if pattern != concrete:
                return False
        return True
