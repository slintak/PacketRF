from __future__ import annotations

# Request envelope keys.
REQUEST_PATH = 0
REQUEST_ARGS = 1

# Shared response envelope keys.
RESPONSE_STATUS = 0
RESPONSE_KIND = 1
RESPONSE_PATH = 2
RESPONSE_ERROR_CODE = 3
RESPONSE_ERROR_DETAIL = 4

# Payload keys by kind.
PAYLOAD_DESCRIPTORS = 10
PAYLOAD_GROUPS = 11
PAYLOAD_TARGETS = 20
PAYLOAD_FIELDS = 21
PAYLOAD_VALUES = 30
PAYLOAD_ITEMS = 40

# Status enum.
STATUS_OK = 0
STATUS_ERROR = 1

# Kind enum.
KIND_SCHEMA_CATALOG = 0
KIND_SCHEMA_TARGET = 1
KIND_DATA = 2
KIND_LIST = 3

# Descriptor auth enum.
AUTH_PUBLIC_READ = 0
AUTH_SIGNED = 1
AUTH_ADMIN_ONLY = 2

# Descriptor match enum.
MATCH_EXACT = 0
MATCH_PREFIX = 1

# Field access enum.
ACCESS_READ_ONLY = 0
ACCESS_WRITE_ONLY = 1
ACCESS_READ_WRITE = 2

# Wire type enum.
WIRE_TYPE_BOOL = 0
WIRE_TYPE_INT64 = 1
WIRE_TYPE_UINT64 = 2
WIRE_TYPE_DOUBLE = 3
WIRE_TYPE_STRING = 4
WIRE_TYPE_BYTES = 5
WIRE_TYPE_IP4 = 6

_STATUS_NAMES = {
    STATUS_OK: "ok",
    STATUS_ERROR: "error",
}

_KIND_NAMES = {
    KIND_SCHEMA_CATALOG: "schema_catalog",
    KIND_SCHEMA_TARGET: "schema_target",
    KIND_DATA: "data",
    KIND_LIST: "list",
}

_AUTH_NAMES = {
    AUTH_PUBLIC_READ: "public_read",
    AUTH_SIGNED: "signed",
    AUTH_ADMIN_ONLY: "admin_only",
}

_MATCH_NAMES = {
    MATCH_EXACT: "exact",
    MATCH_PREFIX: "prefix",
}

_ACCESS_NAMES = {
    ACCESS_READ_ONLY: "read_only",
    ACCESS_WRITE_ONLY: "write_only",
    ACCESS_READ_WRITE: "read_write",
}

_WIRE_TYPE_NAMES = {
    WIRE_TYPE_BOOL: "bool",
    WIRE_TYPE_INT64: "int64",
    WIRE_TYPE_UINT64: "uint64",
    WIRE_TYPE_DOUBLE: "double",
    WIRE_TYPE_STRING: "string",
    WIRE_TYPE_BYTES: "bytes",
    WIRE_TYPE_IP4: "ip4",
}

_ERROR_CODE_NAMES = {
    1001: "invalid_request",
    1002: "unauthorized",
    1101: "bootstrap_required",
    1102: "invalid_bootstrap_code",
    1103: "bootstrap_already_completed",
    1104: "bootstrap_key_flags_invalid",
    1105: "invalid_bootstrap_request",
    1201: "nonce_required",
    1202: "nonce_invalid",
    1203: "nonce_stale",
    1404: "not_found",
    1429: "busy",
    1503: "service_unavailable",
}


def _enum_name(value: int, names: dict[int, str], group: str) -> str:
    if value not in names:
        raise ValueError(f"unknown {group} enum value: {value}")
    return names[value]


def status_name(value: int) -> str:
    return _enum_name(value, _STATUS_NAMES, "status")


def kind_name(value: int) -> str:
    return _enum_name(value, _KIND_NAMES, "kind")


def auth_name(value: int) -> str:
    return _enum_name(value, _AUTH_NAMES, "auth")


def match_name(value: int) -> str:
    return _enum_name(value, _MATCH_NAMES, "match")


def access_name(value: int) -> str:
    return _enum_name(value, _ACCESS_NAMES, "access")


def wire_type_name(value: int) -> str:
    return _enum_name(value, _WIRE_TYPE_NAMES, "wire_type")


def error_code_name(value: int) -> str:
    if value in _ERROR_CODE_NAMES:
        return _ERROR_CODE_NAMES[value]
    return f"error_{value}"
