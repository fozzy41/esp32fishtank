#pragma once
// Drawing helpers shared by every Tidepool app. Shapes here are anti-aliased
// so edges look smooth at full panel resolution.
#include <M5Unified.h>
#include <math.h>

extern M5Canvas canvas;   // each app defines its full-screen canvas

struct RGB { uint8_t r, g, b; };

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline RGB mix(RGB a, RGB b, float t) {
  t = clampf(t, 0, 1);
  return {(uint8_t)(lerpf(a.r, b.r, t) + 0.5f), (uint8_t)(lerpf(a.g, b.g, t) + 0.5f), (uint8_t)(lerpf(a.b, b.b, t) + 0.5f)};
}
static inline RGB hex(uint32_t v) { return {(uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; }
static inline RGB from565(uint16_t c) {
  return {(uint8_t)(((c >> 11) & 31) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
}

// HSL (h in degrees, s and l in percent), as used by the design mockups.
static inline RGB hsl(float h, float s, float l) {
  s /= 100; l /= 100;
  float c = (1 - fabsf(2 * l - 1)) * s;
  float hp = fmodf(h, 360) / 60;
  float x = c * (1 - fabsf(fmodf(hp, 2) - 1));
  float r = 0, g = 0, b = 0;
  if (hp < 1) { r = c; g = x; } else if (hp < 2) { r = x; g = c; } else if (hp < 3) { g = c; b = x; }
  else if (hp < 4) { g = x; b = c; } else if (hp < 5) { r = x; b = c; } else { r = c; b = x; }
  float m = l - c / 2;
  return {(uint8_t)((r + m) * 255), (uint8_t)((g + m) * 255), (uint8_t)((b + m) * 255)};
}

// Global dimming for scenes drawn behind data: colors are pulled toward
// gDimTo by (1 - gDim). Dark themes dim toward black, light themes toward paper.
extern float gDim;
extern RGB gDimTo;
static inline RGB dimmed(RGB c) { return gDim >= 1 ? c : mix(gDimTo, c, gDim); }
static inline uint16_t col(RGB c) { RGB d = dimmed(c); return lgfx::color565(d.r, d.g, d.b); }
static inline uint16_t colRaw(RGB c) { return lgfx::color565(c.r, c.g, c.b); }

// ------------------------------------------------------ anti-aliasing ---

// Blend a color into one pixel with coverage a (0..1).
static inline void blendPixel(int x, int y, RGB c, float a) {
  if (a <= 0.003f || x < 0 || y < 0 || x >= canvas.width() || y >= canvas.height()) return;
  if (a >= 0.997f) { canvas.drawPixel(x, y, colRaw(c)); return; }
  RGB b = from565(canvas.readPixel(x, y));
  canvas.drawPixel(x, y, colRaw(mix(b, c, a)));
}

// Filled, anti-aliased ellipse. Optional yMax clips everything below it
// (used for half-ellipses such as jellyfish bells).
static inline void smoothEllipse(float cx, float cy, float rx, float ry, uint16_t c565, float yMax = 1e9f) {
  if (rx < 0.5f || ry < 0.5f) { canvas.drawPixel(cx, cy, c565); return; }
  RGB c = from565(c565);
  int y0 = (int)floorf(cy - ry - 1), y1 = (int)ceilf(cy + ry + 1);
  if (y1 > yMax) y1 = (int)yMax;
  for (int y = y0; y <= y1; ++y) {
    float dy = (y + 0.5f - cy) / ry;
    if (dy <= -1.05f || dy >= 1.05f) continue;
    float s = 1 - dy * dy;
    float half = s > 0 ? rx * sqrtf(s) : 0;
    float xl = cx - half, xr = cx + half;
    int il = (int)ceilf(xl + 0.5f), ir = (int)floorf(xr - 0.5f);
    if (ir >= il) canvas.drawFastHLine(il, y, ir - il + 1, c565);
    // Edge pixels: coverage from the implicit distance to the boundary.
    for (int x = (int)floorf(xl - 1); x <= (int)ceilf(xr + 1); ++x) {
      if (x >= il && x <= ir) { x = ir; continue; }
      float nx = (x + 0.5f - cx) / rx, ny = dy;
      float f = sqrtf(nx * nx + ny * ny);
      float g = sqrtf(nx * nx / (rx * rx) + ny * ny / (ry * ry));   // |grad f|
      float d = (f - 1) / (g > 1e-4f ? g : 1e-4f);
      blendPixel(x, y, c, clampf(0.5f - d, 0, 1));
    }
  }
}

static inline void smoothCircle(float cx, float cy, float r, uint16_t c) { smoothEllipse(cx, cy, r, r, c); }

// Rotated anti-aliased ellipse (angle in radians).
static inline void smoothRotEllipse(float cx, float cy, float rx, float ry, float a, uint16_t c565) {
  if (rx < 0.5f || ry < 0.5f) return;
  RGB c = from565(c565);
  float ca = cosf(a), sa = sinf(a), R = (rx > ry ? rx : ry) + 1.5f;
  for (int y = (int)(cy - R); y <= (int)(cy + R); ++y)
    for (int x = (int)(cx - R); x <= (int)(cx + R); ++x) {
      float px = x + 0.5f - cx, py = y + 0.5f - cy;
      float lx = (px * ca + py * sa) / rx, ly = (-px * sa + py * ca) / ry;
      float f = sqrtf(lx * lx + ly * ly);
      if (f > 1.6f) continue;
      float g = sqrtf(lx * lx / (rx * rx) + ly * ly / (ry * ry));
      float d = (f - 1) / (g > 1e-4f ? g : 1e-4f);
      float cov = clampf(0.5f - d, 0, 1);
      if (cov >= 0.997f) canvas.drawPixel(x, y, c565);
      else blendPixel(x, y, c, cov);
    }
}

// Anti-aliased thick line with round ends; widths are full widths.
static inline void thickSeg(float x0, float y0, float x1, float y1, float w0, float w1, uint16_t c) {
  canvas.drawWedgeLine(x0, y0, x1, y1, w0 * 0.5f, w1 * 0.5f, c);
}

// Quadratic curve stroked smoothly.
static inline void strokeQuad(float x0, float y0, float cx, float cy, float x1, float y1, float w, uint16_t c, int steps = 8) {
  float px = x0, py = y0;
  for (int i = 1; i <= steps; ++i) {
    float t = (float)i / steps, u = 1 - t;
    float x = u * u * x0 + 2 * u * t * cx + t * t * x1;
    float y = u * u * y0 + 2 * u * t * cy + t * t * y1;
    canvas.drawWedgeLine(px, py, x, y, w * 0.5f, w * 0.5f, c);
    px = x; py = y;
  }
}

// Anti-aliased triangle: solid fill plus smooth edges.
static inline void smoothTriangle(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c) {
  canvas.fillTriangle(x0, y0, x1, y1, x2, y2, c);
  canvas.drawWedgeLine(x0, y0, x1, y1, 0.5f, 0.5f, c);
  canvas.drawWedgeLine(x1, y1, x2, y2, 0.5f, 0.5f, c);
  canvas.drawWedgeLine(x2, y2, x0, y0, 0.5f, 0.5f, c);
}

// Smooth arc stroke with round caps, angles in degrees (0 = 3 o'clock, clockwise).
static inline void smoothArc(float cx, float cy, float r, float a0, float a1, float w, uint16_t c) {
  float span = a1 - a0;
  int steps = (int)(fabsf(span) * r / 900) + 2;
  float px = cx + cosf(a0 * 0.0174533f) * r, py = cy + sinf(a0 * 0.0174533f) * r;
  for (int i = 1; i <= steps; ++i) {
    float a = (a0 + span * i / steps) * 0.0174533f;
    float x = cx + cosf(a) * r, y = cy + sinf(a) * r;
    canvas.drawWedgeLine(px, py, x, y, w * 0.5f, w * 0.5f, c);
    px = x; py = y;
  }
}

// Filled rotated ellipse kept for older call sites; now anti-aliased.
static inline void fillRotEllipse(float x, float y, float rx, float ry, float a, uint16_t c, int = 0) {
  smoothRotEllipse(x, y, rx, ry, a, c);
}

// Vertical gradient over a band of rows with per-row error diffusion, which
// turns 16-bit color banding into fine, invisible steps.
static inline void vGradientRows(int y0, int y1, RGB top, RGB bottom, bool dim = true) {
  int w = canvas.width();
  float er = 0, eg = 0, eb = 0;
  int h = y1 - y0;
  for (int y = y0; y < y1; ++y) {
    RGB c = mix(top, bottom, h > 1 ? (float)(y - y0) / (h - 1) : 0);
    if (dim) c = dimmed(c);
    float r = c.r + er, g = c.g + eg, b = c.b + eb;
    int r5 = (int)clampf(roundf(r * 31 / 255), 0, 31), g6 = (int)clampf(roundf(g * 63 / 255), 0, 63), b5 = (int)clampf(roundf(b * 31 / 255), 0, 31);
    er = r - r5 * 255.0f / 31; eg = g - g6 * 255.0f / 63; eb = b - b5 * 255.0f / 31;
    canvas.drawFastHLine(0, y, w, (uint16_t)((r5 << 11) | (g6 << 5) | b5));
  }
}
static inline void vGradient(RGB top, RGB bottom) { vGradientRows(0, canvas.height(), top, bottom); }
