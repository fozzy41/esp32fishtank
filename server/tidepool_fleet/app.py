"""The running server: sources -> snapshot builder -> HTTP + BLE."""

from __future__ import annotations

import asyncio
import contextlib
import logging
import signal
import time
from typing import Any

import aiohttp

from . import __version__
from .ble import BlePusher
from .config import Config
from .snapshot import Snapshot, SnapshotBuilder
from .sources import Source, build_sources
from .state import StateWatcher, ota_value

log = logging.getLogger(__name__)

#: Seconds to wait after a source update before rebuilding, to coalesce updates.
DEBOUNCE = 1.0
STATE_POLL = 2.0
USER_AGENT = f"tidepool-fleet/{__version__}"


def max_age(source: Source) -> float:
    """Last good data older than this is left out of the snapshot."""
    return max(600.0, 10 * source.interval)


def collect_sections(sources: list[Source], now: float | None = None) -> dict[str, Any]:
    """Map source states to snapshot sections, dropping data that has gone stale."""
    now = time.time() if now is None else now
    sections: dict[str, Any] = {}
    for src in sources:
        st = src.state
        if st.data is None or now - st.updated > max_age(src):
            continue
        if src.name == "glucose":
            sections["g"] = st.data
        elif src.name == "weather":
            sections["w"] = st.data
        elif src.name == "lab":
            sections["lab"] = st.data
        elif src.name == "calendar":
            sections["cal"] = st.data.get("cal", [])
            sections["todo"] = st.data.get("todo", [])
    return sections


class FleetServer:
    def __init__(self, cfg: Config) -> None:
        self.cfg = cfg
        self.builder = SnapshotBuilder(cfg.fleet_key, cfg.tz_posix)
        self.watcher = StateWatcher(cfg.state_file)
        self.sources: list[Source] = []
        self.session: aiohttp.ClientSession | None = None
        self.pusher = BlePusher(cfg.ble, self.current, cfg.push_interval)
        self.started = time.time()
        self._dirty = asyncio.Event()
        self._last_content: dict[str, Any] | None = None
        self._last_built = 0.0

    def current(self) -> Snapshot | None:
        return self.builder.current

    def mark_dirty(self) -> None:
        self._dirty.set()

    def rebuild(self, force: bool = False) -> Snapshot | None:
        """Build a new snapshot if content changed (or ``force``); return it if built."""
        sections = collect_sections(self.sources)
        ota = ota_value(self.watcher.state)
        content = self.builder.preview(sections, ota)
        if not force and content == self._last_content:
            return None
        snap = self.builder.build(sections, ota)
        self._last_content = self.builder.content(snap.data)
        self._last_built = time.monotonic()
        log.debug("snapshot seq %d (%d bytes JSON, %d bytes envelope)", snap.seq, len(snap.json), len(snap.envelope))
        self.pusher.notify()
        return snap

    def health(self) -> dict[str, Any]:
        now = time.time()
        snap = self.current()
        return {
            "ok": snap is not None,
            "version": __version__,
            "seq": snap.seq if snap else None,
            "ts": snap.ts if snap else None,
            "uptime": int(now - self.started),
            "ota": ota_value(self.watcher.state, now),
            "sources": {s.name: s.state.to_health(now) for s in self.sources},
            "ble": self.pusher.health(),
            "displays": [d.to_health() for d in self.pusher.displays.values()],
        }

    async def _build_loop(self) -> None:
        """Rebuild on source changes (debounced), and at least every push_interval."""
        while True:
            remaining = self.cfg.push_interval - (time.monotonic() - self._last_built)
            with contextlib.suppress(asyncio.TimeoutError):
                await asyncio.wait_for(self._dirty.wait(), timeout=max(0.1, remaining))
                await asyncio.sleep(DEBOUNCE)
            self._dirty.clear()
            self.rebuild(force=time.monotonic() - self._last_built >= self.cfg.push_interval)

    async def _state_loop(self) -> None:
        while True:
            await asyncio.sleep(STATE_POLL)
            if self.watcher.poll():
                log.info("state file changed; ota=%s", ota_value(self.watcher.state))
                self.rebuild(force=True)

    async def run(self) -> None:
        from .httpserver import start_http

        self.session = aiohttp.ClientSession(
            timeout=aiohttp.ClientTimeout(total=30), headers={"User-Agent": USER_AGENT}, trust_env=True
        )
        self.sources = build_sources(self.cfg, self.session)
        log.info("sources: %s", ", ".join(s.name for s in self.sources) or "none")
        # First round concurrently so the first snapshot has everything that works.
        await asyncio.gather(*(s.refresh() for s in self.sources))
        self.rebuild(force=True)

        runner = await start_http(self)
        tasks = [asyncio.create_task(s.run(self.mark_dirty), name=f"src-{s.name}") for s in self.sources]
        tasks += [
            asyncio.create_task(self._build_loop(), name="build"),
            asyncio.create_task(self._state_loop(), name="state"),
            asyncio.create_task(self.pusher.run(), name="ble"),
        ]
        stop = asyncio.Event()
        loop = asyncio.get_running_loop()
        for sig in (signal.SIGINT, signal.SIGTERM):
            with contextlib.suppress(NotImplementedError):
                loop.add_signal_handler(sig, stop.set)
        try:
            await stop.wait()
        finally:
            log.info("shutting down")
            for t in tasks:
                t.cancel()
            await self.pusher.stop()
            await asyncio.gather(*tasks, return_exceptions=True)
            await runner.cleanup()
            await self.session.close()


async def snapshot_once(cfg: Config) -> tuple[Snapshot, list[Source]]:
    """Refresh every source once and build one snapshot (for `fleet snapshot`)."""
    async with aiohttp.ClientSession(
        timeout=aiohttp.ClientTimeout(total=30), headers={"User-Agent": USER_AGENT}, trust_env=True
    ) as session:
        sources = build_sources(cfg, session)
        await asyncio.gather(*(s.refresh() for s in sources))
    builder = SnapshotBuilder(cfg.fleet_key, cfg.tz_posix)
    snap = builder.build(collect_sections(sources), ota_value(StateWatcher(cfg.state_file).state))
    return snap, sources
