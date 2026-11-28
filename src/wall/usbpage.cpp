#include "usbpage.h"
#include "usbtool.h"
#include "../common/ui.h"
#include <string.h>

namespace usbpage {

static float k = 1;
static inline float K(float v) { return v * k; }

struct Rect { float x, y, w, h; bool hit(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; } };

enum Dialog { NONE, LIST, CONFIRM };
static Dialog dialog = NONE;
static int chosen = -1;
static bool paused = false;
static int pausedTotal = 0;
static float scrollPx = 0;      // user scroll, in pixels (positive = back in time)
static uint32_t resultUntil = 0;
static bool lastFlashing = false;

static Rect bBaud, bReset, bClear, bPause, bFlash, bClose, bGo, bCancel;
static Rect rows[8];
static int rowItem[8];
static int nRows = 0;

static const uint32_t BAUDS[] = {115200, 9600, 57600, 230400, 460800, 921600, 74880};

static RGB lineColor(uint8_t c) {
  switch (c) {
    case 1: return TH.bad;
    case 2: return TH.ok;
    case 3: return TH.warn;
    case 4: case 6: return TH.accent;
    case 5: return mix(TH.bad, TH.accent, 0.5f);
    case 7: return TH.ink2;
    case 8: return TH.accent;
    default: return TH.ink;
  }
}

static Rect button(float x, float y, float w, const char* label, bool on = false, bool accent = false) {
  Rect r{x, y, w, K(60)};
  ui::panel(r.x, r.y, r.w, r.h, K(18), accent ? TH.accent : on ? mix(TH.panel, TH.accent, 0.35f) : TH.panel);
  RGB ink = accent ? (TH.light ? hex(0xFFFFFF) : TH.bgBottom) : TH.ink;
  ui::text(ui::TEXT23, label, x + w / 2, y + (r.h - ui::height(ui::TEXT23)) / 2, ink, 1);
  return r;
}

static void header(const usbtool::Info& in) {
  ui::text(ui::TEXT32, "USB", K(40), K(30), TH.ink);
  RGB dc = in.state == usbtool::CONNECTED ? TH.ok : in.state == usbtool::FLASHING ? TH.warn : TH.ink2;
  ui::dot(K(130), K(52), K(7), dc);
  const char* name = in.state == usbtool::FLASHING ? "Flashing" : in.device[0] ? in.device : "Nothing plugged in";
  ui::textFit(ui::TEXT26, name, K(148), K(36), K(300), in.device[0] ? TH.ink : TH.ink2);

  char baud[24];
  snprintf(baud, sizeof(baud), "%u baud", (unsigned)in.baud);
  float x = K(1240), y = K(22), gap = K(12);
  bFlash = button(x -= K(150), y, K(150), "Flash...", false, true);
  bPause = button(x -= K(140) + gap, y, K(140), paused ? "Resume" : "Pause", paused);
  bClear = button(x -= K(120) + gap, y, K(120), "Clear");
  bReset = button(x -= K(120) + gap, y, K(120), "Reset");
  bBaud = button(x -= K(190) + gap, y, K(190), baud);
}

static void terminal(const usbtool::Info& in) {
  float x = K(24), y = K(100), w = K(1232), h = K(596);
  ui::panel(x, y, w, h, K(24), TH.light ? hex(0x1B1B1B) : mix(TH.bgBottom, hex(0x000000), 0.5f));
  float lh = ui::height(ui::MONO18) + K(4);
  int rowsFit = (int)((h - K(28)) / lh);
  static usbtool::Line buf[48];
  if (rowsFit > 48) rowsFit = 48;
  int total = usbtool::totalLines();
  int back = (int)(scrollPx / lh) + (paused ? total - pausedTotal : 0);
  if (back > total - rowsFit) back = total - rowsFit > 0 ? total - rowsFit : 0;
  if (back < 0) back = 0;
  int n = usbtool::lines(buf, rowsFit, back);
  float ty = y + K(14);
  RGB ink = TH.light ? hex(0xE8E8E8) : TH.ink;
  for (int i = 0; i < n; ++i) {
    RGB c = buf[i].color == 0 ? ink : lineColor(buf[i].color);
    ui::textFit(ui::MONO18, buf[i].text, x + K(18), ty, w - K(36), c);
    ty += lh;
  }
  char foot[48];
  snprintf(foot, sizeof(foot), back ? "%u bytes  ·  %d lines back" : "%u bytes", (unsigned)in.rxBytes, back);
  ui::text(ui::TEXT17, foot, x + w - K(18), y + h - K(30), TH.ink2, 2);
}

static void flashProgress(const usbtool::Info& in) {
  float w = K(620), h = K(190), x = K(640) - w / 2, y = K(360) - h / 2;
  ui::panel(x, y, w, h, K(28), TH.panel);
  ui::text(ui::TEXT32, "Flashing", x + K(32), y + K(26), TH.ink);
  char pct[8];
  snprintf(pct, sizeof(pct), "%d%%", in.flashPct < 0 ? 0 : in.flashPct);
  ui::text(ui::TEXT32, pct, x + w - K(32), y + K(26), TH.accent, 2);
  ui::bar(x + K(32), y + K(88), w - K(64), K(14), in.flashPct / 100.0f, TH.accent, TH.track);
  ui::textFit(ui::TEXT23, in.flashMsg, x + K(32), y + K(122), w - K(64), TH.ink2);
}

static void listDialog() {
  float w = K(820), h = K(600), x = K(640) - w / 2, y = K(70);
  ui::panel(x, y, w, h, K(28), TH.panel);
  ui::text(ui::TEXT32, "Flash firmware", x + K(32), y + K(26), TH.ink);
  ui::text(ui::TEXT20, "to the board on the USB-A port, from the fleet server's firmware folder", x + K(32), y + K(70), TH.ink2);
  bClose = button(x + w - K(150), y + K(20), K(120), "Close");
  nRows = 0;
  float ry = y + K(118);
  if (usbtool::firmwareLoading()) {
    ui::text(ui::TEXT26, "Loading...", x + K(32), ry, TH.ink2);
    return;
  }
  if (usbtool::firmwareError()[0]) {
    ui::textFit(ui::TEXT26, usbtool::firmwareError(), x + K(32), ry, w - K(64), TH.bad);
    return;
  }
  usbtool::FwItem it;
  for (int i = 0; i < usbtool::firmwareCount() && nRows < 7; ++i) {
    if (!usbtool::firmwareItem(i, it)) continue;
    Rect r{x + K(20), ry, w - K(40), K(64)};
    ui::panel(r.x, r.y, r.w, r.h, K(16), mix(TH.panel, TH.bgTop, 0.5f));
    char title[64], chips[64] = "";
    snprintf(title, sizeof(title), it.version[0] ? "%s  %s" : "%s", it.name, it.version);
    for (int b = 0; b < it.nBuilds; ++b) {
      if (b) strncat(chips, ", ", sizeof(chips) - strlen(chips) - 1);
      strncat(chips, it.builds[b].chip[0] ? it.builds[b].chip : "any chip", sizeof(chips) - strlen(chips) - 1);
    }
    ui::textFit(ui::TEXT26, title, r.x + K(20), r.y + K(16), r.w * 0.6f, TH.ink);
    ui::textFit(ui::TEXT20, chips, r.x + r.w - K(20), r.y + K(20), r.w * 0.35f, TH.ink2, 2);
    rows[nRows] = r;
    rowItem[nRows++] = i;
    ry += K(74);
  }
}

static void confirmDialog(const usbtool::Info& in) {
  usbtool::FwItem it;
  if (!usbtool::firmwareItem(chosen, it)) { dialog = NONE; return; }
  float w = K(700), h = K(300), x = K(640) - w / 2, y = K(360) - h / 2;
  ui::panel(x, y, w, h, K(28), TH.panel);
  char line[96];
  snprintf(line, sizeof(line), "Flash %s%s%s?", it.name, it.version[0] ? " " : "", it.version);
  ui::textFit(ui::TEXT32, line, x + K(32), y + K(30), w - K(64), TH.ink);
  snprintf(line, sizeof(line), "This replaces the firmware on the %s.", in.device[0] ? in.device : "board on the USB-A port");
  ui::textFit(ui::TEXT23, line, x + K(32), y + K(88), w - K(64), TH.ink2);
  ui::text(ui::TEXT20, "If it won't connect: hold BOOT, tap RESET, then try again.", x + K(32), y + K(126), TH.ink2);
  bCancel = button(x + w - K(400), y + h - K(92), K(170), "Cancel");
  bGo = button(x + w - K(212), y + h - K(92), K(180), "Flash", false, true);
}

void draw(float kk) {
  k = kk;
  usbtool::Info in = usbtool::info();
  bool flashing = in.state == usbtool::FLASHING;
  if (lastFlashing && !flashing) resultUntil = millis() + 8000;
  lastFlashing = flashing;
  header(in);
  terminal(in);
  if (flashing) { flashProgress(in); return; }
  if (dialog == LIST) listDialog();
  else if (dialog == CONFIRM) confirmDialog(in);
  else if ((int32_t)(resultUntil - millis()) > 0 && in.flashMsg[0]) {
    float w = ui::width(ui::TEXT26, in.flashMsg) + K(60), h = K(60);
    ui::panel(K(640) - w / 2, K(620), w, h, h / 2, in.flashOk ? TH.ok : TH.bad);
    ui::text(ui::TEXT26, in.flashMsg, K(640), K(620) + (h - ui::height(ui::TEXT26)) / 2, TH.light ? hex(0xFFFFFF) : TH.bgBottom, 1);
  }
}

bool modal() { return dialog != NONE || usbtool::info().state == usbtool::FLASHING; }

bool tap(float x, float y) {
  if (usbtool::info().state == usbtool::FLASHING) return true;
  if (dialog == LIST) {
    if (bClose.hit(x, y)) { dialog = NONE; return true; }
    for (int i = 0; i < nRows; ++i)
      if (rows[i].hit(x, y)) { chosen = rowItem[i]; dialog = CONFIRM; return true; }
    return true;
  }
  if (dialog == CONFIRM) {
    if (bGo.hit(x, y)) { usbtool::flash(chosen); dialog = NONE; }
    else if (bCancel.hit(x, y)) dialog = LIST;
    return true;
  }
  if (bFlash.hit(x, y)) { usbtool::fetchFirmware(); dialog = LIST; return true; }
  if (bPause.hit(x, y)) {
    paused = !paused;
    pausedTotal = usbtool::totalLines();
    if (!paused) scrollPx = 0;
    return true;
  }
  if (bClear.hit(x, y)) { usbtool::clear(); scrollPx = 0; pausedTotal = 0; return true; }
  if (bReset.hit(x, y)) { usbtool::resetTarget(); return true; }
  if (bBaud.hit(x, y)) {
    uint32_t b = usbtool::info().baud;
    int n = sizeof(BAUDS) / sizeof(BAUDS[0]), i = 0;
    while (i < n && BAUDS[i] != b) ++i;
    usbtool::setBaud(BAUDS[(i + 1) % n]);
    return true;
  }
  return false;
}

void drag(float dy) {
  if (dialog != NONE) return;
  scrollPx += dy;
  if (scrollPx < 0) scrollPx = 0;
}

}  // namespace usbpage
