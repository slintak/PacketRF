from __future__ import annotations

from mgmt import normalize_command_response


def test_normalize_command_response_flattens_payload_values() -> None:
    raw = {
        "ok": True,
        "status": "ok",
        "error": None,
        "error_text": None,
        "response_code": "2.05 Content",
        "path": "/system/status",
        "remote": "serial:/dev/null",
        "rtt_ms": 1.2,
        "payload": {
            "status": "ok",
            "kind": "data",
            "path": "/system/status",
            "payload": {"uptime_s": 42, "healthy": True},
        },
        "security": {"response_signed": False},
    }

    normalized = normalize_command_response(raw)

    assert normalized["payload"] == {"uptime_s": 42, "healthy": True}
    assert normalized["error"] is None
    assert normalized["status"] == "ok"


def test_normalize_command_response_maps_numeric_error_code() -> None:
    raw = {
        "ok": False,
        "status": "error",
        "error": 1203,
        "error_text": None,
        "response_code": "4.00 Bad Request",
        "path": "/ip/pool/pool1/set",
        "remote": "serial:/dev/null",
        "rtt_ms": 4.5,
        "payload": {
            "status": "error",
            "path": "/ip/pool/pool1/set",
            "error_code": 1203,
            "error_detail": "nonce_stale",
        },
        "security": {"response_signed": True},
    }

    normalized = normalize_command_response(raw)

    assert normalized["error"] == "nonce_stale"
    assert normalized["error_text"] == "nonce_stale"

