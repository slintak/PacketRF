from __future__ import annotations

from dataclasses import dataclass, field
import threading
import time

from .model import PrefetchStatus


@dataclass
class _PrefetchProgress:
    """Thread-safe tracker for interactive schema warmup status."""

    execute_count: int = 0
    state: str = "idle"
    started_at: float | None = None
    finished_at: float | None = None
    schema_total: int = 0
    schema_done: int = 0
    execute_start: int = 0
    error: str | None = None
    _lock: threading.Lock = field(default_factory=threading.Lock)

    def on_network_request(self) -> None:
        with self._lock:
            self.execute_count += 1

    def reset(self) -> None:
        with self._lock:
            self.state = "idle"
            self.started_at = None
            self.finished_at = None
            self.schema_total = 0
            self.schema_done = 0
            self.execute_start = self.execute_count
            self.error = None

    def start(self) -> None:
        with self._lock:
            self.state = "running"
            self.started_at = time.time()
            self.finished_at = None
            self.schema_total = 0
            self.schema_done = 0
            self.execute_start = self.execute_count
            self.error = None

    def set_total(self, total: int) -> None:
        with self._lock:
            self.schema_total = total

    def step_done(self) -> None:
        with self._lock:
            self.schema_done += 1

    def finish_done(self) -> None:
        with self._lock:
            self.state = "done"
            self.finished_at = time.time()

    def finish_failed(self, error: str) -> None:
        with self._lock:
            self.state = "failed"
            self.finished_at = time.time()
            self.error = error

    def snapshot(self, discovered_paths: int) -> PrefetchStatus:
        with self._lock:
            return PrefetchStatus(
                state=self.state,
                started_at=self.started_at,
                finished_at=self.finished_at,
                discovered_paths=discovered_paths,
                schema_total=self.schema_total,
                schema_done=self.schema_done,
                network_requests=max(0, self.execute_count - self.execute_start),
                error=self.error,
            )
