from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey


@dataclass(frozen=True)
class AdminKey:
    name: str
    pem_path: Path
    meta_path: Path
    public_key: bytes
    key_id: bytes
    private_key: Ed25519PrivateKey


@dataclass(frozen=True)
class TrustedDevice:
    name: str
    public_key: bytes
    key_id: bytes
    host: str | None
    added_utc: str
