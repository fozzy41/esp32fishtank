// Demo data: a believable glucose trace and fleet numbers, used until
// Nightscout is configured (and by the desktop preview).
#include "demo.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

static float demoCurve(uint32_t t) {
  float h = (t % 86400u) / 3600.0f;
  return 125 + 32 * sinf(h * 0.9f) + 14 * sinf(h * 2.7f + 1.3f) + 6 * sinf(h * 7.1f);
}

void demoFill(GlucoseData& g, FleetData& f, uint32_t now) {
  if (now == 0) now = 1764300000u;                    // any fixed time is fine
  uint32_t last = now - (now % 300) - 180;            // "3 min ago"
  g.n = MAX_READINGS;
  for (int i = 0; i < g.n; ++i) {
    uint32_t t = last - i * 300;
    g.r[i] = {t, (uint16_t)lroundf(demoCurve(t))};
  }
  int d = (int)g.r[0].sgv - (int)g.r[1].sgv;
  const char* dir = d >= 15 ? "DoubleUp" : d >= 8 ? "SingleUp" : d >= 3 ? "FortyFiveUp"
                  : d > -3 ? "Flat" : d > -8 ? "FortyFiveDown" : d > -15 ? "SingleDown" : "DoubleDown";
  snprintf(g.direction, sizeof(g.direction), "%s", dir);
  g.tirPct = 70;
  g.valid = true;

  f.valid = true;
  f.cpu = 23; f.temp = 48; f.disk = 61; f.mem = 37;
  f.servicesUp = 5; f.servicesDown = 0;
  f.weatherF = 64;
  snprintf(f.note, sizeof(f.note), "Toolbox 18%%");
  f.noteWarn = true;
}
