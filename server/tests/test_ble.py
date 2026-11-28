"""BLE logic with a fake client (a live BLE test isn't possible here)."""

import asyncio
import json
from types import SimpleNamespace

import pytest

import tidepool_fleet.ble as ble
from tidepool_fleet.config import BleConfig
from tidepool_fleet.crypto import open_envelope, parse_key
from tidepool_fleet.protocol import SERVICE_UUID, SNAPSHOT_CHAR_UUID, STATUS_CHAR_UUID
from tidepool_fleet.snapshot import SnapshotBuilder

from test_crypto import Reassembler

KEY = parse_key("cd" * 32)


class FakeClient:
    def __init__(self, status_seq: int) -> None:
        self.writes: list[tuple[str, bytes, bool]] = []
        self.status_seq = status_seq

    async def write_gatt_char(self, uuid, data, response=None):
        self.writes.append((uuid, bytes(data), response))

    async def read_gatt_char(self, uuid):
        assert uuid == STATUS_CHAR_UUID
        return json.dumps({"host": "tidepool-pocket", "role": "pocket", "bat": 82, "seq": self.status_seq, "wifi": False}).encode()


async def test_push_writes_chunks_with_response_and_reads_status():
    builder = SnapshotBuilder(KEY)
    snap = builder.build({"w": {"t": 1, "desc": "x" * 40}, "todo": [{"t": "a" * 60, "due": 0, "pri": 0}] * 8}, ota=0)
    pusher = ble.BlePusher(BleConfig(), lambda: snap, 60)
    rec = ble.DisplayRecord(address="AA:BB")
    link = ble.DisplayLink(pusher, object(), rec)
    client = FakeClient(status_seq=snap.seq)
    await link._push(client, snap, mtu=100)

    assert all(uuid == SNAPSHOT_CHAR_UUID and resp is True for uuid, _, resp in client.writes)
    assert all(len(d) <= 100 - 3 for _, d, _ in client.writes)
    r = Reassembler()
    out = None
    for _, d, _ in client.writes:
        out = r.feed(d)
    assert json.loads(open_envelope(KEY, out)) == snap.data
    assert rec.accepted is True and rec.last_write_seq == snap.seq and rec.status["bat"] == 82
    assert rec.name == "TP-tidepool-pocket"


async def test_status_seq_mismatch_is_recorded():
    snap = SnapshotBuilder(KEY).build({}, ota=0)
    rec = ble.DisplayRecord(address="AA:BB")
    link = ble.DisplayLink(ble.BlePusher(BleConfig(), lambda: snap, 60), object(), rec)
    await link._push(FakeClient(status_seq=1), snap, mtu=247)
    assert rec.accepted is False


async def test_scan_respects_max_connections(monkeypatch):
    started: list[str] = []

    async def fake_run(self):
        started.append(self.record.address)
        await asyncio.sleep(3600)

    monkeypatch.setattr(ble.DisplayLink, "run", fake_run)
    pusher = ble.BlePusher(BleConfig(max_connections=2), lambda: None, 60)
    adv = SimpleNamespace(service_uuids=[SERVICE_UUID], local_name="TP-x", rssi=-50)
    other = SimpleNamespace(service_uuids=["0000180f-0000-1000-8000-00805f9b34fb"], local_name="Mouse", rssi=-40)
    found = {f"AA:{i}": (SimpleNamespace(name="TP-x", address=f"AA:{i}"), adv) for i in range(4)}
    found["BB:0"] = (SimpleNamespace(name="Mouse", address="BB:0"), other)
    pusher._handle_scan(found)
    await asyncio.sleep(0)
    assert len(started) == 2
    assert "BB:0" not in pusher.displays
    assert pusher.displays["AA:3"].last_error == "max_connections reached"
    pusher._handle_scan(found)  # rescanning doesn't duplicate links
    await asyncio.sleep(0)
    assert len(started) == 2
    await pusher.stop()


async def test_no_adapter_does_not_crash(monkeypatch):
    import bleak

    async def boom(*a, **k):
        raise FileNotFoundError("no D-Bus")

    monkeypatch.setattr(bleak.BleakScanner, "discover", staticmethod(boom))
    monkeypatch.setattr(ble, "UNAVAILABLE_RETRY", 0.01)
    pusher = ble.BlePusher(BleConfig(), lambda: None, 60)
    task = asyncio.create_task(pusher.run())
    await asyncio.sleep(0.05)
    assert not task.done()
    assert pusher.available is False and "no D-Bus" in pusher.error
    task.cancel()
    with pytest.raises(asyncio.CancelledError):
        await task


async def test_disabled():
    pusher = ble.BlePusher(BleConfig(enabled=False), lambda: None, 60)
    await pusher.run()
    assert pusher.health()["available"] is False
