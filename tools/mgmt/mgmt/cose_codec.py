from __future__ import annotations

import hashlib
from dataclasses import dataclass
from typing import Protocol

import cbor2
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from pycose.algorithms import EdDSA
from pycose.headers import Algorithm, ContentType, KID
from pycose.keys.curves import Ed25519
from pycose.keys.keyops import SignOp, VerifyOp
from pycose.keys.keyparam import KpKty, OKPKpCurve, OKPKpD, OKPKpX
from pycose.keys.keytype import KtyOKP
from pycose.keys.okp import OKPKey
from pycose.messages import Sign1Message

from .constants import CONTENT_FORMAT_COSE_SIGN1
from .models import TrustedDevice

PACKETRF_HEADER_NONCE = 1001
PACKETRF_HEADER_BOOTSTRAP_CODE = 1002
PACKETRF_HEADER_BOOTSTRAP_KEY = 1003


@dataclass(frozen=True)
class VerifiedCoseMessage:
    payload: bytes
    content_format: int | None
    key_id: bytes
    verified: bool
    trusted_device: TrustedDevice | None


class SigningKey(Protocol):
    key_id: bytes
    public_key: bytes
    private_key: Ed25519PrivateKey


class TrustedKeyResolver(Protocol):
    def find_trusted_device(self, key_id: bytes) -> TrustedDevice | None:
        ...


class CoseCodec:
    def __init__(self, trusted_resolver: TrustedKeyResolver | None = None) -> None:
        self._trusted_resolver = trusted_resolver

    @staticmethod
    def _admin_okp_key(key: SigningKey) -> OKPKey:
        return OKPKey.from_dict(
            {
                KpKty: KtyOKP,
                OKPKpCurve: Ed25519,
                OKPKpD: key.private_key.private_bytes_raw(),
                OKPKpX: key.public_key,
                "key_ops": [SignOp],
            }
        )

    @staticmethod
    def _public_okp_key(public_key: bytes) -> OKPKey:
        return OKPKey.from_dict(
            {
                KpKty: KtyOKP,
                OKPKpCurve: Ed25519,
                OKPKpX: public_key,
                "key_ops": [VerifyOp],
            }
        )

    def sign1(
        self,
        payload: bytes,
        admin_key: SigningKey,
        content_format: int | None,
        *,
        nonce: bytes | None = None,
        bootstrap_code: int | None = None,
        bootstrap_key: bytes | None = None,
    ) -> bytes:
        protected = {Algorithm: EdDSA, KID: admin_key.key_id}
        if content_format is not None:
            protected[ContentType] = content_format
        if nonce is not None:
            protected[PACKETRF_HEADER_NONCE] = nonce
        if bootstrap_code is not None:
            protected[PACKETRF_HEADER_BOOTSTRAP_CODE] = bootstrap_code
        if bootstrap_key is not None:
            protected[PACKETRF_HEADER_BOOTSTRAP_KEY] = bootstrap_key
        message = Sign1Message(phdr=protected, uhdr={}, payload=payload)
        message.key = self._admin_okp_key(admin_key)
        return message.encode(tag=False)

    def verify_embedded(self, payload: bytes) -> VerifiedCoseMessage:
        cose_obj = cbor2.loads(payload)
        message = Sign1Message.from_cose_obj(cose_obj, allow_unknown_attributes=False)
        key_id = message.phdr.get(KID)
        if not isinstance(key_id, bytes):
            raise ValueError("COSE message is missing byte kid")
        content_format = message.phdr.get(ContentType)
        if content_format is not None and not isinstance(content_format, int):
            raise ValueError("COSE content type must be integer in PacketRF profile")

        trusted_device = self._trusted_resolver.find_trusted_device(key_id) if self._trusted_resolver is not None else None
        verified = False
        if trusted_device is not None:
            message.key = self._public_okp_key(trusted_device.public_key)
            verified = bool(message.verify_signature())

        return VerifiedCoseMessage(
            payload=bytes(message.payload),
            content_format=content_format,
            key_id=key_id,
            verified=verified,
            trusted_device=trusted_device,
        )

    @staticmethod
    def is_cose_content_format(content_format: int | None) -> bool:
        return content_format == CONTENT_FORMAT_COSE_SIGN1

    @staticmethod
    def verify_public_key_matches_key_id(public_key: bytes, key_id: bytes) -> None:
        derived = hashlib.blake2b(public_key, digest_size=16).digest()
        if derived != key_id:
            raise ValueError("public key does not match key_id")
        Ed25519PublicKey.from_public_bytes(public_key)
