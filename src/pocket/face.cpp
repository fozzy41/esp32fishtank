// Pocket pages for the 466x466 round StopWatch, laid out on the design page's grid.
#include "face.h"
#include "../common/widgets.h"
#include "../common/prefs.h"
#include <string.h>

namespace face {

static float m = 1;   // design (466 px) -> canvas scale
static inline float M(float v) { return v * m; }
static float CX() { return canvas.width() / 2.0f; }

const char* pageName(int p) {
  static const char* n[PAGE_COUNT] = {"Glucose", "Next up", "Agenda", "Lab & weather", "Bowl"};
  return n[(p % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT];
}

// Pieces of text separated by middle dots, centred.
struct Piece { const char* s; RGB c; };
static void dotRow(ui::Font f, const Piece* p, int n, float cx, float y, RGB dotC, bool shadow) {
  float gap = ui::height(f) * 0.45f, total = 0;
  for (int i = 0; i < n; ++i) total += ui::width(f, p[i].s) + (i ? gap * 2 : 0);
  float x = cx - total / 2;
  for (int i = 0; i < n; ++i) {
    if (i) { ui::dot(x + gap, y + ui::height(f) * 0.52f, ui::height(f) * 0.07f, dotC); x += gap * 2; }
    x += ui::text(f, p[i].s, x, y, p[i].c, 0, shadow);
  }
}

// --------------------------------------------------------------- ring ---

static void ringTrack() {
  smoothArc(CX(), CX(), M(221), 0, 360, M(13), colRaw(TH.track));
}

static void ringReadings(const fleet::Glucose& g, uint32_t now) {
  ringTrack();
  if (!g.valid || !now) return;
  for (int i = 0; i < g.n; ++i) {
    uint32_t age = now > g.r[i].t ? now - g.r[i].t : 0;
    int slot = 35 - (int)(age / 300);
    if (slot < 0) break;
    float a0 = 270 + slot * 10;
    smoothArc(CX(), CX(), M(221), a0 + 2.2f, a0 + 7.8f, M(11), colRaw(w::rangeColor(g, g.r[i].sgv)));
  }
}

static void ringProgress(float frac, RGB c) {
  ringTrack();
  if (frac > 0.005f) smoothArc(CX(), CX(), M(221), 270, 270 + 360 * clampf(frac, 0, 1), M(11), colRaw(c));
}

// ------------------------------------------------------------- common ---

static void clockTop(uint32_t now, float y, bool shadow) {
  char hm[8];
  w::hm(now, hm, sizeof(hm));
  const char* ap = w::ampm(now);
  float wd = ui::width(ui::LIGHT46, hm) + (ap[0] ? ui::width(ui::TEXT17, ap) + M(6) : 0);
  float x = CX() - wd / 2;
  x += ui::text(ui::LIGHT46, hm, x, M(y), TH.ink, 0, shadow);
  if (ap[0]) ui::text(ui::TEXT17, ap, x + M(6), M(y) + ui::height(ui::LIGHT46) - ui::height(ui::TEXT17) - M(4), TH.ink2, 0, shadow);
}

static void statusRow(const fleet::Snapshot& s, const fleet::Status& st, int bat, float y, bool shadow) {
  char b[12], t[12];
  Piece p[3];
  int n = 0;
  const char* link = st.source == fleet::SRC_DEMO ? "Demo" : st.source == fleet::SRC_NONE ? "No link" : nullptr;
  bool iconBt = st.source == fleet::SRC_BLE, iconWifi = st.source == fleet::SRC_WIFI || st.source == fleet::SRC_NIGHTSCOUT;
  if (link) p[n++] = {link, st.source == fleet::SRC_DEMO ? TH.warn : TH.bad};
  if (bat >= 0) { snprintf(b, sizeof(b), "%d%%", bat); p[n++] = {b, TH.ink2}; }
  bool wx = s.w.valid;
  if (wx) { snprintf(t, sizeof(t), "%d°", s.w.t); p[n++] = {t, TH.ink2}; }
  float iconW = (iconBt || iconWifi) ? M(24) : 0;
  float wxW = wx ? M(28) : 0;
  float gap = ui::height(ui::TEXT20) * 0.45f, total = iconW + wxW;
  for (int i = 0; i < n; ++i) total += ui::width(ui::TEXT20, p[i].s) + (i ? gap * 2 : 0);
  float x = CX() - total / 2;
  if (iconBt) ui::btIcon(x, M(y + 1), M(19), TH.ink2);
  if (iconWifi) ui::wifiIcon(x, M(y), M(20), TH.ink2);
  x += iconW;
  for (int i = 0; i < n; ++i) {
    if (i) { ui::dot(x + gap, M(y) + ui::height(ui::TEXT20) * 0.52f, M(1.6f), TH.ink2); x += gap * 2; }
    if (wx && i == n - 1) { ui::weatherIcon(s.w.code, x + M(12), M(y + 11), M(24), TH.ink2); x += wxW; }
    x += ui::text(ui::TEXT20, p[i].s, x, M(y), p[i].c, 0, shadow);
  }
}

static void glucoseBig(const fleet::Glucose& g, uint32_t now, float y, ui::Font f, float arrowSize, bool shadow) {
  char v[12];
  if (!g.valid) {
    ui::text(f, "---", CX(), M(y), TH.ink2, 1, shadow);
    return;
  }
  bool st = w::stale(g, now);
  int sgv = g.r[0].sgv;
  w::glucose(sgv, v, sizeof(v));
  RGB c = st ? TH.ink2 : sgv < g.low ? TH.bad : TH.ink;
  bool arrow = !st && strcmp(g.dir, "NONE") && g.dir[0];
  bool twin = strncmp(g.dir, "Double", 6) == 0;
  float aw = arrow ? M(arrowSize) * (twin ? 1.35f : 1.0f) + M(8) : 0;
  float wd = ui::width(f, v) + aw;
  float x = CX() - wd / 2;
  x += ui::text(f, v, x, M(y), c, 0, shadow);
  if (arrow) ui::trendArrow(g.dir, x + M(8) + (twin ? M(arrowSize) * 0.18f : 0), M(y) + ui::height(f) * 0.5f, M(arrowSize), TH.warn);
}

// ----------------------------------------------------------- pages ---

static void pageGlucose(const fleet::Snapshot& s, const fleet::Status& st, uint32_t now, int bat, bool hideBottom) {
  const fleet::Glucose& g = s.g;
  bool sh = prefs::p.scene;
  ringReadings(g, now);
  clockTop(now, 38, sh);
  statusRow(s, st, bat, 94, sh);
  glucoseBig(g, now, 122, ui::NUM134, 52, sh);

  char dl[12], ag[24], tir[24];
  Piece p[3];
  int n = 0;
  if (g.valid) {
    bool stl = w::stale(g, now);
    int d = w::glucoseDelta(g);
    if (d != INT16_MIN && !stl) { w::delta(d, dl, sizeof(dl)); p[n++] = {dl, TH.warn}; }
    uint32_t age = w::readingAge(g, now);
    if (now) {
      unsigned mins = age / 60;
      if (mins < 1) snprintf(ag, sizeof(ag), "just now");
      else if (mins < 120) snprintf(ag, sizeof(ag), "%u min ago", mins);
      else snprintf(ag, sizeof(ag), "%u h ago", mins / 60);
      p[n++] = {ag, stl ? TH.bad : TH.warn};
    }
    if (g.tir >= 0) { snprintf(tir, sizeof(tir), "%d%% in range", g.tir); p[n++] = {tir, TH.warn}; }
    dotRow(ui::TEXT23, p, n, CX(), M(268), TH.warn, sh);
  } else {
    const char* msg = st.error[0] ? st.error : "Waiting for data";
    ui::textFit(ui::TEXT20, msg, CX(), M(270), M(330), st.error[0] ? TH.bad : TH.ink2, 1, sh);
  }

  // Lab stats.
  const fleet::Lab& l = s.lab;
  static const char* labels[4] = {"CPU", "TEMP", "DISK", "MEM"};
  int vals[4] = {l.cpu, l.temp, l.disk, l.mem};
  char b[12];
  for (int k = 0; k < 4; ++k) {
    float cx = M(70 + (396 - 70) * (k + 0.5f) / 4);
    bool have = l.valid && vals[k] >= 0;
    if (have) snprintf(b, sizeof(b), k == 1 ? "%d°" : "%d%%", vals[k]);
    else snprintf(b, sizeof(b), "--");
    ui::text(ui::NUM34, b, cx, M(310), have ? TH.ink : TH.ink2, 1, sh);
    ui::text(ui::TEXT15, labels[k], cx, M(350), TH.ink2, 1, sh);
  }

  if (hideBottom) return;
  // Bottom line: the next event if it's soon, otherwise services.
  int idx;
  int mins = w::minutesToNext(s, now, &idx);
  char line[64];
  if (mins >= 0 && mins <= 180) {
    char when[24];
    w::eventWhen(s.cal[idx], now, when, sizeof(when));
    snprintf(line, sizeof(line), "%s %s", s.cal[idx].t, when);
    ui::dot(CX() - M(120), M(398), M(5), TH.warn);
    ui::textFit(ui::TEXT20, line, CX() - M(108), M(386), M(240), TH.warn, 0, sh);
  } else if (l.valid && l.up >= 0) {
    if (l.down > 0) snprintf(line, sizeof(line), "%d up, %d down", l.up, l.down);
    else snprintf(line, sizeof(line), "%d services", l.up);
    RGB c = l.down > 0 ? TH.bad : TH.ok;
    float wd = ui::width(ui::TEXT20, line) + M(16);
    ui::dot(CX() - wd / 2 + M(5), M(398), M(5), c);
    ui::text(ui::TEXT20, line, CX() - wd / 2 + M(16), M(386), c, 0, sh);
  }
}

static void pageNext(const fleet::Snapshot& s, const fleet::Status&, uint32_t now, int bat) {
  bool sh = prefs::p.scene;
  int idx;
  int mins = w::minutesToNext(s, now, &idx);
  ringProgress(mins >= 0 ? 1 - fminf(mins, 120) / 120.0f : 0, TH.accent);
  ui::text(ui::TEXT20, "NEXT", CX(), M(86), TH.ink2, 1, sh);
  char big[12], unit[12];
  if (mins < 0) {
    ui::text(ui::TEXT32, "Nothing scheduled", CX(), M(190), TH.ink, 1, sh);
  } else {
    if (mins < 100) { snprintf(big, sizeof(big), "%d", mins); snprintf(unit, sizeof(unit), mins == 1 ? "minute" : "minutes"); }
    else if (mins < 24 * 60) { snprintf(big, sizeof(big), "%d:%02d", mins / 60, mins % 60); snprintf(unit, sizeof(unit), "hours"); }
    else { snprintf(big, sizeof(big), "%d", mins / 1440); snprintf(unit, sizeof(unit), mins / 1440 == 1 ? "day" : "days"); }
    ui::text(ui::NUM134, big, CX(), M(112), TH.ink, 1, sh);
    ui::text(ui::TEXT23, unit, CX(), M(256), TH.ink2, 1, sh);
    const fleet::Event& e = s.cal[idx];
    ui::textFit(ui::TEXT32, e.t, CX(), M(294), M(340), TH.ink, 1, sh);
    char when[24], line[64];
    w::eventWhen(e, now, when, sizeof(when));
    if (e.loc[0]) snprintf(line, sizeof(line), "%s · %s", when, e.loc);
    else snprintf(line, sizeof(line), "%s", when);
    ui::textFit(ui::TEXT20, line, CX(), M(336), M(300), TH.ink2, 1, sh);
  }
  // Glucose and battery underneath.
  if (s.g.valid) {
    char v[12], b[12], row[40];
    w::glucose(s.g.r[0].sgv, v, sizeof(v));
    if (bat >= 0) snprintf(b, sizeof(b), "%d%%", bat);
    bool st = w::stale(s.g, now);
    float gw = ui::width(ui::TEXT26, v), aw = st ? 0 : M(26);
    snprintf(row, sizeof(row), "%s", bat >= 0 ? b : "");
    float bw = row[0] ? ui::width(ui::TEXT26, row) + M(30) : 0;
    float x = CX() - (gw + aw + bw) / 2;
    x += ui::text(ui::TEXT26, v, x, M(370), st ? TH.ink2 : TH.warn, 0, sh);
    if (!st) ui::trendArrow(s.g.dir, x + M(6), M(370) + ui::height(ui::TEXT26) * 0.55f, M(18), TH.warn);
    x += aw;
    if (row[0]) {
      ui::dot(x + M(12), M(370) + ui::height(ui::TEXT26) * 0.55f, M(2), TH.warn);
      ui::text(ui::TEXT26, row, x + M(28), M(370), TH.warn, 0, sh);
    }
  }
}

static void pageAgenda(const fleet::Snapshot& s, uint32_t now) {
  bool sh = prefs::p.scene;
  ringTrack();
  char d[40];
  w::longDate(now, d, sizeof(d));
  ui::textFit(ui::TEXT20, d, CX(), M(58), M(280), TH.ink2, 1, sh);
  w::agenda(M(78), M(96), M(310), M(300), s, now, ui::TEXT20, ui::TEXT15, 5, 4);
}

static void tile(float x, float y, float wd, const char* label, int val, bool deg, RGB fill) {
  char b[12];
  if (val >= 0) snprintf(b, sizeof(b), deg ? "%d°" : "%d%%", val);
  else snprintf(b, sizeof(b), "--");
  ui::text(ui::TEXT15, label, x, M(y), TH.ink2);
  ui::text(ui::NUM34, b, x, M(y + 18), val >= 0 ? TH.ink : TH.ink2);
  ui::bar(x, M(y + 60), wd, M(6), val >= 0 ? val / 100.0f : 0, fill, TH.track);
}

static void pageLab(const fleet::Snapshot& s, uint32_t now) {
  ringTrack();
  const fleet::Weather& wx = s.w;
  if (wx.valid) {
    char t[12], hl[32];
    snprintf(t, sizeof(t), "%d°", wx.t);
    ui::weatherIcon(wx.code, M(150), M(112), M(78), TH.ink);
    ui::text(ui::NUM48, t, M(204), M(78), TH.ink);
    ui::textFit(ui::TEXT17, wx.desc, M(204), M(132), M(150), TH.ink2);
    snprintf(hl, sizeof(hl), "H %d°  L %d°", wx.hi, wx.lo);
    ui::text(ui::TEXT15, hl, M(204), M(154), TH.ink2);
    if (wx.rainAt && now && wx.rainAt > now) {
      char when[16], line[32];
      w::hm(wx.rainAt, when, sizeof(when));
      snprintf(line, sizeof(line), "Rain at %s %s", when, w::ampm(wx.rainAt));
      ui::text(ui::TEXT15, line, CX(), M(182), TH.warn, 1);
    }
  } else {
    ui::text(ui::TEXT20, "No weather yet", CX(), M(110), TH.ink2, 1);
  }
  const fleet::Lab& l = s.lab;
  float x0 = M(98), x1 = M(246), tw = M(122);
  tile(x0, 212, tw, "CPU", l.valid ? l.cpu : -1, false, TH.accent);
  tile(x1, 212, tw, "MEMORY", l.valid ? l.mem : -1, false, TH.accent);
  tile(x0, 290, tw, "DISK", l.valid ? l.disk : -1, false, l.disk > 85 ? TH.bad : l.disk > 70 ? TH.warn : TH.accent);
  tile(x1, 290, tw, "TEMP", l.valid ? l.temp : -1, true, l.temp > 75 ? TH.bad : TH.accent);
  if (l.valid) {
    char line[64];
    if (l.down > 0) {
      const char* first = "";
      for (int i = 0; i < l.nItems; ++i) if (!l.items[i].ok) { first = l.items[i].n; break; }
      snprintf(line, sizeof(line), "%s down%s", first, l.down > 1 ? " +more" : "");
      ui::dot(CX() - M(100), M(386), M(5), TH.bad);
      ui::textFit(ui::TEXT17, line, CX() - M(88), M(376), M(190), TH.bad);
    } else if (l.note[0]) {
      ui::textFit(ui::TEXT17, l.note, CX(), M(376), M(240), l.warn ? TH.warn : TH.ink2, 1);
    } else if (l.up >= 0) {
      snprintf(line, sizeof(line), "%d services up", l.up);
      ui::text(ui::TEXT17, line, CX(), M(376), TH.ok, 1);
    }
  }
}

void draw(int page, const fleet::Snapshot& s, const fleet::Status& st, uint32_t now, int bat, bool hideBottom) {
  m = canvas.width() / 466.0f;
  switch (page) {
    case GLUCOSE: pageGlucose(s, st, now, bat, hideBottom); break;
    case NEXT: pageNext(s, st, now, bat); break;
    case AGENDA: pageAgenda(s, now); break;
    case LAB: pageLab(s, now); break;
    default: break;
  }
}

void toast(const char* text, float alpha) {
  if (alpha <= 0) return;
  m = canvas.width() / 466.0f;
  float wd = ui::width(ui::TEXT23, text) + M(36), h = M(42);
  float x = CX() - wd / 2, y = M(400) - h / 2;
  ui::panel(x, y, wd, h, h / 2, mix(TH.bgBottom, TH.panel, alpha));
  ui::text(ui::TEXT23, text, CX(), y + (h - ui::height(ui::TEXT23)) / 2, mix(TH.panel, TH.ink, alpha), 1);
}

}  // namespace face
