"""Firmware library for the Tab5's USB flasher.

Drop firmware into the firmware folder (``FLEET_FIRMWARE_DIR``, default
``firmware/`` next to config.yaml) and the Tab5 lists it on its USB page:

* **esp-web-tools manifests** (``*.json``), the format ESPHome, WLED,
  Tasmota and many others publish::

      {"name": "Kitchen sensor", "version": "1.2",
       "builds": [{"chipFamily": "ESP32-S3",
                   "parts": [{"path": "kitchen.factory.bin", "offset": 0}]}]}

  Part paths are relative to the manifest.

* **Loose merged images** (``*.bin`` not used by any manifest). These are
  flashed at offset 0 to any chip, so use a merged/factory image here
  (PlatformIO writes ``firmware.factory.bin``; ``esptool merge-bin`` makes one).

``GET /api/firmware`` returns::

    {"items": [{"name": ..., "version": ..., "builds": [
        {"chip": "ESP32-S3", "parts": [{"url": "/firmware/x.bin", "offset": 0, "size": 123}]}]}]}

``chip`` is "" for "any chip".
"""
from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

MAX_ITEMS = 24


def firmware_dir(config_dir: Path) -> Path:
    env = os.environ.get("FLEET_FIRMWARE_DIR")
    return Path(env) if env else config_dir / "firmware"


def _inside(root: Path, p: Path) -> bool:
    try:
        p.resolve().relative_to(root.resolve())
        return True
    except ValueError:
        return False


def _url(root: Path, p: Path) -> str:
    return "/firmware/" + p.resolve().relative_to(root.resolve()).as_posix()


def list_firmware(root: Path) -> dict[str, Any]:
    """Scan the firmware folder. Never raises on bad files; they're skipped."""
    items: list[dict[str, Any]] = []
    used: set[Path] = set()
    if not root.is_dir():
        return {"items": []}

    for mf in sorted(root.rglob("*.json")):
        try:
            data = json.loads(mf.read_text())
            builds = []
            for b in data.get("builds", []):
                parts = []
                for part in b.get("parts", []):
                    p = (mf.parent / str(part["path"])).resolve()
                    if not p.is_file() or not _inside(root, p):
                        raise ValueError(f"missing part {part['path']}")
                    used.add(p)
                    parts.append({"url": _url(root, p), "offset": int(part.get("offset", 0)), "size": p.stat().st_size})
                if parts:
                    builds.append({"chip": str(b.get("chipFamily", "")), "parts": parts})
            if builds:
                items.append({"name": str(data.get("name") or mf.stem), "version": str(data.get("version", "")),
                              "builds": builds})
        except (ValueError, KeyError, TypeError, OSError):
            continue

    for bin_ in sorted(root.rglob("*.bin")):
        p = bin_.resolve()
        if p in used or not _inside(root, p):
            continue
        items.append({"name": bin_.stem, "version": "",
                      "builds": [{"chip": "", "parts": [{"url": _url(root, p), "offset": 0, "size": p.stat().st_size}]}]})
    return {"items": items[:MAX_ITEMS]}
