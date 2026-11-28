import json
from pathlib import Path

import pytest
from aiohttp.test_utils import TestClient, TestServer

from tidepool_fleet.app import FleetServer, collect_sections
from tidepool_fleet.config import ConfigError, load_config, parse_config
from tidepool_fleet.crypto import open_envelope
from tidepool_fleet.httpserver import make_app

EXAMPLE = Path(__file__).resolve().parent.parent / "config.example.yaml"
KEY = "ab" * 32


def test_example_config_loads():
    cfg = load_config(EXAMPLE)
    assert cfg.http.port == 8787
    assert cfg.glucose.source == "nightscout"
    assert cfg.ble.max_connections == 6
    assert cfg.tz_iana == "America/New_York"


def test_env_values(monkeypatch):
    monkeypatch.setenv("FLEET_KEY", KEY)
    monkeypatch.setenv("PW", "secret")
    cfg = parse_config({"glucose": {"source": "none"}, "calendar": {"enabled": True, "url": "http://x/", "password": "env:PW"}})
    assert cfg.fleet_key == bytes.fromhex(KEY)
    assert cfg.calendar.password == "secret"


def test_config_errors(monkeypatch):
    monkeypatch.delenv("FLEET_KEY", raising=False)
    with pytest.raises(ConfigError, match="fleet_key"):
        parse_config({})
    with pytest.raises(ConfigError, match="unknown"):
        parse_config({"fleet_key": KEY, "glucose": {"source": "none"}, "weather": {"latitude": 1}})
    with pytest.raises(ConfigError, match="nightscout.url"):
        parse_config({"fleet_key": KEY})


async def test_http_endpoints(tmp_path, monkeypatch):
    monkeypatch.delenv("FLEET_STATE_FILE", raising=False)
    cfg = parse_config({"fleet_key": KEY, "glucose": {"source": "none"}, "state_file": str(tmp_path / "s.json"),
                        "timezone": {"posix": "UTC0", "iana": "UTC"}})
    server = FleetServer(cfg)
    client = TestClient(TestServer(make_app(server)))
    await client.start_server()
    try:
        resp = await client.get("/api/snapshot.bin")
        assert resp.status == 503  # nothing built yet
        server.rebuild(force=True)
        resp = await client.get("/api/snapshot.bin")
        assert resp.status == 200 and resp.content_type == "application/octet-stream"
        plain = json.loads(open_envelope(cfg.fleet_key, await resp.read()))
        assert plain["v"] == 1 and plain["tz"] == "UTC0"
        health = await (await client.get("/api/health")).json()
        assert health["ok"] is True and health["seq"] == plain["seq"]
        assert health["displays"] == [] and "ble" in health
        page = await (await client.get("/")).text()
        assert "Tidepool fleet" in page and str(plain["seq"]) in page
    finally:
        await client.close()


def test_stale_sections_dropped():
    class Fake:
        def __init__(self, name, interval, data, updated):
            from tidepool_fleet.sources.base import SourceState
            self.name, self.interval = name, interval
            self.state = SourceState(name, data=data, updated=updated)

    now = 10_000_000.0
    srcs = [Fake("weather", 900, {"t": 1}, now - 100), Fake("glucose", 60, {"sgv": []}, now - 3600),
            Fake("calendar", 120, {"cal": [1], "todo": [2]}, now)]
    assert collect_sections(srcs, now=now) == {"w": {"t": 1}, "cal": [1], "todo": [2]}
