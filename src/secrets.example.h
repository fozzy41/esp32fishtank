#pragma once
// Copy this file to src/secrets.h and fill it in. Every build reads it.
// secrets.h is git-ignored, so your passwords and token stay off GitHub.
//
// Without Wi-Fi, a device only updates over USB. Without OTA_PASSWORD,
// over-the-air updates stay off. Without Nightscout, the pocket face shows
// demo data.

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

// Optional fleet server endpoint (see README). Leave "" for now.
#define FLEET_URL        ""

// POSIX time zone. Examples:
//   US Eastern  "EST5EDT,M3.2.0,M11.1.0"
//   US Central  "CST6CDT,M3.2.0,M11.1.0"
//   US Mountain "MST7MDT,M3.2.0,M11.1.0"
//   US Pacific  "PST8PDT,M3.2.0,M11.1.0"
#define TP_TZ            "EST5EDT,M3.2.0,M11.1.0"
