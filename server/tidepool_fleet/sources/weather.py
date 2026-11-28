"""Weather from Open-Meteo (forecast + air quality). No API key needed."""

from __future__ import annotations

import time
from typing import Any

import aiohttp

from ..config import WeatherConfig
from .base import Source

FORECAST_URL = "https://api.open-meteo.com/v1/forecast"
AIR_URL = "https://air-quality-api.open-meteo.com/v1/air-quality"

#: WMO weather interpretation codes (as used by Open-Meteo) to short text.
WMO_CODES: dict[int, str] = {
    0: "Clear",
    1: "Mostly clear",
    2: "Partly cloudy",
    3: "Overcast",
    45: "Fog",
    48: "Icy fog",
    51: "Light drizzle",
    53: "Drizzle",
    55: "Heavy drizzle",
    56: "Freezing drizzle",
    57: "Freezing drizzle",
    61: "Light rain",
    63: "Rain",
    65: "Heavy rain",
    66: "Freezing rain",
    67: "Freezing rain",
    71: "Light snow",
    73: "Snow",
    75: "Heavy snow",
    77: "Snow grains",
    80: "Light showers",
    81: "Showers",
    82: "Heavy showers",
    85: "Snow showers",
    86: "Snow showers",
    95: "Thunderstorm",
    96: "T-storm, hail",
    99: "T-storm, hail",
}


def wmo_text(code: int | None) -> str:
    if code is None:
        return ""
    return WMO_CODES.get(int(code), "Unknown")


def _int(value: Any) -> int | None:
    return int(round(value)) if isinstance(value, (int, float)) else None


def parse_weather(
    forecast: dict[str, Any], air: dict[str, Any] | None, unit: str, now: float | None = None
) -> dict[str, Any]:
    """Build the ``w`` section from Open-Meteo responses requested with ``timeformat=unixtime``."""
    now = time.time() if now is None else now
    cur = forecast.get("current") or {}
    daily = forecast.get("daily") or {}
    hourly = forecast.get("hourly") or {}
    w: dict[str, Any] = {"unit": unit}

    for key, src in (("t", "temperature_2m"), ("feels", "apparent_temperature")):
        if (v := _int(cur.get(src))) is not None:
            w[key] = v
    code = _int(cur.get("weather_code"))
    if code is not None:
        w["code"] = code
        w["desc"] = wmo_text(code)

    # daily[0] is "today" in the location's own time zone (timezone=auto).
    if (v := _int((daily.get("temperature_2m_max") or [None])[0])) is not None:
        w["hi"] = v
    if (v := _int((daily.get("temperature_2m_min") or [None])[0])) is not None:
        w["lo"] = v
    # Next sunset still ahead (today's, or tomorrow's once today's has passed).
    sunsets = [int(s) for s in daily.get("sunset") or [] if isinstance(s, (int, float))]
    upcoming = [s for s in sunsets if s > now]
    if upcoming:
        w["sunset"] = upcoming[0]
    elif sunsets:
        w["sunset"] = sunsets[-1]

    # rain_at: start of the first hour (current hour included) within the next
    # 12 h whose precipitation probability is >= 50 %, else 0.
    rain_at = 0
    hour_start = now - (now % 3600)
    for t, p in zip(hourly.get("time") or [], hourly.get("precipitation_probability") or []):
        if not isinstance(t, (int, float)) or not isinstance(p, (int, float)):
            continue
        if hour_start <= t < now + 12 * 3600 and p >= 50:
            rain_at = int(t)
            break
    w["rain_at"] = rain_at

    if air and (aqi := _int((air.get("current") or {}).get("us_aqi"))) is not None:
        w["aqi"] = aqi
    return w


class WeatherSource(Source):
    name = "weather"

    def __init__(self, cfg: WeatherConfig, session: aiohttp.ClientSession) -> None:
        super().__init__()
        self.cfg = cfg
        self.session = session
        self.interval = cfg.interval

    async def fetch(self) -> dict[str, Any]:
        base = {"latitude": str(self.cfg.lat), "longitude": str(self.cfg.lon), "timeformat": "unixtime"}
        params = {
            **base,
            "current": "temperature_2m,apparent_temperature,weather_code",
            "hourly": "precipitation_probability",
            "daily": "temperature_2m_max,temperature_2m_min,sunset",
            "temperature_unit": "fahrenheit" if self.cfg.unit == "F" else "celsius",
            "timezone": "auto",
            "forecast_days": "2",
        }
        async with self.session.get(FORECAST_URL, params=params) as resp:
            resp.raise_for_status()
            forecast = await resp.json(content_type=None)
        air: dict[str, Any] | None = None
        try:
            async with self.session.get(AIR_URL, params={**base, "current": "us_aqi"}) as resp:
                resp.raise_for_status()
                air = await resp.json(content_type=None)
        except Exception:  # noqa: BLE001 - AQI is optional
            air = None
        return parse_weather(forecast, air, self.cfg.unit)
