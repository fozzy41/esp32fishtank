// Pocket face for the M5Stack StopWatch: the glucose / fleet face from the
// Tidepool design page, drawn over one of six keychain aquariums.
//
//   Feed button (left)  : drop food            (also: tap the screen)
//   Next button (right) : next bowl            (also: swipe left/right)
//   Hold next button    : data face on/off (bowl only)
//   Any button          : wakes the screen and snoozes an active alert
//
// The screen turns off after TP_SLEEP_S seconds and wakes on a button,
// a touch, lifting the watch, or a low-glucose alert.

#include <M5Unified.h>
#include <time.h>
#include <sys/time.h>
#ifndef TP_PREVIEW
#include <Preferences.h>
#endif
#include "config.h"
#include "data.h"
#include "gfx.h"
#include "bowls.h"
#include "face.h"
#ifndef TP_PREVIEW
#include "../common/ota.h"
#endif

#ifndef TP_OTA_ROLE
#define TP_OTA_ROLE "pocket"
#endif

M5Canvas canvas(&M5.Display);
float gDim = 1;

static float zoom = 1;
static bool faceOn = true;
static bool asleep = false;
static uint32_t lastInput = 0;
static uint32_t wokeAt = 0;
static uint32_t toastUntil = 0;
static const char* toastText = "";

static GlucoseData g;
static FleetData fleet;
static NetStatus net;

// ------------------------------------------------------------ alerts ---

static uint32_t lastAlertReading = 0;    // reading time that last triggered a buzz
static uint32_t snoozeUntil = 0;         // millis
static uint32_t buzzStart = 0;
static uint32_t alertAt = 0;           // millis of the last alert, 0 = none
static bool buzzing = false;

static void startBuzz() {
  buzzing = true;
  buzzStart = millis();
}

// Three pulses: 300 ms on, 200 ms off.
static void serviceBuzz() {
  if (!buzzing) return;
  uint32_t e = millis() - buzzStart;
#ifndef TP_PREVIEW
  bool on = e < 1500 && (e % 500) < 300;
  M5.Power.setVibration(on ? 200 : 0);
#endif
  if (e >= 1500) buzzing = false;
}

static void checkAlert() {
  if (!g.valid || g.n == 0 || net.demo) return;
  const Reading& r = g.r[0];
  if (r.t == lastAlertReading) return;
  int d = glucoseDelta(g);
  bool low = r.sgv <= TP_ALERT_LOW;
  bool falling = d != INT16_MIN && d <= -TP_ALERT_FALL && r.sgv < TP_ALERT_FALL_BELOW;
  uint32_t now = nowEpoch();
  bool fresh = now == 0 || now - r.t < 15 * 60;
  if ((low || falling) && fresh) {
    lastAlertReading = r.t;
    alertAt = millis() | 1;
    if ((int32_t)(millis() - snoozeUntil) >= 0) {
      startBuzz();
      faceOn = true;
      asleep = false;
      M5.Display.wakeup();
      M5.Display.setBrightness(TP_BRIGHTNESS);
      lastInput = millis();
    }
  }
}

// ----------------------------------------------------------- settings --

static void saveSettings() {
#ifndef TP_PREVIEW
  Preferences p;
  p.begin("pocket", false);
  p.putUChar("bowl", bowls::current());
  p.putBool("face", faceOn);
  p.end();
#endif
}

static int loadBowl() {
#ifndef TP_PREVIEW
  Preferences p;
  p.begin("pocket", true);
  int b = p.getUChar("bowl", 0);
  faceOn = p.getBool("face", true);
  p.end();
  return b;
#else
  return 0;
#endif
}

static void showToast(const char* t) {
  toastText = t;
  toastUntil = millis() + 1600;
}

// --------------------------------------------------------------- clock --

// The RTC keeps UTC so the clock is right at boot before Wi-Fi connects.
static void clockBegin() {
  setenv("TZ", TP_TZ, 1);
  tzset();
#ifndef TP_PREVIEW
  if (M5.Rtc.isEnabled()) {
    m5::rtc_datetime_t dt;
    if (M5.Rtc.getDateTime(&dt) && dt.date.year >= 2025) {
      struct tm t = {};
      t.tm_year = dt.date.year - 1900; t.tm_mon = dt.date.month - 1; t.tm_mday = dt.date.date;
      t.tm_hour = dt.time.hours; t.tm_min = dt.time.minutes; t.tm_sec = dt.time.seconds;
      setenv("TZ", "UTC0", 1); tzset();
      time_t epoch = mktime(&t);
      setenv("TZ", TP_TZ, 1); tzset();
      struct timeval tv = {epoch, 0};
      settimeofday(&tv, nullptr);
    }
  }
#endif
}

static void clockService() {
#ifndef TP_PREVIEW
  static bool rtcWritten = false;
  if (!rtcWritten && net.timeSynced && M5.Rtc.isEnabled()) {
    time_t now = time(nullptr);
    struct tm utc;
    gmtime_r(&now, &utc);
    M5.Rtc.setDateTime(&utc);
    rtcWritten = true;
  }
#endif
}

// --------------------------------------------------------------- input --

static bool liftMoved() {
#ifndef TP_PREVIEW
  static float liftBase = 1;
  if (!M5.Imu.isEnabled()) return false;
  float ax, ay, az;
  if (!M5.Imu.getAccel(&ax, &ay, &az)) return false;
  float mag = sqrtf(ax * ax + ay * ay + az * az);
  float tilt = az / (mag + 0.001f);
  bool moved = fabsf(tilt - liftBase) > 0.35f;
  liftBase = lerpf(liftBase, tilt, 0.05f);
  return moved;
#else
  return false;
#endif
}

static void wake() {
  if (asleep) {
    asleep = false;
    M5.Display.wakeup();
    M5.Display.setBrightness(TP_BRIGHTNESS);
    wokeAt = millis();
  }
  lastInput = millis();
}

static void handleInput() {
  auto& feedBtn = TP_SWAP_BUTTONS ? M5.BtnB : M5.BtnA;
  auto& nextBtn = TP_SWAP_BUTTONS ? M5.BtnA : M5.BtnB;
  bool any = feedBtn.wasPressed() || nextBtn.wasPressed();
  // A press only snoozes if an alert went off in the last 6 minutes.
  if (any && alertAt && millis() - alertAt < 6 * 60000u) {
    snoozeUntil = millis() + TP_SNOOZE_MIN * 60000u;
    buzzing = false;
    alertAt = 0;
  }

  if (asleep) {
    // While asleep, the first press only wakes the screen.
    if (any || (M5.Touch.isEnabled() && M5.Touch.getCount() > 0) || liftMoved()) wake();
    return;
  }
  if (any) lastInput = millis();
  if (millis() - wokeAt < 700) return;   // the press that woke us isn't an action

  float cw = canvas.width();
  if (feedBtn.wasClicked()) bowls::feed(cw * 0.5f, cw * 0.3f);
  if (nextBtn.wasClicked()) {
    bowls::select(bowls::current() + 1);
    showToast(bowls::name(bowls::current()));
    saveSettings();
  }
  if (nextBtn.wasHold()) {
    faceOn = !faceOn;
    showToast(faceOn ? "Data face" : "Bowl only");
    saveSettings();
  }

  if (M5.Touch.isEnabled()) {
    auto d = M5.Touch.getDetail();
    if (d.isPressed()) lastInput = millis();
    if (d.wasFlicked() && abs(d.distanceX()) > 40) {
      bowls::select(bowls::current() + (d.distanceX() < 0 ? 1 : -1));
      showToast(bowls::name(bowls::current()));
      saveSettings();
    } else if (d.wasClicked()) {
      bowls::feed(d.x / zoom, d.y / zoom);
    }
  }
  liftMoved();   // keep the baseline current while awake
}

// ------------------------------------------------------------- arduino --

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5.begin(cfg);
  M5.Display.setBrightness(TP_BRIGHTNESS);
  M5.Display.fillScreen(TFT_BLACK);

  int dw = M5.Display.width(), dh = M5.Display.height();
  canvas.setColorDepth(16);
  canvas.setPsram(true);
  int scale = 1;
  while (!canvas.createSprite((dw + scale - 1) / scale, (dh + scale - 1) / scale)) {
    if (++scale > 4) { M5.Display.drawString("Out of memory", 10, 10); for (;;) delay(1000); }
  }
  zoom = scale;
  Serial.printf("pocket: display %dx%d, canvas %dx%d\n", dw, dh, canvas.width(), canvas.height());

  clockBegin();
#ifndef TP_PREVIEW
  ota::begin(TP_OTA_ROLE, false);   // Wi-Fi is started by the network task
#endif
  dataBegin();
  bowls::select(loadBowl());
  lastInput = millis();
}

void loop() {
  static uint32_t last = millis();
  static uint32_t fpsT = millis();
  static int frames = 0;

#ifndef TP_PREVIEW
  ota::loop();
  if (ota::busy()) {             // keep the update progress on screen
    lastInput = millis();
    last = millis();
    delay(1);
    return;
  }
#endif
  M5.update();
  handleInput();

  dataSnapshot(g, fleet, net);
  checkAlert();
  serviceBuzz();
  clockService();

  if (!asleep && TP_SLEEP_S > 0 && !buzzing && millis() - lastInput > TP_SLEEP_S * 1000u) {
    asleep = true;
    M5.Display.setBrightness(0);
    M5.Display.sleep();
  }
  if (asleep) {
    delay(40);
    last = millis();
    return;
  }

  uint32_t now = millis();
  float dt = clampf((now - last) / 1000.0f, 0, 0.1f);
  last = now;

  bowls::tick(dt);
  gDim = faceOn ? 0.5f : 1.0f;
  bowls::draw();
  gDim = 1;
  bool toasting = (int32_t)(toastUntil - now) > 0;
  if (faceOn) {
    int bat = -1;
#ifndef TP_PREVIEW
    bat = M5.Power.getBatteryLevel();
    if (bat > 100) bat = -1;
#endif
    face::draw(g, fleet, net, nowEpoch(), bat, toasting);
  }
  if (toasting) face::toast(toastText, clampf((toastUntil - now) / 300.0f, 0, 1));

  M5.Display.startWrite();
  if (zoom == 1) canvas.pushSprite(0, 0);
  else canvas.pushRotateZoom(&M5.Display, M5.Display.width() * 0.5f, M5.Display.height() * 0.5f, 0, zoom, zoom);
  M5.Display.endWrite();

  ++frames;
  if (now - fpsT >= 10000) {
    Serial.printf("pocket: %.1f fps\n", frames * 1000.0f / (now - fpsT));
    frames = 0;
    fpsT = now;
  }
}
