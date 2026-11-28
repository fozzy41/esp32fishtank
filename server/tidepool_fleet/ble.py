"""BLE central: finds Tidepool displays and pushes each new snapshot to them.

One scanner loop discovers peripherals advertising the Tidepool service. Each
display gets its own :class:`DisplayLink` task that connects, stays connected,
writes every new envelope (chunked to the MTU, write *with* response), then
reads the Status characteristic. Links reconnect with exponential backoff and
give up after a few failures, after which the scanner rediscovers them.

If Bluetooth is unavailable (no adapter, no bluetoothd, no D-Bus), the pusher
logs it, reports it in /api/health and retries every few minutes; the rest of
the server (HTTP) keeps running.
"""

from __future__ import annotations

import asyncio
import json
import logging
import time
from dataclasses import asdict, dataclass, field
from typing import Any
from collections.abc import Callable

from .config import BleConfig
from .crypto import make_chunks
from .protocol import SERVICE_UUID, SNAPSHOT_CHAR_UUID, STATUS_CHAR_UUID
from .snapshot import Snapshot

log = logging.getLogger(__name__)

UNAVAILABLE_RETRY = 300.0
MAX_LINK_FAILURES = 5


@dataclass
class DisplayRecord:
    """What we know about one display, for /api/health."""

    address: str
    name: str = ""
    rssi: int | None = None
    connected: bool = False
    mtu: int | None = None
    first_seen: float = field(default_factory=time.time)
    last_seen: float = field(default_factory=time.time)
    last_write: float | None = None
    last_write_seq: int | None = None
    accepted: bool | None = None  # did the Status seq match what we wrote?
    status: dict[str, Any] | None = None
    last_error: str | None = None
    writes: int = 0
    failures: int = 0

    def to_health(self) -> dict[str, Any]:
        d = asdict(self)
        for k in ("first_seen", "last_seen", "last_write"):
            if d[k] is not None:
                d[k] = int(d[k])
        return d


class DisplayLink:
    """Keeps one display connected and up to date."""

    def __init__(self, pusher: BlePusher, device: Any, record: DisplayRecord) -> None:
        self.pusher = pusher
        self.device = device
        self.record = record
        self.wake = asyncio.Event()
        self._was_connected = False
        self.wake.set()  # push the current snapshot as soon as we connect

    async def run(self) -> None:
        failures = 0
        while failures < MAX_LINK_FAILURES:
            self._was_connected = False
            try:
                await self._session()  # returns only by raising
            except asyncio.CancelledError:
                raise
            except Exception as exc:  # noqa: BLE001 - recorded and retried
                # A session that got connected resets the count: only
                # back-to-back failures to connect make us give up.
                failures = 1 if self._was_connected else failures + 1
                self.record.failures += 1
                self.record.last_error = f"{type(exc).__name__}: {exc}"[:200]
                log.info("BLE %s: %s", self.record.name or self.record.address, self.record.last_error)
            finally:
                self.record.connected = False
            await asyncio.sleep(min(60.0, 2.0 ** failures))
        log.info("BLE %s: giving up for now; the scanner will find it again", self.record.address)

    async def _session(self) -> None:
        from bleak import BleakClient

        cfg = self.pusher.cfg
        disconnected = asyncio.Event()
        loop = asyncio.get_running_loop()

        def on_disconnect(_client: Any) -> None:
            loop.call_soon_threadsafe(disconnected.set)

        async with BleakClient(
            self.device,
            disconnected_callback=on_disconnect,
            timeout=20.0,
            bluez={"adapter": cfg.adapter},
        ) as client:
            mtu = await self._negotiated_mtu(client)
            self.record.connected, self.record.mtu, self.record.last_error = True, mtu, None
            self._was_connected = True
            log.info("BLE %s connected (MTU %d)", self.record.name or self.record.address, mtu)
            self.wake.set()
            while not disconnected.is_set():
                snap = self.pusher.get_snapshot()
                if snap is not None and snap.seq != self.record.last_write_seq:
                    await self._push(client, snap, mtu)
                self.wake.clear()
                waiters = [asyncio.ensure_future(self.wake.wait()), asyncio.ensure_future(disconnected.wait())]
                try:
                    await asyncio.wait(waiters, timeout=self.pusher.push_interval, return_when=asyncio.FIRST_COMPLETED)
                finally:
                    for w in waiters:
                        w.cancel()
            raise ConnectionError("disconnected")

    async def _negotiated_mtu(self, client: Any) -> int:
        """Best-effort MTU. BlueZ only reports it after AcquireWrite/AcquireNotify."""
        backend = getattr(client, "_backend", None)
        if backend is not None and hasattr(backend, "_acquire_mtu"):
            try:
                await backend._acquire_mtu()
            except Exception as exc:  # noqa: BLE001
                log.debug("MTU acquire failed: %s", exc)
        mtu = 23
        try:
            mtu = int(client.mtu_size)
        except Exception:  # noqa: BLE001
            pass
        try:
            char = client.services.get_characteristic(SNAPSHOT_CHAR_UUID)
            if char is not None:
                mtu = max(mtu, int(char.max_write_without_response_size) + 3)
        except Exception:  # noqa: BLE001
            pass
        return mtu

    async def _push(self, client: Any, snap: Snapshot, mtu: int) -> None:
        timeout = self.pusher.cfg.write_timeout
        chunks = make_chunks(snap.envelope, snap.message_id, mtu)
        started = time.monotonic()
        for chunk in chunks:
            await asyncio.wait_for(client.write_gatt_char(SNAPSHOT_CHAR_UUID, chunk, response=True), timeout)
        self.record.last_write, self.record.last_write_seq = time.time(), snap.seq
        self.record.writes += 1
        try:
            raw = await asyncio.wait_for(client.read_gatt_char(STATUS_CHAR_UUID), timeout)
            status = json.loads(bytes(raw).decode("utf-8"))
            if isinstance(status, dict):
                self.record.status = status
                self.record.accepted = status.get("seq") == snap.seq
                if status.get("host"):
                    self.record.name = self.record.name or f"TP-{status['host']}"
        except Exception as exc:  # noqa: BLE001 - status is advisory
            self.record.accepted = None
            log.debug("BLE %s: status read failed: %s", self.record.address, exc)
        log.info(
            "BLE %s: wrote seq %d in %d chunks (%.1fs), accepted=%s",
            self.record.name or self.record.address, snap.seq, len(chunks),
            time.monotonic() - started, self.record.accepted,
        )


class BlePusher:
    """Scans for displays and manages one :class:`DisplayLink` per display."""

    def __init__(self, cfg: BleConfig, get_snapshot: Callable[[], Snapshot | None], push_interval: float) -> None:
        self.cfg = cfg
        self.get_snapshot = get_snapshot
        self.push_interval = push_interval
        self.displays: dict[str, DisplayRecord] = {}
        self.links: dict[str, DisplayLink] = {}
        self._tasks: dict[str, asyncio.Task[None]] = {}
        self.available: bool | None = None
        self.error: str | None = None

    def notify(self) -> None:
        """A new snapshot is ready: wake every connected link."""
        for link in self.links.values():
            link.wake.set()

    def health(self) -> dict[str, Any]:
        return {"enabled": self.cfg.enabled, "available": self.available, "error": self.error,
                "connected": sum(1 for d in self.displays.values() if d.connected)}

    async def run(self) -> None:
        if not self.cfg.enabled:
            self.available = False
            self.error = "disabled in config"
            return
        try:
            from bleak import BleakScanner
        except Exception as exc:  # noqa: BLE001
            self.available, self.error = False, f"bleak not importable: {exc}"
            log.warning("BLE disabled: %s; HTTP only", self.error)
            return
        while True:
            try:
                found = await BleakScanner.discover(
                    timeout=self.cfg.scan_seconds,
                    return_adv=True,
                    service_uuids=[SERVICE_UUID],
                    bluez={"adapter": self.cfg.adapter},
                )
            except asyncio.CancelledError:
                raise
            except Exception as exc:  # noqa: BLE001 - no adapter, no bluetoothd, no D-Bus...
                if self.available is not False:
                    log.warning("Bluetooth unavailable (%s: %s); continuing with HTTP only, retrying every %d s",
                                type(exc).__name__, exc, UNAVAILABLE_RETRY)
                self.available = False
                self.error = (f"{type(exc).__name__}: {exc}"[:160]
                              + " (is bluetoothd running and the system D-Bus reachable?)")
                await asyncio.sleep(UNAVAILABLE_RETRY)
                continue
            if self.available is not True:
                log.info("Bluetooth adapter %s is up; scanning for displays", self.cfg.adapter)
            self.available, self.error = True, None
            self._handle_scan(found)
            await asyncio.sleep(self.cfg.scan_interval)

    def _handle_scan(self, found: dict[str, Any]) -> None:
        for address, (device, adv) in found.items():
            uuids = [u.lower() for u in (getattr(adv, "service_uuids", None) or [])]
            if SERVICE_UUID not in uuids:
                continue  # some backends ignore the scan filter
            rec = self.displays.get(address)
            if rec is None:
                rec = self.displays[address] = DisplayRecord(address=address)
                log.info("BLE found display %s (%s)", adv.local_name or device.name or "?", address)
            rec.name = adv.local_name or device.name or rec.name
            rec.rssi = getattr(adv, "rssi", None)
            rec.last_seen = time.time()
            task = self._tasks.get(address)
            if task is not None and not task.done():
                continue
            if sum(1 for t in self._tasks.values() if not t.done()) >= self.cfg.max_connections:
                rec.last_error = "max_connections reached"
                continue
            link = DisplayLink(self, device, rec)
            self.links[address] = link
            self._tasks[address] = asyncio.create_task(self._run_link(address, link))

    async def _run_link(self, address: str, link: DisplayLink) -> None:
        try:
            await link.run()
        finally:
            self.links.pop(address, None)

    async def stop(self) -> None:
        for t in self._tasks.values():
            t.cancel()
        await asyncio.gather(*self._tasks.values(), return_exceptions=True)
