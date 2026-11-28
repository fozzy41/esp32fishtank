// Tide Pool — an animated rock pool for M5Stack displays.
//
// The water level rises and falls with a tide cycle. At low tide the rocks
// come out of the water, anemones close up and the fish crowd into the deep
// part of the pool. Tap the screen (or press the main button) to drop food.
// Long-press to show or hide the tide gauge.

#include <M5Unified.h>
#include <math.h>
#include "config.h"
#include "../common/ota.h"

#ifndef TP_OTA_ROLE
#define TP_OTA_ROLE "rockpool"
#endif

// ------------------------------------------------------------ helpers ----

static M5Canvas canvas(&M5.Display);

static int W = 0, H = 0;       // canvas size
static float S = 1.0f;         // size unit: 1.0 on a 135 px tall canvas
static float zoom = 1.0f;      // canvas -> display scale
static bool roundPanel = false;

static uint32_t rngState = TP_SEED;
static inline uint32_t rnd() {
  rngState ^= rngState << 13;
  rngState ^= rngState >> 17;
  rngState ^= rngState << 5;
  return rngState;
}
static inline float frand(float a, float b) { return a + (b - a) * (rnd() & 0xFFFFFF) / 16777215.0f; }
static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

struct RGB { uint8_t r, g, b; };
static inline RGB mix(RGB a, RGB b, float t) {
  t = clampf(t, 0, 1);
  return { (uint8_t)lerpf(a.r, b.r, t), (uint8_t)lerpf(a.g, b.g, t), (uint8_t)lerpf(a.b, b.b, t) };
}
static inline uint16_t c565(RGB c) { return lgfx::color565(c.r, c.g, c.b); }
static inline uint16_t c565(uint8_t r, uint8_t g, uint8_t b) { return lgfx::color565(r, g, b); }

// Filled quad segment with tapered width, for kelp and tentacles.
static void thickSeg(float x0, float y0, float x1, float y1, float w0, float w1, uint16_t col) {
  float dx = x1 - x0, dy = y1 - y0;
  float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.01f) return;
  float nx = -dy / len, ny = dx / len;
  float ax = x0 + nx * w0 * 0.5f, ay = y0 + ny * w0 * 0.5f;
  float bx = x0 - nx * w0 * 0.5f, by = y0 - ny * w0 * 0.5f;
  float cx = x1 + nx * w1 * 0.5f, cy = y1 + ny * w1 * 0.5f;
  float ex = x1 - nx * w1 * 0.5f, ey = y1 - ny * w1 * 0.5f;
  canvas.fillTriangle(ax, ay, bx, by, cx, cy, col);
  canvas.fillTriangle(bx, by, cx, cy, ex, ey, col);
}

// ------------------------------------------------------------ palette ----

static const RGB SKY_TOP   = {120, 180, 235};
static const RGB SKY_LOW   = {200, 225, 245};
static const RGB WATER_TOP = { 60, 170, 190};
static const RGB WATER_DEEP= {  8,  50,  90};
static const RGB SAND      = {205, 180, 130};
static const RGB SAND_DARK = {160, 135,  95};
static const RGB ROCK      = { 85,  80,  85};
static const RGB ROCK_LIT  = {125, 118, 120};

// --------------------------------------------------------------- world ----

static float t = 0;            // seconds since boot
static float tide = 1;         // 1 = high tide, 0 = low tide
static float surfaceY = 0;     // mean water surface
static int16_t* sandY = nullptr;

static inline float waveAt(float x) {
  return surfaceY + sinf(x * 0.08f / S + t * 2.0f) * 1.3f * S + sinf(x * 0.031f / S - t * 1.3f) * 0.9f * S;
}
static inline bool underwater(float x, float y) { return y > waveAt(x) + 1; }
static inline float floorAt(float x) { return sandY[(int)clampf(x, 0, W - 1)]; }

struct Rock { float x, y, rx, ry; RGB c; };
static const int MAX_ROCKS = 14;
static Rock rocks[MAX_ROCKS];
static int nRocks = 0;

struct Kelp { float x, len, phase, width, side; RGB c; };
static const int MAX_KELP = 10;
static Kelp kelp[MAX_KELP];
static int nKelp = 0;

struct Anemone { float x, y, size, phase, open; RGB c, tip; };   // y = base
static const int MAX_ANEM = 6;
static Anemone anem[MAX_ANEM];
static int nAnem = 0;

struct Star { float x, y, r, a, va; RGB c; };
static const int MAX_STARS = 3;
static Star stars[MAX_STARS];
static int nStars = 0;

struct Fish { float x, y, vx, vy, size, wag, wx, wy, wanderT; RGB c, fin; };
static const int MAX_FISH = 14;
static Fish fish[MAX_FISH];
static int nFish = 0;

struct Bubble { float x, y, r, phase; bool live; };
static const int MAX_BUBBLES = 40;
static Bubble bubbles[MAX_BUBBLES];

struct Food { float x, y, life; bool live; };
static const int MAX_FOOD = 24;
static Food food[MAX_FOOD];

struct Crab { float x, dir, speed, pause, legT; } crab;

struct Speck { int16_t x, y; uint16_t c; };
static const int MAX_SPECK = 400;
static Speck specks[MAX_SPECK];
static int nSpeck = 0;

static bool showHud = TP_SHOW_HUD;

// --------------------------------------------------------------- setup ----

static void buildWorld() {
  rngState = TP_SEED;

  // Sand floor: gentle hills, deeper in the middle of the pool.
  sandY = (int16_t*)malloc(sizeof(int16_t) * W);
  for (int x = 0; x < W; ++x) {
    float u = (float)x / W;
    float bowl = 0.06f * cosf(u * 2 * PI);            // edges higher than middle
    float hill = 0.015f * sinf(x * 0.05f / S) + 0.01f * sinf(x * 0.13f / S + 1.7f);
    sandY[x] = (int16_t)(H * (0.86f + hill) - H * bowl * 0.5f + H * 0.03f);
  }

  // Rocks: big walls at each side, smaller boulders on the floor.
  nRocks = 0;
  auto addRock = [](float x, float y, float rx, float ry) {
    if (nRocks >= MAX_ROCKS) return;
    RGB c = mix(ROCK, ROCK_LIT, frand(0, 0.35f));
    c = mix(c, RGB{95, 85, 70}, frand(0, 0.5f));
    rocks[nRocks++] = {x, y, rx, ry, c};
  };
  addRock(W * 0.02f, H * 0.78f, W * 0.13f, H * 0.42f);
  addRock(W * 0.98f, H * 0.80f, W * 0.12f, H * 0.38f);
  addRock(W * 0.12f, H * 0.95f, W * 0.10f, H * 0.16f);
  addRock(W * 0.88f, H * 0.96f, W * 0.11f, H * 0.15f);
  int boulders = 4 + (W > 300 ? 3 : 0);
  for (int i = 0; i < boulders; ++i) {
    float x = frand(0.2f, 0.8f) * W;
    float r = frand(5, 11) * S;
    addRock(x, floorAt(x) + r * 0.35f, r * frand(1.1f, 1.6f), r);
  }

  // Kelp.
  nKelp = W > 300 ? MAX_KELP : 6;
  for (int i = 0; i < nKelp; ++i) {
    float x = W * (0.15f + 0.7f * (i + frand(0.1f, 0.9f)) / nKelp);
    RGB c = mix(RGB{40, 120, 50}, RGB{110, 140, 40}, frand(0, 1));
    kelp[i] = {x, H * frand(0.35f, 0.62f), frand(0, 6.28f), frand(2.2f, 3.6f) * S, (i & 1) ? 1.0f : -1.0f, c};
  }

  // Anemones.
  static const RGB anemC[] = {{220, 70, 110}, {240, 140, 60}, {150, 90, 200}, {60, 190, 160}, {230, 200, 80}};
  // Two live high up on the side rocks and close when the tide drops; the
  // rest sit on the pool floor.
  int nFloor = W > 300 ? MAX_ANEM - 2 : 3;
  nAnem = 0;
  for (int i = 0; i < nFloor; ++i) {
    float x = W * (0.12f + 0.76f * (i + frand(0.2f, 0.8f)) / nFloor);
    RGB c = anemC[(i * 2 + 1) % 5];
    anem[nAnem++] = {x, floorAt(x) + 1, frand(7, 11) * S, frand(0, 6.28f), 1.0f, c, mix(c, RGB{255, 255, 255}, 0.5f)};
  }
  for (int k = 0; k < 2; ++k) {
    const Rock& r = rocks[k];                       // the two side walls
    float u = k == 0 ? 0.55f : -0.6f;               // fraction of rx toward the pool
    float x = r.x + r.rx * u;
    float y = r.y - r.ry * sqrtf(1 - u * u) + 2 * S;
    RGB c = anemC[k * 2];
    anem[nAnem++] = {x, y, frand(6, 8) * S, frand(0, 6.28f), 1.0f, c, mix(c, RGB{255, 255, 255}, 0.5f)};
  }

  // Starfish on the sand.
  static const RGB starC[] = {{235, 110, 50}, {200, 60, 90}, {240, 170, 60}};
  nStars = MAX_STARS;
  for (int i = 0; i < nStars; ++i) {
    float x = frand(0.15f, 0.85f) * W;
    stars[i] = {x, floorAt(x) + frand(2, 6) * S, frand(4, 6.5f) * S, frand(0, 6.28f), frand(-0.05f, 0.05f), starC[i % 3]};
  }

  // Fish.
  static const RGB fishC[][2] = {
    {{250, 150, 40}, {255, 255, 255}},  // orange with white fins
    {{60, 120, 230}, {250, 220, 60}},   // blue with yellow fins
    {{240, 220, 60}, {40, 40, 60}},     // yellow with dark fins
    {{200, 200, 215}, {120, 140, 170}}, // silver
    {{230, 80, 90}, {250, 200, 200}},   // red
  };
  nFish = W > 300 ? MAX_FISH : 7;
  for (int i = 0; i < nFish; ++i) {
    int k = i % 5;
    Fish& f = fish[i];
    f.x = frand(0.2f, 0.8f) * W;
    f.y = H * frand(0.55f, 0.8f);
    f.vx = frand(-1, 1) * 10 * S;
    f.vy = 0;
    f.size = frand(3.0f, 5.0f) * S;
    f.wag = frand(0, 6.28f);
    f.wx = f.x; f.wy = f.y; f.wanderT = 0;
    f.c = fishC[k][0]; f.fin = fishC[k][1];
  }

  // Sand specks (static texture).
  nSpeck = min(MAX_SPECK, W * 3 / 2);
  for (int i = 0; i < nSpeck; ++i) {
    int x = rnd() % W;
    int y = sandY[x] + 1 + rnd() % max(1, H - sandY[x]);
    RGB c = (rnd() & 1) ? SAND_DARK : mix(SAND, RGB{255, 245, 220}, 0.5f);
    specks[i] = {(int16_t)x, (int16_t)y, c565(c)};
  }

  crab = {W * 0.4f, 1, 6 * S, 0, 0};
  for (auto& b : bubbles) b.live = false;
  for (auto& f : food) f.live = false;
  rngState = esp_random() | 1;   // layout fixed, behaviour varies per boot
}

// -------------------------------------------------------------- update ----

static void spawnBubble(float x, float y, float r) {
  for (auto& b : bubbles) if (!b.live) { b = {x, y, r, frand(0, 6.28f), true}; return; }
}

static void dropFood(float x) {
  x = clampf(x, W * 0.05f, W * 0.95f);
  for (int n = 0; n < 3; ++n)
    for (auto& f : food)
      if (!f.live) { f = {x + frand(-4, 4) * S, waveAt(x) + 1, 12, true}; break; }
}

static void update(float dt) {
  t += dt;
  tide = 0.5f + 0.5f * cosf(t * 2 * PI / TP_TIDE_PERIOD_S);
  surfaceY = H * lerpf(0.64f, 0.10f, tide);

  // Kelp, anemones respond to being out of the water.
  for (int i = 0; i < nAnem; ++i) {
    Anemone& a = anem[i];
    float topY = a.y - a.size * 0.9f;
    float target = underwater(a.x, topY - a.size) ? 1.0f : 0.0f;
    a.open += (target - a.open) * clampf(dt * 1.5f, 0, 1);
    if (a.open > 0.7f && (rnd() % 1000) < 6) spawnBubble(a.x, topY - a.size, frand(0.8f, 1.6f) * S);
  }

  // Random bubbles from the floor.
  if ((rnd() % 1000) < 25) {
    float x = frand(0.1f, 0.9f) * W;
    if (underwater(x, floorAt(x) - 4)) spawnBubble(x, floorAt(x) - 2, frand(0.7f, 1.8f) * S);
  }
  for (auto& b : bubbles) {
    if (!b.live) continue;
    b.y -= (10 + b.r * 6) * S * dt * 0.6f;
    b.x += sinf(t * 3 + b.phase) * 4 * S * dt;
    if (b.y < waveAt(b.x) + b.r) b.live = false;
  }

  // Food sinks then fades.
  for (auto& f : food) {
    if (!f.live) continue;
    float fl = floorAt(f.x) - 1;
    if (f.y < fl) f.y += 9 * S * dt; else { f.y = fl; f.life -= dt; }
    f.x += sinf(t * 2 + f.y * 0.1f) * 1.5f * S * dt;
    if (f.life <= 0) f.live = false;
  }

  // Fish: wander, chase food, stay in the water.
  for (int i = 0; i < nFish; ++i) {
    Fish& f = fish[i];
    float top = waveAt(f.x) + f.size * 2.0f;
    float bot = floorAt(f.x) - f.size * 1.5f;
    if (top > bot) top = bot;

    float tx = f.wx, ty = f.wy, best = 1e9f;
    Food* target = nullptr;
    for (auto& fd : food) {
      if (!fd.live || !underwater(fd.x, fd.y)) continue;
      float d = fabsf(fd.x - f.x) + fabsf(fd.y - f.y);
      if (d < best) { best = d; target = &fd; }
    }
    if (target) { tx = target->x; ty = target->y; }
    else {
      f.wanderT -= dt;
      if (f.wanderT <= 0 || fabsf(f.wx - f.x) + fabsf(f.wy - f.y) < 4 * S) {
        f.wx = frand(0.08f, 0.92f) * W;
        f.wy = frand(top, bot);
        f.wanderT = frand(3, 9);
      }
      ty = clampf(ty, top, bot);
    }

    float dx = tx - f.x, dy = ty - f.y;
    float d = sqrtf(dx * dx + dy * dy) + 0.001f;
    float speed = (target ? 28 : 11) * S;
    float steer = target ? 3.0f : 1.2f;
    f.vx += (dx / d * speed - f.vx) * clampf(steer * dt, 0, 1);
    f.vy += (dy / d * speed * 0.6f - f.vy) * clampf(steer * dt, 0, 1);

    // Separation: avoid stacking.
    for (int j = 0; j < nFish; ++j) {
      if (j == i) continue;
      float ox = f.x - fish[j].x, oy = f.y - fish[j].y;
      float od = ox * ox + oy * oy, r = (f.size + fish[j].size) * 1.4f;
      if (od < r * r && od > 0.01f) { f.vx += ox * dt * 2; f.vy += oy * dt * 2; }
    }

    f.x += f.vx * dt;
    f.y += f.vy * dt;
    f.x = clampf(f.x, f.size * 2, W - f.size * 2);
    if (f.y < top) { f.y = lerpf(f.y, top, clampf(dt * 4, 0, 1)); f.vy = fabsf(f.vy) * 0.5f; }
    if (f.y > bot) { f.y = bot; f.vy = -fabsf(f.vy) * 0.5f; }
    f.wag += dt * (6 + fabsf(f.vx) / S * 0.4f);

    if (target && best < f.size * 1.5f) target->live = false;   // munch
  }

  // Starfish creep.
  for (int i = 0; i < nStars; ++i) {
    Star& s = stars[i];
    s.a += s.va * dt;
    s.x += sinf(t * 0.05f + i * 2) * 0.4f * S * dt;
    s.x = clampf(s.x, W * 0.1f, W * 0.9f);
  }

  // Hermit crab: walks, pauses, turns around.
  if (crab.pause > 0) crab.pause -= dt;
  else {
    crab.x += crab.dir * crab.speed * dt;
    crab.legT += dt * 10;
    if (crab.x < W * 0.18f) { crab.x = W * 0.18f; crab.dir = 1; crab.pause = frand(1, 3); }
    if (crab.x > W * 0.82f) { crab.x = W * 0.82f; crab.dir = -1; crab.pause = frand(1, 3); }
    if ((rnd() % 1000) < 4) { crab.pause = frand(1.5f, 5); if (rnd() & 1) crab.dir = -crab.dir; }
  }
}

// ---------------------------------------------------------------- draw ----

static void drawBackdrop() {
  int sTop = (int)(surfaceY - 3 * S);
  int sBot = (int)(surfaceY + 3 * S);
  for (int y = 0; y < H; ++y) {
    RGB c;
    if (y < sBot) c = mix(SKY_TOP, SKY_LOW, (float)y / max(1, sBot));
    else c = mix(WATER_TOP, WATER_DEEP, (y - surfaceY) / (H - surfaceY + 1));
    canvas.drawFastHLine(0, y, W, c565(c));
  }

  // Sun.
  if (surfaceY > H * 0.18f) {
    float sx = W * (roundPanel ? 0.66f : 0.78f), sy = H * (roundPanel ? 0.16f : 0.09f);
    canvas.fillCircle(sx, sy, 8 * S, c565(255, 240, 190));
    canvas.fillCircle(sx, sy, 6 * S, c565(255, 250, 225));
  }

  // Surface band: sky above the wave line, water below it.
  uint16_t sky = c565(mix(SKY_TOP, SKY_LOW, (float)sTop / max(1, sBot)));
  uint16_t top = c565(WATER_TOP);
  uint16_t foam = c565(225, 245, 250);
  for (int x = 0; x < W; ++x) {
    int wy = (int)waveAt(x);
    if (wy > sTop) canvas.drawFastVLine(x, sTop, wy - sTop, sky);
    if (sBot > wy) canvas.drawFastVLine(x, wy, sBot - wy + 1, top);
    canvas.drawPixel(x, wy, foam);
  }

  // Caustic shimmer below the surface.
  for (int k = 0; k < 4; ++k) {
    float base = surfaceY + (6 + k * 9) * S;
    if (base > H) break;
    RGB under = mix(WATER_TOP, WATER_DEEP, (base - surfaceY) / (H - surfaceY + 1));
    uint16_t c = c565(mix(under, RGB{200, 240, 240}, 0.35f - k * 0.07f));
    for (int x = 0; x < W; x += 2) {
      float v = sinf(x * 0.11f / S + t * 1.7f + k * 1.3f) + sinf(x * 0.047f / S - t * 1.1f + k);
      if (v > 1.1f) canvas.drawFastHLine(x, base + sinf(x * 0.05f / S + t + k) * 2 * S, 2, c);
    }
  }

  // Light rays.
  for (int k = 0; k < 3; ++k) {
    float x = W * (0.25f + 0.25f * k) + sinf(t * 0.2f + k) * W * 0.05f;
    RGB under = mix(WATER_TOP, WATER_DEEP, 0.35f);
    uint16_t c = c565(mix(under, WATER_TOP, 0.25f));
    float y0 = surfaceY + 3 * S, y1 = H * 0.85f;
    if (y1 > y0) canvas.fillTriangle(x - 3 * S, y0, x + 3 * S, y0, x + 14 * S, y1, c);
  }
}

static void drawSand() {
  uint16_t sand = c565(SAND);
  uint16_t wet = c565(mix(SAND, SAND_DARK, 0.6f));
  for (int x = 0; x < W; ++x) {
    int y = sandY[x];
    canvas.drawFastVLine(x, y, H - y, sand);
    canvas.drawPixel(x, y, wet);
  }
  for (int i = 0; i < nSpeck; ++i) canvas.drawPixel(specks[i].x, specks[i].y, specks[i].c);
}

static void drawRocks() {
  for (int i = 0; i < nRocks; ++i) {
    const Rock& r = rocks[i];
    canvas.fillEllipse(r.x, r.y, r.rx, r.ry, c565(mix(r.c, RGB{20, 20, 30}, 0.35f)));
    canvas.fillEllipse(r.x - r.rx * 0.08f, r.y - r.ry * 0.06f, r.rx * 0.9f, r.ry * 0.9f, c565(r.c));
    canvas.fillEllipse(r.x - r.rx * 0.3f, r.y - r.ry * 0.4f, r.rx * 0.35f, r.ry * 0.25f, c565(mix(r.c, RGB{220, 215, 210}, 0.25f)));
    // Barnacles / algae speckle on the big walls.
    if (r.rx > W * 0.09f) {
      uint32_t s = 1234 + i * 77;
      for (int k = 0; k < 18; ++k) {
        s = s * 1103515245u + 12345u;
        float a = (s >> 8 & 0xFFFF) / 65535.0f * 6.28f;
        float d = ((s >> 4) & 0xFF) / 255.0f * 0.85f;
        float bx = r.x + cosf(a) * r.rx * d, by = r.y + sinf(a) * r.ry * d;
        bool wetRock = underwater(bx, by);
        uint16_t c = wetRock ? c565(70, 130, 70) : c565(220, 215, 200);
        canvas.fillCircle(bx, by, max(1.0f, 0.9f * S), c);
      }
    }
  }
}

static void drawKelp() {
  for (int i = 0; i < nKelp; ++i) {
    const Kelp& k = kelp[i];
    const int segs = 9;
    float x = k.x, y = floorAt(k.x) + 1;
    float segLen = k.len / segs, ang = -PI / 2;
    uint16_t col = c565(k.c), dark = c565(mix(k.c, RGB{10, 40, 20}, 0.4f));
    bool floating = false;
    for (int s = 0; s < segs; ++s) {
      float f = (float)s / segs;
      float sway = sinf(t * 0.9f + k.phase + s * 0.45f) * 0.22f * f + sinf(t * 0.37f + k.phase) * 0.08f;
      float nx = x + cosf(ang + sway) * segLen, ny = y + sinf(ang + sway) * segLen;
      // Out of the water the kelp flops over and lies along the surface.
      // Once a frond reaches the surface the rest of it floats flat on top,
      // drifting to one side.
      if (floating || ny < waveAt(nx) + 1) {
        floating = true;
        nx = clampf(x + k.side * segLen * 0.9f, 0, W - 1);
        ny = waveAt(nx) + 1 + k.width * 0.3f;
      }
      float w0 = k.width * (1 - f * 0.6f), w1 = k.width * (1 - (f + 1.0f / segs) * 0.6f);
      thickSeg(x, y, nx, ny, w0, w1, s & 1 ? col : dark);
      if (s > 1 && (s & 1)) {
        float side = (s & 2) ? 1 : -1;
        canvas.fillEllipse(nx + side * k.width, ny, k.width * 0.9f, k.width * 0.45f, col);
      }
      x = nx; y = ny;
    }
  }
}

static void drawAnemones() {
  for (int i = 0; i < nAnem; ++i) {
    const Anemone& a = anem[i];
    float baseY = a.y;
    float bodyH = a.size * 0.9f, bodyW = a.size * 0.55f;
    uint16_t body = c565(mix(a.c, RGB{40, 20, 30}, 0.3f));
    uint16_t col = c565(a.c), tip = c565(a.tip);
    canvas.fillRoundRect(a.x - bodyW / 2, baseY - bodyH, bodyW, bodyH, bodyW / 3, body);
    float topY = baseY - bodyH;
    if (a.open < 0.15f) {
      canvas.fillEllipse(a.x, topY, bodyW * 0.6f, bodyW * 0.45f, col);   // closed blob
      continue;
    }
    const int N = 9;
    for (int n = 0; n < N; ++n) {
      float spread = (n - (N - 1) / 2.0f) / ((N - 1) / 2.0f);   // -1..1
      float ang = -PI / 2 + spread * 1.1f;
      float len = a.size * (0.8f + 0.25f * (1 - fabsf(spread))) * a.open;
      float x = a.x + spread * bodyW * 0.4f, y = topY;
      for (int s = 0; s < 3; ++s) {
        float sw = sinf(t * 1.8f + a.phase + n * 0.6f + s * 0.8f) * 0.35f;
        float nx = x + cosf(ang + sw) * len / 3, ny = y + sinf(ang + sw) * len / 3;
        thickSeg(x, y, nx, ny, 1.6f * S, 1.0f * S, col);
        x = nx; y = ny;
      }
      canvas.fillCircle(x, y, max(1.0f, 0.9f * S), tip);
    }
    canvas.fillEllipse(a.x, topY, bodyW * 0.45f, bodyW * 0.2f, body);
  }
}

static void drawStar(const Star& s) {
  uint16_t c = c565(s.c), hi = c565(mix(s.c, RGB{255, 240, 200}, 0.4f));
  float inner = s.r * 0.38f;
  for (int k = 0; k < 5; ++k) {
    float a0 = s.a + k * 2 * PI / 5;
    float aL = a0 - PI / 5, aR = a0 + PI / 5;
    float tx = s.x + cosf(a0) * s.r, ty = s.y + sinf(a0) * s.r * 0.6f;
    canvas.fillTriangle(s.x, s.y, s.x + cosf(aL) * inner, s.y + sinf(aL) * inner * 0.6f, tx, ty, c);
    canvas.fillTriangle(s.x, s.y, s.x + cosf(aR) * inner, s.y + sinf(aR) * inner * 0.6f, tx, ty, c);
    canvas.drawPixel(s.x + cosf(a0) * s.r * 0.55f, s.y + sinf(a0) * s.r * 0.33f, hi);
  }
  canvas.fillCircle(s.x, s.y, max(1.0f, inner * 0.5f), hi);
}

static void drawCrab() {
  float y = floorAt(crab.x) - 1;
  float sz = 4.5f * S;
  float bob = crab.pause > 0 ? 0 : sinf(crab.legT * 2) * 0.4f * S;
  uint16_t leg = c565(200, 70, 50), body = c565(220, 90, 60);
  // Legs.
  for (int k = 0; k < 3; ++k) {
    float ph = crab.legT + k * 2.1f;
    float off = (k - 1) * sz * 0.5f;
    float lift = crab.pause > 0 ? 0 : fabsf(sinf(ph)) * 1.2f * S;
    canvas.drawLine(crab.x + off, y - sz * 0.4f + bob, crab.x + off + crab.dir * sz * 0.4f, y - lift, leg);
  }
  // Claw and eyes at the front.
  float fx = crab.x + crab.dir * sz * 0.9f;
  canvas.fillCircle(fx, y - sz * 0.5f + bob, sz * 0.32f, body);
  canvas.drawLine(fx - crab.dir * sz * 0.2f, y - sz * 0.8f + bob, fx - crab.dir * sz * 0.1f, y - sz * 1.3f + bob, leg);
  canvas.fillCircle(fx - crab.dir * sz * 0.1f, y - sz * 1.35f + bob, max(1.0f, 0.6f * S), TFT_BLACK);
  // Spiral shell.
  float sx = crab.x - crab.dir * sz * 0.2f, sy = y - sz * 0.9f + bob;
  canvas.fillCircle(sx, sy, sz, c565(225, 200, 160));
  canvas.fillCircle(sx - crab.dir * sz * 0.15f, sy - sz * 0.1f, sz * 0.65f, c565(195, 160, 120));
  canvas.fillCircle(sx - crab.dir * sz * 0.25f, sy - sz * 0.2f, sz * 0.35f, c565(235, 215, 180));
  canvas.fillCircle(sx - crab.dir * sz * 0.3f, sy - sz * 0.25f, max(1.0f, sz * 0.12f), c565(150, 115, 85));
}

static void drawFish(const Fish& f) {
  float dir = f.vx >= 0 ? 1 : -1;
  float L = f.size * 1.6f, Hh = f.size * 0.75f;
  float wag = sinf(f.wag) * Hh * 0.5f;
  uint16_t c = c565(f.c), fin = c565(f.fin);
  float tx = f.x - dir * L;
  canvas.fillTriangle(tx, f.y, tx - dir * L * 0.6f, f.y - Hh + wag, tx - dir * L * 0.6f, f.y + Hh + wag, fin);
  canvas.fillTriangle(f.x - dir * L * 0.1f, f.y - Hh * 0.6f, f.x - dir * L * 0.6f, f.y - Hh * 1.3f,
                      f.x - dir * L * 0.7f, f.y - Hh * 0.5f, fin);
  canvas.fillEllipse(f.x, f.y, L, Hh, c);
  canvas.fillEllipse(f.x - dir * L * 0.1f, f.y + Hh * 0.35f, L * 0.7f, Hh * 0.35f, c565(mix(f.c, RGB{255, 255, 255}, 0.4f)));
  canvas.drawFastVLine(f.x - dir * L * 0.25f, f.y - Hh * 0.7f, Hh * 1.4f, fin);
  float ex = f.x + dir * L * 0.55f, ey = f.y - Hh * 0.2f;
  canvas.fillCircle(ex, ey, max(1.0f, f.size * 0.22f), TFT_WHITE);
  canvas.drawPixel(ex + dir * 0.5f, ey, TFT_BLACK);
}

static void drawBubbles() {
  uint16_t ring = c565(200, 240, 255), hi = c565(255, 255, 255);
  for (auto& b : bubbles) {
    if (!b.live) continue;
    canvas.drawCircle(b.x, b.y, b.r, ring);
    canvas.drawPixel(b.x - b.r * 0.4f, b.y - b.r * 0.4f, hi);
  }
}

static void drawFood() {
  uint16_t c = c565(180, 110, 60);
  for (auto& f : food)
    if (f.live) canvas.fillCircle(f.x, f.y, max(1.0f, 0.8f * S), c);
}

static void drawHud() {
  if (!showHud) return;
  float rise = -sinf(t * 2 * PI / TP_TIDE_PERIOD_S);   // derivative sign of tide
  int pct = (int)(tide * 100 + 0.5f);
  char buf[32];
  snprintf(buf, sizeof(buf), "%s %d%%", rise > 0 ? "Rising" : "Falling", pct);

  int gh = (int)(H * 0.28f), gw = max(3, (int)(3 * S));
  int gx, gy;
  if (roundPanel) { gx = (int)(W * 0.08f); gy = (int)(H * 0.36f); }   // inside the circle
  else { gx = (int)(4 * S); gy = (int)(H * 0.30f); }

  canvas.fillRect(gx, gy, gw, gh, c565(20, 30, 50));
  int fill = (int)(gh * tide);
  canvas.fillRect(gx, gy + gh - fill, gw, fill, c565(90, 200, 230));
  canvas.drawRect(gx - 1, gy - 1, gw + 2, gh + 2, c565(230, 240, 250));

  canvas.setTextSize(max(1, (int)(S * 0.75f)));
  canvas.setTextColor(c565(20, 30, 50));
  int tx = roundPanel ? W / 2 : gx + gw + 3;
  int ty = roundPanel ? (int)(H * 0.08f) : gy;
  canvas.setTextDatum(roundPanel ? top_center : top_left);
  canvas.drawString(buf, tx + 1, ty + 1);
  canvas.setTextColor(TFT_WHITE);
  canvas.drawString(buf, tx, ty);
}

static void render() {
  drawBackdrop();
  drawRocks();
  drawSand();
  drawKelp();
  for (int i = 0; i < nStars; ++i) drawStar(stars[i]);
  drawAnemones();
  drawCrab();
  drawFood();
  for (int i = 0; i < nFish; ++i) drawFish(fish[i]);
  drawBubbles();
  drawHud();
}

// --------------------------------------------------------------- input ----

static void handleInput() {
  // Touch screens (Tab5, StopWatch).
  if (M5.Touch.isEnabled()) {
    auto d = M5.Touch.getDetail();
    if (d.wasClicked()) dropFood(d.x / zoom);
    if (d.wasHold()) showHud = !showHud;
  }
  // Main button (Cardputer G0, StopWatch side button).
  if (M5.BtnA.wasClicked()) dropFood(frand(0.2f, 0.8f) * W);
  if (M5.BtnA.wasHold()) showHud = !showHud;
  if (M5.BtnB.wasClicked()) dropFood(frand(0.2f, 0.8f) * W);
}

// ------------------------------------------------------------ arduino ----

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5.begin(cfg);

  auto board = M5.getBoard();
  roundPanel = (board == m5::board_t::board_M5StopWatch || board == m5::board_t::board_M5Dial);

  // Landscape on rectangular panels.
  if (!roundPanel && M5.Display.width() < M5.Display.height()) M5.Display.setRotation(M5.Display.getRotation() ^ 1);
  M5.Display.setBrightness(TP_BRIGHTNESS);
  M5.Display.fillScreen(TFT_BLACK);

  int dw = M5.Display.width(), dh = M5.Display.height();
  int scale = 1;
  while (max(dw, dh) / scale > TP_MAX_CANVAS) ++scale;

  canvas.setColorDepth(16);
  canvas.setPsram(psramFound());
  for (;; ++scale) {
    W = (dw + scale - 1) / scale;
    H = (dh + scale - 1) / scale;
    if (canvas.createSprite(W, H)) break;
    if (scale > 8) { M5.Display.drawString("Out of memory", 10, 10); for (;;) delay(1000); }
  }
  zoom = scale;
  S = min(W, H) / 135.0f;

  Serial.printf("TidePool: board=%d display=%dx%d canvas=%dx%d scale=%d psram=%d\n",
                (int)board, dw, dh, W, H, scale, (int)psramFound());

  buildWorld();
  update(0);
  ota::begin(TP_OTA_ROLE, true);
}

void loop() {
  static uint32_t last = millis();
  static uint32_t fpsT = last;
  static int frames = 0;

  ota::loop();
  if (ota::busy()) {             // keep the update progress on screen
    last = millis();
    delay(1);
    return;
  }

  M5.update();
  handleInput();

  uint32_t now = millis();
  float dt = clampf((now - last) / 1000.0f, 0, 0.05f);
  last = now;

  update(dt);
  render();

  M5.Display.startWrite();
  if (zoom == 1) canvas.pushSprite(0, 0);
  else canvas.pushRotateZoom(&M5.Display, M5.Display.width() * 0.5f, M5.Display.height() * 0.5f, 0, zoom, zoom);
  M5.Display.endWrite();

  ++frames;
  if (now - fpsT >= 5000) {
    Serial.printf("TidePool: %.1f fps, tide %d%%\n", frames * 1000.0f / (now - fpsT), (int)(tide * 100));
    frames = 0;
    fpsT = now;
  }
}
