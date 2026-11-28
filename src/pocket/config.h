#pragma once
// Pocket face (M5Stack StopWatch) settings. Override any of these with -D flags
// in platformio.ini. Wi-Fi, fleet, Nightscout and OTA details go in
// src/secrets.h (copy src/secrets.example.h; secrets.h is git-ignored).
// Theme, brightness, screen-off time and units are in the on-device Settings.

#include "../common/settings.h"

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
// After a button press acknowledges an alert, stay quiet this long (minutes).
#ifndef TP_SNOOZE_MIN
#define TP_SNOOZE_MIN 30
#endif
// Swap the two side buttons if "feed" and "next" end up on the wrong sides.
#ifndef TP_SWAP_BUTTONS
#define TP_SWAP_BUTTONS 0
#endif
