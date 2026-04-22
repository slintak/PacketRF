from __future__ import annotations

from typing import Any, Callable

from ..client import ClientSession
from ..messages import DeviceRequest


class _SchemaTransport:
    """Thin transport adapter for schema/list/status request execution."""

    def __init__(self, session: ClientSession, on_request: Callable[[], None]) -> None:
        self._session = session
        self._on_request = on_request

    def execute_schema(self, path: str) -> dict[str, Any]:
        payload = self._session.execute(DeviceRequest(command="schema", path=path)).response_payload
        self._on_request()
        return payload
