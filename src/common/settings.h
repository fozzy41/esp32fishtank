#pragma once
// Wi-Fi, OTA and service settings shared by every build. Real values go in
// src/secrets.h (copy src/secrets.example.h; secrets.h is git-ignored).

#if __has_include("../secrets.h")
#include "../secrets.h"
#endif

#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif

// Password for over-the-air updates. OTA stays off until this is set.
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif
// Network name; the device answers at <hostname>.local. Defaults to
// "tidepool-" + the build's role, e.g. tidepool-pocket.
#ifndef OTA_HOSTNAME
#define OTA_HOSTNAME ""
#endif

// Base URL of your Nightscout site, no trailing slash.
#ifndef NIGHTSCOUT_URL
#define NIGHTSCOUT_URL ""
#endif
// Nightscout access token with the "readable" role (Admin Tools > Subjects).
#ifndef NIGHTSCOUT_TOKEN
#define NIGHTSCOUT_TOKEN ""
#endif
// Fleet server: shared encryption key (64 hex characters, from `fleet keygen`)
// and its address for the Wi-Fi fallback, e.g. "http://lab.local:8787".
#ifndef FLEET_KEY
#define FLEET_KEY ""
#endif
#ifndef FLEET_SERVER
#define FLEET_SERVER ""
#endif
// POSIX time zone string. Leave empty to use the one the fleet server sends
// (US Eastern until then).
#ifndef TP_TZ
#define TP_TZ ""
#endif
