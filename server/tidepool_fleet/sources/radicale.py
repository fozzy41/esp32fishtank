"""Calendar events and reminders from a CalDAV server (self-hosted Radicale).

The network part uses the ``caldav`` library (blocking, so it runs in a thread
executor). It only downloads raw iCalendar text; recurrence expansion and
parsing happen here with ``icalendar`` + ``recurring_ical_events`` so they are
identical for every server and testable offline.
"""

from __future__ import annotations

import asyncio
import logging
import time
from datetime import date, datetime, timedelta, tzinfo
from typing import Any
from collections.abc import Iterable

import icalendar
import recurring_ical_events

from ..config import CalendarConfig
from ..protocol import MAX_CAL
from .base import Source

log = logging.getLogger(__name__)

WINDOW = timedelta(days=7)
DONE_STATUSES = {"COMPLETED", "CANCELLED"}


def to_unix(value: date | datetime, tz: tzinfo) -> int:
    """Unix seconds for an iCalendar date/datetime. Dates and floating times use ``tz``."""
    if isinstance(value, datetime):
        if value.tzinfo is None:
            value = value.replace(tzinfo=tz)
        return int(value.timestamp())
    return int(datetime(value.year, value.month, value.day, tzinfo=tz).timestamp())


def _parse(text: str) -> icalendar.Calendar | None:
    try:
        return icalendar.Calendar.from_ical(text)
    except Exception as exc:  # noqa: BLE001 - one bad object must not hide the rest
        log.warning("skipping unparsable calendar object: %s", exc)
        return None


def parse_events(
    ics_texts: Iterable[str],
    tz: tzinfo,
    now: datetime | None = None,
    window: timedelta = WINDOW,
    limit: int = MAX_CAL,
) -> list[dict[str, Any]]:
    """Expand events (recurrences included) overlapping [now, now + window], soonest first.

    Events already in progress are included. Output items:
    ``{"s": start, "e": end, "t": title, "loc": location?, "all": all_day}``.
    """
    now = now or datetime.now(tz)
    end = now + window
    now_ts, end_ts = int(now.timestamp()), int(end.timestamp())
    events: list[dict[str, Any]] = []
    seen: set[tuple[Any, ...]] = set()
    for text in ics_texts:
        cal = _parse(text)
        if cal is None:
            continue
        try:
            occurrences = recurring_ical_events.of(cal, skip_bad_series=True).between(now, end)
        except Exception as exc:  # noqa: BLE001
            log.warning("skipping calendar object with bad recurrence: %s", exc)
            continue
        for ev in occurrences:
            if str(ev.get("STATUS", "")).upper() == "CANCELLED":
                continue
            dtstart = ev.decoded("DTSTART")
            all_day = not isinstance(dtstart, datetime)
            if "DTEND" in ev:
                dtend = ev.decoded("DTEND")
            elif "DURATION" in ev:
                dtend = dtstart + ev.decoded("DURATION")
            else:
                dtend = dtstart + timedelta(days=1) if all_day else dtstart
            s, e = to_unix(dtstart, tz), to_unix(dtend, tz)
            if max(e, s + 1) <= now_ts:
                continue  # already over
            if s >= end_ts:
                continue
            title = str(ev.get("SUMMARY", "") or "").strip() or "(no title)"
            key = (s, e, title)
            if key in seen:
                continue
            seen.add(key)
            item: dict[str, Any] = {"s": s, "e": e, "t": title}
            loc = str(ev.get("LOCATION", "") or "").strip()
            if loc:
                item["loc"] = loc
            item["all"] = all_day
            events.append(item)
    events.sort(key=lambda x: (x["s"], x["e"], x["t"]))
    return events[:limit]


def parse_todos(ics_texts: Iterable[str], tz: tzinfo) -> list[dict[str, Any]]:
    """Open VTODOs as ``{"t", "due", "pri"}`` (unsorted; see snapshot.sort_todos).

    ``due`` is unix seconds or 0. A date-only DUE becomes local midnight of that
    day, and the private key ``_eod`` holds the end of that day so the sorter
    doesn't call it overdue until the day is over. ``_``-keys never reach the
    displays.
    """
    todos: list[dict[str, Any]] = []
    for text in ics_texts:
        cal = _parse(text)
        if cal is None:
            continue
        for td in cal.walk("VTODO"):
            status = str(td.get("STATUS", "") or "").upper()
            if status in DONE_STATUSES or "COMPLETED" in td:
                continue
            try:
                if int(td.get("PERCENT-COMPLETE", 0) or 0) >= 100:
                    continue
            except (TypeError, ValueError):
                pass
            title = str(td.get("SUMMARY", "") or "").strip()
            if not title:
                continue
            due = 0
            eod = 0
            if "DUE" in td:
                d = td.decoded("DUE")
                due = to_unix(d, tz)
                eod = due + 86400 if not isinstance(d, datetime) else due
            try:
                pri = int(td.get("PRIORITY", 0) or 0)
            except (TypeError, ValueError):
                pri = 0
            if not 0 <= pri <= 9:
                pri = 0
            todos.append({"t": title, "due": due, "pri": pri, "_eod": eod})
    return todos


def fetch_raw(cfg: CalendarConfig, start: datetime, end: datetime) -> tuple[list[str], list[str]]:
    """Blocking: download raw VEVENT objects overlapping [start, end] and open VTODOs."""
    import caldav  # imported lazily: it is slow to import

    client = caldav.DAVClient(  # type: ignore[operator]
        url=cfg.url,
        username=cfg.username or None,
        password=cfg.password or None,
        ssl_verify_cert=cfg.verify_tls,
        timeout=30,
    )
    principal = client.principal()
    event_texts: list[str] = []
    todo_texts: list[str] = []
    wanted_cals = {n.lower() for n in cfg.calendars}
    wanted_lists = {n.lower() for n in cfg.reminder_lists}
    for collection in principal.calendars():
        name = (collection.get_display_name() or collection.name or "").strip()
        try:
            comps = {str(c).upper() for c in collection.get_supported_components()}
        except Exception:  # noqa: BLE001 - assume both if the server won't say
            comps = {"VEVENT", "VTODO"}
        if "VEVENT" in comps and (not wanted_cals or name.lower() in wanted_cals):
            for obj in collection.search(start=start, end=end, event=True, expand=False):
                event_texts.append(obj.data)
        if "VTODO" in comps and (not wanted_lists or name.lower() in wanted_lists):
            for obj in collection.todos(include_completed=False):
                todo_texts.append(obj.data)
    return event_texts, todo_texts


class CalendarSource(Source):
    """Produces ``{"cal": [...], "todo": [...]}``."""

    name = "calendar"

    def __init__(self, cfg: CalendarConfig, tz: tzinfo) -> None:
        super().__init__()
        self.cfg = cfg
        self.tz = tz
        self.interval = cfg.interval
        self.timeout = 90.0

    async def fetch(self) -> dict[str, Any]:
        now = datetime.now(self.tz)
        loop = asyncio.get_running_loop()
        event_texts, todo_texts = await loop.run_in_executor(
            None, fetch_raw, self.cfg, now - timedelta(days=1), now + WINDOW
        )
        started = time.time()
        result = {
            "cal": parse_events(event_texts, self.tz, now=now),
            "todo": parse_todos(todo_texts, self.tz),
        }
        log.debug("calendar parsed in %.2fs", time.time() - started)
        return result
