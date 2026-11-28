#pragma once
// Small drawing helpers shared by the bowls and the face.
#include <M5Unified.h>
#include <math.h>

extern M5Canvas canvas;

struct RGB { uint8_t r, g, b; };

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline RGB mix(RGB a, RGB b, float t) {
  t = clampf(t, 0, 1);
  return {(uint8_t)lerpf(a.r, b.r, t), (uint8_t)lerpf(a.g, b.g, t), (uint8_t)lerpf(a.b, b.b, t)};
}
static inline RGB hex(uint32_t v) { return {(uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; }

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

// Global dimming: the bowls draw at half brightness behind the data face.
extern float gDim;
static inline uint16_t col(RGB c) {
  return lgfx::color565((uint8_t)(c.r * gDim), (uint8_t)(c.g * gDim), (uint8_t)(c.b * gDim));
}
static inline uint16_t colRaw(RGB c) { return lgfx::color565(c.r, c.g, c.b); }

// Thick segment with tapered width.
static inline void thickSeg(float x0, float y0, float x1, float y1, float w0, float w1, uint16_t c) {
  float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
  if (len < 0.01f) return;
  float nx = -dy / len * 0.5f, ny = dx / len * 0.5f;
  canvas.fillTriangle(x0 + nx * w0, y0 + ny * w0, x0 - nx * w0, y0 - ny * w0, x1 + nx * w1, y1 + ny * w1, c);
  canvas.fillTriangle(x0 - nx * w0, y0 - ny * w0, x1 + nx * w1, y1 + ny * w1, x1 - nx * w1, y1 - ny * w1, c);
}

// Quadratic curve stroked with round joins (like canvas lineCap=round).
static inline void strokeQuad(float x0, float y0, float cx, float cy, float x1, float y1, float w, uint16_t c, int steps = 8) {
  float px = x0, py = y0;
  for (int i = 1; i <= steps; ++i) {
    float t = (float)i / steps, u = 1 - t;
    float x = u * u * x0 + 2 * u * t * cx + t * t * x1;
    float y = u * u * y0 + 2 * u * t * cy + t * t * y1;
    thickSeg(px, py, x, y, w, w, c);
    canvas.fillCircle(x, y, w * 0.5f, c);
    px = x; py = y;
  }
  canvas.fillCircle(x0, y0, w * 0.5f, c);
}

// Filled ellipse rotated by angle a (radians), as a triangle fan.
static inline void fillRotEllipse(float x, float y, float rx, float ry, float a, uint16_t c, int seg = 18) {
  float ca = cosf(a), sa = sinf(a);
  float px = x + rx * ca, py = y + rx * sa;
  for (int i = 1; i <= seg; ++i) {
    float th = i * 6.2831853f / seg;
    float ex = cosf(th) * rx, ey = sinf(th) * ry;
    float nx = x + ex * ca - ey * sa, ny = y + ex * sa + ey * ca;
    canvas.fillTriangle(x, y, px, py, nx, ny, c);
    px = nx; py = ny;
  }
}

// Vertical gradient over the whole canvas.
static inline void vGradient(RGB top, RGB bottom) {
  int h = canvas.height(), w = canvas.width();
  for (int y = 0; y < h; ++y) canvas.drawFastHLine(0, y, w, col(mix(top, bottom, (float)y / (h - 1))));
}
