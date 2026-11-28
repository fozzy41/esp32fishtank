# Tide Pool

An animated rock pool for M5Stack ESP32 displays. The water rises and falls with
a tide cycle. At low tide the rocks come out of the water, the kelp floats flat
on the surface, the anemones on the rocks close up and the fish crowd into what's
left of the pool. There's also a hermit crab, starfish, bubbles and light
shimmering through the water.

![Tab5 preview: high, falling, low and rising tide](docs/preview-tab5.png)

| Target | Device | Screen | Rendered at |
|---|---|---|---|
| `tab5` (default) | M5Stack Tab5, ESP32-P4 | 1280×720 | 640×360, scaled 2× |
| `cardputer` | M5Stack Cardputer, ESP32-S3 | 240×135 | native |
| `stopwatch` | M5Stack StopWatch, ESP32-S3R8 | 466×466 round AMOLED | 233×233, scaled 2× |

One source tree runs on all three. M5Unified detects the board when it starts.

## Build and flash

Install [PlatformIO](https://platformio.org/install), plug the device in over
USB-C, and run:

```sh
pio run -e tab5      -t upload
pio run -e cardputer -t upload
pio run -e stopwatch -t upload
```

Add `-t monitor` (or run `pio device monitor`) to see the board it detected
and the frame rate.

If an upload won't start, put the device in download mode and try again:
- **Tab5:** hold the reset button for about 2 s.
- **Cardputer:** hold `G0` while you plug it in.
- **StopWatch:** see M5Stack's StopWatch docs for its download-mode button.

## Controls

| Action | Touch (Tab5, StopWatch) | Button (Cardputer `G0`, StopWatch) |
|---|---|---|
| Drop food | Tap where you want it | Press |
| Show/hide tide gauge | Long-press | Long-press |

## Settings

`src/config.h` holds the settings. Override any of them with `build_flags` in
`platformio.ini`:

| Setting | Default | What it does |
|---|---|---|
| `TP_TIDE_PERIOD_S` | `300` | Seconds per full tide cycle. `44712` is a real 12 h 25 min tide. |
| `TP_MAX_CANVAS` | per target | Longest side of the off-screen canvas. Lower = faster, chunkier. |
| `TP_BRIGHTNESS` | `160` | Backlight, 0–255. |
| `TP_SHOW_HUD` | `1` | Show the tide gauge at boot. |
| `TP_SEED` | — | Changes the layout of rocks, kelp and anemones. |

## Notes

- This uses the [pioarduino](https://github.com/pioarduino/platform-espressif32)
  platform (55.03.39, Arduino core 3.3.9) because it supports the ESP32-P4.
  M5GFX and M5Unified are pinned to 0.3.0.
- The `tab5` target uses pioarduino's `m5stack-tab5-p4` board, which is meant
  for P4 chips older than revision 3.0. If your Tab5 reports chip revision v3.x,
  change `board` to `esp32-p4_r3` and keep the M5Unified dependency.
- The `stopwatch` target uses a generic ESP32-S3 board set up for 16 MB flash
  and 8 MB octal PSRAM.
