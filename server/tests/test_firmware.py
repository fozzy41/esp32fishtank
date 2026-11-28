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


def _app(chip_id: int, n: int = 64) -> bytes:
    head = bytearray(b"\xff" * n)
    head[0] = 0xE9
    head[12:14] = chip_id.to_bytes(2, "little")
    return bytes(head)


def test_own_builds_platformio_and_idf(tmp_path, monkeypatch):
    import os
    import time

    from tidepool_fleet.firmware import list_firmware, resolve_build_file

    projects = tmp_path / "projects"
    # PlatformIO project with a merged factory image (ESP32-S3).
    env = projects / "stick-remote" / ".pio" / "build" / "m5stick-s3"
    env.mkdir(parents=True)
    (projects / "stick-remote" / "platformio.ini").write_text("[env:m5stick-s3]\n")
    (env / "firmware.bin").write_bytes(_app(9))
    (env / "firmware.factory.bin").write_bytes(b"\xe9" + b"\0" * 200)
    # PlatformIO project without a factory image (ESP32): three parts, bootloader at 0x1000.
    env2 = projects / "nested" / "controller" / ".pio" / "build" / "m5stick-c-plus2"
    env2.mkdir(parents=True)
    (projects / "nested" / "controller" / "platformio.ini").write_text("")
    for name, data in (("bootloader.bin", b"b"), ("partitions.bin", b"p"), ("firmware.bin", _app(0))):
        (env2 / name).write_bytes(data)
    # ESP-IDF project (ESP32-C3).
    idf = projects / "idf-thing" / "build"
    (idf / "bootloader").mkdir(parents=True)
    (idf / "bootloader" / "bootloader.bin").write_bytes(b"b")
    (idf / "app.bin").write_bytes(_app(5))
    (idf / "flasher_args.json").write_text(
        '{"flash_files": {"0x10000": "app.bin", "0x0": "bootloader/bootloader.bin"}, "extra_esptool_args": {"chip": "esp32c3"}}')
    # Make the controller the newest build.
    now = time.time()
    for f in env2.iterdir():
        os.utime(f, (now + 60, now + 60))

    monkeypatch.setenv("FLEET_BUILD_DIRS", str(projects))
    items = list_firmware(tmp_path / "no-firmware-folder")["items"]
    names = [i["name"] for i in items]
    assert names[0] == "controller · m5stick-c-plus2"
    assert set(names) == {"controller · m5stick-c-plus2", "stick-remote · m5stick-s3", "idf-thing"}
    by = {i["name"]: i["builds"][0] for i in items}
    ctrl = by["controller · m5stick-c-plus2"]
    assert ctrl["chip"] == "ESP32" and [p["offset"] for p in ctrl["parts"]] == [0x1000, 0x8000, 0x10000]
    assert by["stick-remote · m5stick-s3"]["chip"] == "ESP32-S3"
    assert [p["offset"] for p in by["stick-remote · m5stick-s3"]["parts"]] == [0]
    assert by["idf-thing"]["chip"] == "ESP32-C3" and [p["offset"] for p in by["idf-thing"]["parts"]] == [0, 0x10000]
    # URLs carry no paths and resolve back to the right files.
    url = by["stick-remote · m5stick-s3"]["parts"][0]["url"]
    assert str(projects) not in url and url.startswith("/firmware/builds/")
    assert resolve_build_file(url.removeprefix("/firmware/builds/"), [projects]) == (env / "firmware.factory.bin").resolve()
    assert resolve_build_file("0000000000.bin", [projects]) is None
