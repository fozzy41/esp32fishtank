// Wall display for the M5Stack Tab5 (1280x720), from the 7" layout on the
// design page: clock, date, next event, weather, the glucose card, lab tiles,
// and services / calendar / reminders panels.
//
// Pages: Dashboard · Agenda · USB · Tide pool
//   Swipe left/right: change page      Tap (tide pool): drop food
//   USB page: serial monitor for the board on the USB-A port, and a flasher
//   Long-press anywhere: Settings      (in Settings, tap a row to change it)
//
// Data arrives over Bluetooth from the fleet server, with Wi-Fi as fallback.

#include <M5Unified.h>
#include "../common/settings.h"
#include "../common/gfx.h"
#include "../common/theme.h"
#include "../common/ui.h"
#include "../common/prefs.h"
#include "../common/menu.h"
#include "../common/widgets.h"
#include "../common/fleet.h"
#include "../rockpool/rockpool.h"
#include "usbtool.h"
#include "usbpage.h"
#ifndef TP_PREVIEW
#include "../common/ota.h"
#endif

M5Canvas canvas(&M5.Display);

enum Page { DASH, AGENDA, USB, POOL, PAGE_COUNT };
static int page = DASH;
static float zoom = 1;
static float k = 1;   // design (1280 px wide) -> canvas
static inline float K(float v) { return v * k; }
static uint32_t lastInput = 0;
static bool asleep = false;

static fleet::Snapshot snap;
static fleet::Status linkSt;

// ----------------------------------------------------------- helpers ---

static void clockBig(uint32_t now, float x, float y) {
  char hm[8];
  w::hm(now, hm, sizeof(hm));
  float wd = ui::text(ui::LIGHT154, hm, x, y, TH.ink);
  const char* ap = w::ampm(now);
  if (ap[0]) ui::text(ui::TEXT32, ap, x + wd + K(10), y + ui::height(ui::LIGHT154) - ui::height(ui::TEXT32) - K(14), TH.ink2);
}

static void glucoseCard(float x, float y, float wd, float ht, uint32_t now) {
  const fleet::Glucose& g = snap.g;
  bool st = w::stale(g, now);
  bool low = g.valid && !st && g.r[0].sgv < g.low;
  RGB bg = low ? TH.bad : TH.hot, ink = low ? hex(0xFFFFFF) : TH.hotInk, ink2 = low ? hex(0xFFE4DE) : TH.hotInk2;
  if (st) { bg = TH.panel; ink = TH.ink2; ink2 = TH.ink2; }
  ui::panel(x, y, wd, ht, K(34), bg);
  ui::text(ui::TEXT26, "Glucose", x + K(22), y + K(18), ink2);
  char v[12], line[64];
  if (!g.valid) {
    ui::text(ui::NUM134, "---", x + K(22), y + K(52), ink);
    return;
  }
  w::glucose(g.r[0].sgv, v, sizeof(v));
  float vw = ui::text(ui::NUM134, v, x + K(22), y + K(44), ink);
  if (!st) ui::trendArrow(g.dir, x + K(40) + vw, y + K(44) + ui::height(ui::NUM134) * 0.5f, K(64), ink);
  // Change and age.
  int d = w::glucoseDelta(g);
  uint32_t age = w::readingAge(g, now);
  char dl[12] = "";
  if (d != INT16_MIN && !st) w::delta(d, dl, sizeof(dl));
  if (dl[0]) snprintf(line, sizeof(line), "%s · %u min ago", dl, (unsigned)(age / 60));
  else snprintf(line, sizeof(line), "%u min ago", (unsigned)(age / 60));
  ui::text(ui::TEXT26, line, x + K(22), y + K(196), st ? TH.bad : ink2);
  // IOB / COB / TIR.
  char a[24] = "", b[24] = "", c[24] = "";
  if (g.iob >= 0) snprintf(a, sizeof(a), "IOB %.1f u", g.iob);
  if (g.cob >= 0) snprintf(b, sizeof(b), "COB %d g", (int)g.cob);
  if (g.tir >= 0) snprintf(c, sizeof(c), "%d%% in range", g.tir);
  snprintf(line, sizeof(line), "%s%s%s", a, a[0] && b[0] ? " · " : "", b);
  ui::text(ui::TEXT23, line, x + K(22), y + K(236), ink2);
  ui::text(ui::TEXT23, c, x + K(22), y + K(266), ink2);
  w::sparkline(x + wd - K(262), y + ht - K(112), K(240), K(90), g, now, 3, ink, mix(bg, ink, 0.12f));
}

static void tile(float x, float y, float wd, float ht, const char* label, int val, const char* fmt, float frac, RGB fill) {
  ui::panel(x, y, wd, ht, K(24), TH.panel);
  ui::text(ui::TEXT23, label, x + K(16), y + K(12), TH.ink2);
  char b[16];
  if (val >= 0) snprintf(b, sizeof(b), fmt, val);
  else snprintf(b, sizeof(b), "--");
  ui::text(ui::NUM48, b, x + K(16), y + K(42), val >= 0 ? TH.ink : TH.ink2);
  if (frac >= 0) ui::bar(x + K(16), y + ht - K(22), wd - K(32), K(9), frac, fill, TH.track);
}

static void servicesPanel(float x, float y, float wd, float ht) {
  ui::panel(x, y, wd, ht, K(24), TH.panel);
  ui::text(ui::TEXT23, "Services", x + K(18), y + K(14), TH.ink2);
  const fleet::Lab& l = snap.lab;
  float ry = y + K(52), rh = K(36);
  if (!l.valid) { ui::text(ui::TEXT26, "No lab data yet", x + K(18), ry, TH.ink2); return; }
  char line[48];
  snprintf(line, sizeof(line), "%d up%s", l.up < 0 ? 0 : l.up, l.down ? "" : " · all good");
  if (l.down) snprintf(line, sizeof(line), "%d up · %d down", l.up, l.down);
  ui::dot(x + K(28), ry + K(15), K(7), l.down ? TH.bad : TH.ok);
  ui::text(ui::TEXT26, line, x + K(44), ry, TH.ink);
  ry += rh;
  for (int i = 0; i < l.nItems && ry + rh <= y + ht - K(36); ++i) {
    ui::dot(x + K(28), ry + K(15), K(7), l.items[i].ok ? TH.ok : TH.bad);
    snprintf(line, sizeof(line), "%s%s", l.items[i].n, l.items[i].ok ? "" : " stopped");
    ui::textFit(ui::TEXT26, line, x + K(44), ry, wd - K(62), l.items[i].ok ? TH.ink : TH.bad);
    ry += rh;
  }
  if (l.note[0]) {
    ui::dot(x + K(28), y + ht - K(26), K(7), l.warn ? TH.warn : TH.ok);
    ui::textFit(ui::TEXT23, l.note, x + K(44), y + ht - K(40), wd - K(62), l.warn ? TH.warn : TH.ink2);
  }
}

static void listPanel(float x, float y, float wd, float ht, const char* title, uint32_t now, bool events) {
  ui::panel(x, y, wd, ht, K(24), TH.panel);
  ui::text(ui::TEXT23, title, x + K(18), y + K(14), TH.ink2);
  fleet::Snapshot s = snap;
  if (events) s.nTodo = 0;
  else s.nCal = 0;
  if (!events && s.nTodo == 0) { ui::text(ui::TEXT26, "All done", x + K(18), y + K(52), TH.ink2); return; }
  if (events && s.nCal == 0) { ui::text(ui::TEXT26, "Nothing coming up", x + K(18), y + K(52), TH.ink2); return; }
  w::agenda(x + K(18), y + K(52), wd - K(36), ht - K(62), s, now, ui::TEXT26, ui::TEXT17, 5, 5, false);
}

// ------------------------------------------------------------- pages ---

static void pageDash(uint32_t now) {
  clockBig(now, K(32), K(14));
  char d[48];
  w::longDate(now, d, sizeof(d));
  ui::text(ui::TEXT32, d, K(38), K(188), TH.ink2);
  // Next event.
  int idx;
  int mins = w::minutesToNext(snap, now, &idx);
  if (mins >= 0) {
    char when[32], line[96];
    w::eventWhen(snap.cal[idx], now, when, sizeof(when));
    snprintf(line, sizeof(line), "%s %s", snap.cal[idx].t, when);
    ui::textFit(ui::TEXT32, line, K(38), K(236), K(590), mins <= 60 ? TH.warn : TH.ink);
  }
  // Weather line.
  const fleet::Weather& wx = snap.w;
  if (wx.valid) {
    ui::weatherIcon(wx.code, K(58), K(300), K(44), TH.ink2);
    char line[96], extra[48] = "";
    if (wx.rainAt && now && wx.rainAt > now) {
      char hm[8];
      w::hm(wx.rainAt, hm, sizeof(hm));
      snprintf(extra, sizeof(extra), " · rain at %s %s", hm, w::ampm(wx.rainAt));
    }
    snprintf(line, sizeof(line), "%d° %s%s", wx.t, wx.desc, extra);
    if (wx.aqi >= 0) snprintf(line + strlen(line), sizeof(line) - strlen(line), " · AQI %d", wx.aqi);
    ui::textFit(ui::TEXT26, line, K(92), K(286), K(560), TH.ink2);
  }
  glucoseCard(K(666), K(26), K(588), K(298), now);

  // Tiles.
  const fleet::Lab& l = snap.lab;
  float tx = K(26), ty = K(346), tw = K(190), th = K(144), gap = (K(1280 - 52) - tw * 6) / 5;
  bool v = l.valid;
  tile(tx, ty, tw, th, "CPU", v ? l.cpu : -1, "%d%%", v && l.cpu >= 0 ? l.cpu / 100.0f : 0, TH.accent);
  tile(tx += tw + gap, ty, tw, th, "GPU", v ? l.gpu : -1, "%d°", v && l.gpu >= 0 ? l.gpu / 100.0f : 0, l.gpu > 80 ? TH.bad : TH.accent);
  tile(tx += tw + gap, ty, tw, th, "Disk", v ? l.disk : -1, "%d%%", v && l.disk >= 0 ? l.disk / 100.0f : 0, l.disk > 85 ? TH.bad : l.disk > 70 ? TH.warn : TH.accent);
  tile(tx += tw + gap, ty, tw, th, "Memory", v ? l.mem : -1, "%d%%", v && l.mem >= 0 ? l.mem / 100.0f : 0, TH.accent);
  tile(tx += tw + gap, ty, tw, th, "CPU temp", v ? l.temp : -1, "%d°", v && l.temp >= 0 ? l.temp / 100.0f : 0, l.temp > 75 ? TH.bad : TH.accent);
  tile(tx += tw + gap, ty, tw, th, "Services up", v ? l.up : -1, "%d", -1, TH.accent);
  if (v && l.down) ui::text(ui::TEXT23, "1+ down", tx + K(16), ty + th - K(40), TH.bad);

  // Bottom panels.
  float py = K(512), ph = K(186), pw = (K(1280 - 52) - K(26) * 2) / 3;
  servicesPanel(K(26), py, pw, ph);
  listPanel(K(26) + pw + K(26), py, pw, ph, "Calendar", now, true);
  listPanel(K(26) + (pw + K(26)) * 2, py, pw, ph, "Reminders", now, false);
}

static void pageAgenda(uint32_t now) {
  char d[48], hm[8];
  w::longDate(now, d, sizeof(d));
  ui::text(ui::TEXT32, d, K(48), K(36), TH.ink);
  w::hm(now, hm, sizeof(hm));
  char t[16];
  snprintf(t, sizeof(t), "%s %s", hm, w::ampm(now));
  ui::text(ui::TEXT32, t, K(1232), K(36), TH.ink2, 2);
  ui::panel(K(32), K(100), K(1216) * 0.56f, K(588), K(28), TH.panel);
  ui::text(ui::TEXT23, "CALENDAR", K(60), K(124), TH.ink2);
  fleet::Snapshot s = snap;
  s.nTodo = 0;
  w::agenda(K(60), K(166), K(1216) * 0.56f - K(56), K(500), s, now, ui::TEXT32, ui::TEXT23, 8, 0);
  float rx = K(32) + K(1216) * 0.56f + K(24), rw = K(1248) - rx;
  ui::panel(rx, K(100), rw, K(588), K(28), TH.panel);
  ui::text(ui::TEXT23, "REMINDERS", rx + K(28), K(124), TH.ink2);
  s = snap;
  s.nCal = 0;
  if (s.nTodo == 0) ui::text(ui::TEXT26, "All done", rx + K(28), K(166), TH.ink2);
  else w::agenda(rx + K(28), K(166), rw - K(56), K(500), s, now, ui::TEXT26, ui::TEXT23, 0, 8, false);
}

static void pagePool(uint32_t now) {
  // Small glass pill with time and glucose over the rock pool.
  char hm[8], v[12], line[40];
  w::hm(now, hm, sizeof(hm));
  if (snap.g.valid) w::glucose(snap.g.r[0].sgv, v, sizeof(v));
  else snprintf(v, sizeof(v), "---");
  snprintf(line, sizeof(line), "%s %s", hm, w::ampm(now));
  float w1 = ui::width(ui::TEXT32, line), w2 = ui::width(ui::TEXT32, v);
  float pw = w1 + w2 + K(110), ph = K(64);
  ui::panel(K(24), K(24), pw, ph, ph / 2, mix(TH.panel, TH.bgBottom, 0.3f));
  float x = K(48);
  x += ui::text(ui::TEXT32, line, x, K(24) + (ph - ui::height(ui::TEXT32)) / 2, TH.ink);
  bool st = w::stale(snap.g, now);
  RGB gc = !snap.g.valid || st ? TH.ink2 : w::rangeColor(snap.g, snap.g.r[0].sgv);
  ui::dot(x + K(22), K(24) + ph / 2, K(5), TH.ink2);
  x += K(44);
  x += ui::text(ui::TEXT32, v, x, K(24) + (ph - ui::height(ui::TEXT32)) / 2, gc);
  if (snap.g.valid && !st) ui::trendArrow(snap.g.dir, x + K(8), K(24) + ph / 2, K(26), gc);
}

// ------------------------------------------------------------- input ---

static void applyPrefs() {
  theme::set(prefs::p.theme);
  M5.Display.setBrightness(prefs::brightness());
}

static void handleInput() {
  if (!M5.Touch.isEnabled()) return;
  auto t = M5.Touch.getDetail();
  if (t.isPressed()) {
    if (asleep) { asleep = false; M5.Display.wakeup(); M5.Display.setBrightness(prefs::brightness()); }
    lastInput = millis();
  }
  if (menu::isOpen()) {
    if (t.wasClicked()) menu::input(menu::M_NONE, t.x / zoom, t.y / zoom);
    if (t.wasFlicked() && t.distanceY() > 60) menu::input(menu::M_BACK);
    if (menu::takeChanged()) applyPrefs();
    return;
  }
  if (page == USB) {
    if (t.isDragging()) usbpage::drag(t.deltaY() / zoom);
    if (t.wasClicked() && usbpage::tap(t.x / zoom, t.y / zoom)) return;
    if (usbpage::modal()) return;   // dialogs and flashing keep the page
  }
  if (t.wasHold()) { menu::open(); return; }
  if (t.wasFlicked() && abs(t.distanceX()) > 80 && abs(t.distanceX()) > abs(t.distanceY())) {
    page = (page + (t.distanceX() < 0 ? 1 : PAGE_COUNT - 1)) % PAGE_COUNT;
    prefs::p.page = page;
    prefs::save();
  } else if (t.wasClicked() && page == POOL) {
    rockpool::feed(t.x / zoom);
  }
}

// ------------------------------------------------------------ arduino ---

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5.begin(cfg);
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(M5.Display.getRotation() ^ 1);

  Prefs d;
  d.sleep = 4;    // wall power: never sleep
  d.wifi = 0;
  prefs::load(d);
  theme::set(prefs::p.theme);
  M5.Display.setBrightness(prefs::brightness());
  M5.Display.fillScreen(TFT_BLACK);

  int dw = M5.Display.width(), dh = M5.Display.height();
  canvas.setColorDepth(16);
  canvas.setPsram(true);
  int scale = 1;
  while (!canvas.createSprite((dw + scale - 1) / scale, (dh + scale - 1) / scale)) {
    if (++scale > 4) { M5.Display.drawString("Out of memory", 10, 10); for (;;) delay(1000); }
  }
  zoom = scale;
  k = canvas.width() / 1280.0f;
  ui::begin();
  rockpool::begin();
  fleet::begin("wall");
  usbtool::begin();
  page = prefs::p.page % PAGE_COUNT;
  lastInput = millis();
}

void loop() {
  static uint32_t last = millis();
  static uint32_t fpsT = millis();
  static int frames = 0;
#ifndef TP_PREVIEW
  ota::loop();
  if (ota::busy()) { last = lastInput = millis(); delay(1); return; }
#endif
  M5.update();
  handleInput();
  fleet::get(snap, linkSt);

  uint32_t sleepMs = prefs::sleepMs();
  if (!asleep && sleepMs && !menu::isOpen() && millis() - lastInput > sleepMs) {
    asleep = true;
    M5.Display.setBrightness(0);
    M5.Display.sleep();
  }
  if (asleep) { delay(40); last = millis(); return; }

  uint32_t ms = millis();
  float dt = clampf((ms - last) / 1000.0f, 0, 0.1f);
  last = ms;
  uint32_t now = fleet::now();

  if (menu::isOpen()) {
    menu::draw();
  } else {
    bool scene = page == POOL || (prefs::p.scene && page != USB);
    if (scene) {
      rockpool::step(dt);
      gDim = page == POOL ? 1.0f : TH.sceneDim * 0.6f;
      rockpool::render();
      gDim = 1;
    } else {
      ui::background();
    }
    if (page == DASH) pageDash(now);
    else if (page == AGENDA) pageAgenda(now);
    else if (page == USB) usbpage::draw(k);
    else pagePool(now);
  }

  M5.Display.startWrite();
  if (zoom == 1) canvas.pushSprite(0, 0);
  else canvas.pushRotateZoom(&M5.Display, M5.Display.width() * 0.5f, M5.Display.height() * 0.5f, 0, zoom, zoom);
  M5.Display.endWrite();

  ++frames;
  if (ms - fpsT >= 10000) {
    Serial.printf("wall: %.1f fps, link %s\n", frames * 1000.0f / (ms - fpsT), fleet::sourceName(linkSt.source));
    frames = 0;
    fpsT = ms;
  }
}
