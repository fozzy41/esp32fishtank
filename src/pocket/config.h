#pragma once
// Pocket face (M5Stack StopWatch) settings. Override any of these with -D flags
// in platformio.ini. Wi-Fi, Nightscout, fleet-server and OTA details go in
// src/secrets.h (copy src/secrets.example.h; secrets.h is git-ignored).

#include "../common/settings.h"

// ----------------------------------------------------------- glucose ----
// 0 = mg/dL, 1 = mmol/L
#ifndef TP_MMOL
#define TP_MMOL 0
#endif
// Range limits in mg/dL (used for colors, time in range and alerts).
#ifndef TP_LOW
#define TP_LOW 70
#endif
#ifndef TP_HIGH
#define TP_HIGH 180
#endif
// Buzz when a reading is at or below this (mg/dL).
#ifndef TP_ALERT_LOW
#define TP_ALERT_LOW 70
#endif
// Also buzz when falling at least this fast (mg/dL per 5 min) below TP_ALERT_FALL_BELOW.
#ifndef TP_ALERT_FALL
#define TP_ALERT_FALL 15
#endif
#ifndef TP_ALERT_FALL_BELOW
#define TP_ALERT_FALL_BELOW 100
#endif
// Readings older than this many minutes are shown as stale.
#ifndef TP_STALE_MIN
#define TP_STALE_MIN 15
#endif
// After a button press acknowledges an alert, stay quiet this long (minutes).
#ifndef TP_SNOOZE_MIN
#define TP_SNOOZE_MIN 30
#endif

// ------------------------------------------------------------ device ----
#ifndef TP_BRIGHTNESS
#define TP_BRIGHTNESS 170
#endif
// Seconds without input before the screen turns off. 0 = never.
#ifndef TP_SLEEP_S
#define TP_SLEEP_S 20
#endif
// Swap the two side buttons if "feed" and "next bowl" end up on the wrong sides.
#ifndef TP_SWAP_BUTTONS
#define TP_SWAP_BUTTONS 0
#endif
// How often to poll Nightscout and the fleet server (seconds).
#ifndef TP_POLL_S
#define TP_POLL_S 60
#endif
