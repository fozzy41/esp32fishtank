"""HTTP: the Wi-Fi fallback endpoint, health JSON and a read-only status page.

- ``GET /api/snapshot.bin``: current envelope (application/octet-stream)
- ``GET /api/health``: JSON for humans and monitoring
- ``GET /api/firmware``: firmware the Tab5 can flash to other ESP boards
- ``GET /firmware/...``: the firmware files themselves
- ``GET /``: status page showing the *decrypted* snapshot. Anyone on the LAN
  who can reach the port can read it; see README "Security".
"""

from __future__ import annotations

import html
import json
import logging
from datetime import datetime
from typing import TYPE_CHECKING, Any

from aiohttp import web

from .firmware import build_dirs, firmware_dir, list_firmware, resolve_build_file

if TYPE_CHECKING:
    from .app import FleetServer

log = logging.getLogger(__name__)

SERVER_KEY: web.AppKey[FleetServer] = web.AppKey("fleet", object)  # type: ignore[arg-type]


async def snapshot_bin(request: web.Request) -> web.Response:
    snap = request.app[SERVER_KEY].current()
    if snap is None:
        return web.Response(status=503, text="no snapshot yet\n")
    return web.Response(
        body=snap.envelope,
        content_type="application/octet-stream",
        headers={"Cache-Control": "no-store", "X-Tidepool-Seq": str(snap.seq)},
    )


async def health(request: web.Request) -> web.Response:
    return web.json_response(request.app[SERVER_KEY].health(), dumps=lambda o: json.dumps(o, indent=1))


def _when(ts: Any, tz: Any, fmt: str = "%a %d %b %H:%M") -> str:
    if not isinstance(ts, (int, float)) or ts <= 0:
        return "-"
    return datetime.fromtimestamp(ts, tz).strftime(fmt)


def _rows(rows: list[tuple[str, Any]]) -> str:
    return "".join(f"<tr><th>{html.escape(k)}</th><td>{html.escape(str(v))}</td></tr>" for k, v in rows)


def render_status(server: FleetServer) -> str:
    snap = server.current()
    h = server.health()
    tz = server.cfg.tz
    e = html.escape
    parts: list[str] = []

    src_rows = "".join(
        f"<tr><th>{e(name)}</th><td class={'ok' if s['ok'] else 'bad'}>{'ok' if s['ok'] else 'error'}</td>"
        f"<td>{'-' if s['age'] is None else str(s['age']) + ' s ago'}</td><td>{e(s['error'] or '')}</td></tr>"
        for name, s in h["sources"].items()
    )
    parts.append(f"<h2>Sources</h2><table>{src_rows or '<tr><td>none configured</td></tr>'}</table>")

    ble = h["ble"]
    disp_rows = "".join(
        f"<tr><th>{e(d['name'] or d['address'])}</th><td class={'ok' if d['connected'] else 'bad'}>"
        f"{'connected' if d['connected'] else 'not connected'}</td>"
        f"<td>seq {e(str(d['last_write_seq']))} accepted={e(str(d['accepted']))}</td>"
        f"<td>{e(json.dumps(d['status']) if d['status'] else '')}</td><td>{e(d['last_error'] or '')}</td></tr>"
        for d in h["displays"]
    )
    ble_line = "Bluetooth: " + ("available" if ble["available"] else f"unavailable ({ble['error'] or 'starting'})")
    parts.append(f"<h2>Displays (BLE)</h2><p>{e(ble_line)}</p><table>{disp_rows or '<tr><td>none seen yet</td></tr>'}</table>")

    if snap is None:
        parts.append("<p>No snapshot yet.</p>")
    else:
        d = snap.data
        head = [("seq", d["seq"]), ("time", _when(d["ts"], tz, "%Y-%m-%d %H:%M:%S")),
                ("ota until", _when(d.get("ota"), tz)), ("JSON bytes", len(snap.json)),
                ("envelope bytes", len(snap.envelope))]
        parts.append(f"<h2>Snapshot</h2><table>{_rows(head)}</table>")
        if g := d.get("g"):
            latest = g["sgv"][0] if g.get("sgv") else None
            rows = [("latest", f"{latest[1]} mg/dL at {_when(latest[0], tz, '%H:%M')}" if latest else "-"),
                    ("direction", g.get("dir")), ("time in range 24 h", f"{g.get('tir', '-')} %"),
                    ("IOB", g.get("iob", "-")), ("COB", g.get("cob", "-")), ("source", g.get("src"))]
            parts.append(f"<h3>Glucose</h3><table>{_rows(rows)}</table>")
        if w := d.get("w"):
            rows = [("now", f"{w.get('t', '-')} {w.get('unit')} (feels {w.get('feels', '-')})"),
                    ("today", f"{w.get('lo', '-')} to {w.get('hi', '-')}"), ("sky", w.get("desc", "-")),
                    ("rain at", _when(w.get("rain_at"), tz, "%H:%M")), ("sunset", _when(w.get("sunset"), tz, "%H:%M")),
                    ("US AQI", w.get("aqi", "-"))]
            parts.append(f"<h3>Weather</h3><table>{_rows(rows)}</table>")
        if lab := d.get("lab"):
            rows = [(k, lab[k]) for k in ("cpu", "mem", "disk", "temp", "gpu", "up", "down", "note", "warn") if k in lab]
            rows += [(it["n"], "ok" if it["ok"] else "DOWN") for it in lab.get("items", [])]
            parts.append(f"<h3>Lab</h3><table>{_rows(rows)}</table>")
        if "cal" in d:
            rows = [(_when(ev["s"], tz, "%a %d %b" if ev["all"] else "%a %d %b %H:%M"),
                     ev["t"] + (f" ({ev['loc']})" if ev.get("loc") else "")) for ev in d["cal"]]
            parts.append(f"<h3>Calendar</h3><table>{_rows(rows) or '<tr><td>nothing coming up</td></tr>'}</table>")
        if "todo" in d:
            rows = [(_when(t["due"], tz) if t["due"] else "no date", f"{t['t']} (pri {t['pri']})") for t in d["todo"]]
            parts.append(f"<h3>Reminders</h3><table>{_rows(rows) or '<tr><td>all done</td></tr>'}</table>")
        parts.append(f"<h3>Raw JSON</h3><pre>{e(json.dumps(d, indent=1, ensure_ascii=False))}</pre>")

    return f"""<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="refresh" content="30"><title>Tidepool fleet</title>
<style>
body{{font:14px/1.4 system-ui,sans-serif;margin:16px;max-width:900px;background:#fff;color:#111}}
table{{border-collapse:collapse;margin-bottom:8px}}th,td{{text-align:left;padding:2px 10px 2px 0;vertical-align:top}}
th{{font-weight:600}}.ok{{color:#176c2b}}.bad{{color:#b3261e}}pre{{background:#f3f3f3;padding:8px;overflow:auto}}
@media (prefers-color-scheme: dark){{body{{background:#111;color:#eee}}pre{{background:#222}}.ok{{color:#7bd88f}}.bad{{color:#ff8a80}}}}
</style></head><body><h1>Tidepool fleet</h1><p>Read-only. Refreshes every 30 s.
<a href="/api/health">/api/health</a></p>{''.join(parts)}</body></html>"""


async def status_page(request: web.Request) -> web.Response:
    return web.Response(text=render_status(request.app[SERVER_KEY]), content_type="text/html")


def _fw_root(server: FleetServer):
    return firmware_dir(server.cfg.state_file.parent)


async def firmware_list(request: web.Request) -> web.Response:
    return web.json_response(list_firmware(_fw_root(request.app[SERVER_KEY])))


async def firmware_file(request: web.Request) -> web.StreamResponse:
    rel = request.match_info["path"]
    if rel.startswith("builds/"):
        built = resolve_build_file(rel[len("builds/"):], build_dirs())
        if built is None:
            raise web.HTTPNotFound()
        return web.FileResponse(built, headers={"Content-Type": "application/octet-stream"})
    root = _fw_root(request.app[SERVER_KEY]).resolve()
    path = (root / rel).resolve()
    try:
        path.relative_to(root)
    except ValueError:
        raise web.HTTPNotFound()
    if not path.is_file() or path.suffix.lower() != ".bin":
        raise web.HTTPNotFound()
    return web.FileResponse(path, headers={"Content-Type": "application/octet-stream"})


def make_app(server: FleetServer) -> web.Application:
    app = web.Application()
    app[SERVER_KEY] = server
    app.router.add_get("/", status_page)
    app.router.add_get("/api/snapshot.bin", snapshot_bin)
    app.router.add_get("/api/health", health)
    app.router.add_get("/api/firmware", firmware_list)
    app.router.add_get("/firmware/{path:.+}", firmware_file)
    return app


async def start_http(server: FleetServer) -> web.AppRunner:
    runner = web.AppRunner(make_app(server), access_log=None)
    await runner.setup()
    site = web.TCPSite(runner, server.cfg.http.bind, server.cfg.http.port)
    await site.start()
    log.info("HTTP listening on %s:%d", server.cfg.http.bind, server.cfg.http.port)
    return runner
