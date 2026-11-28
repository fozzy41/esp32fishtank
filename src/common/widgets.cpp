#include "widgets.h"
#include "prefs.h"
#include <time.h>
#include <string.h>

namespace w {

static struct tm local(uint32_t t) {
  time_t tt = t;
  struct tm lt;
  localtime_r(&tt, &lt);
  return lt;
}

void hm(uint32_t t, char* out, size_t n) {
  if (!t) { snprintf(out, n, "--:--"); return; }
  struct tm lt = local(t);
  if (prefs::p.clock24) snprintf(out, n, "%02d:%02d", lt.tm_hour, lt.tm_min);
  else snprintf(out, n, "%d:%02d", lt.tm_hour % 12 ? lt.tm_hour % 12 : 12, lt.tm_min);
}

const char* ampm(uint32_t t) {
  if (prefs::p.clock24 || !t) return "";
  return local(t).tm_hour < 12 ? "AM" : "PM";
}

void longDate(uint32_t t, char* out, size_t n) {
  if (!t) { out[0] = 0; return; }
  struct tm lt = local(t);
  strftime(out, n, "%A, %B %e", &lt);
  // strftime %e pads single digits with a space; collapse it.
  char* dbl = strstr(out, "  ");
  if (dbl) memmove(dbl, dbl + 1, strlen(dbl));
}

void glucose(int mgdl, char* out, size_t n) {
  if (prefs::p.mmol) snprintf(out, n, "%.1f", mgdl / 18.0f);
  else snprintf(out, n, "%d", mgdl);
}

void delta(int d, char* out, size_t n) {
  if (prefs::p.mmol) snprintf(out, n, "%+.1f", d / 18.0f);
  else snprintf(out, n, "%+d", d);
}

int glucoseDelta(const fleet::Glucose& g) {
  if (!g.valid || g.n < 2) return INT16_MIN;
  uint32_t dt = g.r[0].t - g.r[1].t;
  if (dt < 180 || dt > 600) return INT16_MIN;
  return (int)g.r[0].sgv - (int)g.r[1].sgv;
}

RGB rangeColor(const fleet::Glucose& g, int sgv) {
  return sgv < g.low ? TH.bad : sgv > g.high ? TH.warn : TH.ok;
}

uint32_t readingAge(const fleet::Glucose& g, uint32_t now) {
  if (!g.valid || !now || now < g.r[0].t) return 0;
  return now - g.r[0].t;
}

bool stale(const fleet::Glucose& g, uint32_t now) { return g.valid && now && readingAge(g, now) > 15 * 60; }

static int dayIndex(uint32_t t) {
  struct tm lt = local(t);
  return lt.tm_year * 400 + lt.tm_yday;
}

static void clockStr(uint32_t t, char* out, size_t n) {
  char h[8];
  hm(t, h, sizeof(h));
  const char* ap = ampm(t);
  snprintf(out, n, ap[0] ? "%s %s" : "%s", h, ap);
}

void eventWhen(const fleet::Event& e, uint32_t now, char* out, size_t n) {
  if (!now) { out[0] = 0; return; }
  if (e.s <= now && e.e > now) { snprintf(out, n, e.all ? "Today" : "Now"); return; }
  int dd = dayIndex(e.s) - dayIndex(now);
  if (e.all) {
    if (dd <= 0) snprintf(out, n, "Today");
    else if (dd == 1) snprintf(out, n, "Tomorrow");
    else { struct tm lt = local(e.s); strftime(out, n, "%a", &lt); }
    return;
  }
  uint32_t mins = (e.s - now + 59) / 60;
  char c[16];
  clockStr(e.s, c, sizeof(c));
  if (mins <= 90) snprintf(out, n, "in %u min", (unsigned)mins);
  else if (dd == 0) snprintf(out, n, "%s", c);
  else if (dd == 1) snprintf(out, n, "Tomorrow %s", c);
  else { struct tm lt = local(e.s); char d[8]; strftime(d, sizeof(d), "%a", &lt); snprintf(out, n, "%s %s", d, c); }
}

void todoWhen(const fleet::Todo& t, uint32_t now, char* out, size_t n) {
  if (!t.due || !now) { out[0] = 0; return; }
  if (t.due < now) { snprintf(out, n, "Overdue"); return; }
  int dd = dayIndex(t.due) - dayIndex(now);
  if (dd == 0) {
    struct tm lt = local(t.due);
    if (lt.tm_hour == 0 && lt.tm_min == 0) snprintf(out, n, "Today");
    else { char c[16]; clockStr(t.due, c, sizeof(c)); snprintf(out, n, "Today %s", c); }
  } else if (dd == 1) snprintf(out, n, "Tomorrow");
  else { struct tm lt = local(t.due); strftime(out, n, "%a", &lt); }
}

int minutesToNext(const fleet::Snapshot& s, uint32_t now, int* index) {
  for (int i = 0; i < s.nCal; ++i) {
    if (s.cal[i].all || s.cal[i].s < now) continue;
    if (index) *index = i;
    return (int)((s.cal[i].s - now + 59) / 60);
  }
  if (index) *index = -1;
  return -1;
}

void sparkline(float x, float y, float wd, float ht, const fleet::Glucose& g, uint32_t now, float hours, RGB line, RGB band) {
  if (!g.valid || !now) return;
  const float lo = 40, hi = 300;
  auto Y = [&](float v) { return y + ht - (clampf(v, lo, hi) - lo) / (hi - lo) * ht; };
  float span = hours * 3600;
  canvas.fillSmoothRoundRect(x, Y(g.high), wd, Y(g.low) - Y(g.high), 4, colRaw(band));
  float px = -1, py = 0;
  uint16_t c = colRaw(line);
  for (int i = g.n - 1; i >= 0; --i) {
    float age = (float)now - g.r[i].t;
    if (age > span || age < -60) continue;
    float qx = x + wd * (1 - age / span), qy = Y(g.r[i].sgv);
    if (px >= 0 && qx - px < wd / 6) canvas.drawWedgeLine(px, py, qx, qy, 1.6f, 1.6f, c);
    px = qx; py = qy;
  }
  if (px >= 0) smoothCircle(px, py, 4, c);
}

float agenda(float x, float y, float wd, float ht, const fleet::Snapshot& s, uint32_t now, ui::Font title, ui::Font small,
             int maxEvents, int maxTodos, bool todoHeading) {
  float bottom = y + ht;
  int th = ui::height(title), sh = ui::height(small);
  float rowH = th + sh * 0.35f + 4;
  char when[32];
  int shown = 0;
  for (int i = 0; i < s.nCal && shown < maxEvents; ++i) {
    const fleet::Event& e = s.cal[i];
    if (!e.all && e.e && e.e < now) continue;
    if (y + rowH > bottom) return y;
    eventWhen(e, now, when, sizeof(when));
    float ww = ui::width(small, when);
    bool soon = !e.all && e.s > now && e.s - now < 3600;
    ui::text(small, when, x + wd, y + (th - sh) * 0.6f, soon ? TH.warn : TH.ink2, 2);
    ui::textFit(title, e.t, x, y, wd - ww - 12, TH.ink);
    y += rowH;
    ++shown;
  }
  if (s.nTodo && maxTodos > 0) {
    if (todoHeading) {
      if (shown) y += sh * 0.4f;
      if (y + sh * 1.4f > bottom) return y;
      ui::text(small, "REMINDERS", x, y, TH.ink2);
      y += sh * 1.4f;
    }
    for (int i = 0; i < s.nTodo && i < maxTodos; ++i) {
      if (y + rowH > bottom) break;
      const fleet::Todo& t = s.todo[i];
      todoWhen(t, now, when, sizeof(when));
      float r = th * 0.2f;
      canvas.drawCircle(x + r + 1, y + th * 0.55f, r, colRaw(t.pri == 1 ? TH.warn : TH.ink2));
      canvas.drawCircle(x + r + 1, y + th * 0.55f, r - 1, colRaw(t.pri == 1 ? TH.warn : TH.ink2));
      float ww = when[0] ? ui::width(small, when) : 0;
      if (when[0]) ui::text(small, when, x + wd, y + (th - sh) * 0.6f, strcmp(when, "Overdue") == 0 ? TH.bad : TH.ink2, 2);
      ui::textFit(title, t.t, x + r * 2 + 10, y, wd - ww - r * 2 - 22, TH.ink);
      y += rowH;
    }
  }
  if (!shown && !s.nTodo) ui::text(small, "Nothing coming up", x, y, TH.ink2);
  return y;
}

}  // namespace w
