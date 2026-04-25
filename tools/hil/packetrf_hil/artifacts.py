from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path


def _sanitize_nodeid(nodeid: str) -> str:
    out = []
    for ch in nodeid:
        if ch.isalnum() or ch in {"-", "_", "."}:
            out.append(ch)
        else:
            out.append("_")
    return "".join(out).strip("_")


@dataclass
class ArtifactManager:
    root: Path

    @classmethod
    def create(cls, root_dir: str | Path) -> "ArtifactManager":
        timestamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        root = Path(root_dir) / timestamp
        root.mkdir(parents=True, exist_ok=True)
        return cls(root=root)

    def session_path(self, relative: str) -> Path:
        path = self.root / "session" / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        return path

    def test_path(self, nodeid: str, relative: str) -> Path:
        test_dir = self.root / "tests" / _sanitize_nodeid(nodeid)
        test_dir.mkdir(parents=True, exist_ok=True)
        path = test_dir / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        return path
