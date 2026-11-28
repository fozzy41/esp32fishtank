#include "ui.h"
#include "fonts/fonts.h"
#include <string.h>

namespace ui {

static lgfx::PointerWrapper wraps[FONT_COUNT];
static lgfx::VLWfont vlw[FONT_COUNT];
static bool loaded = false;

static const struct { const uint8_t* data; size_t len; int px; } SRC[FONT_COUNT] = {
  {tp_font_text11, sizeof(tp_font_text11), 11},   {tp_font_text13, sizeof(tp_font_text13), 13},
  {tp_font_text15, sizeof(tp_font_text15), 15},   {tp_font_text17, sizeof(tp_font_text17), 17},
  {tp_font_text20, sizeof(tp_font_text20), 20},   {tp_font_text23, sizeof(tp_font_text23), 23},
  {tp_font_text26, sizeof(tp_font_text26), 26},   {tp_font_text32, sizeof(tp_font_text32), 32},
  {tp_font_num22, sizeof(tp_font_num22), 22},     {tp_font_num34, sizeof(tp_font_num34), 34},
  {tp_font_num48, sizeof(tp_font_num48), 48},     {tp_font_num134, sizeof(tp_font_num134), 134},
  {tp_font_light40, sizeof(tp_font_light40), 40}, {tp_font_light46, sizeof(tp_font_light46), 46},
  {tp_font_light154, sizeof(tp_font_light154), 154},
  {tp_font_mono18, sizeof(tp_font_mono18), 18},
};

void begin() {
  if (loaded) return;
  for (int i = 0; i < FONT_COUNT; ++i) {
    wraps[i].set(SRC[i].data, SRC[i].len);
    vlw[i].loadFont(&wraps[i]);
  }
  loaded = true;
}

void font(Font f) {
  canvas.setFont(&vlw[f]);
  canvas.setTextSize(1);
}

Font textFont(float px) {
  static const Font order[] = {TEXT11, TEXT13, TEXT15, TEXT17, TEXT20, TEXT23, TEXT26, TEXT32};
  Font best = TEXT11;
  float bd = 1e9f;
  for (Font f : order) {
    float d = fabsf(SRC[f].px - px);
    if (d < bd) { bd = d; best = f; }
  }
  return best;
}

float width(Font f, const char* s) {
  font(f);
  return canvas.textWidth(s);
}

int height(Font f) {
  font(f);
  return canvas.fontHeight();
}

float text(Font f, const char* s, float x, float y, RGB c, int align, bool shadow) {
  font(f);
  float w = canvas.textWidth(s);
  float x0 = align == 1 ? x - w / 2 : align == 2 ? x - w : x;
  canvas.setTextDatum(top_left);
  if (shadow) {
    float o = SRC[f].px >= 60 ? 3 : SRC[f].px >= 30 ? 2 : 1;
    canvas.setTextColor(colRaw(TH.shadow));
    canvas.drawString(s, x0 + o, y + o);
  }
  canvas.setTextColor(colRaw(c));
  canvas.drawString(s, x0, y);
  return w;
}

float textFit(Font f, const char* s, float x, float y, float maxW, RGB c, int align, bool shadow) {
  if (width(f, s) <= maxW) return text(f, s, x, y, c, align, shadow);
  bool num = f >= NUM22 && f != MONO18;
  const char* ell = num ? "..." : "\xE2\x80\xA6";
  char buf[96];
  size_t n = strnlen(s, sizeof(buf) - 4);
  while (n > 0) {
    --n;
    while (n > 0 && (s[n] & 0xC0) == 0x80) --n;   // stay on a UTF-8 boundary
    memcpy(buf, s, n);
    strcpy(buf + n, ell);
    if (width(f, buf) <= maxW) break;
  }
  if (n == 0) strcpy(buf, ell);
  return text(f, buf, x, y, c, align, shadow);
}

void panel(float x, float y, float w, float h, float r, RGB c) {
  canvas.fillSmoothRoundRect(x, y, w, h, r, colRaw(c));
}

void bar(float x, float y, float w, float h, float frac, RGB fill, RGB track) {
  frac = clampf(frac, 0, 1);
  canvas.fillSmoothRoundRect(x, y, w, h, h / 2, colRaw(track));
  if (frac > 0) canvas.fillSmoothRoundRect(x, y, fmaxf(h, w * frac), h, h / 2, colRaw(fill));
}

void dot(float x, float y, float r, RGB c) { smoothCircle(x, y, r, colRaw(c)); }

bool trendArrow(const char* d, float x, float cy, float size, RGB c) {
  struct { const char* name; float a; bool twin; } map[] = {
    {"DoubleUp", -90, true}, {"SingleUp", -90, false}, {"FortyFiveUp", -45, false}, {"Flat", 0, false},
    {"FortyFiveDown", 45, false}, {"SingleDown", 90, false}, {"DoubleDown", 90, true}};
  float ang = 0;
  bool twin = false, found = false;
  for (auto& e : map)
    if (d && strcmp(d, e.name) == 0) { ang = e.a; twin = e.twin; found = true; }
  if (!found) return false;
  uint16_t cc = colRaw(c);
  float a = ang * 0.0174533f, ca = cosf(a), sa = sinf(a);
  auto one = [&](float ox) {
    float cx = x + size * 0.5f + ox;
    float tx = cx + ca * size * 0.5f, ty = cy + sa * size * 0.5f;
    float bx = cx - ca * size * 0.5f, by = cy - sa * size * 0.5f;
    float hx = cx + ca * size * 0.02f, hy = cy + sa * size * 0.02f;
    float nx = -sa, ny = ca;
    canvas.drawWedgeLine(bx, by, hx, hy, size * 0.08f, size * 0.08f, cc);
    smoothTriangle(tx, ty, hx + nx * size * 0.3f, hy + ny * size * 0.3f, hx - nx * size * 0.3f, hy - ny * size * 0.3f, cc);
  };
  if (twin) { one(-size * 0.2f); one(size * 0.2f); }
  else one(0);
  return true;
}

static void cloud(float x, float y, float s, uint16_t c) {
  smoothCircle(x - s * 0.22f, y + s * 0.05f, s * 0.24f, c);
  smoothCircle(x + s * 0.08f, y - s * 0.08f, s * 0.3f, c);
  smoothCircle(x + s * 0.32f, y + s * 0.08f, s * 0.2f, c);
  canvas.fillSmoothRoundRect(x - s * 0.44f, y + s * 0.02f, s * 0.94f, s * 0.26f, s * 0.13f, c);
}

static void sun(float x, float y, float s, uint16_t c) {
  smoothCircle(x, y, s * 0.22f, c);
  for (int i = 0; i < 8; ++i) {
    float a = i * 0.785398f;
    canvas.drawWedgeLine(x + cosf(a) * s * 0.32f, y + sinf(a) * s * 0.32f, x + cosf(a) * s * 0.44f, y + sinf(a) * s * 0.44f,
                         s * 0.04f, s * 0.04f, c);
  }
}

void weatherIcon(int code, float x, float y, float s, RGB c) {
  uint16_t cc = colRaw(c);
  uint16_t sunc = colRaw(mix(c, hex(0xF2B35C), 0.7f));
  if (code == 0) { sun(x, y, s, sunc); return; }
  if (code <= 2) { sun(x + s * 0.18f, y - s * 0.16f, s * 0.75f, sunc); cloud(x - s * 0.05f, y + s * 0.1f, s * 0.8f, cc); return; }
  cloud(x, y - s * 0.08f, s, cc);
  bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
  bool rain = (code >= 51 && code <= 67) || (code >= 80 && code <= 82);
  bool storm = code >= 95;
  bool fog = code == 45 || code == 48;
  float by = y + s * 0.34f;
  if (rain || storm)
    for (int i = 0; i < 3; ++i)
      canvas.drawWedgeLine(x - s * 0.22f + i * s * 0.2f, by, x - s * 0.28f + i * s * 0.2f, by + s * 0.16f, s * 0.03f, s * 0.03f, cc);
  if (snow)
    for (int i = 0; i < 3; ++i) smoothCircle(x - s * 0.22f + i * s * 0.2f, by + s * 0.08f, s * 0.045f, cc);
  if (storm) {
    uint16_t bolt = colRaw(hex(0xFFD23F));
    smoothTriangle(x + s * 0.02f, by - s * 0.04f, x - s * 0.1f, by + s * 0.12f, x + s * 0.0f, by + s * 0.12f, bolt);
    smoothTriangle(x + s * 0.0f, by + s * 0.1f, x + s * 0.1f, by + s * 0.1f, x - s * 0.04f, by + s * 0.28f, bolt);
  }
  if (fog)
    for (int i = 0; i < 2; ++i)
      canvas.drawWedgeLine(x - s * 0.38f, by + i * s * 0.1f, x + s * 0.38f, by + i * s * 0.1f, s * 0.03f, s * 0.03f, cc);
}

void wifiIcon(float x, float y, float s, RGB c) {
  uint16_t cc = colRaw(c);
  float cx = x + s * 0.5f, cy = y + s * 0.9f;
  smoothArc(cx, cy, s * 0.66f, 225, 315, s * 0.12f, cc);
  smoothArc(cx, cy, s * 0.4f, 225, 315, s * 0.12f, cc);
  smoothCircle(cx, cy - s * 0.08f, s * 0.09f, cc);
}

void btIcon(float x, float y, float s, RGB c) {
  uint16_t cc = colRaw(c);
  float w = s * 0.07f;
  float cx = x + s * 0.45f, t = y + s * 0.05f, b = y + s * 0.95f, m = y + s * 0.5f;
  float r = cx + s * 0.25f, l = cx - s * 0.25f;
  canvas.drawWedgeLine(cx, t, cx, b, w, w, cc);
  canvas.drawWedgeLine(cx, t, r, t + s * 0.22f, w, w, cc);
  canvas.drawWedgeLine(r, t + s * 0.22f, l, m + s * 0.2f, w, w, cc);
  canvas.drawWedgeLine(cx, b, r, b - s * 0.22f, w, w, cc);
  canvas.drawWedgeLine(r, b - s * 0.22f, l, m - s * 0.2f, w, w, cc);
}

void background() { vGradientRows(0, canvas.height(), TH.bgTop, TH.bgBottom, false); }

}  // namespace ui
