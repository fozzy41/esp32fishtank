"""Shared machinery for data sources.

Each source runs in its own task on its own interval. A failure is recorded
(error string + time) and the last good data is kept, so one broken source
never blocks or erases the others.
"""

from __future__ import annotations

import asyncio
import logging
import time
from abc import ABC, abstractmethod
from dataclasses import dataclass
from typing import Any
from collections.abc import Callable

log = logging.getLogger(__name__)


@dataclass
class SourceState:
    """Last known result of one source, as shown in /api/health."""

    name: str
    data: Any = None
    updated: float = 0.0  # unix time of last success
    attempted: float = 0.0  # unix time of last attempt
    error: str | None = None
    failures: int = 0

    def age(self, now: float | None = None) -> float | None:
        if not self.updated:
            return None
        return (now or time.time()) - self.updated

    def to_health(self, now: float | None = None) -> dict[str, Any]:
        age = self.age(now)
        return {
            "ok": self.error is None and self.updated > 0,
            "age": None if age is None else round(age),
            "updated": int(self.updated) or None,
            "error": self.error,
            "failures": self.failures,
        }


class Source(ABC):
    """A periodically refreshed data source. Subclasses implement :meth:`fetch`."""

    #: name used for the snapshot section bookkeeping and /api/health
    name: str = "source"
    #: refresh interval in seconds
    interval: float = 60.0
    #: max seconds one fetch may take
    timeout: float = 45.0

    def __init__(self) -> None:
        self.state = SourceState(self.name)

    @abstractmethod
    async def fetch(self) -> Any:
        """Return fresh data (a JSON-ready dict or list) or raise."""

    async def refresh(self) -> bool:
        """Fetch once and record the outcome. Never raises (except cancellation)."""
        self.state.attempted = time.time()
        try:
            data = await asyncio.wait_for(self.fetch(), timeout=self.timeout)
        except asyncio.CancelledError:
            raise
        except Exception as exc:  # noqa: BLE001 - every failure is recorded, not raised
            msg = str(exc) or type(exc).__name__
            self.state.error = f"{type(exc).__name__}: {msg}"[:300]
            self.state.failures += 1
            log.warning("%s: refresh failed: %s", self.name, self.state.error)
            return False
        self.state.data = data
        self.state.updated = time.time()
        self.state.error = None
        self.state.failures = 0
        log.debug("%s: refreshed", self.name)
        return True

    async def run(self, on_update: Callable[[], None]) -> None:
        """Refresh forever on :attr:`interval`, calling ``on_update`` after each success.

        Failures are retried sooner (at most every 30 s), never in a tight loop.
        A refresh that already happened (e.g. at startup) counts.
        """
        while True:
            period = self.interval if self.state.error is None else min(self.interval, 30.0)
            delay = period - (time.time() - self.state.attempted)
            if delay > 0:
                await asyncio.sleep(delay)
            if await self.refresh():
                on_update()
