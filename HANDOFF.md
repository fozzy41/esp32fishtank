# Where we left off (Nov 29, 2026)

Notes so the next session (or the next person) can pick up straight away.

## Decided

- **Server:** runs on the home server, which runs **ZimaOS** (Docker apps,
  not Debian). `server/install.sh` uses apt, so it **won't work there**.
  The server goes in as a Docker Compose app instead (to do, below).
- **Bluetooth: only phone ↔ StopWatch.**
  - The Libre 3 sensor talks to the phone as it does now.
  - Glucose reaches the server through LibreLinkUp or Nightscout.
  - The server gathers lab stats, reminders, calendar and weather.
  - The **phone** relays the server's encrypted snapshot to the StopWatch
    over Bluetooth.
  - The server itself doesn't need Bluetooth (`ble.enabled: false`).
- **Phone:** iPhone, **no Mac**.
- **Tab5:** wall dashboard at home over **Wi-Fi**, straight from the server.
  It keeps its USB serial-monitor and flasher page.
- **Cardputer:** not part of the fleet. Leave it out of setup.
- **Toolbox screen:** a Waveshare board with a battery in a 3D-printed case.
  It shows a dashboard and gets its data over **Wi-Fi at home/shop**. The
  exact model is unknown; check the box or the order. The design page
  mentions a 2.8" (320x240) toolbox screen, and the 4.3"/7" are 800x480.
- **GitHub pushes fail (403).** Fix: reconnect GitHub at
  https://claude.ai/connect-github and install the Claude GitHub App on
  `fozzy41/esp32fishtank`. Until then the code only exists in the cloud
  session and in the zip downloads in the chat.

## Open decision: how the iPhone feeds the StopWatch

iOS has no way to script Bluetooth (Shortcuts can't do it), so it needs a
small companion app. Without a Mac, the options are:

1. **Build in GitHub Actions, install with TestFlight.** Needs the Apple
   Developer Program ($99/yr). There's no re-signing, and it runs in the
   background reliably enough for this. *Recommended.*
2. **Build in GitHub Actions, sideload with SideStore or AltStore.** Free, but
   it needs a Windows or Linux PC once to set up, and the app has to be
   re-signed every 7 days. SideStore can do that from the phone.
3. **Stopgap, no app:** the StopWatch uses Wi-Fi at home and your iPhone's
   Personal Hotspot when you're out. It fetches the same encrypted snapshot
   from the server over the internet, e.g. through a Cloudflare Tunnel. The
   snapshot is encrypted and authenticated, so exposing that endpoint is
   safe. Costs phone battery, and the hotspot has to be on.

## Next steps

1. Fix GitHub access so this can be pushed.
2. ZimaOS:
   - Add a ZimaOS-ready `docker-compose.yml`: no apt and no Bluetooth, the
     fleet image plus Radicale, with paths under `/DATA/AppData/tidepool`.
   - Add a small "first-run" web page or CLI that writes `config.yaml`.
   - Write the import steps for ZimaOS (App Store → "+" → Install a
     customized app → import the compose file).
3. Make `src/secrets.h` on the laptop, from the key the server prints.
4. Flash the Tab5 and StopWatch over USB from the laptop:
   `pio run -e tab5 -t upload`, `pio run -e stopwatch -t upload`.
5. Choose the iPhone option above, then build the companion app.
6. Identify the Waveshare toolbox board and add a `toolbox` build for it,
   on Wi-Fi.
7. Optional: install Claude Code on the laptop and run `claude remote-control`
   in the repo folder, so Claude can drive the setup there.
