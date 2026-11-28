#!/usr/bin/env bash
# One-command setup for the Tidepool fleet server on a Debian, Ubuntu or
# Raspberry Pi OS lab machine:
#
#   cd esp32fishtank/server && sudo ./install.sh
#
# It installs Docker and BlueZ if needed, asks a few questions, writes
# config.yaml, creates your calendar/reminders login, starts Radicale and the
# fleet server, and writes ../src/secrets.h so you can flash the displays from
# this machine. Safe to run again: existing settings are kept unless you
# choose to replace them.
set -euo pipefail

cd "$(dirname "$0")"
SERVER_DIR=$(pwd)
REPO_DIR=$(cd .. && pwd)
SECRETS="$REPO_DIR/src/secrets.h"

bold() { printf '\n\033[1m%s\033[0m\n' "$*"; }
ok() { printf '  \033[32m✓\033[0m %s\n' "$*"; }
warn() { printf '  \033[33m!\033[0m %s\n' "$*"; }
ask() {  # ask VAR "Question" "default"
  local var=$1 q=$2 def=${3:-} ans
  if [[ -n "$def" ]]; then read -r -p "  $q [$def]: " ans; else read -r -p "  $q: " ans; fi
  printf -v "$var" '%s' "${ans:-$def}"
}
ask_secret() {
  local var=$1 q=$2 ans
  read -r -s -p "  $q: " ans; echo
  printf -v "$var" '%s' "$ans"
}

if [[ $EUID -ne 0 ]]; then
  echo "Please run with sudo:  sudo ./install.sh"
  exit 1
fi
RUN_USER=${SUDO_USER:-root}

# ------------------------------------------------------------- packages ---
bold "1/6  Packages"
apt-get update -qq
need=()
command -v docker >/dev/null || need+=(docker.io)
docker compose version >/dev/null 2>&1 || need+=(docker-compose-v2)
command -v bluetoothctl >/dev/null || need+=(bluez)
command -v avahi-daemon >/dev/null || need+=(avahi-daemon)
command -v curl >/dev/null || need+=(curl)
command -v python3 >/dev/null || need+=(python3)
if ((${#need[@]})); then
  # Older releases call the compose plugin docker-compose-plugin.
  apt-get install -y -qq "${need[@]}" || {
    need=("${need[@]/docker-compose-v2/docker-compose-plugin}")
    apt-get install -y -qq "${need[@]}"
  }
fi
systemctl enable --now docker >/dev/null 2>&1 || true
systemctl enable --now bluetooth >/dev/null 2>&1 || warn "No Bluetooth service; the server will run over Wi-Fi only"
systemctl enable --now avahi-daemon >/dev/null 2>&1 || true
usermod -aG docker,bluetooth "$RUN_USER" 2>/dev/null || true
ok "Docker $(docker --version | awk '{print $3}' | tr -d ,), BlueZ, mDNS"
if bluetoothctl list 2>/dev/null | grep -q Controller; then
  ok "Bluetooth adapter: $(bluetoothctl list | head -1 | awk '{print $2}')"
else
  warn "No Bluetooth adapter found. A USB Bluetooth 5 dongle works; until then the displays use Wi-Fi"
fi

# --------------------------------------------------------------- config ---
bold "2/6  Settings"
HOST=$(hostname)
IANA=$(timedatectl show -p Timezone --value 2>/dev/null || echo UTC)
POSIX=$(tail -n1 "/usr/share/zoneinfo/$IANA" 2>/dev/null | tr -d '\n' || true)
[[ -z "$POSIX" ]] && POSIX="UTC0"

write_config=yes
if [[ -f config.yaml ]]; then
  ask keep "config.yaml exists. Keep it? (y/n)" "y"
  [[ "$keep" =~ ^[Yy] ]] && write_config=no
fi

if [[ $write_config == yes ]]; then
  echo "  Glucose source: 1) Nightscout  2) LibreLinkUp (Libre app's sharing; unofficial)"
  ask src "Choose 1 or 2" "1"
  NS_URL=""; NS_TOKEN=""; LLU_EMAIL=""; LLU_PASS=""; LLU_REGION=""
  if [[ "$src" == 2 ]]; then
    ask LLU_EMAIL "LibreLinkUp email"
    ask_secret LLU_PASS "LibreLinkUp password"
    ask LLU_REGION "Region (us, eu, de, fr, jp, ap, au, ae, ca, la; blank = auto)" ""
  else
    ask NS_URL "Nightscout URL (https://...)"
    NS_URL=${NS_URL%/}
    ask NS_TOKEN "Nightscout token (Admin Tools > Subjects, role: readable)"
  fi

  ask CITY "Town for the weather (e.g. Asheville)" ""
  LAT=40.7128; LON=-74.0060
  if [[ -n "$CITY" ]]; then
    geo=$(curl -fsS --get "https://geocoding-api.open-meteo.com/v1/search" --data-urlencode "name=$CITY" -d count=1 || true)
    read -r LAT LON NAME < <(python3 - "$geo" <<'PY' || true
import json, sys
try:
    r = json.loads(sys.argv[1])["results"][0]
    print(r["latitude"], r["longitude"], (r.get("name", "") + ", " + r.get("admin1", "")).replace(" ", "_"))
except Exception:
    print("40.7128 -74.0060 not_found")
PY
)
    [[ "$NAME" == not_found ]] && warn "Couldn't find '$CITY'; edit lat/lon in config.yaml later" || ok "Weather for ${NAME//_/ } ($LAT, $LON)"
  fi
  ask UNIT "Temperature unit (F or C)" "F"

  ask CAL_USER "Calendar & reminders username" "$RUN_USER"
  while :; do
    ask_secret CAL_PASS "Calendar & reminders password (you'll type it on your phone)"
    [[ ${#CAL_PASS} -ge 8 ]] && break
    warn "Use at least 8 characters"
  done

  FLEET_KEY=$(python3 -c 'import secrets; print(secrets.token_hex(32))')
  umask 077
  cat > config.yaml <<EOF
# Written by install.sh on $(date). See config.example.yaml for every option.
fleet_key: "$FLEET_KEY"
timezone:
  posix: "$POSIX"
  iana: "$IANA"
http:
  port: 8787
ble:
  enabled: true
glucose:
  source: $([[ "$src" == 2 ]] && echo librelinkup || echo nightscout)
  low: 70
  high: 180
  nightscout:
    url: "$NS_URL"
    token: "$NS_TOKEN"
  librelinkup:
    email: "$LLU_EMAIL"
    password: "$LLU_PASS"
    region: "$LLU_REGION"
weather:
  lat: $LAT
  lon: $LON
  unit: $UNIT
lab:
  disk_mount: "/"
calendar:
  enabled: true
  url: "http://127.0.0.1:5232/"
  username: "$CAL_USER"
  password: "$CAL_PASS"
EOF
  umask 022
  ok "Wrote config.yaml (readable only by root)"

  # Radicale login (bcrypt hash, made with the httpd image so nothing extra is installed).
  docker run --rm httpd:2.4-alpine htpasswd -nbB "$CAL_USER" "$CAL_PASS" | head -n1 > radicale/users
  chmod 644 radicale/users   # bcrypt hash; the Radicale container reads it as its own user
  ok "Created the calendar login '$CAL_USER'"
else
  FLEET_KEY=$(python3 -c 'import re,sys; print(re.search(r"fleet_key:\s*\"?([0-9a-fA-F]{64})", open("config.yaml").read()).group(1))')
  ok "Kept config.yaml"
fi
sed -i "s|TZ: .*|TZ: $IANA          # only affects log timestamps|" docker-compose.yml

# Where your own firmware projects live: their newest builds appear on the
# Tab5's Flash list (read-only; nothing outside it is visible to the server).
RUN_HOME=$(getent passwd "$RUN_USER" | cut -d: -f6)
DEF_PROJ="$RUN_HOME/projects"
[[ -d "$DEF_PROJ" ]] || DEF_PROJ="$RUN_HOME"
CUR_PROJ=$(grep -s '^TIDEPOOL_PROJECTS=' .env | cut -d= -f2-)
ask PROJ "Folder with your ESP projects (PlatformIO / ESP-IDF)" "${CUR_PROJ:-$DEF_PROJ}"
if [[ -d "$PROJ" ]]; then
  echo "TIDEPOOL_PROJECTS=$PROJ" > .env
  ok "The Tab5 will list builds from $PROJ"
else
  warn "$PROJ doesn't exist; builds from this repo will still be listed"
  : > .env
fi
mkdir -p data/radicale data/fleet

# --------------------------------------------------------------- start ---
bold "3/6  Starting Radicale and the fleet server"
docker compose up -d --build 2>&1 | tail -n 3
for i in $(seq 1 30); do
  curl -fsS http://127.0.0.1:8787/api/health >/dev/null 2>&1 && break
  sleep 2
done
if curl -fsS http://127.0.0.1:8787/api/health >/dev/null 2>&1; then
  ok "Fleet server is up: http://$HOST.local:8787"
else
  warn "The fleet server isn't answering yet. Check:  docker compose logs fleet"
fi

# ----------------------------------------------------- display settings ---
bold "4/6  Display settings (src/secrets.h)"
write_secrets=yes
if [[ -f "$SECRETS" ]]; then
  ask keep "src/secrets.h exists. Keep it? (y/n)" "y"
  [[ "$keep" =~ ^[Yy] ]] && write_secrets=no
fi
if [[ $write_secrets == yes ]]; then
  ask WIFI_SSID "Wi-Fi name the displays should use (fallback + updates)"
  ask_secret WIFI_PASS "Wi-Fi password"
  OTA_PASS=$(python3 -c 'import secrets; print(secrets.token_urlsafe(12))')
  umask 077
  cat > "$SECRETS" <<EOF
#pragma once
// Written by server/install.sh. git-ignored. See secrets.example.h for notes.
#define WIFI_SSID        "$WIFI_SSID"
#define WIFI_PASS        "$WIFI_PASS"
#define OTA_PASSWORD     "$OTA_PASS"
#define FLEET_KEY        "$FLEET_KEY"
#define FLEET_SERVER     "http://$HOST.local:8787"
#define NIGHTSCOUT_URL   "${NS_URL:-}"
#define NIGHTSCOUT_TOKEN "${NS_TOKEN:-}"
#define TP_TZ            "$POSIX"
EOF
  umask 022
  chown "$RUN_USER" "$SECRETS"
  ok "Wrote src/secrets.h (OTA password: $OTA_PASS, also saved in that file)"
else
  ok "Kept src/secrets.h"
fi

# ------------------------------------------------------------ flashing ---
bold "5/6  Flashing tools"
if sudo -u "$RUN_USER" bash -lc 'command -v pio' >/dev/null 2>&1; then
  ok "PlatformIO already installed"
else
  ask want "Install PlatformIO so you can flash the displays from this machine? (y/n)" "y"
  if [[ "$want" =~ ^[Yy] ]]; then
    apt-get install -y -qq pipx >/dev/null
    sudo -u "$RUN_USER" pipx install platformio >/dev/null
    sudo -u "$RUN_USER" pipx ensurepath >/dev/null
    ok "PlatformIO installed (open a new terminal for the 'pio' command)"
  fi
fi
usermod -aG dialout "$RUN_USER" 2>/dev/null || true
ok "$RUN_USER can use USB serial ports (log out and back in once)"

# ---------------------------------------------------------------- done ---
IP=$(hostname -I | awk '{print $1}')
bold "6/6  Done"
cat <<EOF
  Fleet server status   http://$HOST.local:8787   (or http://$IP:8787)
  Calendar & reminders  http://$HOST.local:5232   user: ${CAL_USER:-see radicale/users}

  Add the calendar to your phone (CalDAV):
    iPhone   Settings > Calendar > Accounts > Add Account > Other > Add CalDAV Account
             Server: $IP   User: ${CAL_USER:-}   then Advanced: Use SSL off, Port 5232
             (Reminders uses the same account)
    Android  DAVx5 app > add account with URL http://$IP:5232/

  Flash each display once over USB, from the repo folder:
    pio run -e stopwatch -t upload
    pio run -e tab5      -t upload
    pio run -e cardputer -t upload

  They appear here within a minute: http://$HOST.local:8787/api/health
EOF
