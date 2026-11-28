# Tidepool fleet

Small screens around the house that show your glucose, calendar, reminders,
lab stats, weather and the time, with fish swimming behind them.

```
  Nightscout ─┐
  Open-Meteo ─┤                       Bluetooth (encrypted)   ┌─ StopWatch  (pocket)
  Radicale  ──┼──► fleet server ──────────────────────────────┼─ Tab5       (wall)
  lab stats ──┘    (your lab box)     Wi-Fi fallback          └─ Cardputer  (toolbox)
```

- **The fleet server** (`server/`) runs on your lab machine. It gathers:
  - glucose from Nightscout, or straight from LibreLinkUp
  - weather from Open-Meteo
  - lab stats from the host, Docker and health checks
  - your calendar and reminders from a self-hosted Radicale

  It pushes all of it to every display **over Bluetooth**, encrypted with a
  shared key.
- **The displays** use Wi-Fi only as a fallback. If Bluetooth has been quiet for
  3 minutes, they poll the server over Wi-Fi. If the server can't be reached at
  all, they fetch glucose straight from Nightscout. Wi-Fi turns itself off
  again once Bluetooth is delivering.
- **Calendar and reminders** are self-hosted with Radicale on the lab. Your
  phone's own Calendar and Reminders apps sync to it over CalDAV (see
  [server/README.md](server/README.md)).

## The displays

Everything is drawn at full panel resolution:
- Text is pre-rendered at exact sizes in Outfit, the typeface from the design
  page.
- Shapes are anti-aliased.
- Background gradients are dithered so they don't band.

Every display has a **Settings** screen with these options:

| Setting | Options |
|---|---|
| Theme | Deep water, 90s jet ski, Midnight, Night, Paper |
| Background | Fish (animated scene behind the data) or Plain |
| Bluetooth | On, Off |
| Wi-Fi | Fallback only, Always on, Off |
| Brightness | 20 % to 100 % |
| Screen off | 10 s, 20 s, 1 min, 5 min, Never |
| Glucose units | mg/dL, mmol/L |
| Clock | 12 h, 24 h |
| Updates | Opens over-the-air updates for 15 min |
| Link | Read-only: where data is coming from, and the IP address |

### StopWatch: pocket face

![StopWatch pages: glucose, next up, agenda, lab & weather, bowl, and a low alert](docs/pocket-pages.png)

Pages: **Glucose · Next up · Agenda · Lab & weather · Bowl**.

They sit over one of seven aquariums: goldfish bowl, reef, jellyfish, deep
sea, koi pond, betta, and the tide pool.

![The same face in each theme, and the tide pool bowl](docs/pocket-themes.png)

| | Buttons | Touch |
|---|---|---|
| Drop food | Feed button | Tap |
| Next page | Next button | Swipe up or down |
| Next aquarium | Hold next | Swipe left or right |
| Settings | Hold feed | Long-press |

The watch vibrates on a low or fast-falling reading. Any button snoozes the
alert for 30 minutes. It wakes when you lift it, press a button or touch the
screen.

### Tab5: wall display

![Tab5 pages: dashboard, agenda, tide pool, settings](docs/wall-pages.png)

The dashboard follows the 7″ layout from the design page:
- clock and date, the next event, and weather with rain timing and air quality
- the glucose card, with IOB, COB, time in range and a 3-hour line
- six lab tiles
- Services, Calendar and Reminders panels

There's also a full **Agenda** page and a **Tide pool** page. Swipe left or
right to change page, tap the tide pool to feed it, and long-press for
Settings.

![Tab5 dashboard in the 90s jet ski, Midnight, Night and Paper themes](docs/wall-themes.png)

### Cardputer: toolbox display

![Cardputer pages and themes](docs/toolbox.png)

Pages: **Dashboard · Agenda · Tide pool**. All the controls are on the `G0`
button:

| Press | Action |
|---|---|
| Click | Next page |
| Double-click | Feed the tide pool |
| Hold | Settings |
| In Settings: click | Next row |
| In Settings: hold | Change the value |

## Setup

1. **Server.** Follow [server/README.md](server/README.md):
   - run it with Docker or systemd on the lab
   - create the Radicale user and add the CalDAV account on your phone
   - run `fleet keygen` and put the key in `config.yaml`
2. **Displays.** Copy `src/secrets.example.h` to `src/secrets.h` and fill in:
   - `FLEET_KEY`: the same key as the server
   - `FLEET_SERVER`: e.g. `http://lab.local:8787`
   - `WIFI_SSID` and `WIFI_PASS`
   - `OTA_PASSWORD`
   - Nightscout, optionally, as the last-resort glucose source

   `secrets.h` is git-ignored.
3. **Flash each display once over USB:**

   ```sh
   pio run -e stopwatch -t upload
   pio run -e tab5      -t upload
   pio run -e cardputer -t upload
   ```

The displays appear to the server as `TP-tidepool-pocket`, `TP-tidepool-wall`
and `TP-tidepool-toolbox`. The server finds and connects to them by itself.
Without a fleet key or Nightscout, a display shows demo data.

## Over-the-air updates

Wi-Fi is usually off while Bluetooth is working, so first open an update
window in one of these ways:
- On the display: **Settings → Updates**. It stays open for 15 min.
- From the server: `fleet ota --minutes 15`. This opens every display at once.
- Or set **Wi-Fi → Always on**.

Then push the update:

```sh
export TIDEPOOL_OTA_PASSWORD='your OTA password'
pio run -e stopwatch-ota -t upload     # or tab5-ota, cardputer-ota
```

You can also upload from a phone. Open `http://tidepool-pocket.local/update`
(or `tidepool-wall`, `tidepool-toolbox`), sign in as `admin` with your OTA
password, and upload `.pio/build/<env>/firmware.bin`.

The screen shows progress, and a failed update leaves the old build running.
The browser page sends its password over plain HTTP, so use it only on your
own network. PlatformIO's push uses a challenge, so its password isn't sent in
the clear.

## How it fits together

| Path | What's there |
|---|---|
| `server/` | Fleet server (Python), Radicale, Docker Compose, systemd unit, tests |
| `docs/protocol.md` | The Bluetooth and HTTP protocol: AES-256-GCM envelope, snapshot JSON, chunking |
| `docs/test-vector.json` | A known envelope used to check the firmware and the server agree |
| `src/common/` | Fleet link (BLE, Wi-Fi fallback, decryption), themes, fonts, widgets, Settings, OTA |
| `src/pocket/` | StopWatch app and the seven aquariums |
| `src/wall/` | Tab5 app |
| `src/toolbox/` | Cardputer app |
| `src/rockpool/` | The tide pool scene, shared by all three |
| `tools/mkfont.py` | Regenerates the smooth fonts (`src/common/fonts/`) |

**Snapshot security:**
- A display only accepts a snapshot that decrypts with its key.
- Each snapshot must be newer than the last one it accepted.
- It must also be less than 30 minutes old by the display's clock.

So someone nearby can't feed it a fake glucose reading or replay an old one.

**This is a convenience display, not a medical device.** Keep using your CGM
app's own alarms.

## Build notes

- This uses [pioarduino](https://github.com/pioarduino/platform-espressif32)
  55.03.39 (Arduino core 3.3.9), M5GFX and M5Unified 0.3.0, and ArduinoJson
  7.4.2.
- On the Tab5, Wi-Fi and Bluetooth both go through its ESP32-C6 co-processor.
- The `tab5` env uses the `m5stack-tab5-p4` board, which is for ESP32-P4 chips
  before revision 3.0. If yours reports v3.x at boot, switch to `esp32-p4_r3`.
- The Cardputer has no PSRAM, so it accepts snapshots up to 8 KB. Typical
  snapshots are 2–4 KB.
- Fonts: Outfit, SIL Open Font License 1.1 (`tools/fonts/Outfit-OFL.txt`).
