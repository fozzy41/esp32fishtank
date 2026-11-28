"""Data sources. Each one fills one snapshot section (calendar fills two)."""

from __future__ import annotations

import aiohttp

from ..config import Config
from .base import Source, SourceState
from .lab import LabSource
from .librelinkup import LibreLinkUpSource
from .nightscout import NightscoutSource
from .radicale import CalendarSource
from .weather import WeatherSource

__all__ = ["Source", "SourceState", "build_sources"]


def build_sources(cfg: Config, session: aiohttp.ClientSession) -> list[Source]:
    """Instantiate the sources enabled in the config."""
    sources: list[Source] = []
    if cfg.glucose.source == "nightscout":
        sources.append(NightscoutSource(cfg.glucose, session))
    elif cfg.glucose.source == "librelinkup":
        sources.append(LibreLinkUpSource(cfg.glucose, session))
    if cfg.weather.enabled:
        sources.append(WeatherSource(cfg.weather, session))
    if cfg.lab.enabled:
        sources.append(LabSource(cfg.lab, session))
    if cfg.calendar.enabled:
        sources.append(CalendarSource(cfg.calendar, cfg.tz))
    return sources
