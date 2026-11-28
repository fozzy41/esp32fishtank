import os
import time
from datetime import datetime
from zoneinfo import ZoneInfo


from tidepool_fleet.config import NoteRule
from tidepool_fleet.sources.lab import evaluate_notes, format_age
from tidepool_fleet.sources.librelinkup import TREND_ARROWS, parse_graph, parse_llu_timestamp, trend_to_direction
from tidepool_fleet.sources.nightscout import parse_devicestatus, parse_entries
from tidepool_fleet.sources.radicale import parse_events, parse_todos
from tidepool_fleet.sources.weather import WMO_CODES, parse_weather, wmo_text
from tidepool_fleet.snapshot import sort_todos

from conftest import NOW

NY = ZoneInfo("America/New_York")


# ---------------------------------------------------------------- Nightscout

def test_nightscout_entries(fixture_json):
    g = parse_entries(fixture_json("nightscout_entries.json"), low=70, high=180, now=NOW + 234)
    assert g["src"] == "nightscout" and g["units"] == "mgdl"
    assert g["low"] == 70 and g["high"] == 180
    # newest first, mbg and the duplicate dropped, unix seconds
    assert g["sgv"][:3] == [[1764351054, 124], [1764350754, 118], [1764350454, 192]]
    assert len(g["sgv"]) == 7
    assert g["dir"] == "FortyFiveUp"
    # 24 h window excludes the 250 from yesterday: in range = 124,118,180,70 of 6
    assert g["tir"] == round(100 * 4 / 6)


def test_nightscout_direction_unknown_maps_to_none():
    g = parse_entries([{"type": "sgv", "sgv": 100, "date": NOW * 1000, "direction": "NOT COMPUTABLE"}], 70, 180, now=NOW)
    assert g["dir"] == "NONE"
    assert parse_entries([], 70, 180, now=NOW)["dir"] == "NONE"
    assert "tir" not in parse_entries([], 70, 180, now=NOW)


def test_nightscout_keeps_at_most_40(fixture_json):
    entries = [{"type": "sgv", "sgv": 100, "date": (NOW - i * 300) * 1000} for i in range(288)]
    g = parse_entries(entries, 70, 180, now=NOW)
    assert len(g["sgv"]) == 40 and g["sgv"][0][0] == NOW
    assert g["tir"] == 100


def test_devicestatus_loop(fixture_json):
    now = datetime(2025, 11, 28, 17, 30, tzinfo=ZoneInfo("UTC")).timestamp()
    assert parse_devicestatus(fixture_json("devicestatus_loop.json"), now=now) == (1.23, 18)


def test_devicestatus_aaps(fixture_json):
    now = datetime(2025, 11, 28, 17, 30, tzinfo=ZoneInfo("UTC")).timestamp()
    assert parse_devicestatus(fixture_json("devicestatus_aaps.json"), now=now) == (0.85, 12)


def test_devicestatus_missing_or_stale(fixture_json):
    now = datetime(2025, 11, 28, 17, 30, tzinfo=ZoneInfo("UTC")).timestamp()
    assert parse_devicestatus(fixture_json("devicestatus_uploader_only.json"), now=now) == (None, None)
    assert parse_devicestatus([], now=now) == (None, None)
    assert parse_devicestatus(fixture_json("devicestatus_loop.json"), now=now + 3600) == (None, None)


# ---------------------------------------------------------------- LibreLinkUp

def test_trend_arrows():
    assert TREND_ARROWS == {1: "SingleDown", 2: "FortyFiveDown", 3: "Flat", 4: "FortyFiveUp", 5: "SingleUp"}
    assert trend_to_direction(0) == "NONE" and trend_to_direction(None) == "NONE"


def test_llu_graph_parsing():
    assert parse_llu_timestamp("11/28/2025 5:30:54 PM") == 1764351054
    data = {
        "connection": {"glucoseMeasurement": {"FactoryTimestamp": "11/28/2025 5:30:54 PM", "ValueInMgPerDl": 124, "TrendArrow": 4}},
        "graphData": [
            {"FactoryTimestamp": "11/28/2025 5:15:54 PM", "ValueInMgPerDl": 190},
            {"FactoryTimestamp": "11/28/2025 5:00:54 PM", "ValueInMgPerDl": 110},
        ],
    }
    g = parse_graph(data, 70, 180, now=NOW + 60)
    assert g["sgv"] == [[1764351054, 124], [1764350154, 190], [1764349254, 110]]
    assert g["dir"] == "FortyFiveUp" and g["src"] == "librelinkup"
    assert g["tir"] == 67


# ---------------------------------------------------------------- Weather

def test_wmo_mapping():
    assert wmo_text(0) == "Clear"
    assert wmo_text(2) == "Partly cloudy"
    assert wmo_text(3) == "Overcast"
    assert wmo_text(45) == "Fog"
    assert wmo_text(63) == "Rain"
    assert wmo_text(75) == "Heavy snow"
    assert wmo_text(95) == "Thunderstorm"
    assert wmo_text(42) == "Unknown"
    assert wmo_text(None) == ""
    assert all(len(v) <= 16 for v in WMO_CODES.values())  # short enough for small screens


def test_weather_parsing(fixture_json):
    w = parse_weather(fixture_json("openmeteo_forecast.json"), fixture_json("openmeteo_air.json"), "F", now=NOW)
    assert w == {
        "unit": "F", "t": 64, "feels": 62, "code": 2, "desc": "Partly cloudy",
        "hi": 70, "lo": 51, "sunset": 1764369480,
        "rain_at": 1764363600,  # 80 % at 13:00 is before the current hour; 55 % at 21:00 UTC is the first
        "aqi": 31,
    }


def test_weather_no_rain_and_next_sunset(fixture_json):
    fc = fixture_json("openmeteo_forecast.json")
    fc["hourly"]["precipitation_probability"] = [0] * len(fc["hourly"]["time"])
    w = parse_weather(fc, None, "F", now=1764370000)  # after today's sunset
    assert w["rain_at"] == 0
    assert w["sunset"] == 1764455850
    assert "aqi" not in w


# ---------------------------------------------------------------- Radicale / iCalendar

def test_radicale_events(fixture_text):
    now = datetime(2025, 11, 28, 12, 30, tzinfo=NY)
    events = parse_events([fixture_text("radicale.ics")], NY, now=now, limit=50)
    titles = [e["t"] for e in events]
    # Past, cancelled and out-of-window events are gone.
    assert "Breakfast" not in titles and "Cancelled meeting" not in titles and "Holiday party" not in titles
    # Recurrence: Mon Dec 1 standup EXDATE'd, Wed Dec 3 moved to 11:00, Fri Dec 5 normal.
    standups = [(datetime.fromtimestamp(e["s"], NY), e["t"]) for e in events if e["t"].startswith("Standup")]
    assert standups == [
        (datetime(2025, 12, 3, 11, 0, tzinfo=NY), "Standup (moved)"),
        (datetime(2025, 12, 5, 9, 30, tzinfo=NY), "Standup"),
    ]
    # Daily floating-time event, 10 occurrences from Nov 25: Nov 28..Dec 4 are in the window.
    assert titles.count("Feed the fish") == 7
    # In-progress all-day event first, as local midnight.
    first = events[0]
    assert first == {"s": int(datetime(2025, 11, 28, tzinfo=NY).timestamp()),
                     "e": int(datetime(2025, 11, 29, tzinfo=NY).timestamp()),
                     "t": "Thanksgiving leftovers", "all": True}
    assert events[1] == {"s": 1764356400, "e": 1764360000, "t": "Dentist", "loc": "Main St", "all": False}
    assert [e["s"] for e in events] == sorted(e["s"] for e in events)


def test_radicale_events_limit(fixture_text):
    now = datetime(2025, 11, 28, 12, 30, tzinfo=NY)
    assert len(parse_events([fixture_text("radicale.ics")], NY, now=now)) == 8


def test_radicale_todos(fixture_text):
    todos = parse_todos([fixture_text("radicale.ics")], NY)
    assert {t["t"] for t in todos} == {
        "Pick up filament", "Renew registration", "Call mom", "Water plants",
        "Buy new filter", "Read manual", "Backup photos", "Clean the tank",
    }  # completed and cancelled are gone
    ordered = sort_todos(todos, now=datetime(2025, 11, 28, 12, 30, tzinfo=NY).timestamp())
    assert [t["t"] for t in ordered] == [
        "Renew registration", "Water plants",            # overdue
        "Call mom", "Pick up filament", "Clean the tank",  # by due date
        "Backup photos", "Buy new filter", "Read manual",  # undated: pri 1, 9, none
    ]
    by = {t["t"]: t for t in ordered}
    assert by["Pick up filament"] == {"t": "Pick up filament", "due": 1764374400, "pri": 1}
    assert by["Call mom"]["due"] == int(datetime(2025, 11, 28, tzinfo=NY).timestamp())


def test_bad_ics_is_skipped():
    assert parse_events(["not a calendar"], NY) == []
    assert parse_todos(["BEGIN:VCALENDAR\r\nnonsense"], NY) == []


# ---------------------------------------------------------------- Lab notes

def test_format_age():
    assert format_age(120) == "2 min"
    assert format_age(31 * 3600) == "31 h"
    assert format_age(5 * 86400) == "5 d"


def test_note_rules(tmp_path):
    fresh = tmp_path / "fresh"
    fresh.write_text("x")
    old_dir = tmp_path / "backups"
    old_dir.mkdir()
    (old_dir / "a.tar").write_text("x")
    old = time.time() - 31 * 3600
    os.utime(old_dir / "a.tar", (old, old))
    os.utime(old_dir, (old, old))
    rules = [NoteRule("Sync", str(fresh), 1), NoteRule("Backups", str(old_dir), 26)]
    assert evaluate_notes(rules) == ("Backups 31 h ago", True)
    assert evaluate_notes(rules[:1]) == ("Sync 0 min ago", False)
    assert evaluate_notes([NoteRule("Gone", str(tmp_path / "nope"), 1)]) == ("Gone: missing", True)
    assert evaluate_notes([]) is None
