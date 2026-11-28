# Tidepool fleet protocol (v1)

The fleet server gathers glucose, weather, lab stats, calendar and reminders
into one **snapshot**. It delivers the snapshot to every display:

1. **Bluetooth LE (primary).** The server is the BLE central. Each display is a
   peripheral that advertises the Tidepool service. The server connects to
   every display it finds, stays connected, and writes the snapshot whenever
   it changes, and at least every 60 s.
2. **Wi-Fi (fallback).** If a display hasn't received a valid snapshot over
   BLE for 3 minutes, it turns Wi-Fi on and polls the server over HTTP for the
   same encrypted snapshot every 60 s. If the server can't be reached either,
   the display fetches glucose straight from Nightscout, as before.

Both transports carry the same encrypted envelope, so nothing readable crosses
Bluetooth or the LAN, and a display only accepts snapshots made with the shared
key.

## Envelope

```
offset  size  field
0       3     magic  "TP1" (ASCII)
3       12    nonce  (random per snapshot)
15      n     ciphertext  (AES-256-GCM of the UTF-8 JSON snapshot)
15+n    16    GCM tag
```

- Key: 32 bytes, configured as 64 hex characters (`FLEET_KEY`). It's the same
  on the server and every display.
- Additional authenticated data (AAD): the 3 ASCII bytes `TP1`.
- Maximum envelope size: 16384 bytes. The server trims lists to stay under
  12 KB of JSON.

## Snapshot JSON (plaintext inside the envelope)

Keys are short to keep BLE transfers quick. Any section may be missing.
Missing numeric fields mean "unknown". All times are unix seconds (UTC).

```json
{
  "v": 1,
  "seq": 1764351234567,
  "ts": 1764351234,
  "tz": "EST5EDT,M3.2.0,M11.1.0",
  "ota": 0,

  "g": {
    "src": "nightscout",
    "units": "mgdl",
    "sgv": [[1764351054, 124], [1764350754, 118]],
    "dir": "FortyFiveUp",
    "tir": 70,
    "iob": 1.2,
    "cob": 18,
    "low": 70, "high": 180
  },

  "w": {
    "t": 64, "feels": 62, "hi": 70, "lo": 51,
    "code": 2, "desc": "Partly cloudy",
    "rain_at": 1764363600,
    "sunset": 1764369480,
    "aqi": 31,
    "unit": "F"
  },

  "lab": {
    "cpu": 23, "mem": 37, "disk": 61, "temp": 48, "gpu": 61,
    "up": 11, "down": 1,
    "items": [{"n": "immich", "ok": false}, {"n": "nextcloud", "ok": true}],
    "note": "Backups 31 h ago", "warn": true
  },

  "cal": [
    {"s": 1764357600, "e": 1764361200, "t": "Dentist", "loc": "Main St", "all": false}
  ],

  "todo": [
    {"t": "Pick up filament", "due": 1764374400, "pri": 1}
  ]
}
```

| Field | Meaning |
|---|---|
| `seq` | Strictly increasing per server. It's the server clock in milliseconds. A display ignores any snapshot whose `seq` isn't greater than the last one it accepted. |
| `ts` | Server time. Displays without NTP (Bluetooth-only) set their clock from it. They also reject snapshots more than 30 min older than their own clock, once the clock is set. |
| `tz` | POSIX time zone the server wants displays to use. Optional; a display's own `TP_TZ` wins if set. |
| `ota` | Unix time until which displays should keep Wi-Fi on for over-the-air updates. 0 means none. The `fleet ota` command sets it. |
| `g.sgv` | Newest first, up to 40 readings (about 3 h), mg/dL. |
| `g.dir` | Nightscout direction name (`DoubleUp`, `SingleUp`, `FortyFiveUp`, `Flat`, `FortyFiveDown`, `SingleDown`, `DoubleDown`, or `NONE`). |
| `g.tir` | Percent of readings in range over the last 24 h. |
| `w.code` | WMO weather code from Open-Meteo. |
| `w.rain_at` | Start of the next hour with ≥ 50 % precipitation probability in the next 12 h, or 0. |
| `lab.items` | Up to 8 services. Down ones come first. |
| `cal` | Up to 8 events from now through 7 days out, soonest first. `all` marks an all-day event. |
| `todo` | Up to 8 open reminders. Overdue first, then by due date (0 = no date), then priority (1 = high, 9 = low, 0 = none). |

## Bluetooth LE

| | UUID |
|---|---|
| Service | `7d1a0001-5c3b-4f2a-9e57-1d0c7a7e7001` |
| Snapshot (write, write without response) | `7d1a0002-5c3b-4f2a-9e57-1d0c7a7e7001` |
| Status (read, notify) | `7d1a0003-5c3b-4f2a-9e57-1d0c7a7e7001` |

- Advertised name: `TP-<hostname>`, e.g. `TP-tidepool-pocket`. The service UUID
  is in the advertisement so the server can filter scans.
- The server requests the largest MTU it can (displays allow 517).
- **Chunking.** The envelope is split into chunks, each written to the Snapshot
  characteristic *with response*:

  ```
  offset  size  field
  0       4     message id  (uint32 little-endian, new for each envelope)
  4       2     chunk index (uint16 LE, from 0)
  6       2     chunk count (uint16 LE)
  8       ...   chunk data  (up to MTU - 3 - 8 bytes)
  ```

  The display reassembles the chunks of the current message id. A chunk with a
  new message id discards any partial message. When all chunks have arrived,
  the display decrypts and applies the snapshot.
- **Status** is a small plaintext JSON the server may read after a write:
  `{"host":"tidepool-pocket","role":"pocket","fw":"Nov 28 2026 20:54:41","bat":82,"seq":1764351234567,"wifi":false}`.
  `seq` is the last snapshot the display accepted, so the server can tell
  whether a write landed.

## HTTP (Wi-Fi fallback)

`GET http://<server>:8787/api/snapshot.bin`

The response is the same envelope (`application/octet-stream`), with no
authentication beyond the encryption. Displays find the server through
`FLEET_SERVER` in `secrets.h`, e.g. `http://lab.local:8787`.

`GET /api/health` returns `{"ok":true,"seq":...,"displays":[...]}` for
humans and monitoring.
