"""Nightscout glucose source (entries + optional devicestatus IOB/COB)."""

from __future__ import annotations

import time
from datetime import datetime
from typing import Any

import aiohttp

from ..config import GlucoseConfig
from ..protocol import DIRECTIONS, MAX_SGV
from .base import Source

DAY = 24 * 3600
#: IOB/COB older than this is not shown (it would be misleading).
DEVICESTATUS_MAX_AGE = 30 * 60


def normalize_direction(value: Any) -> str:
    """Map a Nightscout direction to one of the protocol names, else ``NONE``."""
    if isinstance(value, str) and value in DIRECTIONS:
        return value
    return "NONE"


def parse_entries(
    entries: list[dict[str, Any]], low: int, high: int, now: float | None = None
) -> dict[str, Any]:
    """Turn ``/api/v1/entries/sgv.json`` output into the ``g`` section (minus iob/cob).

    - sgv: newest first, up to 40 ``[unix_seconds, mg/dL]`` pairs
    - dir: direction of the newest reading
    - tir: percent of readings in [low, high] over the 24 h before ``now``
    """
    now = time.time() if now is None else now
    readings: dict[int, tuple[int, str]] = {}
    for e in entries:
        if not isinstance(e, dict):
            continue
        if e.get("type", "sgv") != "sgv":
            continue
        sgv, date = e.get("sgv"), e.get("date")
        if not isinstance(sgv, (int, float)) or not isinstance(date, (int, float)):
            continue
        if sgv < 20 or sgv > 600:  # sensor errors / calibration markers
            continue
        ts = int(date // 1000)
        readings.setdefault(ts, (int(round(sgv)), str(e.get("direction") or "")))
    ordered = sorted(readings.items(), key=lambda kv: kv[0], reverse=True)

    out: dict[str, Any] = {"src": "nightscout", "units": "mgdl", "low": low, "high": high}
    out["sgv"] = [[ts, v] for ts, (v, _) in ordered[:MAX_SGV]]
    out["dir"] = normalize_direction(ordered[0][1][1]) if ordered else "NONE"
    day = [v for ts, (v, _) in ordered if now - DAY <= ts <= now + 300]
    if day:
        out["tir"] = round(100 * sum(1 for v in day if low <= v <= high) / len(day))
    return out


def _num(value: Any) -> float | None:
    if isinstance(value, bool):
        return None
    if isinstance(value, (int, float)):
        return float(value)
    if isinstance(value, str):
        try:
            return float(value)
        except ValueError:
            return None
    return None


def _dig(obj: Any, *path: str) -> Any:
    for key in path:
        if isinstance(obj, list):
            obj = obj[0] if obj else None
        if not isinstance(obj, dict):
            return None
        obj = obj.get(key)
    return obj


def parse_devicestatus(
    statuses: list[dict[str, Any]], now: float | None = None
) -> tuple[float | None, float | None]:
    """Extract (iob, cob) from the newest devicestatus, for Loop, AAPS/OpenAPS or pump-only uploads.

    Returns ``(None, None)`` for anything unrecognised or older than 30 minutes.
    """
    now = time.time() if now is None else now
    if not statuses or not isinstance(statuses[0], dict):
        return None, None
    ds = statuses[0]
    created = ds.get("created_at") or ds.get("mills")
    ts: float | None = None
    if isinstance(created, (int, float)):
        ts = created / 1000
    elif isinstance(created, str):
        try:
            ts = datetime.fromisoformat(created.replace("Z", "+00:00")).timestamp()
        except ValueError:
            ts = None
    if ts is not None and now - ts > DEVICESTATUS_MAX_AGE:
        return None, None

    iob = _num(_dig(ds, "loop", "iob", "iob"))
    cob = _num(_dig(ds, "loop", "cob", "cob"))
    if iob is None:
        iob = _num(_dig(ds, "openaps", "iob", "iob"))
    if cob is None:
        cob = _num(_dig(ds, "openaps", "suggested", "COB"))
    if cob is None:
        cob = _num(_dig(ds, "openaps", "enacted", "COB"))
    if iob is None:
        iob = _num(_dig(ds, "pump", "iob", "iob"))
    if iob is None:
        iob = _num(_dig(ds, "pump", "iob", "bolusiob"))
    return (
        None if iob is None else round(iob, 2),
        None if cob is None else round(cob),
    )


class NightscoutSource(Source):
    name = "glucose"

    def __init__(self, cfg: GlucoseConfig, session: aiohttp.ClientSession) -> None:
        super().__init__()
        self.cfg = cfg
        self.session = session
        self.interval = cfg.interval

    async def _get(self, path: str, params: dict[str, str]) -> Any:
        ns = self.cfg.nightscout
        if ns.token:
            params = {**params, "token": ns.token}
        async with self.session.get(
            f"{ns.url}{path}", params=params, headers={"Accept": "application/json"}
        ) as resp:
            if resp.status in (401, 403):
                raise RuntimeError(f"Nightscout refused the token (HTTP {resp.status})")
            resp.raise_for_status()
            return await resp.json(content_type=None)

    async def fetch(self) -> dict[str, Any]:
        entries = await self._get("/api/v1/entries/sgv.json", {"count": "288"})
        if not isinstance(entries, list):
            raise RuntimeError("unexpected entries response")
        g = parse_entries(entries, self.cfg.low, self.cfg.high)
        try:
            statuses = await self._get("/api/v1/devicestatus.json", {"count": "1"})
            iob, cob = parse_devicestatus(statuses if isinstance(statuses, list) else [])
        except Exception:  # noqa: BLE001 - IOB/COB are optional
            iob, cob = None, None
        if iob is not None:
            g["iob"] = iob
        if cob is not None:
            g["cob"] = cob
        return g
