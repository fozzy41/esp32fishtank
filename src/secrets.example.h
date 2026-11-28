#pragma once
// Copy this file to src/secrets.h and fill it in. Every build reads it.
// secrets.h is git-ignored, so your passwords and token stay off GitHub.
//
// Data comes from the fleet server over Bluetooth (FLEET_KEY). Wi-Fi is the
// fallback and is used for over-the-air updates (OTA_PASSWORD). Nightscout is
// the last resort for glucose if the server can't be reached. With no fleet
// key and no Nightscout, the displays show demo data.

#define WIFI_SSID        "your-wifi"
#define WIFI_PASS        "your-wifi-password"

// Over-the-air updates: PlatformIO and the browser upload page both use this password.
#define OTA_PASSWORD     "pick-a-long-password"
// Optional: a custom network name. Give each device its own name if you have
// two of the same kind, e.g. "tidepool-pocket-2". Default: tidepool-<role>.
// #define OTA_HOSTNAME  "tidepool-pocket"

// Your Nightscout site, no trailing slash.
#define NIGHTSCOUT_URL   "https://your-site.example.com"
// Admin Tools > Subjects > add a subject with the "readable" role, copy its token.
#define NIGHTSCOUT_TOKEN "readable-xxxxxxxxxxxxxxxx"

// Fleet server (server/ in this repo). FLEET_KEY must match fleet_key in the
// server's config.yaml; make one with `fleet keygen`. FLEET_SERVER is used only
// for the Wi-Fi fallback when Bluetooth hasn't delivered for 3 minutes.
#define FLEET_KEY        "paste-the-64-hex-character-key-here"
#define FLEET_SERVER     "http://lab.local:8787"

// POSIX time zone. Optional: leave it out to use the one the fleet server sends.
// Examples:
//   US Eastern  "EST5EDT,M3.2.0,M11.1.0"
//   US Central  "CST6CDT,M3.2.0,M11.1.0"
//   US Mountain "MST7MDT,M3.2.0,M11.1.0"
//   US Pacific  "PST8PDT,M3.2.0,M11.1.0"
#define TP_TZ            "EST5EDT,M3.2.0,M11.1.0"
