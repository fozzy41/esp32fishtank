"""YAML configuration loading.

Any string value written as ``env:NAME`` is replaced with the environment
variable ``NAME`` (handy for passwords in Docker). ``fleet_key`` may also be
supplied via the ``FLEET_KEY`` environment variable, which wins over the file,
and ``state_file`` via ``FLEET_STATE_FILE`` (the Docker image sets it).
"""

from __future__ import annotations

import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any
from zoneinfo import ZoneInfo

import yaml

from .crypto import parse_key


class ConfigError(ValueError):
    """Raised for missing or invalid settings."""


@dataclass
class HttpConfig:
    bind: str = "0.0.0.0"
    port: int = 8787


@dataclass
class BleConfig:
    enabled: bool = True
    adapter: str = "hci0"
    max_connections: int = 6
    scan_seconds: float = 8.0
    scan_interval: float = 20.0
    write_timeout: float = 10.0


@dataclass
class NightscoutConfig:
    url: str = ""
    token: str = ""


@dataclass
class LibreLinkUpConfig:
    email: str = ""
    password: str = ""
    region: str = ""  # "" = global (api.libreview.io), else e.g. "us", "eu", "de"
    version: str = "4.12.0"
    patient_id: str = ""  # optional; default = first connection


@dataclass
class GlucoseConfig:
    source: str = "nightscout"  # nightscout | librelinkup | none
    interval: float = 60.0
    low: int = 70
    high: int = 180
    nightscout: NightscoutConfig = field(default_factory=NightscoutConfig)
    librelinkup: LibreLinkUpConfig = field(default_factory=LibreLinkUpConfig)


@dataclass
class WeatherConfig:
    enabled: bool = True
    interval: float = 900.0
    lat: float = 0.0
    lon: float = 0.0
    unit: str = "F"  # F | C


@dataclass
class HealthCheck:
    name: str
    url: str
    status: int = 200
    verify_tls: bool = True


@dataclass
class NoteRule:
    label: str
    path: str
    max_age_hours: float = 26.0


@dataclass
class DockerConfig:
    enabled: bool = True
    socket: str = "/var/run/docker.sock"
    ignore: list[str] = field(default_factory=list)


@dataclass
class LabConfig:
    enabled: bool = True
    interval: float = 30.0
    disk_mount: str = "/"
    docker: DockerConfig = field(default_factory=DockerConfig)
    checks: list[HealthCheck] = field(default_factory=list)
    notes: list[NoteRule] = field(default_factory=list)


@dataclass
class CalendarConfig:
    enabled: bool = False
    interval: float = 120.0
    url: str = ""
    username: str = ""
    password: str = ""
    calendars: list[str] = field(default_factory=list)
    reminder_lists: list[str] = field(default_factory=list)
    verify_tls: bool = True


@dataclass
class Config:
    fleet_key: bytes
    tz_posix: str = ""
    tz_iana: str = "UTC"
    push_interval: float = 60.0
    state_file: Path = Path("fleet-state.json")
    http: HttpConfig = field(default_factory=HttpConfig)
    ble: BleConfig = field(default_factory=BleConfig)
    glucose: GlucoseConfig = field(default_factory=GlucoseConfig)
    weather: WeatherConfig = field(default_factory=WeatherConfig)
    lab: LabConfig = field(default_factory=LabConfig)
    calendar: CalendarConfig = field(default_factory=CalendarConfig)

    @property
    def tz(self) -> ZoneInfo:
        return ZoneInfo(self.tz_iana)


def _resolve_env(value: Any) -> Any:
    if isinstance(value, str) and value.startswith("env:"):
        name = value[4:].strip()
        if name not in os.environ:
            raise ConfigError(f"environment variable {name} is not set")
        return os.environ[name]
    if isinstance(value, dict):
        return {k: _resolve_env(v) for k, v in value.items()}
    if isinstance(value, list):
        return [_resolve_env(v) for v in value]
    return value


def _section(raw: dict[str, Any], key: str) -> dict[str, Any]:
    value = raw.get(key) or {}
    if not isinstance(value, dict):
        raise ConfigError(f"'{key}' must be a mapping")
    return value


def _build(cls: Any, raw: dict[str, Any], where: str) -> Any:
    known = set(cls.__dataclass_fields__)
    unknown = set(raw) - known
    if unknown:
        raise ConfigError(f"unknown setting(s) in {where}: {', '.join(sorted(unknown))}")
    try:
        return cls(**raw)
    except TypeError as exc:
        raise ConfigError(f"{where}: {exc}") from exc


def parse_config(raw: dict[str, Any], base_dir: Path | None = None) -> Config:
    """Build a :class:`Config` from a parsed YAML mapping."""
    raw = _resolve_env(raw or {})
    base_dir = base_dir or Path.cwd()

    key_hex = os.environ.get("FLEET_KEY") or str(raw.get("fleet_key") or "")
    if not key_hex:
        raise ConfigError("fleet_key is missing (run `fleet keygen`)")
    try:
        key = parse_key(key_hex)
    except ValueError as exc:
        raise ConfigError(str(exc)) from exc

    tz = _section(raw, "timezone")
    tz_iana = str(tz.get("iana") or "UTC")
    try:
        ZoneInfo(tz_iana)
    except Exception as exc:
        raise ConfigError(f"timezone.iana '{tz_iana}' is not a known IANA zone") from exc

    g = dict(_section(raw, "glucose"))
    ns = _build(NightscoutConfig, g.pop("nightscout", None) or {}, "glucose.nightscout")
    llu = _build(LibreLinkUpConfig, g.pop("librelinkup", None) or {}, "glucose.librelinkup")
    glucose = _build(GlucoseConfig, g, "glucose")
    glucose.nightscout, glucose.librelinkup = ns, llu
    glucose.nightscout.url = glucose.nightscout.url.rstrip("/")
    if glucose.source not in ("nightscout", "librelinkup", "none"):
        raise ConfigError("glucose.source must be nightscout, librelinkup or none")
    if glucose.source == "nightscout" and not ns.url:
        raise ConfigError("glucose.nightscout.url is required when source is nightscout")
    if glucose.source == "librelinkup" and not (llu.email and llu.password):
        raise ConfigError("glucose.librelinkup.email and password are required")

    weather = _build(WeatherConfig, _section(raw, "weather"), "weather")
    weather.unit = weather.unit.upper()
    if weather.unit not in ("F", "C"):
        raise ConfigError("weather.unit must be F or C")

    lab_raw = dict(_section(raw, "lab"))
    docker = _build(DockerConfig, lab_raw.pop("docker", None) or {}, "lab.docker")
    checks = [_build(HealthCheck, c, "lab.checks[]") for c in lab_raw.pop("checks", None) or []]
    notes = [_build(NoteRule, n, "lab.notes[]") for n in lab_raw.pop("notes", None) or []]
    lab = _build(LabConfig, lab_raw, "lab")
    lab.docker, lab.checks, lab.notes = docker, checks, notes

    calendar = _build(CalendarConfig, _section(raw, "calendar"), "calendar")
    if calendar.enabled and not calendar.url:
        raise ConfigError("calendar.url is required when calendar is enabled")

    state_file = Path(os.environ.get("FLEET_STATE_FILE") or str(raw.get("state_file") or "fleet-state.json"))
    if not state_file.is_absolute():
        state_file = base_dir / state_file

    ble = _build(BleConfig, _section(raw, "ble"), "ble")
    ble.max_connections = max(1, int(ble.max_connections))

    return Config(
        fleet_key=key,
        tz_posix=str(tz.get("posix") or ""),
        tz_iana=tz_iana,
        push_interval=float(raw.get("push_interval") or 60.0),
        state_file=state_file,
        http=_build(HttpConfig, _section(raw, "http"), "http"),
        ble=ble,
        glucose=glucose,
        weather=weather,
        lab=lab,
        calendar=calendar,
    )


def load_config(path: str | Path) -> Config:
    """Read and validate a YAML config file."""
    path = Path(path)
    try:
        raw = yaml.safe_load(path.read_text(encoding="utf-8")) or {}
    except FileNotFoundError as exc:
        raise ConfigError(f"config file not found: {path}") from exc
    except yaml.YAMLError as exc:
        raise ConfigError(f"config file is not valid YAML: {exc}") from exc
    if not isinstance(raw, dict):
        raise ConfigError("config file must be a YAML mapping")
    return parse_config(raw, base_dir=path.resolve().parent)
