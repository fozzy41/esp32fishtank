"""Home-lab stats: host (psutil), NVIDIA GPU, Docker containers, HTTP checks, file-age notes."""

from __future__ import annotations

import asyncio
import logging
import os
import shutil
import time
from pathlib import Path
from typing import Any

import aiohttp
import psutil

from ..config import HealthCheck, LabConfig, NoteRule
from .base import Source

log = logging.getLogger(__name__)

#: psutil sensor names that usually mean "the CPU", in order of preference.
CPU_SENSORS = ("coretemp", "k10temp", "zenpower", "cpu_thermal", "cpu-thermal", "soc_thermal", "acpitz")


def cpu_temperature() -> int | None:
    """Best-effort CPU package temperature in deg C, or None."""
    try:
        temps = psutil.sensors_temperatures()  # type: ignore[attr-defined]
    except (AttributeError, OSError):
        return None
    if not temps:
        return None
    for name in CPU_SENSORS:
        entries = temps.get(name)
        if entries:
            pkg = next((e for e in entries if "package" in (e.label or "").lower()), entries[0])
            return int(round(pkg.current))
    first = next(iter(temps.values()))
    return int(round(first[0].current)) if first else None


def host_stats(disk_mount: str) -> dict[str, Any]:
    """CPU %, memory %, disk % of ``disk_mount`` and CPU temperature (blocking, cheap)."""
    out: dict[str, Any] = {
        "cpu": int(round(psutil.cpu_percent(interval=None))),
        "mem": int(round(psutil.virtual_memory().percent)),
    }
    try:
        out["disk"] = int(round(psutil.disk_usage(disk_mount).percent))
    except OSError as exc:
        log.debug("disk usage of %s failed: %s", disk_mount, exc)
    if (t := cpu_temperature()) is not None:
        out["temp"] = t
    return out


async def gpu_temperature() -> int | None:
    """Hottest NVIDIA GPU temperature via nvidia-smi, or None if absent."""
    exe = shutil.which("nvidia-smi")
    if not exe:
        return None
    try:
        proc = await asyncio.create_subprocess_exec(
            exe, "--query-gpu=temperature.gpu", "--format=csv,noheader,nounits",
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL,
        )
        stdout, _ = await asyncio.wait_for(proc.communicate(), timeout=10)
    except (TimeoutError, OSError):
        return None
    temps = [int(x) for x in stdout.decode().split() if x.strip().isdigit()]
    return max(temps) if temps else None


async def docker_containers(socket_path: str) -> list[dict[str, Any]] | None:
    """List all containers via the Docker Engine API on the unix socket, or None if unreachable."""
    if not os.path.exists(socket_path):
        return None
    connector = aiohttp.UnixConnector(path=socket_path)
    try:
        async with aiohttp.ClientSession(
            connector=connector, timeout=aiohttp.ClientTimeout(total=10)
        ) as s:
            async with s.get("http://docker/containers/json", params={"all": "1"}) as resp:
                resp.raise_for_status()
                return await resp.json()
    except (TimeoutError, aiohttp.ClientError, OSError) as exc:
        log.debug("docker socket %s not usable: %s", socket_path, exc)
        return None


def container_name(c: dict[str, Any]) -> str:
    names = c.get("Names") or []
    return (names[0] if names else c.get("Id", "?")[:12]).lstrip("/")


async def run_check(session: aiohttp.ClientSession, check: HealthCheck) -> bool:
    try:
        async with session.get(
            check.url,
            timeout=aiohttp.ClientTimeout(total=8),
            ssl=check.verify_tls,
        ) as resp:
            return resp.status == check.status
    except (TimeoutError, aiohttp.ClientError, OSError):
        return False


def format_age(seconds: float) -> str:
    hours = seconds / 3600
    if hours < 1:
        return f"{max(0, int(seconds // 60))} min"
    if hours < 48:
        return f"{int(hours)} h"
    return f"{int(hours // 24)} d"


def path_mtime(path: Path) -> float:
    """mtime of a file; for a directory, the newest of it and its direct children."""
    newest = path.stat().st_mtime
    if path.is_dir():
        with os.scandir(path) as it:
            for entry in it:
                try:
                    newest = max(newest, entry.stat(follow_symlinks=False).st_mtime)
                except OSError:
                    pass
    return newest


def evaluate_notes(rules: list[NoteRule], now: float | None = None) -> tuple[str, bool] | None:
    """Return (note, warn) for the first rule that warns, else for the first rule."""
    now = time.time() if now is None else now
    results: list[tuple[str, bool]] = []
    for rule in rules:
        try:
            age = now - path_mtime(Path(rule.path))
        except OSError:
            results.append((f"{rule.label}: missing", True))
            continue
        results.append((f"{rule.label} {format_age(age)} ago", age > rule.max_age_hours * 3600))
    if not results:
        return None
    return next((r for r in results if r[1]), results[0])


class LabSource(Source):
    name = "lab"

    def __init__(self, cfg: LabConfig, session: aiohttp.ClientSession) -> None:
        super().__init__()
        self.cfg = cfg
        self.session = session
        self.interval = cfg.interval
        psutil.cpu_percent(interval=None)  # prime: the first call always returns 0
        self._primed = time.monotonic()

    async def fetch(self) -> dict[str, Any]:
        loop = asyncio.get_running_loop()
        if (wait := 1.0 - (time.monotonic() - self._primed)) > 0:
            await asyncio.sleep(wait)  # give cpu_percent a real measuring window
        lab: dict[str, Any] = await loop.run_in_executor(None, host_stats, self.cfg.disk_mount)
        if (gpu := await gpu_temperature()) is not None:
            lab["gpu"] = gpu

        items: list[dict[str, Any]] = []
        up = down = 0
        have_counts = False

        if self.cfg.docker.enabled:
            containers = await docker_containers(self.cfg.docker.socket)
            if containers is not None:
                have_counts = True
                for c in containers:
                    name = container_name(c)
                    if name in self.cfg.docker.ignore:
                        continue
                    if c.get("State") == "running":
                        up += 1
                    else:
                        down += 1
                        items.append({"n": name, "ok": False})

        if self.cfg.checks:
            have_counts = True
            results = await asyncio.gather(*(run_check(self.session, c) for c in self.cfg.checks))
            for check, ok in zip(self.cfg.checks, results):
                items.append({"n": check.name, "ok": ok})
                up, down = (up + 1, down) if ok else (up, down + 1)

        if have_counts:
            lab["up"], lab["down"] = up, down
            lab["items"] = items  # the snapshot builder sorts (down first) and caps at 8

        if self.cfg.notes:
            note = await loop.run_in_executor(None, evaluate_notes, self.cfg.notes)
            if note:
                lab["note"], lab["warn"] = note
        return lab
