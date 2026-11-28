# Tidepool fleet

Firmware for the Tidepool screens: small displays that show your glucose and
home-lab status, with fish swimming behind them.

This repo currently has:

- **Pocket face** for the **M5Stack StopWatch** (`stopwatch` build). It shows
  the clock, glucose from Nightscout, a 3-hour ring and fleet stats over one of
  six keychain aquariums.
- **Rock pool**: a standalone animated tide pool for the Tab5, Cardputer and
  StopWatch. It shows no data.

The fleet server and the other faces (7″ and 4.3″ walls, 2.8″ toolbox,
e-ink brain map) come next.

## Pocket face (StopWatch)

![Pocket face over each of the six bowls](docs/pocket-faces.png)

| Part | What it shows |
|---|---|
| Outer ring | The last 3 hours of readings, one segment per 5 minutes, starting at 12 o'clock. Teal is in range, amber is high, red is low. |
| Top | Clock, Wi-Fi, battery, weather (from the fleet server). |
| Middle | Current glucose and Nightscout trend arrow. Then the change since the last reading, its age, and time in range over 24 h. |
| Bottom | CPU, temperature, disk and memory, then services and one note from the fleet server. |

If the newest reading is more than 15 minutes old, the number turns grey and
the age turns red.

![Low and falling, and stale with no Wi-Fi](docs/pocket-states.png)

### The six bowls

![Goldfish bowl, reef, jellyfish, deep sea, koi pond, betta](docs/pocket-bowls.png)

Goldfish bowl, reef, jellyfish, deep sea, koi pond, betta. Food you drop sinks
(or floats, on the koi pond) and the fish go after it. The StopWatch remembers
the last bowl you were on.

### Controls

| Action | Buttons | Touch |
|---|---|---|
| Drop food | Feed button | Tap |
| Next bowl | Next button | Swipe left or right |
| Data face on/off (bowl only) | Hold the next button | – |
| Wake the screen | Any button | Touch, or lift the watch |
| Snooze an alert for 30 min | Any button | – |

The feed button is `BtnA` and the next button is `BtnB`. If they end up on the
wrong sides, build with `-DTP_SWAP_BUTTONS=1`.

The screen turns off after 20 s with no input.

### Low alerts

The StopWatch vibrates three times and turns the screen on when a new reading:
- is at or below 70 mg/dL, or
- drops 15 mg/dL or more in 5 minutes while under 100.

It buzzes once per new reading, so roughly every 5 minutes while the condition
lasts. Any button snoozes it for 30 minutes.

**This is a convenience display, not a medical device.** Keep using your CGM's
own app and alarms.

### Setup

1. Copy `src/pocket/secrets.example.h` to `src/pocket/secrets.h`. The copy is
   git-ignored.
2. Fill in your Wi-Fi, your Nightscout URL and a Nightscout token:
   - In Nightscout, open **Admin Tools**, add a subject with the `readable`
     role, and copy its token.
   - Use the `https://` address of your site.
3. Set your time zone (`TP_TZ`). The file has examples.
4. Flash it:

   ```sh
   pio run -e stopwatch -t upload
   pio device monitor        # optional: shows Wi-Fi, readings and fps
   ```

Without `secrets.h` the face runs on demo data and shows **DEMO** at the top.

How it fetches data:
- It polls Nightscout every 60 s from `/api/v1/entries/sgv.json?count=288`.
- HTTPS certificates are checked against ESP-IDF's built-in root certificate
  bundle, so the token isn't sent to a server that can't prove it's your site.
- After the first sync the clock is saved to the StopWatch's RTC, so the time
  is right at boot before Wi-Fi connects.

### Fleet server format

Until the fleet server exists, the stats row shows dashes. Set `FLEET_URL` to
any URL that returns JSON like this; every field is optional:

```json
{
  "cpu": 23, "temp": 48, "disk": 61, "mem": 37,
  "services_up": 5, "services_down": 0,
  "weather_f": 64,
  "note": "Toolbox 18%", "note_level": "warn"
}
```

### Settings

These are in `src/pocket/config.h`. Override any of them with `build_flags`.

| Setting | Default | |
|---|---|---|
| `TP_MMOL` | `0` | `1` shows mmol/L. |
| `TP_LOW` / `TP_HIGH` | `70` / `180` | Range for colors and time in range (mg/dL). |
| `TP_ALERT_LOW` | `70` | Buzz at or below this. |
| `TP_ALERT_FALL` / `TP_ALERT_FALL_BELOW` | `15` / `100` | Buzz when falling this fast below this level. |
| `TP_STALE_MIN` | `15` | Minutes until a reading counts as stale. |
| `TP_SNOOZE_MIN` | `30` | Alert snooze after a button press. |
| `TP_SLEEP_S` | `20` | Screen-off timeout; `0` keeps it on. |
| `TP_BRIGHTNESS` | `170` | 0–255. |
| `TP_POLL_S` | `60` | Polling interval for Nightscout and the fleet server. |

## Rock pool

![Rock pool on the Tab5 at high, falling, low and rising tide](docs/rockpool-tab5.png)

An animated rock pool on a tide cycle:
- At low tide the rocks come out of the water, the kelp floats flat and the
  rock anemones close.
- Tap or press the button to drop food. Long-press toggles the tide gauge.

```sh
pio run -e rockpool-tab5      -t upload   # Tab5, 1280x720 (drawn at 640x360, scaled 2x)
pio run -e rockpool-cardputer -t upload   # Cardputer, 240x135
pio run -e rockpool-stopwatch -t upload   # StopWatch, 466x466 round
```

Its settings are in `src/rockpool/config.h`. `TP_TIDE_PERIOD_S` defaults to
300 s; set it to `44712` for a real 12 h 25 min tide.

## Build notes

- This uses [pioarduino](https://github.com/pioarduino/platform-espressif32)
  55.03.39 (Arduino core 3.3.9) because it supports the ESP32-P4 in the Tab5.
  M5GFX and M5Unified are pinned to 0.3.0, and ArduinoJson to 7.4.2.
- The StopWatch builds use a generic ESP32-S3 board set up for its 16 MB flash
  and 8 MB octal PSRAM.
- The Tab5 build uses pioarduino's `m5stack-tab5-p4` board, which is for P4
  chips older than revision 3.0. If your Tab5 reports chip revision v3.x at
  boot, change `board` to `esp32-p4_r3`.
- If an upload won't start, put the device in download mode and retry:
  - **Tab5:** hold reset for about 2 s.
  - **Cardputer:** hold `G0` while plugging in.
  - **StopWatch:** see M5Stack's StopWatch docs.
