from __future__ import annotations

import json
import os
from datetime import datetime, timezone
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.serialization import Encoding, NoEncryption, PrivateFormat, PublicFormat

from ..models import AdminKey, TrustedDevice


class KeyStore:
    def __init__(self, config_home: Path | None = None) -> None:
        self._config_home = config_home or self._default_config_home()

    @staticmethod
    def _default_config_home() -> Path:
        xdg = os.environ.get("XDG_CONFIG_HOME")
        if xdg:
            return Path(xdg) / "packetrf"
        return Path.home() / ".config" / "packetrf"

    @property
    def admin_key_dir(self) -> Path:
        return self._config_home / "keys"

    @property
    def trusted_device_dir(self) -> Path:
        return self._config_home / "trusted_devices"

    def _admin_key_pem_path(self, name: str) -> Path:
        return self.admin_key_dir / f"{name}.pem"

    def _admin_key_meta_path(self, name: str) -> Path:
        return self.admin_key_dir / f"{name}.json"

    def _trusted_device_meta_path(self, name: str) -> Path:
        return self.trusted_device_dir / f"{name}.json"

    @staticmethod
    def derive_key_id(public_key: bytes) -> bytes:
        import hashlib

        return hashlib.blake2b(public_key, digest_size=16).digest()

    def ensure_admin_key_dir(self) -> None:
        self.admin_key_dir.mkdir(mode=0o700, parents=True, exist_ok=True)

    def ensure_trusted_device_dir(self) -> None:
        self.trusted_device_dir.mkdir(mode=0o700, parents=True, exist_ok=True)

    def load_admin_key(self, name: str) -> AdminKey:
        meta_path = self._admin_key_meta_path(name)
        pem_path = self._admin_key_pem_path(name)
        if not meta_path.exists() or not pem_path.exists():
            raise FileNotFoundError(f"admin key '{name}' does not exist")

        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        public_key_hex = meta.get("public_key_hex")
        key_id_hex = meta.get("key_id_hex")
        if not isinstance(public_key_hex, str) or not isinstance(key_id_hex, str):
            raise ValueError(f"admin key '{name}' metadata is invalid")

        key = serialization.load_pem_private_key(pem_path.read_bytes(), password=None)
        if not isinstance(key, Ed25519PrivateKey):
            raise ValueError(f"admin key '{name}' is not an Ed25519 private key")
        public_key = key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
        key_id = self.derive_key_id(public_key)
        if public_key.hex() != public_key_hex or key_id.hex() != key_id_hex:
            raise ValueError(f"admin key '{name}' metadata does not match private key material")

        return AdminKey(
            name=name,
            pem_path=pem_path,
            meta_path=meta_path,
            public_key=public_key,
            key_id=key_id,
            private_key=key,
        )

    def generate_admin_key(self, name: str) -> AdminKey:
        self.ensure_admin_key_dir()
        pem_path = self._admin_key_pem_path(name)
        meta_path = self._admin_key_meta_path(name)
        if pem_path.exists() or meta_path.exists():
            raise FileExistsError(f"admin key '{name}' already exists")

        private_key = Ed25519PrivateKey.generate()
        pem_path.write_bytes(private_key.private_bytes(Encoding.PEM, PrivateFormat.PKCS8, NoEncryption()))
        os.chmod(pem_path, 0o600)

        public_key = private_key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
        key_id = self.derive_key_id(public_key)
        meta = {
            "name": name,
            "algorithm": "Ed25519",
            "public_key_hex": public_key.hex(),
            "key_id_hex": key_id.hex(),
            "created_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        }
        meta_path.write_text(json.dumps(meta, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        os.chmod(meta_path, 0o600)
        return self.load_admin_key(name)

    def list_admin_key_names(self) -> list[str]:
        if not self.admin_key_dir.is_dir():
            return []
        return sorted(path.stem for path in self.admin_key_dir.glob("*.json"))

    def list_trusted_devices(self) -> list[TrustedDevice]:
        if not self.trusted_device_dir.is_dir():
            return []
        out: list[TrustedDevice] = []
        for path in sorted(self.trusted_device_dir.glob("*.json")):
            meta = json.loads(path.read_text(encoding="utf-8"))
            name = meta.get("name")
            serial_number = meta.get("serial_number")
            public_key_hex = meta.get("public_key_hex")
            key_id_hex = meta.get("key_id_hex")
            host = meta.get("host")
            added_utc = meta.get("added_utc")
            if not isinstance(public_key_hex, str) or not isinstance(key_id_hex, str) or not isinstance(added_utc, str):
                raise ValueError(f"trusted device metadata '{path}' is invalid")
            if not isinstance(serial_number, str):
                if not isinstance(name, str):
                    raise ValueError(f"trusted device metadata '{path}' is invalid")
                # Backward compatibility with records created before serial_number
                # became the canonical trusted-device identity.
                serial_number = name
            public_key = bytes.fromhex(public_key_hex)
            key_id = bytes.fromhex(key_id_hex)
            if self.derive_key_id(public_key) != key_id:
                raise ValueError(f"trusted device '{serial_number}' has mismatched key_id")
            out.append(
                TrustedDevice(
                    name=serial_number,
                    public_key=public_key,
                    key_id=key_id,
                    host=host if isinstance(host, str) else None,
                    added_utc=added_utc,
                )
            )
        return out

    def find_trusted_device(self, key_id: bytes) -> TrustedDevice | None:
        for record in self.list_trusted_devices():
            if record.key_id == key_id:
                return record
        return None

    def store_trusted_device(self, serial_number: str, public_key: bytes, key_id: bytes, host: str | None) -> TrustedDevice:
        self.ensure_trusted_device_dir()
        normalized_serial = serial_number.strip()
        if not normalized_serial:
            raise ValueError("serial_number must not be empty")
        record = {
            "name": normalized_serial,
            "serial_number": normalized_serial,
            "algorithm": "Ed25519",
            "public_key_hex": public_key.hex(),
            "key_id_hex": key_id.hex(),
            "host": host,
            "added_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        }
        path = self._trusted_device_meta_path(normalized_serial)
        path.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        os.chmod(path, 0o600)
        return TrustedDevice(
            name=normalized_serial,
            public_key=public_key,
            key_id=key_id,
            host=host,
            added_utc=record["added_utc"],
        )
