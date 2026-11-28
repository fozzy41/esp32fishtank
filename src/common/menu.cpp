#include "menu.h"
#include "ui.h"
#include "prefs.h"
#include "fleet.h"
#include "ota.h"
#include <stdio.h>

namespace menu {

enum Item { THEME, SCENE, BT, WIFI, BRIGHT, SLEEP, UNITS, CLOCK, UPDATES, INFO, DONE, ITEM_COUNT };

static bool openNow = false;
static bool changed = false;
static int sel = 0;
static float scrollY = 0;

void open() { openNow = true; sel = 0; scrollY = 0; }
bool isOpen() { return openNow; }
void close() { openNow = false; prefs::save(); }
bool takeChanged() { bool c = changed; changed = false; return c; }

static const char* label(int i) {
  static const char* L[ITEM_COUNT] = {"Theme", "Background", "Bluetooth", "Wi-Fi", "Brightness", "Screen off",
                                      "Glucose units", "Clock", "Updates", "Link", "Done"};
  return L[i];
}

static void value(int i, char* out, size_t n) {
  Prefs& p = prefs::p;
  fleet::Snapshot s;
  fleet::Status st;
  switch (i) {
    case THEME: snprintf(out, n, "%s", theme::get(p.theme).name); break;
    case SCENE: snprintf(out, n, "%s", p.scene ? "Fish" : "Plain"); break;
    case BT: snprintf(out, n, "%s", p.bt ? "On" : "Off"); break;
    case WIFI: snprintf(out, n, "%s", p.wifi == 0 ? "Fallback" : p.wifi == 1 ? "Always on" : "Off"); break;
    case BRIGHT: snprintf(out, n, "%d%%", 20 + p.bright * 20); break;
    case SLEEP: snprintf(out, n, "%s", prefs::sleepLabel(p.sleep)); break;
    case UNITS: snprintf(out, n, "%s", p.mmol ? "mmol/L" : "mg/dL"); break;
    case CLOCK: snprintf(out, n, "%s", p.clock24 ? "24 h" : "12 h"); break;
    case UPDATES: {
      fleet::get(s, st);
      int32_t left = st.updatesUntilMs ? (int32_t)(st.updatesUntilMs - millis()) : 0;
      if (left > 0) snprintf(out, n, "Open %d min", (int)(left / 60000) + 1);
      else snprintf(out, n, "Open 15 min");
      break;
    }
    case INFO: {
      fleet::get(s, st);
      if (st.wifiUp && st.ip[0]) snprintf(out, n, "%s · %s", fleet::sourceName(st.source), st.ip);
      else snprintf(out, n, "%s", fleet::sourceName(st.source));
      break;
    }
    default: out[0] = 0;
  }
}

static void change(int i) {
  Prefs& p = prefs::p;
  switch (i) {
    case THEME: p.theme = (p.theme + 1) % theme::COUNT; theme::set(p.theme); break;
    case SCENE: p.scene ^= 1; break;
    case BT: p.bt ^= 1; fleet::applyPrefs(); break;
    case WIFI: p.wifi = (p.wifi + 1) % 3; break;
    case BRIGHT: p.bright = (p.bright + 1) % 5; break;
    case SLEEP: p.sleep = (p.sleep + 1) % prefs::SLEEP_COUNT; break;
    case UNITS: p.mmol ^= 1; break;
    case CLOCK: p.clock24 ^= 1; break;
    case UPDATES: fleet::openForUpdates(15); break;
    case DONE: close(); break;
    default: return;
  }
  changed = true;
}

// Layout: rows inside a safe area (round screens keep away from the edge).
struct Layout { float x, y, w, rowH, top; ui::Font f; bool round; };
static Layout layout() {
  float W = canvas.width(), H = canvas.height();
  bool round = W == H && W > 300;
  Layout L;
  L.round = round;
  float inset = round ? W * 0.16f : W * 0.04f;
  L.x = inset;
  L.w = W - inset * 2;
  float s = (W < H ? W : H);
  L.f = ui::textFont(s / (round ? 20 : 9.5f));
  L.rowH = ui::height(L.f) * 1.75f;
  L.top = round ? H * 0.2f : H * 0.04f + L.rowH;
  L.y = L.top;
  return L;
}

void input(Action a, float tx, float ty) {
  if (!openNow) return;
  if (tx >= 0) {
    Layout L = layout();
    int row = (int)floorf((ty - L.top + scrollY) / L.rowH);
    if (row >= 0 && row < ITEM_COUNT) { sel = row; change(row); }
    return;
  }
  switch (a) {
    case M_NEXT: sel = (sel + 1) % ITEM_COUNT; break;
    case M_PREV: sel = (sel + ITEM_COUNT - 1) % ITEM_COUNT; break;
    case M_CHANGE: change(sel); break;
    case M_BACK: close(); break;
    default: break;
  }
}

void draw() {
  ui::background();
  Layout L = layout();
  float H = canvas.height(), W = canvas.width();
  // Keep the selected row visible.
  float maxY = L.round ? H * 0.80f - L.rowH : H - L.rowH * 1.1f;   // last row's top
  float visible = maxY - L.top + L.rowH;
  float selTop = sel * L.rowH;
  if (selTop - scrollY > visible - L.rowH) scrollY = selTop - visible + L.rowH;
  if (selTop < scrollY) scrollY = selTop;

  ui::Font tf = ui::textFont(ui::height(L.f) * 1.15f);
  ui::text(tf, "Settings", W / 2, L.top - L.rowH * (L.round ? 1.15f : 1.0f), TH.ink, 1);

  char val[48];
  for (int i = 0; i < ITEM_COUNT; ++i) {
    float y = L.top + i * L.rowH - scrollY;
    if (y < L.top - L.rowH * 0.5f || y > maxY + 1) continue;
    float th = ui::height(L.f);
    if (i == sel) ui::panel(L.x - 8, y, L.w + 16, L.rowH * 0.9f, L.rowH * 0.3f, TH.panel);
    float ty = y + (L.rowH * 0.9f - th) / 2;
    RGB lc = i == DONE ? TH.accent : TH.ink;
    ui::text(L.f, label(i), L.x + 4, ty, lc);
    value(i, val, sizeof(val));
    if (val[0]) ui::textFit(L.f, val, L.x + L.w - 4, ty, L.w * 0.55f, i == sel ? TH.accent : TH.ink2, 2);
  }
}

}  // namespace menu
