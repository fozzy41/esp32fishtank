#pragma once
// USB tools for the Tab5's USB-A port: a serial monitor for whatever is
// plugged in, and a flasher that writes firmware from the fleet server to
// ESP boards.
//
// Supported adapters: ESP chips with native USB (S2/S3/C3/C5/C6/H2/P4 USB
// Serial/JTAG), CP210x, CH340/CH341, and other CDC-ACM devices (monitor only
// unless they're one of the first three).
#include <stdint.h>

namespace usbtool {

enum State : uint8_t { NO_DEVICE, CONNECTED, FLASHING };

struct Info {
  State state = NO_DEVICE;
  char device[40] = "";      // "CP210x", "ESP native USB", ...
  uint32_t baud = 115200;
  bool paused = false;
  int flashPct = -1;          // -1 = not flashing
  char flashMsg[64] = "";     // current step or last result
  bool flashOk = false;       // last flash succeeded
  uint32_t rxBytes = 0;
};

static const int LINE_LEN = 200;
struct Line { char text[LINE_LEN]; uint8_t color; };   // color: 0 ink, 1 red, 2 green, 3 yellow, 4 blue, 5 magenta, 6 cyan, 7 dim, 8 flasher

struct FwPart { char url[112]; uint32_t offset, size; };
struct FwBuild { char chip[16]; FwPart parts[4]; uint8_t nParts; };
struct FwItem { char name[40]; char version[16]; FwBuild builds[4]; uint8_t nBuilds; };

void begin();
Info info();

// Terminal: copy up to `max` of the most recent lines (oldest first), skipping
// the newest `scrollBack` lines. Returns how many were copied.
int lines(Line* out, int max, int scrollBack = 0);
int totalLines();
void clear();
void setPaused(bool p);
void setBaud(uint32_t baud);
void resetTarget();

// Firmware list from the fleet server (fetched in the background).
void fetchFirmware();
bool firmwareLoading();
const char* firmwareError();
int firmwareCount();
bool firmwareItem(int i, FwItem& out);
// Flash item i (the build matching the attached chip, or the "any chip" build).
void flash(int item);

}  // namespace usbtool
