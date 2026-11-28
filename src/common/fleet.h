#pragma once
// Fleet data link (see docs/protocol.md).
//
//   1. Bluetooth LE: the fleet server pushes encrypted snapshots.
//   2. Wi-Fi fallback: if nothing has arrived over Bluetooth for 3 minutes,
//      Wi-Fi comes on and the display polls the server for the same snapshot.
//   3. Last resort: glucose straight from Nightscout.
// With no fleet key and no Nightscout configured, a demo snapshot is shown.
#include <stdint.h>

namespace fleet {

struct Reading { uint32_t t; uint16_t sgv; };

struct Glucose {
  bool valid = false;
  Reading r[40];
  int n = 0;
  char dir[16] = "";
  int tir = -1;
  float iob = -1, cob = -1;
  int low = 70, high = 180;
};

struct Weather {
  bool valid = false;
  int t = 0, feels = 0, hi = 0, lo = 0, code = -1, aqi = -1;
  char desc[24] = "";
  uint32_t rainAt = 0, sunset = 0;
  char unit = 'F';
};

struct LabItem { char n[20]; bool ok; };
struct Lab {
  bool valid = false;
  int cpu = -1, mem = -1, disk = -1, temp = -1, gpu = -1, up = -1, down = 0;
  LabItem items[8];
  int nItems = 0;
  char note[40] = "";
  bool warn = false;
};

struct Event { uint32_t s, e; char t[48]; char loc[32]; bool all; };
struct Todo { char t[48]; uint32_t due; int pri; };

struct Snapshot {
  bool valid = false;
  uint32_t ts = 0;          // server time of this snapshot
  uint32_t receivedMs = 0;  // millis() when it arrived
  uint32_t otaUntil = 0;
  Glucose g;
  Weather w;
  Lab lab;
  Event cal[8];
  int nCal = 0;
  Todo todo[8];
  int nTodo = 0;
};

enum Source : uint8_t { SRC_NONE, SRC_BLE, SRC_WIFI, SRC_NIGHTSCOUT, SRC_DEMO };

struct Status {
  Source source = SRC_NONE;   // where the current data came from
  bool bleOn = false, bleConnected = false;
  bool wifiOn = false, wifiUp = false;
  bool timeSet = false;
  uint32_t lastBleMs = 0;     // last valid snapshot over Bluetooth
  uint32_t lastWifiMs = 0;    // last valid snapshot or reading over Wi-Fi
  uint32_t updatesUntilMs = 0;   // local "open for updates" window
  char ip[16] = "";
  char error[48] = "";
};

// role: "pocket", "wall", "toolbox" (used for the Bluetooth name and OTA hostname).
void begin(const char* role);
// Copy out the latest data. Cheap; call every frame.
void get(Snapshot& s, Status& st);
// Re-read Bluetooth / Wi-Fi settings after the user changes them.
void applyPrefs();
// Keep Wi-Fi on for over-the-air updates for this many minutes.
void openForUpdates(uint32_t minutes);
// Battery percentage reported to the server (-1 = none).
void setBattery(int pct);
// Current unix time, 0 if the clock isn't set yet.
uint32_t now();
const char* sourceName(Source s);

}  // namespace fleet
