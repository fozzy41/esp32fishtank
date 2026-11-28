import json

from tidepool_fleet.crypto import open_envelope, parse_key
from tidepool_fleet.protocol import MAX_JSON
from tidepool_fleet.snapshot import SnapshotBuilder, apply_limits, assemble, sort_todos, to_json
from tidepool_fleet.state import ota_value, set_ota_window, StateWatcher

KEY = parse_key("ab" * 32)
NOW = 1764351000


def big_sections(n: int = 100, title_len: int = 200) -> dict:
    return {
        "g": {"src": "nightscout", "units": "mgdl", "sgv": [[NOW - i * 300, 100 + i] for i in range(n)], "dir": "Flat"},
        "w": {"t": 64, "desc": "Partly cloudy", "unit": "F"},
        "lab": {"cpu": 1, "items": [{"n": f"svc{i}" + "x" * title_len, "ok": i % 3 != 0} for i in range(n)]},
        "cal": [{"s": NOW + i, "e": NOW + i + 60, "t": "Event " + "é" * title_len, "loc": "L" * title_len, "all": False} for i in range(n)],
        "todo": [{"t": "Todo " + "t" * title_len, "due": 0, "pri": 0} for _ in range(n)],
    }


def test_lists_are_capped():
    snap = apply_limits(assemble(big_sections(), seq=1, ts=NOW, tz="UTC0", ota=0))
    assert len(snap["g"]["sgv"]) == 40
    assert snap["g"]["sgv"][0][0] == NOW  # newest first kept
    assert len(snap["lab"]["items"]) == 8
    assert len(snap["cal"]) == 8
    assert len(snap["todo"]) == 8
    assert len(to_json(snap)) <= MAX_JSON


def test_down_items_come_first():
    items = [{"n": "a", "ok": True}, {"n": "b", "ok": False}, {"n": "c", "ok": True}, {"n": "d", "ok": False}]
    snap = apply_limits({"lab": {"items": items}})
    assert [i["n"] for i in snap["lab"]["items"]] == ["b", "d", "a", "c"]


def test_titles_capped_at_64_by_default():
    snap = apply_limits({"cal": [{"s": 1, "e": 2, "t": "x" * 100, "all": False}]})
    assert len(snap["cal"][0]["t"]) == 64


def test_oversized_snapshot_is_truncated_under_12kb():
    # Simulate a huge snapshot with a tight limit to exercise every trimming stage.
    raw = assemble(big_sections(title_len=60), seq=1, ts=NOW, tz="UTC0", ota=0)
    for limit in (12 * 1024, 4000, 2500, 1200):
        snap = apply_limits(raw, max_json=limit)
        assert len(to_json(snap)) <= limit
    # Text gets shortened before anything is dropped.
    snap = apply_limits(raw, max_json=4000)
    assert all(len(ev["t"]) <= 48 for ev in snap["cal"])


def test_unicode_is_utf8_and_not_split():
    snap = apply_limits({"cal": [{"s": 1, "e": 2, "t": "🐟" * 100, "all": False}]}, max_json=200)
    data = to_json(snap)
    assert len(data) <= 200
    json.loads(data.decode("utf-8"))


def test_missing_sections_are_omitted():
    snap = assemble({"w": {"t": 1}}, seq=5, ts=NOW, tz="", ota=0)
    assert set(snap) == {"v", "seq", "ts", "ota", "w"}
    assert snap["v"] == 1


def test_todo_sorting():
    now = NOW
    todos = [
        {"t": "undated low", "due": 0, "pri": 9},
        {"t": "undated none", "due": 0, "pri": 0},
        {"t": "undated high", "due": 0, "pri": 1},
        {"t": "later high", "due": now + 7200, "pri": 1},
        {"t": "soon none", "due": now + 3600, "pri": 0},
        {"t": "soon high", "due": now + 3600, "pri": 1},
        {"t": "overdue recent", "due": now - 60, "pri": 9},
        {"t": "overdue old", "due": now - 86400 * 3, "pri": 0},
        # A date-only reminder due today: not overdue until the day ends.
        {"t": "today date-only", "due": now - 3600 * 12, "pri": 0, "_eod": now + 3600 * 12},
    ]
    out = sort_todos(todos, now=now)
    assert [t["t"] for t in out] == [
        "overdue old",
        "overdue recent",
        "today date-only",
        "soon high",
        "soon none",
        "later high",
        "undated high",
        "undated low",
        "undated none",
    ]
    assert all(not any(k.startswith("_") for k in t) for t in out)


def test_builder_seq_strictly_increasing_and_envelope_decrypts():
    b = SnapshotBuilder(KEY, "EST5EDT,M3.2.0,M11.1.0")
    s1 = b.build({"w": {"t": 1}}, ota=0, now=NOW)
    s2 = b.build({"w": {"t": 1}}, ota=0, now=NOW)  # same clock: still increases
    s3 = b.build({"w": {"t": 1}}, ota=0, now=NOW - 10)  # clock went backwards
    assert s1.seq == NOW * 1000
    assert s1.seq < s2.seq < s3.seq
    assert s1.message_id != s2.message_id
    plain = json.loads(open_envelope(KEY, s3.envelope))
    assert plain == s3.data
    assert plain["seq"] == s3.seq and plain["ts"] == NOW - 10
    assert plain["tz"] == "EST5EDT,M3.2.0,M11.1.0"


def test_preview_matches_content():
    b = SnapshotBuilder(KEY)
    sections = big_sections(n=12)
    snap = b.build(sections, ota=0, now=NOW)
    assert b.preview(sections, 0, now=NOW) == b.content(snap.data)


def test_ota_state_file(tmp_path):
    path = tmp_path / "state.json"
    w = StateWatcher(path)
    assert ota_value(w.state) == 0
    until = set_ota_window(path, 15, now=NOW)
    assert until == NOW + 900
    assert w.poll() is True
    assert ota_value(w.state, now=NOW) == NOW + 900
    assert ota_value(w.state, now=NOW + 901) == 0
    set_ota_window(path, 0)
    w.poll()
    assert ota_value(w.state) == 0
