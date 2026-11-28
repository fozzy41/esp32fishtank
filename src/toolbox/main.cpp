// Toolbox display for the M5Stack Cardputer (240x135): the 2.8" toolbox
// layout from the design page, squeezed onto one small landscape face.
//
// Pages: Dashboard · Agenda · Tide pool
//   G0 button  click: next page   double-click: drop food (tide pool)
//              hold: Settings     (in Settings: click = next row, hold = change)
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
#ifndef TP_PREVIEW
#include "../common/ota.h"
#endif

M5Canvas canvas(&M5.Display);

enum Page { DASH, AGENDA, POOL, PAGE_COUNT };
static int page = DASH;
static uint32_t lastInput = 0;
static bool asleep = false;

static fleet::Snapshot snap;
static fleet::Status linkSt;

// ------------------------------------------------------------- pages ---

static void pageDash(uint32_t now, int bat) {
  // Clock and date, top left.
  char hm[8], d[40];
  w::hm(now, hm, sizeof(hm));
  float cw = ui::text(ui::LIGHT40, hm, 6, 0, TH.ink);
  const char* ap = w::ampm(now);
  if (ap[0]) ui::text(ui::TEXT11, ap, 8 + cw, 28, TH.ink2);
  w::longDate(now, d, sizeof(d));
  char* comma = strchr(d, ',');               // "Saturday" is plenty here
  if (comma) *comma = 0;
  // Status: link icon, battery, weather.
  float sx = 8, sy = 46;
  if (linkSt.source == fleet::SRC_BLE) ui::btIcon(sx, sy, 11, TH.ink2), sx += 14;
  else if (linkSt.source == fleet::SRC_WIFI || linkSt.source == fleet::SRC_NIGHTSCOUT) ui::wifiIcon(sx, sy, 12, TH.ink2), sx += 16;
  char st[40];
  if (snap.w.valid) snprintf(st, sizeof(st), "%s · %d°", d, snap.w.t);
  else snprintf(st, sizeof(st), "%s", d);
  if (bat >= 0) snprintf(st + strlen(st), sizeof(st) - strlen(st), " · %d%%", bat);
  ui::textFit(ui::TEXT13, st, sx, sy - 1, 124 - sx, TH.ink2);

  // Glucose card, top right.
  const fleet::Glucose& g = snap.g;
  bool stl = w::stale(g, now);
  bool low = g.valid && !stl && g.r[0].sgv < g.low;
  RGB bg = stl || !g.valid ? TH.panel : low ? TH.bad : TH.hot;
  RGB ink = stl || !g.valid ? TH.ink2 : low ? hex(0xFFFFFF) : TH.hotInk;
  RGB ink2 = stl || !g.valid ? TH.ink2 : low ? hex(0xFFE4DE) : TH.hotInk2;
  ui::panel(130, 4, 106, 62, 12, bg);
  char v[12], line[32];
  if (g.valid) w::glucose(g.r[0].sgv, v, sizeof(v));
  else snprintf(v, sizeof(v), "---");
  float vw = ui::text(ui::NUM34, v, 138, 7, ink);
  if (g.valid && !stl) ui::trendArrow(g.dir, 142 + vw, 7 + ui::height(ui::NUM34) * 0.5f, 18, ink);
  if (g.valid) {
    int dl = w::glucoseDelta(g);
    char ds[12] = "";
    if (dl != INT16_MIN && !stl) w::delta(dl, ds, sizeof(ds));
    unsigned age = w::readingAge(g, now) / 60;
    if (ds[0]) snprintf(line, sizeof(line), "%s · %u min", ds, age);
    else snprintf(line, sizeof(line), "%u min ago", age);
    ui::text(ui::TEXT11, line, 138, 48, stl ? TH.bad : ink2);
  }

  // Four lab tiles.
  const fleet::Lab& l = snap.lab;
  static const char* labels[4] = {"CPU", "TEMP", "DISK", "MEM"};
  int vals[4] = {l.cpu, l.temp, l.disk, l.mem};
  for (int i = 0; i < 4; ++i) {
    float x = 4 + i * 58, y = 68, wd = 54, ht = 38;
    ui::panel(x, y, wd, ht, 8, TH.panel);
    ui::text(ui::TEXT11, labels[i], x + 6, y + 3, TH.ink2);
    char b[12];
    bool have = l.valid && vals[i] >= 0;
    if (have) snprintf(b, sizeof(b), i == 1 ? "%d°" : "%d%%", vals[i]);
    else snprintf(b, sizeof(b), "--");
    ui::text(ui::TEXT15, b, x + 6, y + 13, have ? TH.ink : TH.ink2);
    if (have && i != 1) ui::bar(x + 6, y + ht - 5, wd - 12, 2, vals[i] / 100.0f, vals[i] > 85 ? TH.bad : TH.accent, TH.track);
  }

  // Bottom line: next event, or services.
  int idx;
  int mins = w::minutesToNext(snap, now, &idx);
  if (mins >= 0) {
    char when[24], ln[80];
    w::eventWhen(snap.cal[idx], now, when, sizeof(when));
    snprintf(ln, sizeof(ln), "%s · %s", snap.cal[idx].t, when);
    ui::dot(9, 120, 3, mins <= 60 ? TH.warn : TH.accent);
    ui::textFit(ui::TEXT15, ln, 17, 111, 218, mins <= 60 ? TH.warn : TH.ink);
  } else if (l.valid && l.up >= 0) {
    snprintf(line, sizeof(line), l.down ? "%d up · %d down" : "%d services up", l.up, l.down);
    ui::dot(9, 120, 3, l.down ? TH.bad : TH.ok);
    ui::text(ui::TEXT15, line, 17, 111, l.down ? TH.bad : TH.ink);
  }
}

static void pageAgenda(uint32_t now) {
  char d[40], hm[8], t[16];
  w::longDate(now, d, sizeof(d));
  ui::textFit(ui::TEXT13, d, 6, 3, 160, TH.ink2);
  w::hm(now, hm, sizeof(hm));
  snprintf(t, sizeof(t), "%s %s", hm, w::ampm(now));
  ui::text(ui::TEXT13, t, 234, 3, TH.ink2, 2);
  w::agenda(6, 22, 228, 110, snap, now, ui::TEXT15, ui::TEXT11, 4, 3);
}

static void pagePool(uint32_t now) {
  char hm[8], v[12], line[32];
  w::hm(now, hm, sizeof(hm));
  if (snap.g.valid) w::glucose(snap.g.r[0].sgv, v, sizeof(v));
  else snprintf(v, sizeof(v), "---");
  snprintf(line, sizeof(line), "%s · %s", hm, v);
  float pw = ui::width(ui::TEXT13, line) + (snap.g.valid ? 30 : 16);
  ui::panel(4, 4, pw, 20, 10, mix(TH.panel, TH.bgBottom, 0.3f));
  float x = 12 + ui::text(ui::TEXT13, line, 12, 6, TH.ink);
  if (snap.g.valid && !w::stale(snap.g, now)) ui::trendArrow(snap.g.dir, x + 3, 14, 10, TH.ink);
}

// ------------------------------------------------------------- input ---

static void applyPrefs() {
  theme::set(prefs::p.theme);
  M5.Display.setBrightness(prefs::brightness());
}

static void handleInput() {
  auto& b = M5.BtnA;   // G0
  if (b.wasPressed()) {
    lastInput = millis();
    if (asleep) {
      asleep = false;
      M5.Display.wakeup();
      M5.Display.setBrightness(prefs::brightness());
      return;
    }
  }
  if (menu::isOpen()) {
    if (b.wasClicked()) menu::input(menu::M_NEXT);
    if (b.wasHold()) menu::input(menu::M_CHANGE);
    if (menu::takeChanged()) applyPrefs();
    return;
  }
  if (b.wasHold()) { menu::open(); return; }
  if (b.wasDoubleClicked() && page == POOL) rockpool::feed(canvas.width() * 0.5f);
  else if (b.wasDecideClickCount() && b.getClickCount() == 1) {
    page = (page + 1) % PAGE_COUNT;
    prefs::p.page = page;
    prefs::save();
  }
}

// ------------------------------------------------------------ arduino ---

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5.begin(cfg);
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(M5.Display.getRotation() ^ 1);

  Prefs d;
  d.sleep = 2;   // 1 min on battery
  prefs::load(d);
  theme::set(prefs::p.theme);
  M5.Display.setBrightness(prefs::brightness());
  M5.Display.fillScreen(TFT_BLACK);

  canvas.setColorDepth(16);
  if (!canvas.createSprite(M5.Display.width(), M5.Display.height())) {
    M5.Display.drawString("Out of memory", 4, 4);
    for (;;) delay(1000);
  }
  ui::begin();
  rockpool::begin();
  fleet::begin("toolbox");
  page = prefs::p.page % PAGE_COUNT;
  lastInput = millis();
}

void loop() {
  static uint32_t last = millis();
#ifndef TP_PREVIEW
  ota::loop();
  if (ota::busy()) { last = lastInput = millis(); delay(1); return; }
  int bat = M5.Power.getBatteryLevel();
  if (bat > 100) bat = -1;
#else
  int bat = 64;
#endif
  fleet::setBattery(bat);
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
    bool scene = page == POOL || (prefs::p.scene && page == AGENDA);
    if (scene) {
      rockpool::step(dt);
      gDim = page == POOL ? 1.0f : TH.sceneDim * 0.5f;
      rockpool::render();
      gDim = 1;
    } else {
      ui::background();
    }
    if (page == DASH) pageDash(now, bat);
    else if (page == AGENDA) pageAgenda(now);
    else pagePool(now);
  }
  M5.Display.startWrite();
  canvas.pushSprite(0, 0);
  M5.Display.endWrite();
}
