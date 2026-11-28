"""Snapshot assembly, limits/trimming and encryption."""

from __future__ import annotations

import copy
import json
import secrets
import time
from dataclasses import dataclass
from typing import Any

from .crypto import seal
from .protocol import MAX_CAL, MAX_ITEMS, MAX_JSON, MAX_SGV, MAX_TODO

#: Text fields that may be shortened to fit, per section.
DEFAULT_TEXT_CAP = 64
TEXT_CAPS = (48, 32, 24, 16, 10)
SECTION_ORDER = ("g", "w", "lab", "cal", "todo")


def sort_todos(todos: list[dict[str, Any]], now: float | None = None) -> list[dict[str, Any]]:
    """Order reminders per the spec and drop private ``_`` keys.

    Overdue first; then by due date, with undated (``due`` 0) after dated ones;
    then priority 1 (high) .. 9 (low), with 0 (none) last; then title.
    """
    now = time.time() if now is None else now

    def key(t: dict[str, Any]) -> tuple[Any, ...]:
        due = int(t.get("due") or 0)
        deadline = int(t.get("_eod") or due)
        overdue = bool(due) and deadline < now
        pri = int(t.get("pri") or 0)
        return (0 if overdue else 1, 0 if due else 1, due, pri if pri else 10, str(t.get("t", "")).lower())

    return [{k: v for k, v in t.items() if not k.startswith("_")} for t in sorted(todos, key=key)]


def sort_items(items: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """Down services first; otherwise keep the source's order."""
    return sorted(items, key=lambda i: 0 if i.get("ok") is False else 1)


def to_json(snapshot: dict[str, Any]) -> bytes:
    return json.dumps(snapshot, separators=(",", ":"), ensure_ascii=False).encode("utf-8")


def _cap_text(snap: dict[str, Any], cap: int) -> None:
    def cut(obj: dict[str, Any], key: str) -> None:
        v = obj.get(key)
        if isinstance(v, str) and len(v) > cap:
            obj[key] = v[:cap].rstrip()

    if isinstance(snap.get("w"), dict):
        cut(snap["w"], "desc")
    lab = snap.get("lab")
    if isinstance(lab, dict):
        cut(lab, "note")
        for it in lab.get("items") or []:
            cut(it, "n")
    for ev in snap.get("cal") or []:
        cut(ev, "t")
        cut(ev, "loc")
    for td in snap.get("todo") or []:
        cut(td, "t")


def apply_limits(snapshot: dict[str, Any], max_json: int = MAX_JSON) -> dict[str, Any]:
    """Return a copy that satisfies every protocol limit.

    Lists are capped (40 sgv, 8 items, 8 cal, 8 todo) and text is capped at 64
    characters. If the JSON is still over ``max_json`` bytes, text is cut
    further, then list tails are dropped (longest list first) until it fits.
    """
    snap = copy.deepcopy(snapshot)
    g, lab = snap.get("g"), snap.get("lab")
    if isinstance(g, dict) and isinstance(g.get("sgv"), list):
        g["sgv"] = g["sgv"][:MAX_SGV]
    if isinstance(lab, dict) and isinstance(lab.get("items"), list):
        lab["items"] = sort_items(lab["items"])[:MAX_ITEMS]
    if isinstance(snap.get("cal"), list):
        snap["cal"] = snap["cal"][:MAX_CAL]
    if isinstance(snap.get("todo"), list):
        snap["todo"] = snap["todo"][:MAX_TODO]
    _cap_text(snap, DEFAULT_TEXT_CAP)

    for cap in TEXT_CAPS:
        if len(to_json(snap)) <= max_json:
            return snap
        _cap_text(snap, cap)

    while len(to_json(snap)) > max_json:
        lists: list[list[Any]] = [
            lst
            for lst in (
                snap.get("cal"),
                snap.get("todo"),
                lab.get("items") if isinstance(lab, dict) else None,
                g.get("sgv") if isinstance(g, dict) else None,
            )
            if isinstance(lst, list) and lst
        ]
        if not lists:
            raise ValueError("snapshot cannot be trimmed under the size limit")
        max(lists, key=len).pop()
    return snap


def assemble(
    sections: dict[str, Any], *, seq: int, ts: int, tz: str, ota: int, now: float | None = None
) -> dict[str, Any]:
    """Combine section data into a snapshot dict (before limits)."""
    snap: dict[str, Any] = {"v": 1, "seq": seq, "ts": ts}
    if tz:
        snap["tz"] = tz
    snap["ota"] = ota
    for key in SECTION_ORDER:
        value = sections.get(key)
        if value is None:
            continue
        if key == "todo":
            value = sort_todos(value, now=ts if now is None else now)
        snap[key] = value
    return snap


@dataclass(frozen=True)
class Snapshot:
    """A built snapshot: plaintext dict/JSON plus its encrypted envelope."""

    seq: int
    ts: int
    data: dict[str, Any]
    json: bytes
    envelope: bytes
    message_id: int


class SnapshotBuilder:
    """Builds snapshots with strictly increasing ``seq`` and fresh nonces."""

    def __init__(self, key: bytes, tz_posix: str = "") -> None:
        self.key = key
        self.tz_posix = tz_posix
        self._last_seq = 0
        self._message_id = secrets.randbits(32)
        self.current: Snapshot | None = None

    def next_seq(self, now: float) -> int:
        seq = max(int(now * 1000), self._last_seq + 1)
        self._last_seq = seq
        return seq

    @staticmethod
    def content(snapshot: dict[str, Any]) -> dict[str, Any]:
        """The parts of a snapshot that matter for "did it change?"."""
        return {k: v for k, v in snapshot.items() if k not in ("seq", "ts")}

    def preview(self, sections: dict[str, Any], ota: int, now: float | None = None) -> dict[str, Any]:
        """The :meth:`content` a build would have right now, without using up a seq."""
        now = time.time() if now is None else now
        draft = assemble(sections, seq=int(now * 1000), ts=int(now), tz=self.tz_posix, ota=ota)
        return self.content(apply_limits(draft))

    def build(
        self, sections: dict[str, Any], ota: int, now: float | None = None, nonce: bytes | None = None
    ) -> Snapshot:
        now = time.time() if now is None else now
        seq = self.next_seq(now)
        data = apply_limits(assemble(sections, seq=seq, ts=int(now), tz=self.tz_posix, ota=ota))
        payload = to_json(data)
        self._message_id = (self._message_id + 1) & 0xFFFFFFFF
        snap = Snapshot(
            seq=seq,
            ts=int(now),
            data=data,
            json=payload,
            envelope=seal(self.key, payload, nonce),
            message_id=self._message_id,
        )
        self.current = snap
        return snap
