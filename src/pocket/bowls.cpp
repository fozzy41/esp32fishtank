#include "bowls.h"
#include "../common/gfx.h"
#include "../rockpool/rockpool.h"

namespace bowls {

static const float T = 240, C = 120;   // design space
static float K = 1;                    // design -> canvas scale
static int cur = 0;
static float t = 0;    // time in 60 Hz ticks
static float st = 1;   // ticks elapsed this frame

static inline float frand(float a, float b) { return a + (b - a) * (float)(esp_random() & 0xFFFFFF) / 16777215.0f; }
static inline float X(float v) { return v * K; }

const char* name(int i) {
  static const char* names[COUNT] = {"Goldfish bowl", "Reef", "Jellyfish", "Deep sea", "Koi pond", "Betta", "Tide pool"};
  return names[(i % COUNT + COUNT) % COUNT];
}
int current() { return cur; }

// ------------------------------------------------------------ shared ----

struct Fish { float x, y, ty, s, d, v, ph; RGB c1, c2; bool hasC2; };
struct Bub { float x, y, r, s; };
struct Pellet { float x, y; int age; bool live; };

static Fish fish[4];
static int nFish = 0;
static Bub bub[12];
static int nBub = 0;
static Pellet food[12];

static Fish mk(float x, float y, float s, uint32_t c1, int32_t c2) {
  Fish f;
  f.x = x; f.y = y; f.ty = y; f.s = s;
  f.d = frand(0, 1) < 0.5f ? 1 : -1;
  f.v = 0.3f + frand(0, 0.4f);
  f.ph = frand(0, 6.28f);
  f.c1 = hex(c1);
  f.hasC2 = c2 >= 0;
  f.c2 = f.hasC2 ? hex((uint32_t)c2) : RGB{0, 0, 0};
  return f;
}

static void mkBub(int n) {
  nBub = n;
  for (int i = 0; i < n; ++i) bub[i] = {frand(50, 190), frand(0, T), 1.5f + frand(0, 2), 0.3f + frand(0, 0.4f)};
}

static Pellet* nearestFood(float x, float y) {
  Pellet* best = nullptr;
  float bd = 1e9f;
  for (auto& p : food) {
    if (!p.live) continue;
    float d = fabsf(p.x - x) + fabsf(p.y - y);
    if (d < bd) { bd = d; best = &p; }
  }
  return best;
}

static void swim(Fish& f, float lo, float hi) {
  Pellet* p = nearestFood(f.x, f.y);
  if (p) {
    f.ty = p->y;
    if (fabsf(p->x - f.x) > 2) f.d = p->x > f.x ? 1 : -1;
    f.x += f.v * 2.2f * f.d * st;
    f.y += (f.ty - f.y) * clampf(0.04f * st, 0, 1);
    if (fabsf(p->x - f.x) + fabsf(p->y - f.y) < f.s * 0.9f) p->live = false;
  } else {
    f.x += f.v * f.d * st;
    if (frand(0, 1) < 0.004f * st) f.ty = lo + frand(0, hi - lo);
    f.y += ((f.ty - f.y) * 0.01f + sinf(t * 0.08f + f.ph) * 0.3f) * st;
  }
  if (hypotf(f.x - C, f.y - C) > C - 16) f.d = f.x > C ? -1 : 1;
}

// Draw a fish in its own mirrored frame (design units).
static void fishDraw(const Fish& f, bool stripes) {
  float s = f.s, wag = sinf(t * 0.25f + f.ph) * 0.5f;
  auto px = [&](float lx) { return X(f.x + f.d * lx); };
  auto py = [&](float ly) { return X(f.y + ly); };
  uint16_t c1 = col(f.c1);
  smoothTriangle(px(-s * 0.8f), py(0), px(-s * 1.3f), py(-s * 0.5f + wag * s * 0.3f), px(-s * 1.3f), py(s * 0.5f + wag * s * 0.3f), c1);
  smoothEllipse(px(0), py(0), X(s), X(s * 0.55f), c1);
  if (f.hasC2) {
    uint16_t c2 = col(f.c2);
    if (stripes) {
      smoothEllipse(px(-s * 0.45f), py(0), X(s * 0.14f), X(s * 0.5f), c2);
      smoothEllipse(px(s * 0.15f), py(0), X(s * 0.14f), X(s * 0.5f), c2);
    } else {
      smoothEllipse(px(s * 0.15f), py(0), X(s * 0.18f), X(s * 0.5f), c2);
    }
  }
  smoothCircle(px(s * 0.6f), py(-s * 0.12f), X(s * 0.12f), col({255, 255, 255}));
  smoothCircle(px(s * 0.64f), py(-s * 0.12f), X(s * 0.06f), col(hex(0x0b1a22)));
}

static void weeds(int n, float base, float hue, float lum, float w) {
  for (int i = 0; i < n; ++i) {
    float px = 46 + i * (148.0f / (n > 1 ? n - 1 : 1)), h = 26 + (i * 23) % 26, sw = sinf(t * 0.05f + i) * 5;
    strokeQuad(X(px), X(base), X(px + sw * 0.5f), X(base - h / 2), X(px + sw), X(base - h), X(w), col(hsl(hue + i * 8, 45, lum)));
  }
}

static void bubbles(RGB c) {
  uint16_t cc = col(c);
  for (int i = 0; i < nBub; ++i) {
    Bub& o = bub[i];
    o.y -= o.s * st;
    if (o.y < -6) { o.y = T + 6; o.x = frand(50, 190); }
    smoothArc(X(o.x), X(o.y), X(o.r), 0, 360, max(1.2f, X(0.5f)), cc);
  }
}

static void bgG(uint32_t a, uint32_t b) { vGradient(hex(a), hex(b)); }
static RGB bgAt(uint32_t a, uint32_t b, float y) { return mix(hex(a), hex(b), y / T); }

static void drawFood(bool floating) {
  uint16_t c = col(hex(0xC08A4A));
  for (auto& p : food) {
    if (!p.live) continue;
    if (!floating) {
      if (p.y < T - 22) p.y += 0.35f * st;
      p.x += sinf(t * 0.05f + p.y) * 0.08f * st;
    } else {
      p.x += sinf(t * 0.02f + p.age * 0.01f) * 0.05f * st;
    }
    p.age += (int)(st + 0.5f);
    if (p.age > 900) p.live = false;
    smoothCircle(X(p.x), X(p.y), X(1.6f), c);
  }
}

// Bezier helpers for the betta's fins.
struct Pt { float x, y; };
static int bez(Pt* out, int n, Pt p0, Pt p1, Pt p2, Pt p3, int steps) {
  for (int i = 1; i <= steps; ++i) {
    float u = (float)i / steps, v = 1 - u;
    out[n++] = {v * v * v * p0.x + 3 * v * v * u * p1.x + 3 * v * u * u * p2.x + u * u * u * p3.x,
                v * v * v * p0.y + 3 * v * v * u * p1.y + 3 * v * u * u * p2.y + u * u * u * p3.y};
  }
  return n;
}
static void fillPoly(const Pt* p, int n, uint16_t c) {
  float cx = 0, cy = 0;
  for (int i = 0; i < n; ++i) { cx += p[i].x; cy += p[i].y; }
  cx /= n; cy /= n;
  for (int i = 0; i < n; ++i) {
    const Pt& a = p[i];
    const Pt& b = p[(i + 1) % n];
    smoothTriangle(cx, cy, a.x, a.y, b.x, b.y, c);
  }
}

// ---------------------------------------------------------- jellies ----
struct Jelly { float x, y, r, v, ph; RGB c; };
static Jelly jel[4];

// ---------------------------------------------------------- deep sea ---
struct Snow { float x, y, v; };
static Snow snow[40];

// -------------------------------------------------------------- koi ----
struct Koi { float x, y, a, v, ph; RGB c0, c1; };
static Koi koi[3];

// ------------------------------------------------------------ seeding --

void select(int i) {
  cur = (i % COUNT + COUNT) % COUNT;
  K = canvas.width() / T;
  for (auto& p : food) p.live = false;
  nFish = 0;
  nBub = 0;
  switch (cur) {
    case 0:
      fish[nFish++] = mk(100, 120, 13, 0xF28C28, 0xFFC46B);
      fish[nFish++] = mk(150, 150, 8, 0xF5A623, -1);
      mkBub(6);
      break;
    case 1:
      fish[nFish++] = mk(90, 110, 10, 0xFF7A1A, 0xFFFFFF);
      fish[nFish++] = mk(160, 150, 10, 0x2E6BFF, 0xFFD400);
      fish[nFish++] = mk(120, 80, 6, 0xF8E71C, -1);
      mkBub(5);
      break;
    case 2:
      for (int k = 0; k < 4; ++k)
        jel[k] = {frand(50, 190), frand(0, T), 10 + frand(0, 10), 0.2f + frand(0, 0.25f), frand(0, 6.28f),
                  (k % 2) ? RGB{255, 120, 200} : RGB{120, 230, 255}};
      mkBub(10);
      break;
    case 3:
      for (auto& p : snow) p = {frand(0, T), frand(0, T), 0.1f + frand(0, 0.2f)};
      fish[nFish] = mk(110, 130, 18, 0x16242E, -1);
      fish[nFish].d = 1; fish[nFish].v = 0.18f; fish[nFish].ph = 0;
      ++nFish;
      break;
    case 4: {
      static const uint32_t kc[3][2] = {{0xF7F3EA, 0xF26B1D}, {0xF2A541, 0xF7F3EA}, {0xF7F3EA, 0x1E1E1E}};
      for (int k = 0; k < 3; ++k)
        koi[k] = {70.0f + k * 50, 80.0f + k * 40, frand(0, 6.28f), 0.35f + frand(0, 0.2f), frand(0, 6.28f), hex(kc[k][0]), hex(kc[k][1])};
      break;
    }
    case 5:
      fish[nFish] = mk(120, 120, 14, 0xC0294F, -1);
      fish[nFish].v = 0.25f;
      ++nFish;
      mkBub(5);
      break;
    case 6:
      rockpool::begin();
      break;
  }
}

void feed(float x, float y) {
  if (cur == 6) { rockpool::feed(x); return; }
  float dx = x / K, dy = y / K;
  bool koiPond = cur == 4;
  for (int n = 0; n < 3; ++n)
    for (auto& p : food)
      if (!p.live) {
        p.x = clampf(dx + frand(-8, 8), 40, 200);
        p.y = koiPond ? clampf(dy + frand(-8, 8), 40, 200) : 30 + frand(0, 10);
        p.age = 0;
        p.live = true;
        break;
      }
}

void tick(float dt) {
  st = clampf(dt * 60, 0, 4);
  t += st;
  if (cur == 6) rockpool::step(dt);
}

// ---------------------------------------------------------- drawing ----

static void drawGold() {
  bgG(0xCFEFFF, 0x2F8FD0);
  smoothEllipse(X(C), X(T + 12), X(135), X(38), col(hex(0xA3845F)));
  static const uint32_t stones[4] = {0xE8574C, 0xF2B35C, 0x5DD3C0, 0xF4F0E6};
  for (int i = 0; i < 16; ++i) smoothCircle(X(30 + i * 12), X(T - 8 + sinf(i * 3) * 4), X(3), col(hex(stones[i % 4])));
  weeds(3, T - 8, 125, 35, 4);
  drawFood(false);
  for (int i = 0; i < nFish; ++i) { swim(fish[i], 60, 180); fishDraw(fish[i], false); }
  bubbles(mix(bgAt(0xCFEFFF, 0x2F8FD0, 120), {220, 245, 255}, 0.6f));
}

static void drawReef() {
  bgG(0x1287C4, 0x031E33);
  smoothEllipse(X(C), X(T + 30), X(150), X(60), col(hex(0x2D3F4A)));
  static const float cx[3] = {60, 120, 180};
  static const uint32_t cc[3] = {0xFF5E8A, 0xFF9A3C, 0xB06BFF};
  static const float off[4] = {-18, -6, 8, 20};
  for (int i = 0; i < 3; ++i) {
    float sw = sinf(t * 0.04f + i) * 2;
    for (int j = 0; j < 4; ++j)
      strokeQuad(X(cx[i]), X(T - 14), X(cx[i] + off[j] * 0.4f), X(T - 40), X(cx[i] + off[j] + sw), X(T - 56 - (j % 2) * 14), X(5), col(hex(cc[i])));
  }
  uint16_t ray = col(mix(hex(0x2D3F4A), {255, 160, 200}, 0.55f));
  for (int i = 0; i < 9; ++i) {
    float a = 3.14f + i * 0.39f;
    thickSeg(X(C), X(T - 10), X(C + cosf(a) * 34), X(T - 10 + sinf(a) * 34), X(1.5f), X(1.5f), ray);
  }
  drawFood(false);
  for (int i = 0; i < nFish; ++i) { swim(fish[i], 50, 170); fishDraw(fish[i], i == 0); }
  bubbles(mix(bgAt(0x1287C4, 0x031E33, 120), {220, 245, 255}, 0.6f));
}

static void drawJelly() {
  bgG(0x2A0E52, 0x06021A);
  bubbles(mix(bgAt(0x2A0E52, 0x06021A, 120), {200, 180, 255}, 0.25f));
  drawFood(false);
  for (auto& j : jel) {
    j.y -= j.v * st;
    j.x += sinf(t * 0.02f + j.ph) * 0.3f * st;
    if (j.y < -30) { j.y = T + 30; j.x = frand(50, 190); }
    float p = 1 + sinf(t * 0.1f + j.ph) * 0.12f, r = j.r * p;
    RGB bg = bgAt(0x2A0E52, 0x06021A, clampf(j.y, 0, T));
    uint16_t tc = col(mix(bg, j.c, 0.55f));
    for (int k = 0; k < 5; ++k) {
      float ox = (k - 2) * r * 0.35f, px = j.x + ox, py = j.y;
      for (int s = 1; s <= 5; ++s) {
        float nx = j.x + ox + sinf(t * 0.12f + k + s * 0.8f) * 3, ny = j.y + s * r * 0.5f;
        thickSeg(X(px), X(py), X(nx), X(ny), X(1.5f), X(1.5f), tc);
        px = nx; py = ny;
      }
    }
    // Bell: radial gradient approximated by nested half-ellipses.
    const int steps = 7;
    for (int s = 0; s < steps; ++s) {
      float q = 1 - (float)s / steps;                 // 1 = rim
      float alpha = 0.9f - 0.75f * q;
      int rx = (int)X(r * q), ry = (int)X(r * 0.75f * q);
      if (rx < 1) break;
      smoothEllipse(X(j.x), X(j.y), rx, ry, col(mix(bg, j.c, alpha)), X(j.y));
    }
  }
}

static void drawDeep() {
  bgG(0x061119, 0x000000);
  for (auto& p : snow) {
    p.y += p.v * st;
    if (p.y > T) p.y = -2;
    canvas.fillRect(X(p.x), X(p.y), max(1.0f, X(1.2f)), max(1.0f, X(1.2f)), col(mix(bgAt(0x061119, 0, p.y), {200, 220, 230}, 0.5f)));
  }
  drawFood(false);
  Fish& a = fish[0];
  swim(a, 80, 170);
  float s = a.s;
  auto px = [&](float lx) { return X(a.x + a.d * lx); };
  auto py = [&](float ly) { return X(a.y + ly); };
  float lx = s * 0.9f, ly = -s * 1.1f + sinf(t * 0.07f) * 3;
  RGB bg = bgAt(0x061119, 0, a.y);
  for (int k = 10; k >= 1; --k) {                     // lure glow
    float q = k / 10.0f, alpha = q < 0.25f ? lerpf(0.9f, 0.35f, q / 0.25f) : lerpf(0.35f, 0, (q - 0.25f) / 0.75f);
    RGB gc = q < 0.25f ? RGB{180, 255, 240} : RGB{120, 230, 210};
    smoothCircle(px(lx), py(ly), X(s * 1.6f * q), col(mix(bg, gc, alpha)));
  }
  strokeQuad(px(s * 0.3f), py(-s * 0.5f), px(s * 0.2f), py(-s * 1.3f), px(lx), py(ly), max(1.0f, X(1.5f)), col(hex(0x8FBFB8)));
  float wag = sinf(t * 0.2f) * 0.5f;
  uint16_t body = col(a.c1);
  smoothTriangle(px(-s * 0.9f), py(0), px(-s * 1.4f), py(-s * 0.5f + wag * s * 0.3f), px(-s * 1.4f), py(s * 0.5f + wag * s * 0.3f), body);
  smoothEllipse(px(0), py(0), X(s), X(s * 0.7f), body);
  uint16_t tooth = col(hex(0xE8F7F5));
  for (int k = 0; k < 4; ++k)
    smoothTriangle(px(s * 0.35f + k * s * 0.16f), py(s * 0.15f), px(s * 0.42f + k * s * 0.16f), py(s * 0.5f), px(s * 0.49f + k * s * 0.16f), py(s * 0.15f), tooth);
  smoothCircle(px(s * 0.45f), py(-s * 0.3f), X(s * 0.1f), col(hex(0xB8FFF0)));
}

static void drawKoi() {
  bgG(0x3E8A5B, 0x153D2A);
  static const int rp[3] = {0, 60, 120};
  for (int i = 0; i < 3; ++i) {
    float rr = fmodf(t + rp[i], 180);
    float cy = 60 + i * 50;
    canvas.drawCircle(X(80 + i * 40), X(cy), X(rr * 0.5f), col(mix(bgAt(0x3E8A5B, 0x153D2A, cy), {220, 255, 235}, 0.18f)));
  }
  static const float pads[3][3] = {{48, 52, 20}, {190, 70, 16}, {70, 190, 18}};
  for (int i = 0; i < 3; ++i) {
    // Lily pad: a disc with a wedge-shaped notch cut back to the water color.
    float px = X(pads[i][0]), py = X(pads[i][1]), pr = X(pads[i][2]);
    smoothCircle(px, py, pr, col(hex(i ? 0x3DAA4D : 0x2F9144)));
    float a0 = 0.6f + i - 0.35f, a1 = 0.6f + i + 0.35f;
    uint16_t water = col(bgAt(0x3E8A5B, 0x153D2A, pads[i][1]));
    smoothTriangle(px, py, px + cosf(a0) * pr * 1.2f, py + sinf(a0) * pr * 1.2f, px + cosf(a1) * pr * 1.2f, py + sinf(a1) * pr * 1.2f, water);
    if (i == 1) smoothCircle(X(pads[i][0] + 6), X(pads[i][1] - 6), X(4), col(hex(0xFFB6D1)));
  }
  drawFood(true);
  for (auto& k : koi) {
    Pellet* p = nearestFood(k.x, k.y);
    float speed = k.v;
    k.a += sinf(t * 0.02f + k.ph) * 0.03f * st;
    float dx = k.x - C, dy = k.y - C;
    auto turnTo = [&](float ta, float rate) {
      float d = fmodf(ta - k.a + 3.14159f, 6.28318f);
      if (d < 0) d += 6.28318f;
      k.a += (d - 3.14159f) * clampf(rate * st, 0, 1);
    };
    if (p) {
      turnTo(atan2f(p->y - k.y, p->x - k.x), 0.1f);
      speed *= 1.8f;
      if (fabsf(p->x - k.x) + fabsf(p->y - k.y) < 8) p->live = false;
    }
    if (hypotf(dx, dy) > C - 22) turnTo(atan2f(-dy, -dx), 0.08f);
    k.x += cosf(k.a) * speed * st;
    k.y += sinf(k.a) * speed * st;
    float ca = cosf(k.a), sa = sinf(k.a);
    auto wx = [&](float lx, float ly) { return X(k.x + lx * ca - ly * sa); };
    auto wy = [&](float lx, float ly) { return X(k.y + lx * sa + ly * ca); };
    float wag = sinf(t * 0.2f + k.ph) * 3;
    uint16_t c0 = col(k.c0), c1 = col(k.c1);
    smoothTriangle(wx(-10, 0), wy(-10, 0), wx(-19, -5 + wag), wy(-19, -5 + wag), wx(-19, 5 + wag), wy(-19, 5 + wag), c0);
    fillRotEllipse(wx(0, 0), wy(0, 0), X(13), X(5.5f), k.a, c0);
    fillRotEllipse(wx(4, -1), wy(4, -1), X(4), X(3), k.a, c1, 12);
    fillRotEllipse(wx(-5, 1.5f), wy(-5, 1.5f), X(3.5f), X(2.5f), k.a, c1, 12);
    uint16_t eye = col(hex(0x111111));
    smoothCircle(wx(9, -2.2f), wy(9, -2.2f), max(1.0f, X(0.9f)), eye);
    smoothCircle(wx(9, 2.2f), wy(9, 2.2f), max(1.0f, X(0.9f)), eye);
  }
}

static void drawBetta() {
  bgG(0x0E2140, 0x020814);
  weeds(4, T, 140, 26, 4);
  drawFood(false);
  Fish& f = fish[0];
  swim(f, 70, 170);
  float s = f.s, w = sinf(t * 0.12f + f.ph) * s * 0.5f;
  auto P = [&](float lx, float ly) { return Pt{X(f.x + f.d * lx), X(f.y + ly)}; };
  RGB bg = bgAt(0x0E2140, 0x020814, f.y);
  uint16_t fin = col(mix(bg, {226, 60, 110}, 0.78f));
  Pt pts[40];
  int n = 0;
  pts[n++] = P(-s * 0.7f, 0);
  n = bez(pts, n, P(-s * 0.7f, 0), P(-s * 1.4f, -s * 1.5f + w), P(-s * 2.6f, -s * 0.8f + w), P(-s * 2.3f, s * 0.1f), 10);
  n = bez(pts, n, P(-s * 2.3f, s * 0.1f), P(-s * 2.6f, s * 1 + w * 0.5f), P(-s * 1.4f, s * 1.4f - w), P(-s * 0.7f, s * 0.1f), 10);
  fillPoly(pts, n, fin);
  n = 0;
  pts[n++] = P(-s * 0.6f, -s * 0.4f);
  n = bez(pts, n, P(-s * 0.6f, -s * 0.4f), P(-s * 0.3f, -s * 1.4f + w * 0.4f), P(s * 0.5f, -s * 1.2f), P(s * 0.5f, -s * 0.4f), 10);
  fillPoly(pts, n, fin);
  n = 0;
  pts[n++] = P(-s * 0.6f, s * 0.4f);
  n = bez(pts, n, P(-s * 0.6f, s * 0.4f), P(-s * 0.4f, s * 1.3f - w * 0.4f), P(s * 0.3f, s * 1.1f), P(s * 0.4f, s * 0.4f), 10);
  fillPoly(pts, n, fin);
  // Body: red-to-blue gradient from tail to head, one column at a time.
  int x0 = (int)X(f.x - s), x1 = (int)X(f.x + s);
  for (int x = x0; x <= x1; ++x) {
    float lx = (x / K - f.x) * f.d;                   // local x, +head
    float q = lx / s;
    if (q < -1 || q > 1) continue;
    float hh = X(s * 0.5f) * sqrtf(1 - q * q);
    canvas.drawFastVLine(x, X(f.y) - hh, hh * 2 + 1, col(mix(hex(0xC0294F), hex(0x3A5BD9), (q + 1) / 2)));
  }
  smoothCircle(P(s * 0.62f, -s * 0.1f).x, P(s * 0.62f, -s * 0.1f).y, X(s * 0.1f), col({255, 255, 255}));
  smoothCircle(P(s * 0.66f, -s * 0.1f).x, P(s * 0.66f, -s * 0.1f).y, X(s * 0.05f), col(hex(0x0b1a22)));
  bubbles(mix(bgAt(0x0E2140, 0x020814, 120), {220, 245, 255}, 0.6f));
}

void draw() {
  switch (cur) {
    case 0: drawGold(); break;
    case 1: drawReef(); break;
    case 2: drawJelly(); break;
    case 3: drawDeep(); break;
    case 4: drawKoi(); break;
    case 5: drawBetta(); break;
    case 6: rockpool::render(); break;
  }
}

}  // namespace bowls
