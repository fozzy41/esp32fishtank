// The pocket data face, laid out on the 466x466 design from the fleet page.
#include "face.h"
#include "gfx.h"
#include "config.h"
#include <time.h>

static float m = 1;   // design (466 px) -> canvas scale
static inline float M(float v) { return v * m; }

static const RGB C_INK = hex(0xE8F1F5), C_INK2 = hex(0x9FB6C4), C_AMBER = hex(0xF2B35C),
                 C_TEAL = hex(0x5DD3C0), C_RED = hex(0xE86A5B), C_RING = hex(0x1C2A36), C_STALE = hex(0x6B7F8C);

// ------------------------------------------------------------- text ----

static const lgfx::IFont* fontFor(float px, float* scale) {
  static const struct { const lgfx::IFont* f; int n; } fonts_[] = {
    {&fonts::DejaVu12, 12}, {&fonts::DejaVu18, 18}, {&fonts::DejaVu24, 24},
    {&fonts::DejaVu40, 40}, {&fonts::DejaVu56, 56}, {&fonts::DejaVu72, 72}};
  for (auto& e : fonts_)
    if (e.n >= px * 0.95f) { *scale = px / e.n; return e.f; }
  *scale = px / 72;
  return &fonts::DejaVu72;
}

// DejaVu Sans runs wider than the design's font, so sizes are scaled down a little.
static const float TK = 0.84f;

static void setFontPx(float px) {
  float sc;
  canvas.setFont(fontFor(M(px * TK), &sc));
  canvas.setTextSize(sc);
}

static float textW(const char* s, float px) {
  setFontPx(px);
  return canvas.textWidth(s);
}

// Draw text with its top-left at (x, y) in canvas pixels, with a soft shadow.
static void txt(const char* s, float x, float y, float px, RGB c, bool shadow = true) {
  setFontPx(px);
  canvas.setTextDatum(top_left);
  if (shadow) {
    canvas.setTextColor(colRaw({0, 0, 0}));
    canvas.drawString(s, x + M(2), y + M(2));
  }
  canvas.setTextColor(colRaw(c));
  canvas.drawString(s, x, y);
}

// A row of pieces separated by middle dots, centred on cx.
struct Piece { const char* s; RGB c; bool degree; };
static void dotRow(const Piece* p, int n, float cx, float y, float px, RGB dotC) {
  float k = px * TK, gap = M(k * 0.55f), deg = M(k * 0.32f);
  float total = 0;
  for (int i = 0; i < n; ++i) total += textW(p[i].s, px) + (p[i].degree ? deg : 0) + (i ? gap * 2 : 0);
  float x = cx - total / 2;
  for (int i = 0; i < n; ++i) {
    if (i) {
      canvas.fillCircle(x + gap, y + M(k * 0.6f), max(1.0f, M(k * 0.09f)), colRaw(dotC));
      x += gap * 2;
    }
    txt(p[i].s, x, y, px, p[i].c);
    x += textW(p[i].s, px);
    if (p[i].degree) {
      float r = M(k * 0.11f);
      canvas.drawCircle(x + r + M(1), y + M(k * 0.2f), r, colRaw(p[i].c));
      canvas.drawCircle(x + r + M(1), y + M(k * 0.2f), r - 1, colRaw(p[i].c));
      x += deg;
    }
  }
}

// ----------------------------------------------------------- glucose ---

int glucoseDelta(const GlucoseData& g) {
  if (!g.valid || g.n < 2) return INT16_MIN;
  uint32_t dt = g.r[0].t - g.r[1].t;
  if (dt < 180 || dt > 600) return INT16_MIN;
  return (int)g.r[0].sgv - (int)g.r[1].sgv;
}

static void fmtGlucose(char* out, size_t n, int mgdl) {
  if (TP_MMOL) snprintf(out, n, "%.1f", mgdl / 18.0f);
  else snprintf(out, n, "%d", mgdl);
}

static void fmtDelta(char* out, size_t n, int d) {
  if (TP_MMOL) snprintf(out, n, "%+.1f", d / 18.0f);
  else snprintf(out, n, "%+d", d);
}

static RGB rangeColor(int sgv) { return sgv < TP_LOW ? C_RED : sgv > TP_HIGH ? C_AMBER : C_TEAL; }

// Trend arrow: angle 0 = flat (pointing right), -90 = straight up.
static void arrow(float x, float cy, float size, float angleDeg, bool twin, RGB c) {
  uint16_t cc = colRaw(c);
  float a = angleDeg * 0.0174533f, ca = cosf(a), sa = sinf(a);
  auto one = [&](float ox) {
    float cx = x + size * 0.5f + ox;
    float tx = cx + ca * size * 0.5f, ty = cy + sa * size * 0.5f;     // tip
    float bx = cx - ca * size * 0.5f, by = cy - sa * size * 0.5f;     // tail
    float hx = cx + ca * size * 0.05f, hy = cy + sa * size * 0.05f;   // head base
    float nx = -sa, ny = ca;
    thickSeg(bx, by, hx, hy, size * 0.16f, size * 0.16f, cc);
    canvas.fillTriangle(tx, ty, hx + nx * size * 0.32f, hy + ny * size * 0.32f, hx - nx * size * 0.32f, hy - ny * size * 0.32f, cc);
  };
  if (twin) { one(-size * 0.22f); one(size * 0.22f); }
  else one(0);
}

static bool directionArrow(const char* d, float* angle, bool* twin) {
  struct { const char* name; float a; bool twin; } map[] = {
    {"DoubleUp", -90, true}, {"SingleUp", -90, false}, {"FortyFiveUp", -45, false}, {"Flat", 0, false},
    {"FortyFiveDown", 45, false}, {"SingleDown", 90, false}, {"DoubleDown", 90, true}};
  for (auto& e : map)
    if (strcmp(d, e.name) == 0) { *angle = e.a; *twin = e.twin; return true; }
  return false;
}

// ------------------------------------------------------------- ring ----

static void ring(const GlucoseData& g, uint32_t now) {
  float cx = canvas.width() / 2.0f, cy = canvas.height() / 2.0f;
  float r0 = M(221 - 6.5f), r1 = M(221 + 6.5f);
  canvas.fillArc(cx, cy, r0, r1, 0, 360, colRaw(C_RING));
  if (!g.valid || now == 0) return;
  // 36 five-minute slots, oldest at 12 o'clock, newest just before it.
  for (int i = 0; i < g.n; ++i) {
    uint32_t age = now > g.r[i].t ? now - g.r[i].t : 0;
    int slot = 35 - (int)(age / 300);
    if (slot < 0) break;
    float a0 = 270 + slot * 10 + 0.8f;
    canvas.fillArc(cx, cy, r0, r1, a0, a0 + 8.4f, colRaw(rangeColor(g.r[i].sgv)));
  }
}

// ------------------------------------------------------------- face ----

static void wifiIcon(float x, float y, float s, RGB c) {
  uint16_t cc = colRaw(c);
  float cx = x + s * 0.5f, cy = y + s * 0.85f;
  canvas.fillArc(cx, cy, s * 0.62f, s * 0.75f, 225, 315, cc);
  canvas.fillArc(cx, cy, s * 0.34f, s * 0.47f, 225, 315, cc);
  canvas.fillCircle(cx, cy - s * 0.05f, s * 0.1f, cc);
}

void face::draw(const GlucoseData& g, const FleetData& f, const NetStatus& s, uint32_t now, int batteryPct,
                bool hideBottom) {
  m = canvas.width() / 466.0f;
  float cx = canvas.width() / 2.0f;
  char buf[48];

  ring(g, now);

  // Clock.
  if (now) {
    time_t tt = now;
    struct tm lt;
    localtime_r(&tt, &lt);
    char hh[4], mm[4];
    snprintf(hh, sizeof(hh), "%02d:", lt.tm_hour);
    snprintf(mm, sizeof(mm), "%02d", lt.tm_min);
    float w = textW(hh, 46) + textW(mm, 46);
    txt(hh, cx - w / 2, M(40), 46, C_INK);
    txt(mm, cx - w / 2 + textW(hh, 46), M(40), 46, C_INK);
  } else {
    float w = textW("--:--", 46);
    txt("--:--", cx - w / 2, M(40), 46, C_INK2);
  }

  // Status line: Wi-Fi, battery, weather.
  {
    Piece p[3];
    int n = 0;
    char bat[16], wx[16];
    if (s.demo) p[n++] = {"DEMO", C_AMBER, false};
    else if (!s.wifiUp) p[n++] = {"No Wi-Fi", C_RED, false};
    else p[n++] = {"Wi-Fi", C_INK2, false};
    if (batteryPct >= 0) { snprintf(bat, sizeof(bat), "%d%%", batteryPct); p[n++] = {bat, C_INK2, false}; }
    if (f.valid && f.weatherF > -999) { snprintf(wx, sizeof(wx), "%d", f.weatherF); p[n++] = {wx, C_INK2, true}; }
    dotRow(p, n, cx + M(12), M(94), 21, C_INK2);
    if (!s.demo && s.wifiUp) {
      float total = 0;
      for (int i = 0; i < n; ++i) total += textW(p[i].s, 21) + (p[i].degree ? M(21 * TK * 0.32f) : 0) + (i ? M(21 * TK * 0.55f) * 2 : 0);
      wifiIcon(cx + M(12) - total / 2 - M(24), M(95), M(18), C_INK2);
    }
  }

  // Glucose value and arrow.
  bool have = g.valid && g.n > 0;
  uint32_t age = have && now > g.r[0].t ? now - g.r[0].t : 0;
  bool stale = have && now && age > TP_STALE_MIN * 60u;
  if (have) {
    int sgv = g.r[0].sgv;
    fmtGlucose(buf, sizeof(buf), sgv);
    RGB vc = stale ? C_STALE : sgv < TP_LOW ? C_RED : C_INK;
    float ang = 0;
    bool twin = false, hasArrow = !stale && directionArrow(g.direction, &ang, &twin);
    float aw = hasArrow ? M(twin ? 70 : 52) : 0;
    float w = textW(buf, 134) + (hasArrow ? M(6) + aw : 0);
    float x = cx - w / 2;
    txt(buf, x, M(128), 134, vc);
    if (hasArrow) arrow(x + textW(buf, 134) + M(6) + (twin ? M(9) : 0), M(128 + 60), M(52), ang, twin, C_AMBER);
  } else {
    float w = textW("---", 134);
    txt("---", cx - w / 2, M(128), 134, C_STALE);
  }

  // Delta, age, time in range.
  {
    Piece p[3];
    int n = 0;
    char dl[12], ag[20], tir[24];
    if (have) {
      int d = glucoseDelta(g);
      if (d != INT16_MIN && !stale) { fmtDelta(dl, sizeof(dl), d); p[n++] = {dl, C_AMBER, false}; }
      if (now) {
        unsigned mins = age / 60;
        if (mins < 1) snprintf(ag, sizeof(ag), "just now");
        else if (mins < 120) snprintf(ag, sizeof(ag), "%u min ago", mins);
        else snprintf(ag, sizeof(ag), "%u h ago", mins / 60);
        p[n++] = {ag, stale ? C_RED : C_AMBER, false};
      }
      if (g.tirPct >= 0) { snprintf(tir, sizeof(tir), "%d%% in range", g.tirPct); p[n++] = {tir, C_AMBER, false}; }
      dotRow(p, n, cx, M(268), 23, C_AMBER);
    } else {
      const char* msg = s.error[0] ? s.error : !s.wifiConfigured ? "Add Wi-Fi in secrets.h"
                      : !s.wifiUp ? "Connecting to Wi-Fi" : "Waiting for Nightscout";
      float w = textW(msg, 21);
      txt(msg, cx - w / 2, M(270), 21, s.error[0] ? C_RED : C_INK2);
    }
  }

  // Fleet stats.
  {
    static const char* labels[4] = {"CPU", "TEMP", "DISK", "MEM"};
    int vals[4] = {f.cpu, f.temp, f.disk, f.mem};
    for (int k = 0; k < 4; ++k) {
      float colX = M(70 + (396 - 70) * (k + 0.5f) / 4);
      bool deg = k == 1;
      if (f.valid && vals[k] >= 0) snprintf(buf, sizeof(buf), deg ? "%d" : "%d%%", vals[k]);
      else snprintf(buf, sizeof(buf), "--");
      float w = textW(buf, 34) + (deg && f.valid && vals[k] >= 0 ? M(9) : 0);
      txt(buf, colX - w / 2, M(312), 34, f.valid ? C_INK : C_STALE);
      if (deg && f.valid && vals[k] >= 0) {
        float r = M(3.5f);
        canvas.drawCircle(colX - w / 2 + textW(buf, 34) + r + M(1), M(317), r, colRaw(C_INK));
        canvas.drawCircle(colX - w / 2 + textW(buf, 34) + r + M(1), M(317), r - 1, colRaw(C_INK));
      }
      float lw = textW(labels[k], 15);
      txt(labels[k], colX - lw / 2, M(348), 15, C_INK2);
    }
  }

  // Services and fleet note.
  if (!hideBottom && f.valid && (f.servicesUp >= 0 || f.note[0])) {
    char sv[48];
    float w[2];
    const char* str[2] = {nullptr, nullptr};
    RGB dc[2];
    int n = 0;
    if (f.servicesUp >= 0) {
      if (f.servicesDown > 0) snprintf(sv, sizeof(sv), "%d up, %d down", f.servicesUp, f.servicesDown);
      else snprintf(sv, sizeof(sv), "%d services", f.servicesUp);
      str[n] = sv; dc[n] = f.servicesDown > 0 ? C_RED : C_TEAL; ++n;
    }
    if (f.note[0]) { str[n] = f.note; dc[n] = f.noteWarn ? C_AMBER : C_TEAL; ++n; }
    float dot = M(15), gap = M(22), total = 0;
    for (int i = 0; i < n; ++i) { w[i] = textW(str[i], 20); total += dot + w[i] + (i ? gap : 0); }
    float px = cx - total / 2;
    for (int i = 0; i < n; ++i) {
      if (i) px += gap;
      canvas.fillCircle(px + M(5), M(386 + 10), M(5), colRaw(dc[i]));
      txt(str[i], px + dot, M(386), 20, dc[i]);
      px += dot + w[i];
    }
  }
}

void face::toast(const char* text, float alpha) {
  if (alpha <= 0) return;
  m = canvas.width() / 466.0f;
  float w = textW(text, 22) + M(32), h = M(40);
  float x = canvas.width() / 2.0f - w / 2, y = M(398) - h / 2;
  canvas.fillRoundRect(x, y, w, h, h / 2, colRaw(mix({0, 0, 0}, hex(0x0F3047), alpha)));
  txt(text, x + M(16), y + M(8), 22, mix({0, 0, 0}, C_INK, alpha), false);
}
