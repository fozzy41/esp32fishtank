import json

from tidepool_fleet.firmware import list_firmware


def test_manifest_and_loose_bins(tmp_path):
    (tmp_path / "kitchen").mkdir()
    (tmp_path / "kitchen" / "fw.bin").write_bytes(b"\xe9" + b"\0" * 99)
    (tmp_path / "kitchen" / "manifest.json").write_text(json.dumps({
        "name": "Kitchen", "version": "1.2",
        "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": "fw.bin", "offset": 0}]}]}))
    (tmp_path / "blink.bin").write_bytes(b"\xe9" * 8)
    (tmp_path / "broken.json").write_text("{nope")
    (tmp_path / "missing.json").write_text(json.dumps({"builds": [{"parts": [{"path": "gone.bin", "offset": 0}]}]}))
    items = list_firmware(tmp_path)["items"]
    names = [i["name"] for i in items]
    assert names == ["Kitchen", "blink"]          # manifest parts aren't listed again as loose bins
    k = items[0]["builds"][0]
    assert k["chip"] == "ESP32-S3" and k["parts"] == [{"url": "/firmware/kitchen/fw.bin", "offset": 0, "size": 100}]
    assert items[1]["builds"][0]["chip"] == "" and items[1]["builds"][0]["parts"][0]["size"] == 8


def test_parts_outside_root_are_rejected(tmp_path):
    root = tmp_path / "fw"
    root.mkdir()
    (tmp_path / "secret.bin").write_bytes(b"x")
    (root / "evil.json").write_text(json.dumps({"builds": [{"parts": [{"path": "../secret.bin", "offset": 0}]}]}))
    assert list_firmware(root)["items"] == []


def test_missing_dir(tmp_path):
    assert list_firmware(tmp_path / "nope") == {"items": []}


async def test_firmware_http(tmp_path, monkeypatch):
    from aiohttp.test_utils import TestClient, TestServer

    from tidepool_fleet.app import FleetServer
    from tidepool_fleet.config import parse_config
    from tidepool_fleet.httpserver import make_app

    fw = tmp_path / "fw"
    fw.mkdir()
    (fw / "blink.bin").write_bytes(b"\xe9abc")
    (fw / "notes.txt").write_text("hi")
    (tmp_path / "outside.bin").write_bytes(b"secret")
    monkeypatch.setenv("FLEET_FIRMWARE_DIR", str(fw))
    monkeypatch.delenv("FLEET_STATE_FILE", raising=False)
    cfg = parse_config({"fleet_key": "ab" * 32, "glucose": {"source": "none"}, "state_file": str(tmp_path / "s.json")})
    client = TestClient(TestServer(make_app(FleetServer(cfg))))
    await client.start_server()
    try:
        items = (await (await client.get("/api/firmware")).json())["items"]
        assert [i["name"] for i in items] == ["blink"]
        resp = await client.get(items[0]["builds"][0]["parts"][0]["url"])
        assert resp.status == 200 and await resp.read() == b"\xe9abc"
        assert (await client.get("/firmware/notes.txt")).status == 404
        assert (await client.get("/firmware/..%2Foutside.bin")).status == 404
        assert (await client.get("/firmware/../outside.bin")).status == 404
    finally:
        await client.close()
