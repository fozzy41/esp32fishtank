#pragma once
// User settings, stored in flash and changed from the on-device Settings menu.
#include <stdint.h>

struct Prefs {
  uint8_t theme = 0;       // theme::get()
  uint8_t scene = 1;       // 1 = fish / rock pool behind the data, 0 = plain theme background
  uint8_t bt = 1;          // Bluetooth on
  uint8_t wifi = 0;        // 0 = fallback only, 1 = always on, 2 = off
  uint8_t bright = 3;      // 0..4 -> 20..100 %
  uint8_t sleep = 1;       // index into prefs::sleepSeconds
  uint8_t mmol = 0;        // glucose units
  uint8_t clock24 = 0;     // 24-hour clock
  uint8_t page = 0;        // last page shown (app-specific)
  uint8_t bowl = 0;        // last bowl / scene (app-specific)
};

namespace prefs {
extern Prefs p;
void load(const Prefs& defaults);   // defaults differ per device
void save();
int brightness();                   // 0..255 for setBrightness
uint32_t sleepMs();                 // 0 = never
const char* sleepLabel(int i);
static const int SLEEP_COUNT = 5;
}
