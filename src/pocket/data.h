#pragma once
// Data shared between the network task and the renderer.
#include <stdint.h>

struct Reading {
  uint32_t t;     // unix seconds
  uint16_t sgv;   // mg/dL
};

static const int MAX_READINGS = 40;   // a bit over 3 h of 5-minute readings

struct GlucoseData {
  bool valid = false;
  Reading r[MAX_READINGS];            // newest first
  int n = 0;
  char direction[20] = "";
  int tirPct = -1;                    // time in range over the last 24 h
};

struct FleetData {
  bool valid = false;
  int cpu = -1, temp = -1, disk = -1, mem = -1;
  int servicesUp = -1, servicesDown = 0;
  int weatherF = -999;
  char note[24] = "";
  bool noteWarn = false;
};

struct NetStatus {
  bool wifiConfigured = false;
  bool wifiUp = false;
  bool timeSynced = false;
  bool demo = true;                   // no Nightscout configured
  char error[40] = "";
};

// Thread-safe snapshot access (implemented in net.cpp / demo.cpp).
void dataBegin();
void dataSnapshot(GlucoseData& g, FleetData& f, NetStatus& s);
uint32_t nowEpoch();                  // 0 if the clock isn't set yet
