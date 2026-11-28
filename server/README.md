# Tidepool fleet server

The fleet server runs on your home lab (a Linux box or a Raspberry Pi with
Bluetooth). It collects:

- **glucose** from Nightscout (or, unofficially, straight from LibreLinkUp),
- **weather** from Open-Meteo (free, no key),
- **lab stats**: CPU, memory, disk, temperatures, Docker containers, optional
  HTTP health checks and "backup is too old" notes,
- **calendar events and reminders** from Radicale, a small CalDAV server you
  host yourself and sync with your phone,

and puts it all in one encrypted **snapshot**. It pushes the snapshot to every
M5Stack display over **Bluetooth LE** (the server connects to the displays) and
also serves it over **HTTP** on port 8787 as the Wi-Fi fallback. The wire format
is in [../docs/protocol.md](../docs/protocol.md).

**Quickest:** `sudo ./install.sh` does everything below on Debian, Ubuntu or
Raspberry Pi OS: it installs Docker and BlueZ, asks a few questions, writes
`config.yaml` and the displays' `src/secrets.h`, and starts it all. The rest of
this page is the manual route and the reference.

It also serves **firmware for the Tab5's USB flasher** (see
[Firmware for the Tab5](#9-firmware-for-the-tab5-flasher)).

There are two ways to run it by hand. Pick one:

- **Docker route**: Docker Compose runs both Radicale and the fleet server. Easiest.
- **systemd route**: the fleet server runs as a normal service in a Python
  virtual environment. Radicale can still run in Docker.

Every command below runs in a terminal on the lab machine, from the `server/`
folder of this repository unless it says otherwise.

---

## 1. Check Bluetooth (both routes)

The server talks to the Bluetooth adapter through BlueZ, the standard Linux
Bluetooth service.

```sh
sudo apt install bluez            # Debian / Ubuntu / Raspberry Pi OS (usually already there)
systemctl status bluetooth        # should say "active (running)"
bluetoothctl list                 # shows your adapter, e.g. "Controller B8:27:EB:... lab [default]"
bluetoothctl power on
```

If `bluetoothctl list` shows nothing, the machine has no working adapter. The
server still runs; it just serves HTTP only and says so in `/api/health`. Plug
in a USB Bluetooth dongle and it picks it up within 5 minutes.

The adapter name (usually `hci0`) goes in `ble.adapter` in the config.

---

## 2. Generate the fleet key

All displays and the server share one secret key. It encrypts every snapshot,
so nothing readable crosses Bluetooth or the LAN.

Docker route (nothing to install first):

```sh
docker run --rm python:3.12-slim python -c "import secrets; print(secrets.token_hex(32))"
```

systemd route, once the server is installed (step 5b):

```sh
/opt/tidepool-fleet/venv/bin/fleet keygen
```

You get 64 hex characters. Put the **same** value in two places:

1. `fleet_key:` in `config.yaml` (next step).
2. Every display's `src/secrets.h`:

   ```c
   #define FLEET_KEY    "paste-the-64-hex-characters-here"
   #define FLEET_SERVER "http://lab.local:8787"   // the lab's name or IP, port 8787
   ```

   (These are the names used in `docs/protocol.md`. The display firmware has
   to read them; the server doesn't build or flash the displays.)

Keep the key private. If it leaks, generate a new one and update everything.

---

## 3. Write the config

```sh
cp config.example.yaml config.yaml
chmod 600 config.yaml
nano config.yaml
```

Every setting is explained in the file. The ones you must change:

| Setting | What to put |
|---|---|
| `fleet_key` | the key from step 2 |
| `timezone.posix` / `timezone.iana` | your time zone, both ways (examples in the file) |
| `glucose.nightscout.url` / `token` | your Nightscout site and a token with the "readable" role |
| `weather.lat` / `lon` / `unit` | where you are, F or C |
| `calendar.*` | after step 4 (set `enabled: true`, your Radicale user and password) |

`config.yaml` is git-ignored. Don't commit it.

Any value can be written as `env:NAME` to read it from an environment variable
instead, for example `password: env:RADICALE_PASSWORD`.

---

## 4. Create the Radicale user

Radicale stores your calendars and reminders. It uses a password file,
`radicale/users`, with bcrypt-hashed passwords. Pick a user name (here `me`)
and a password, then either:

```sh
sudo apt install apache2-utils
htpasswd -B -c radicale/users me          # asks for the password twice
```

or, without installing anything:

```sh
docker run --rm httpd:2.4-alpine htpasswd -nbB me 'your-password' > radicale/users
```

To add another person later, run `htpasswd -B radicale/users someone` (no `-c`,
which would overwrite the file) and restart Radicale. Each user only sees their
own calendars.

`radicale/config` already turns on password login (`htpasswd`, `bcrypt`).
`radicale/users` is git-ignored.

In `config.yaml`, set:

```yaml
calendar:
  enabled: true
  url: "http://127.0.0.1:5232/"
  username: "me"
  password: "your-password"
```

---

## 5a. Docker route

Install Docker and the Compose plugin (`docker compose version` should work),
then:

```sh
cd server
docker compose up -d --build
docker compose logs -f fleet          # Ctrl-C to stop watching
```

This starts:

- `radicale` on port 5232, data in `server/data/radicale/`.
- `fleet`, built from `server/Dockerfile`, on port 8787. It uses the host's
  network (so the displays can reach it as `lab.local` and BLE works), the
  host's D-Bus (to reach bluetoothd), and the Docker socket read-only (to count
  containers). It runs as root inside the container, which BlueZ allows without
  extra setup. Its state file is `server/data/fleet/fleet-state.json`.

Notes:

- `config.yaml` must exist before `docker compose up`, or Docker creates an
  empty folder with that name. If that happened: `docker compose down`,
  `rm -r config.yaml`, then step 3.
- Inside the container, `lab.disk_mount: /` is the disk Docker lives on. For
  another disk, add a read-only mount in `docker-compose.yml` (there's an
  example) and point `disk_mount` at it.
- `nvidia-smi` isn't in the image, so the GPU temperature shows up only with
  the systemd route.

Update after pulling new code: `docker compose up -d --build`.

## 5b. systemd route

Needs Python 3.11 or newer (`python3 --version`; Raspberry Pi OS Bookworm has 3.11).

```sh
# A user for the service, allowed to use Bluetooth (and Docker, for container stats).
sudo useradd --system --no-create-home --shell /usr/sbin/nologin tidepool
sudo usermod -aG bluetooth tidepool
sudo usermod -aG docker tidepool        # optional; skip if you don't want container stats

# Install into its own virtual environment.
sudo apt install python3-venv
sudo python3 -m venv /opt/tidepool-fleet/venv
sudo /opt/tidepool-fleet/venv/bin/pip install /path/to/esp32fishtank/server

# Config.
sudo mkdir -p /etc/tidepool-fleet
sudo cp config.yaml /etc/tidepool-fleet/config.yaml
sudo chown root:tidepool /etc/tidepool-fleet/config.yaml
sudo chmod 640 /etc/tidepool-fleet/config.yaml
```

In `/etc/tidepool-fleet/config.yaml`, set
`state_file: /var/lib/tidepool-fleet/fleet-state.json` (systemd creates that
folder for the service).

```sh
sudo cp fleet.service /etc/systemd/system/tidepool-fleet.service
sudo systemctl daemon-reload
sudo systemctl enable --now tidepool-fleet
journalctl -u tidepool-fleet -f
```

Notes:

- Membership in the `docker` group is effectively root access. The server only
  reads the container list, but leave it out if that worries you.
- Radicale: the simplest is still Docker, just that one service:
  `docker compose up -d radicale`. You can also install Radicale with its own
  instructions (https://radicale.org) and copy `radicale/config`.
- Update after pulling new code: rerun the `pip install` line, then
  `sudo systemctl restart tidepool-fleet`.

---

## 6. Check it works

On the lab:

```sh
curl http://localhost:8787/api/health
```

You get something like:

```json
{
 "ok": true,
 "seq": 1764351234567,
 "sources": {
  "glucose":  {"ok": true,  "age": 12,  "error": null, ...},
  "weather":  {"ok": true,  "age": 300, "error": null, ...},
  "lab":      {"ok": true,  "age": 4,   "error": null, ...},
  "calendar": {"ok": false, "age": null, "error": "AuthorizationError: ...", ...}
 },
 "ble": {"enabled": true, "available": true, "error": null, "connected": 2},
 "displays": [
  {"address": "24:58:7C:...", "name": "TP-tidepool-pocket", "connected": true, "mtu": 517,
   "last_write_seq": 1764351234567, "accepted": true,
   "status": {"host": "tidepool-pocket", "bat": 82, "seq": 1764351234567, "wifi": false}, ...}
 ]
}
```

- `sources.*.error` says why a source fails. Each source keeps its last good
  data, so one failing source never blanks the others. Data older than 10
  refresh intervals (at least 10 minutes) is left out of the snapshot.
- `displays[].accepted: true` means the display's Status reported the same
  `seq` the server just wrote, so the write landed.

From any computer on the LAN, open `http://lab.local:8787/` for a status page
with the decoded snapshot (glucose, weather, lab, calendar, reminders, raw JSON).

To see exactly what the displays would get, without starting the server:

```sh
fleet snapshot -c /etc/tidepool-fleet/config.yaml                  # systemd route
docker compose exec fleet fleet snapshot -c /config/config.yaml    # Docker route
```

It fetches every source once, prints the JSON and lists any errors.

---

## 7. Phones: add the calendar and reminders

Radicale speaks CalDAV, which iPhone and Android both understand. Your phone
needs to reach the lab on port 5232 (same Wi-Fi, or your VPN). Use the lab's IP
address if `lab.local` doesn't resolve on the phone.

Create at least one calendar first. Phones can do it, but the easiest is the
Radicale web page: open `http://lab.local:5232/`, log in, and choose
"Create new addressbook or calendar". Make one with type *calendar* (events)
and one with type *tasks* (reminders), or a single *calendar and tasks* for both.

### iPhone (Calendar and Reminders)

1. Settings > Calendar > Accounts > Add Account > Other > **Add CalDAV Account**
   (on newer iOS: Settings > Apps > Calendar > Calendar Accounts).
2. Server: `lab.local` (or the IP). User name and password from step 4.
   Description: anything, e.g. "Lab".
3. Tap Next. Because Radicale here uses plain HTTP, iOS can't verify SSL. When it
   offers, continue without SSL, or open the account's **Advanced Settings**,
   turn **Use SSL** off, set **Port** to `5232`, and **Account URL** to
   `http://lab.local:5232/me/` (your user name at the end).
4. Leave **Calendars** and **Reminders** both on. Reminders uses the same account.
5. In the Reminders app, the account's lists appear under its name. To make new
   reminders go there by default: Settings > Reminders > Default List.

### Android

1. Install **DAVx5** (Play Store or F-Droid) and a tasks app it supports:
   **Tasks.org** or **jtx Board**. Install the tasks app first.
2. DAVx5 > + > **Login with URL and user name**. Base URL
   `http://lab.local:5232/` (or the IP), user name and password from step 4.
   Accept the warning about plain HTTP.
3. Pick the calendars and task lists to sync. Events appear in your normal
   calendar app, reminders in Tasks.org or jtx Board.

### Privacy note

Radicale here runs plain HTTP, so your Radicale password and calendar data
travel unencrypted on your LAN. That's usually acceptable at home. For more,
put a TLS reverse proxy (Caddy, nginx, Traefik) in front, change the port line
in `docker-compose.yml` to `"127.0.0.1:5232:5232"`, and use HTTPS URLs on the
phones.

---

## 8. Over-the-air updates: `fleet ota`

Bluetooth-only displays keep Wi-Fi off. To update their firmware over the air,
ask them to keep Wi-Fi on for a while:

```sh
fleet ota -c /etc/tidepool-fleet/config.yaml --minutes 15                  # systemd route
docker compose exec fleet fleet ota -c /config/config.yaml --minutes 15    # Docker route
```

`--minutes 0` ends the window early.

How it works: the command writes `{"ota_until": <unix time>}` to the state file
(`state_file` in the config; `/data/fleet-state.json` in Docker). The running
server checks that file every 2 seconds and pushes a new snapshot at once, with
`ota` set to that time. After the time passes, `ota` goes back to 0.

For the systemd route, run the command as the service user so it can write the
state file: `sudo -u tidepool /opt/tidepool-fleet/venv/bin/fleet ota -c ...`.

---

## 9. Firmware for the Tab5 flasher

The Tab5's **USB** page flashes boards plugged into its USB-A port, with
firmware from this server. It lists your own builds first, newest first:

- **Your projects.** Every PlatformIO project (`.pio/build/<env>/`) and ESP-IDF
  project (`build/flasher_args.json`) under your projects folder. Build as
  usual (`pio run -e m5stick-s3`, `idf.py build`); the new build is on the
  Tab5's list straight away. The chip is read from the image, so a Stick only
  gets offered builds that fit it. This repo's own builds are listed too, so
  the Tab5 can flash Tidepool onto a Cardputer or StopWatch.
  - Docker: `install.sh` asks for the folder and saves it as
    `TIDEPOOL_PROJECTS` in `server/.env`; it's mounted read-only.
  - systemd: add `FLEET_BUILD_DIRS=/home/you/projects` (colon-separated for
    more) to `/etc/tidepool-fleet/env`.
- **Downloaded firmware** in `server/firmware/`: esp-web-tools manifests or
  merged `.bin` files (see [firmware/README.md](firmware/README.md)).

`GET /api/firmware` shows what the Tab5 will see. Download links carry an
opaque id, never your project paths, and only files that are part of a current
build (or in `firmware/`) can be fetched.

---

## Security

- Snapshots are encrypted (AES-256-GCM) on both Bluetooth and HTTP.
  `/api/snapshot.bin` needs no password because only key holders can read it.
- **The status page at `/` and `/api/health` are not encrypted and need no
  password.** Anyone on your LAN who can reach port 8787 can see the decoded
  snapshot (glucose, calendar titles, reminders). That's a deliberate trade-off
  for a home LAN. Don't forward port 8787 to the internet. To hide it from the
  LAN, firewall port 8787 to the displays' addresses.
- `config.yaml` and `radicale/users` hold secrets and are git-ignored. Only
  `config.example.yaml` is in git.

---

## Troubleshooting

**`/api/health` shows `"ble": {"available": false, ...}`**
- `systemctl status bluetooth` must be active, `bluetoothctl list` must show the
  adapter, and `ble.adapter` must match its name (`hci0`...).
- Docker: `/var/run/dbus` has to be mounted (it is in the compose file).
  Some hosts with AppArmor block D-Bus from containers; add
  `security_opt: [apparmor:unconfined]` to the `fleet` service, or use the
  systemd route.
- systemd: the `tidepool` user must be in the `bluetooth` group
  (`groups tidepool`). On distributions whose BlueZ D-Bus policy has no
  `bluetooth` group rule, run the service as root instead.

**Displays never show up in `displays`**
- Check from the lab: `bluetoothctl scan on` should list `TP-...` names.
- Each display must be within range and advertising (see the display README).
- Most adapters handle 5 to 7 connections at once. Raise or lower
  `ble.max_connections` to match.
- On a Raspberry Pi, the built-in Bluetooth shares its radio with Wi-Fi. If
  connections drop a lot, a USB Bluetooth dongle helps.

**A display is connected but `accepted` is false**
- Almost always a key mismatch: `FLEET_KEY` in the display's `secrets.h` must be
  exactly `fleet_key` from the config. Also check the display's clock (it
  rejects snapshots more than 30 minutes old once its clock is set).
- To test a display's decryptor, use `docs/test-vector.json`: a fixed key,
  nonce, plaintext, the resulting envelope, and the BLE chunks for MTU 247.

**`glucose` error**
- `refused the token (HTTP 401)`: the Nightscout token needs the "readable"
  role (Admin Tools > Subjects).
- LibreLinkUp is unofficial: if it says to accept terms, open the LibreLinkUp
  app and accept them; if login fails after an app update, raise
  `glucose.librelinkup.version`; HTTP 429 means you are polling too often
  (raise `glucose.interval`).

**`calendar` error**
- `AuthorizationError` / 401: user name or password doesn't match `radicale/users`.
- Connection refused: is Radicale running (`docker compose ps`)? The URL is
  `http://127.0.0.1:5232/` when both run on the lab.
- No events: the server shows events from now to 7 days ahead, and only from
  the calendars named in `calendar.calendars` (empty = all).

**`weather` error**
- The lab needs internet access to `api.open-meteo.com` and
  `air-quality-api.open-meteo.com`.

**Docker: `config.yaml` is a directory** — see the note in step 5a.

**Logs with more detail**: add `-v` to `fleet run` (in `fleet.service`'s
`ExecStart`, or the `CMD` in `docker-compose.yml` via
`command: ["run", "-c", "/config/config.yaml", "-v"]`).

---

## Development

```sh
cd server
python3 -m venv .venv && . .venv/bin/activate
pip install -e '.[test]'
pytest
python scripts/make_test_vector.py --check     # docs/test-vector.json still matches the code
```

Layout: `tidepool_fleet/sources/` (one file per data source),
`snapshot.py` (limits, sorting, seq), `crypto.py` (envelope and chunks),
`ble.py` (BLE central), `httpserver.py`, `app.py` (wiring), `cli.py`.
