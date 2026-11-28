// Demo snapshot: believable data for every section, used until the fleet
// server or Nightscout is configured (and by the desktop preview).
#include "fleet_demo.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace fleet {

static float curve(uint32_t t) {
  float h = (t % 86400u) / 3600.0f;
  return 125 + 32 * sinf(h * 0.9f) + 14 * sinf(h * 2.7f + 1.3f) + 6 * sinf(h * 7.1f);
}

void demoSnapshot(Snapshot& s, uint32_t now) {
  if (now == 0) now = 1764351000u;
  s = Snapshot();
  s.valid = true;
  s.ts = now;

  Glucose& g = s.g;
  uint32_t last = now - (now % 300) - 180;
  g.n = 40;
  for (int i = 0; i < g.n; ++i) {
    uint32_t t = last - i * 300;
    g.r[i] = {t, (uint16_t)lroundf(curve(t))};
  }
  int d = (int)g.r[0].sgv - (int)g.r[1].sgv;
  snprintf(g.dir, sizeof(g.dir), "%s", d >= 15 ? "DoubleUp" : d >= 8 ? "SingleUp" : d >= 3 ? "FortyFiveUp" : d > -3 ? "Flat"
                                       : d > -8 ? "FortyFiveDown" : d > -15 ? "SingleDown" : "DoubleDown");
  g.tir = 70; g.iob = 1.2f; g.cob = 18;
  g.valid = true;

  Weather& w = s.w;
  w.valid = true;
  w.t = 64; w.feels = 62; w.hi = 70; w.lo = 51; w.code = 2; w.aqi = 31;
  snprintf(w.desc, sizeof(w.desc), "Partly cloudy");
  w.rainAt = now - (now % 3600) + 4 * 3600;
  w.sunset = now - (now % 3600) + 6 * 3600 + 48 * 60;

  Lab& l = s.lab;
  l.valid = true;
  l.cpu = 23; l.mem = 37; l.disk = 61; l.temp = 48; l.gpu = 61; l.up = 11; l.down = 1;
  const char* names[] = {"immich", "nextcloud", "pihole", "jellyfin", "radicale"};
  for (int i = 0; i < 5; ++i) { snprintf(l.items[i].n, sizeof(l.items[i].n), "%s", names[i]); l.items[i].ok = i != 0; }
  l.nItems = 5;
  snprintf(l.note, sizeof(l.note), "Backups 31 h ago");
  l.warn = true;

  struct { int mins, dur; const char* t; const char* loc; } ev[] = {
    {40, 60, "Dentist", "Main St"}, {170, 45, "Shop meeting", ""}, {290, 30, "Pick up filament", "Micro Center"},
    {60 * 24 + 120, 60, "Truck inspection", ""}, {60 * 24 * 3, 0, "Trip packing day", ""}};
  s.nCal = 5;
  for (int i = 0; i < s.nCal; ++i) {
    Event& e = s.cal[i];
    e.s = now + ev[i].mins * 60;
    e.e = e.s + ev[i].dur * 60;
    e.all = ev[i].dur == 0;
    snprintf(e.t, sizeof(e.t), "%s", ev[i].t);
    snprintf(e.loc, sizeof(e.loc), "%s", ev[i].loc);
  }
  struct { const char* t; int dueH; int pri; } td[] = {
    {"Order Libre sensors", -2, 1}, {"Call pharmacy about refill", 5, 1}, {"Swap air filter", 30, 5}, {"Back up the NAS", 0, 0}};
  s.nTodo = 4;
  for (int i = 0; i < s.nTodo; ++i) {
    snprintf(s.todo[i].t, sizeof(s.todo[i].t), "%s", td[i].t);
    s.todo[i].due = td[i].dueH ? now + td[i].dueH * 3600 : 0;
    s.todo[i].pri = td[i].pri;
  }
}

}  // namespace fleet
