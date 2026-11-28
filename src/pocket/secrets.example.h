#pragma once
// Copy this file to secrets.h (same folder) and fill it in.
// secrets.h is git-ignored so your passwords and token stay off GitHub.
// With no Wi-Fi or Nightscout set, the face runs on demo data.

#define WIFI_SSID        "your-wifi"
#define WIFI_PASS        "your-wifi-password"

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
