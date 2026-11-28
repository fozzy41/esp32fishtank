"""Tiny persistent state shared between `fleet ota` and the running server.

The state file is JSON, e.g. ``{"ota_until": 1764352134}``. `fleet ota` writes
it atomically; the running server polls its mtime every couple of seconds and
pushes a fresh snapshot when it changes.
"""

from __future__ import annotations

import json
import os
import tempfile
import time
from pathlib import Path
from typing import Any


def read_state(path: Path) -> dict[str, Any]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def write_state(path: Path, data: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=".fleet-state-", dir=path.parent)
    with os.fdopen(fd, "w", encoding="utf-8") as fh:
        json.dump(data, fh)
    os.chmod(tmp, 0o644)
    os.replace(tmp, path)


def set_ota_window(path: Path, minutes: float, now: float | None = None) -> int:
    """Set (minutes > 0) or clear (minutes <= 0) the OTA window; return ota_until."""
    now = time.time() if now is None else now
    until = int(now + minutes * 60) if minutes > 0 else 0
    state = read_state(path)
    state["ota_until"] = until
    write_state(path, state)
    return until


def ota_value(state: dict[str, Any], now: float | None = None) -> int:
    """The snapshot's ``ota`` field: ota_until while it's in the future, else 0."""
    now = time.time() if now is None else now
    try:
        until = int(state.get("ota_until") or 0)
    except (TypeError, ValueError):
        return 0
    return until if until > now else 0


class StateWatcher:
    """Re-reads the state file when its mtime changes."""

    def __init__(self, path: Path) -> None:
        self.path = path
        self._mtime: float | None = None
        self.state: dict[str, Any] = {}
        self.poll()

    def poll(self) -> bool:
        """Return True if the file changed since the last poll."""
        try:
            mtime = self.path.stat().st_mtime
        except OSError:
            mtime = None
        if mtime == self._mtime:
            return False
        self._mtime = mtime
        self.state = read_state(self.path) if mtime is not None else {}
        return True
