// Pocket face for the M5Stack StopWatch.
//
// Pages: Glucose · Next up · Agenda · Lab & weather · Bowl only,
// drawn over one of seven aquariums (or the plain theme background).
//
//   Feed button (left)   click: drop food        hold: Settings
//   Next button (right)  click: next page        hold: next bowl
//   Touch                tap: food   swipe up/down: page   swipe left/right: bowl
//                        long-press: Settings
//   Any button           wakes the screen and snoozes an active alert
//
// Data arrives over Bluetooth from the fleet server, with Wi-Fi as fallback.

#include <M5Unified.h>
#include "config.h"
#include "../common/gfx.h"
#include "../common/theme.h"
#include "../common/ui.h"
#include "../common/prefs.h"
#include "../common/menu.h"
#include "../common/widgets.h"
#include "../common/fleet.h"
#ifndef TP_PREVIEW
#include "../common/ota.h"
#endif
#include "bowls.h"
#include "face.h"

M5Canvas canvas(&M5.Display);

static float zoom = 1;
static bool asleep = false;
static uint32_t lastInput = 0, wokeAt = 0;
static uint32_t toastUntil = 0;
static const char* toastText = "";
static int page = face::GLUCOSE;

static fleet::Snapshot snap;
static fleet::Status linkSt;

// ------------------------------------------------------------ alerts ---

static uint32_t lastAlertReading = 0;
static uint32_t snoozeUntil = 0;
static uint32_t buzzStart = 0, alertAt = 0;
static bool buzzing = false;

static void serviceBuzz() {
  if (!buzzing) return;
  uint32_t e = millis() - buzzStart;
#ifndef TP_PREVIEW
  bool on = e < 1500 && (e % 500) < 300;
  M5.Power.setVibration(on ? 200 : 0);
#endif
  if (e >= 1500) buzzing = false;
}

static void wake() {
  if (asleep) {
    asleep = false;
    M5.Display.wakeup();
    M5.Display.setBrightness(prefs::brightness());
    wokeAt = millis();
  }
  lastInput = millis();
}

static void checkAlert() {
  const fleet::Glucose& g = snap.g;
  if (!g.valid || linkSt.source == fleet::SRC_DEMO) return;
  const fleet::Reading& r = g.r[0];
  if (r.t == lastAlertReading) return;
  int d = w::glucoseDelta(g);
  bool low = r.sgv <= TP_ALERT_LOW;
  bool falling = d != INT16_MIN && d <= -TP_ALERT_FALL && r.sgv < TP_ALERT_FALL_BELOW;
  uint32_t now = fleet::now();
  bool fresh = now == 0 || now - r.t < 15 * 60;
  if ((low || falling) && fresh) {
    lastAlertReading = r.t;
    alertAt = millis() | 1;
    if ((int32_t)(millis() - snoozeUntil) >= 0) {
      buzzing = true;
      buzzStart = millis();
      page = face::GLUCOSE;
      wake();
    }
  }
}

static void showToast(const char* t) {
  toastText = t;
  toastUntil = millis() + 1600;
}

static void setPage(int p) {
  page = (p % face::PAGE_COUNT + face::PAGE_COUNT) % face::PAGE_COUNT;
  prefs::p.page = page;
  prefs::save();
  showToast(face::pageName(page));
}

static void setBowl(int b) {
  bowls::select(b);
  prefs::p.bowl = bowls::current();
  prefs::save();
  showToast(bowls::name(bowls::current()));
}

static void applyPrefs() {
  theme::set(prefs::p.theme);
  M5.Display.setBrightness(prefs::brightness());
}

// --------------------------------------------------------------- input --

static bool liftMoved() {
#ifndef TP_PREVIEW
  static float base = 1;
  if (!M5.Imu.isEnabled()) return false;
  float ax, ay, az;
  if (!M5.Imu.getAccel(&ax, &ay, &az)) return false;
  float mag = sqrtf(ax * ax + ay * ay + az * az);
  float tilt = az / (mag + 0.001f);
  bool moved = fabsf(tilt - base) > 0.35f;
  base = lerpf(base, tilt, 0.05f);
  return moved;
#else
  return false;
#endif
}

static void handleInput() {
  auto& feedBtn = TP_SWAP_BUTTONS ? M5.BtnB : M5.BtnA;
  auto& nextBtn = TP_SWAP_BUTTONS ? M5.BtnA : M5.BtnB;
  bool any = feedBtn.wasPressed() || nextBtn.wasPressed();
  if (any && alertAt && millis() - alertAt < 6 * 60000u) {   // acknowledge the alert
    snoozeUntil = millis() + TP_SNOOZE_MIN * 60000u;
    buzzing = false;
    alertAt = 0;
  }
  if (asleep) {
    if (any || (M5.Touch.isEnabled() && M5.Touch.getCount() > 0) || liftMoved()) wake();
    return;
  }
  if (any) lastInput = millis();
  if (millis() - wokeAt < 700) return;   // the press that woke us isn't an action

  float cw = canvas.width();
  auto touch = M5.Touch.getDetail();   // a copy; all-false when there's no touch screen
  if (M5.Touch.isEnabled() && touch.isPressed()) lastInput = millis();

  if (menu::isOpen()) {
    if (feedBtn.wasClicked()) menu::input(menu::M_CHANGE);
    if (nextBtn.wasClicked()) menu::input(menu::M_NEXT);
    if (feedBtn.wasHold() || nextBtn.wasHold()) menu::input(menu::M_BACK);
    if (M5.Touch.isEnabled() && touch.wasClicked()) menu::input(menu::M_NONE, touch.x / zoom, touch.y / zoom);
    if (M5.Touch.isEnabled() && touch.wasFlicked() && touch.distanceY() > 40) menu::input(menu::M_BACK);
    if (menu::takeChanged()) applyPrefs();
    return;
  }

  if (feedBtn.wasClicked()) bowls::feed(cw * 0.5f, cw * 0.3f);
  if (feedBtn.wasHold()) menu::open();
  if (nextBtn.wasClicked()) setPage(page + 1);
  if (nextBtn.wasHold()) setBowl(bowls::current() + 1);

  if (M5.Touch.isEnabled()) {
    if (touch.wasFlicked()) {
      int dx = touch.distanceX(), dy = touch.distanceY();
      if (abs(dx) > abs(dy) && abs(dx) > 40) setBowl(bowls::current() + (dx < 0 ? 1 : -1));
      else if (abs(dy) > 40) setPage(page + (dy < 0 ? 1 : -1));
    } else if (touch.wasHold()) {
      menu::open();
    } else if (touch.wasClicked()) {
      bowls::feed(touch.x / zoom, touch.y / zoom);
    }
  }
  liftMoved();
}

// ------------------------------------------------------------- arduino --

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5.begin(cfg);

  Prefs d;
  d.sleep = 1;   // 20 s: it's a watch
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
  ui::begin();
  fleet::begin("pocket");
  page = prefs::p.page % face::PAGE_COUNT;
  bowls::select(prefs::p.bowl);
  lastInput = millis();
}

void loop() {
  static uint32_t last = millis();
  static uint32_t fpsT = millis();
  static int frames = 0;

#ifndef TP_PREVIEW
  ota::loop();
  if (ota::busy()) {             // keep the update progress on screen
    lastInput = last = millis();
    delay(1);
    return;
  }
  int bat = M5.Power.getBatteryLevel();
  if (bat > 100) bat = -1;
#else
  int bat = 82;
#endif
  fleet::setBattery(bat);

  M5.update();
  handleInput();
  fleet::get(snap, linkSt);
  checkAlert();
  serviceBuzz();

  uint32_t sleepMs = prefs::sleepMs();
  if (!asleep && sleepMs && !buzzing && !menu::isOpen() && millis() - lastInput > sleepMs) {
    asleep = true;
    M5.Display.setBrightness(0);
    M5.Display.sleep();
  }
  if (asleep) {
    delay(40);
    last = millis();
    return;
  }

  uint32_t ms = millis();
  float dt = clampf((ms - last) / 1000.0f, 0, 0.1f);
  last = ms;
  uint32_t now = fleet::now();

  if (menu::isOpen()) {
    menu::draw();
  } else {
    bowls::tick(dt);
    bool scene = prefs::p.scene || page == face::BOWL;
    if (scene) {
      gDim = page == face::BOWL ? 1.0f : TH.sceneDim;
      bowls::draw();
      gDim = 1;
    } else {
      ui::background();
    }
    bool toasting = (int32_t)(toastUntil - ms) > 0;
    face::draw(page, snap, linkSt, now, bat, toasting);
    if (toasting) face::toast(toastText, clampf((toastUntil - ms) / 300.0f, 0, 1));
  }

  M5.Display.startWrite();
  if (zoom == 1) canvas.pushSprite(0, 0);
  else canvas.pushRotateZoom(&M5.Display, M5.Display.width() * 0.5f, M5.Display.height() * 0.5f, 0, zoom, zoom);
  M5.Display.endWrite();

  ++frames;
  if (ms - fpsT >= 10000) {
    Serial.printf("pocket: %.1f fps, linkSt %s\n", frames * 1000.0f / (ms - fpsT), fleet::sourceName(linkSt.source));
    frames = 0;
    fpsT = ms;
  }
}
