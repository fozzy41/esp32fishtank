"""LibreLinkUp glucose source.

UNOFFICIAL AND BEST-EFFORT. Abbott publishes no API for LibreLinkUp; this
follows the flow commonly used by community projects (login, connections,
graph). Abbott can change or block it at any time, and may require a newer
``version`` header. Nightscout is the recommended source.

You need a LibreLinkUp *follower* account: in the Libre 3 app, share with a
LibreLinkUp user, accept the invite in the LibreLinkUp app, then put that
follower's email/password here.
"""

from __future__ import annotations

import hashlib
import time
from datetime import datetime, UTC
from typing import Any

import aiohttp

from ..config import GlucoseConfig
from ..protocol import MAX_SGV
from .base import Source

#: LibreLinkUp TrendArrow (1-5) to Nightscout direction names.
TREND_ARROWS: dict[int, str] = {
    1: "SingleDown",
    2: "FortyFiveDown",
    3: "Flat",
    4: "FortyFiveUp",
    5: "SingleUp",
}

DAY = 24 * 3600


def base_url(region: str) -> str:
    region = (region or "").strip().lower()
    if region in ("", "global", "www"):
        return "https://api.libreview.io"
    return f"https://api-{region}.libreview.io"


def trend_to_direction(arrow: Any) -> str:
    return TREND_ARROWS.get(arrow, "NONE") if isinstance(arrow, int) else "NONE"


def parse_llu_timestamp(value: str) -> int:
    """Parse ``FactoryTimestamp`` ("11/28/2026 8:40:12 PM", UTC) to unix seconds."""
    dt = datetime.strptime(value.strip(), "%m/%d/%Y %I:%M:%S %p").replace(tzinfo=UTC)
    return int(dt.timestamp())


def _reading(m: dict[str, Any]) -> tuple[int, int] | None:
    value = m.get("ValueInMgPerDl", m.get("Value"))
    stamp = m.get("FactoryTimestamp") or m.get("Timestamp")
    if not isinstance(value, (int, float)) or not isinstance(stamp, str):
        return None
    try:
        return parse_llu_timestamp(stamp), int(round(value))
    except ValueError:
        return None


def parse_graph(data: dict[str, Any], low: int, high: int, now: float | None = None) -> dict[str, Any]:
    """Turn the ``/llu/connections/{id}/graph`` ``data`` object into the ``g`` section.

    graphData usually covers ~12 h, so ``tir`` is computed over what is available
    within the last 24 h.
    """
    now = time.time() if now is None else now
    points: dict[int, int] = {}
    for m in data.get("graphData") or []:
        if isinstance(m, dict) and (r := _reading(m)):
            points[r[0]] = r[1]
    current = (data.get("connection") or {}).get("glucoseMeasurement") or {}
    direction = "NONE"
    if isinstance(current, dict) and (r := _reading(current)):
        points[r[0]] = r[1]
        direction = trend_to_direction(current.get("TrendArrow"))
    ordered = sorted(points.items(), reverse=True)
    out: dict[str, Any] = {
        "src": "librelinkup",
        "units": "mgdl",
        "sgv": [[ts, v] for ts, v in ordered[:MAX_SGV]],
        "dir": direction,
        "low": low,
        "high": high,
    }
    day = [v for ts, v in ordered if now - DAY <= ts]
    if day:
        out["tir"] = round(100 * sum(1 for v in day if low <= v <= high) / len(day))
    return out


class LibreLinkUpSource(Source):
    name = "glucose"

    def __init__(self, cfg: GlucoseConfig, session: aiohttp.ClientSession) -> None:
        super().__init__()
        self.cfg = cfg
        self.session = session
        self.interval = cfg.interval
        self._base = base_url(cfg.librelinkup.region)
        self._token: str | None = None
        self._token_expires = 0.0
        self._account_id = ""
        self._patient_id = cfg.librelinkup.patient_id

    def _headers(self) -> dict[str, str]:
        h = {
            "product": "llu.android",
            "version": self.cfg.librelinkup.version,
            "Accept": "application/json",
            "Content-Type": "application/json",
            "Cache-Control": "no-cache",
        }
        if self._token:
            h["Authorization"] = f"Bearer {self._token}"
            h["Account-Id"] = self._account_id
        return h

    async def _login(self) -> None:
        llu = self.cfg.librelinkup
        self._token = None
        for _ in range(3):  # follow at most a couple of region redirects
            async with self.session.post(
                f"{self._base}/llu/auth/login",
                json={"email": llu.email, "password": llu.password},
                headers=self._headers(),
            ) as resp:
                body = await resp.json(content_type=None)
            data = body.get("data") or {}
            if data.get("redirect") and data.get("region"):
                self._base = base_url(str(data["region"]))
                continue
            status = body.get("status")
            if status == 4:
                step = (data.get("step") or {}).get("type", "terms")
                raise RuntimeError(
                    f"LibreLinkUp wants you to accept '{step}' in the LibreLinkUp app first"
                )
            if status != 0 or "authTicket" not in data:
                err = (body.get("error") or {}).get("message") or f"status {status}"
                raise RuntimeError(f"LibreLinkUp login failed: {err}")
            ticket = data["authTicket"]
            self._token = ticket["token"]
            self._token_expires = float(ticket.get("expires") or (time.time() + 3600))
            user_id = str((data.get("user") or {}).get("id", ""))
            self._account_id = hashlib.sha256(user_id.encode()).hexdigest()
            return
        raise RuntimeError("LibreLinkUp login: too many region redirects")

    async def _get(self, path: str) -> dict[str, Any]:
        async with self.session.get(f"{self._base}{path}", headers=self._headers()) as resp:
            if resp.status == 401:
                self._token = None
                raise RuntimeError("LibreLinkUp session expired")
            if resp.status == 429:
                raise RuntimeError("LibreLinkUp rate limit (HTTP 429)")
            resp.raise_for_status()
            body = await resp.json(content_type=None)
        if body.get("status") not in (0, None):
            raise RuntimeError(f"LibreLinkUp error status {body.get('status')}")
        return body

    async def fetch(self) -> dict[str, Any]:
        if not self._token or time.time() > self._token_expires - 300:
            await self._login()
        if not self._patient_id:
            conns = (await self._get("/llu/connections")).get("data") or []
            if not conns:
                raise RuntimeError("LibreLinkUp account follows nobody (no connections)")
            self._patient_id = str(conns[0]["patientId"])
        graph = await self._get(f"/llu/connections/{self._patient_id}/graph")
        return parse_graph(graph.get("data") or {}, self.cfg.low, self.cfg.high)
