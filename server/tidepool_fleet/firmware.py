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

**Your own builds** are picked up automatically too. Every folder listed in
``FLEET_BUILD_DIRS`` (colon-separated) is searched for compiled projects, newest
build first:

* PlatformIO: ``<project>/.pio/build/<env>/`` with ``firmware.factory.bin``
  (merged image at 0), or ``bootloader.bin`` + ``partitions.bin`` +
  ``firmware.bin``, or just ``firmware.bin`` at 0x10000 (app-only update).
* ESP-IDF: ``<project>/build/flasher_args.json`` (exact offsets from the build).

The chip is read from the app image header, so the Tab5 only offers a build
to a board it fits.
"""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
from typing import Any

MAX_ITEMS = 24
MAX_DEPTH = 4
SKIP_DIRS = {".git", "node_modules", "__pycache__", ".venv", "venv", "managed_components"}

# Chip IDs in the ESP app image header (byte 12, uint16 LE).
CHIP_IDS = {0: "ESP32", 2: "ESP32-S2", 5: "ESP32-C3", 9: "ESP32-S3", 12: "ESP32-C2", 13: "ESP32-C6",
            16: "ESP32-H2", 18: "ESP32-P4", 20: "ESP32-C61", 23: "ESP32-C5"}
IDF_CHIPS = {"esp32": "ESP32", "esp32s2": "ESP32-S2", "esp32s3": "ESP32-S3", "esp32c2": "ESP32-C2",
             "esp32c3": "ESP32-C3", "esp32c5": "ESP32-C5", "esp32c6": "ESP32-C6", "esp32c61": "ESP32-C61",
             "esp32h2": "ESP32-H2", "esp32p4": "ESP32-P4"}


def bootloader_offset(chip: str) -> int:
    if chip in ("ESP32", "ESP32-S2"):
        return 0x1000
    if chip in ("ESP32-P4", "ESP32-C5"):
        return 0x2000
    return 0x0


def image_chip(path: Path) -> str:
    """Chip family from an ESP app image header, or "" if it isn't one."""
    try:
        with path.open("rb") as f:
            head = f.read(16)
    except OSError:
        return ""
    if len(head) < 14 or head[0] != 0xE9:
        return ""
    return CHIP_IDS.get(int.from_bytes(head[12:14], "little"), "")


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


def build_dirs() -> list[Path]:
    raw = os.environ.get("FLEET_BUILD_DIRS", "")
    return [Path(p).expanduser() for p in raw.split(":") if p.strip()]


def _walk(root: Path, depth: int = 0):
    """Directories under root, skipping build output and VCS folders."""
    if depth > MAX_DEPTH:
        return
    try:
        entries = sorted(e for e in root.iterdir() if e.is_dir() and not e.is_symlink())
    except OSError:
        return
    yield root
    for e in entries:
        if e.name in SKIP_DIRS or e.name in (".pio", "build"):
            continue
        yield from _walk(e, depth + 1)


def _when(t: float) -> str:
    import time
    return time.strftime("%b %d %H:%M", time.localtime(t))


def _pio_builds(project: Path) -> list[tuple[float, dict[str, Any], list[Path]]]:
    out = []
    build_root = project / ".pio" / "build"
    if not build_root.is_dir():
        return out
    for env in sorted(p for p in build_root.iterdir() if p.is_dir()):
        app = env / "firmware.bin"
        if not app.is_file():
            continue
        chip = image_chip(app)
        factory = env / "firmware.factory.bin"
        boot, parts_bin = env / "bootloader.bin", env / "partitions.bin"
        if factory.is_file():
            files = [(factory, 0)]
        elif boot.is_file() and parts_bin.is_file():
            files = [(boot, bootloader_offset(chip)), (parts_bin, 0x8000), (app, 0x10000)]
        else:
            files = [(app, 0x10000)]      # app only: keeps the board's bootloader and partitions
        mtime = max(f.stat().st_mtime for f, _ in files)
        item = {"name": f"{project.name} · {env.name}", "version": _when(mtime),
                "builds": [{"chip": chip, "parts": [{"offset": off, "_path": f} for f, off in files]}]}
        out.append((mtime, item, [f for f, _ in files]))
    return out


def _idf_build(project: Path) -> list[tuple[float, dict[str, Any], list[Path]]]:
    args_file = project / "build" / "flasher_args.json"
    if not args_file.is_file():
        return []
    try:
        args = json.loads(args_file.read_text())
        chip = IDF_CHIPS.get(str(args.get("extra_esptool_args", {}).get("chip", "")).lower(), "")
        files = []
        for off, rel in sorted(args["flash_files"].items(), key=lambda kv: int(kv[0], 16)):
            f = (args_file.parent / rel).resolve()
            if not f.is_file():
                return []
            files.append((f, int(off, 16)))
    except (ValueError, KeyError, TypeError, OSError):
        return []
    if not files:
        return []
    mtime = max(f.stat().st_mtime for f, _ in files)
    item = {"name": project.name, "version": _when(mtime),
            "builds": [{"chip": chip, "parts": [{"offset": off, "_path": f} for f, off in files]}]}
    return [(mtime, item, [f for f, _ in files])]


def scan_builds(roots: list[Path]) -> list[tuple[float, dict[str, Any], list[Path]]]:
    found = []
    seen: set[Path] = set()
    for root in roots:
        for d in _walk(root):
            rp = d.resolve()
            if rp in seen:
                continue
            seen.add(rp)
            if (d / "platformio.ini").is_file():
                found += _pio_builds(d)
            if (d / "build" / "flasher_args.json").is_file():
                found += _idf_build(d)
    found.sort(key=lambda t: -t[0])
    return found


def build_token(path: Path) -> str:
    """Stable, opaque id for a build file (project paths never leave the server)."""
    return hashlib.sha256(str(path.resolve()).encode()).hexdigest()[:20]


def resolve_build_file(token: str, roots: list[Path]) -> Path | None:
    """Map /firmware/builds/<token>.bin back to a file, only if it's a current build part."""
    token = token.removesuffix(".bin")
    for _, _, files in scan_builds(roots):
        for f in files:
            if build_token(f) == token:
                return f
    return None


def list_firmware(root: Path) -> dict[str, Any]:
    """Scan the firmware folder. Never raises on bad files; they're skipped."""
    items: list[dict[str, Any]] = []
    used: set[Path] = set()
    manifests = sorted(root.rglob("*.json")) if root.is_dir() else []
    bins = sorted(root.rglob("*.bin")) if root.is_dir() else []

    for mf in manifests:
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

    for bin_ in bins:
        p = bin_.resolve()
        if p in used or not _inside(root, p):
            continue
        items.append({"name": bin_.stem, "version": "",
                      "builds": [{"chip": "", "parts": [{"url": _url(root, p), "offset": 0, "size": p.stat().st_size}]}]})

    # Your own builds come first, newest first.
    own = []
    for _, item, _files in scan_builds(build_dirs()):
        for b in item["builds"]:
            for part in b["parts"]:
                f = part.pop("_path")
                part["url"] = f"/firmware/builds/{build_token(f)}.bin"
                part["size"] = f.stat().st_size
        own.append(item)
    return {"items": (own + items)[:MAX_ITEMS]}
