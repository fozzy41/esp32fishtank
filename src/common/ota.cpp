#include "ota.h"
#include <M5Unified.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <HTTPUpdateServer.h>
#include <Update.h>
#include "settings.h"

namespace ota {

static const bool haveWifi = sizeof(WIFI_SSID) > 1;
static const bool havePass = sizeof(OTA_PASSWORD) > 1;

static char host[40] = "tidepool";
static const char* roleName = "";
static bool started = false, warned = false;
static bool active = false, pushing = false;
static int lastPct = -1;
static uint32_t lastProgressMs = 0;
static WebServer* web = nullptr;
static HTTPUpdateServer* updater = nullptr;

const char* hostname() { return host; }
bool busy() { return active; }

// ------------------------------------------------------------ screen ---

static void screen(const char* title, const char* detail, int pct, uint32_t accent) {
  auto& d = M5.Display;
  d.wakeup();
  d.setBrightness(150);
  int w = d.width(), h = d.height(), cx = w / 2, cy = h / 2;
  float u = (w < h ? w : h) / 240.0f;
  uint16_t acc = lgfx::color565(accent >> 16, (accent >> 8) & 0xFF, accent & 0xFF);
  uint16_t dim = lgfx::color565(28, 42, 54);
  d.startWrite();
  d.fillScreen(TFT_BLACK);
  if (pct >= 0) {
    if (w == h) {                                  // round screen: ring
      int r1 = w / 2 - (int)(6 * u), r0 = r1 - (int)(10 * u);
      d.fillArc(cx, cy, r0, r1, 0, 360, dim);
      if (pct > 0) d.fillArc(cx, cy, r0, r1, 270, 270 + 3.6f * pct, acc);
    } else {                                       // bar
      int bw = (int)(w * 0.6f), bh = (int)(10 * u), bx = cx - bw / 2, by = cy + (int)(34 * u);
      d.fillRoundRect(bx, by, bw, bh, bh / 2, dim);
      if (pct > 0) d.fillRoundRect(bx, by, bw * pct / 100, bh, bh / 2, acc);
    }
  }
  d.setTextDatum(middle_center);
  d.setFont(&fonts::DejaVu24);
  d.setTextSize(u > 1.5f ? u / 1.5f : 1);
  d.setTextColor(TFT_WHITE);
  char line[48];
  if (pct >= 0 && pct < 100) snprintf(line, sizeof(line), "%s %d%%", title, pct);
  else snprintf(line, sizeof(line), "%s", title);
  d.drawString(line, cx, cy - (int)(10 * u));
  d.setFont(&fonts::DejaVu12);
  d.setTextSize(u > 1.5f ? u / 1.5f : 1);
  d.setTextColor(lgfx::color565(159, 182, 196));
  d.drawString(detail, cx, cy + (int)(14 * u));
  d.endWrite();
}

static void progress(size_t done, size_t total) {
  // Browser uploads don't know the image size up front; use the request length.
  if (!pushing && web && web->clientContentLength() > 0) total = web->clientContentLength();
  if (total == 0) return;
  int pct = (int)(done * 100 / total);
  if (pct > 99) pct = 99;
  lastProgressMs = millis();
  if (!active) { active = true; lastPct = -1; Serial.println("ota: receiving update"); }
  if (pct != lastPct) {
    lastPct = pct;
    screen("Updating", host, pct, 0x5DD3C0);
  }
}

// ------------------------------------------------------------- start ---

static void rootPage() {
  char page[700];
  snprintf(page, sizeof(page),
           "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
           "<title>%s</title><body style='font:16px system-ui;margin:24px;background:#061A2B;color:#E8F1F5'>"
           "<h2 style='font-weight:500'>%s</h2>"
           "<p>Role: %s<br>Build: %s %s<br>IP: %s<br>Free heap: %u bytes<br>Uptime: %lu min</p>"
           "<p><a style='color:#5DD3C0' href='/update'>Upload new firmware</a> (user <b>admin</b>, your OTA password)</p>",
           host, host, roleName, __DATE__, __TIME__, WiFi.localIP().toString().c_str(),
           (unsigned)ESP.getFreeHeap(), (unsigned long)(millis() / 60000));
  web->send(200, "text/html", page);
}

static void start() {
  ArduinoOTA.setHostname(host);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { pushing = true; active = true; lastPct = -1; screen("Updating", host, 0, 0x5DD3C0); });
  ArduinoOTA.onEnd([]() { screen("Update done", "Restarting", 100, 0x5DD3C0); });
  ArduinoOTA.onError([](ota_error_t e) {
    const char* why = e == OTA_AUTH_ERROR ? "Wrong password" : e == OTA_BEGIN_ERROR ? "Not enough space"
                    : e == OTA_CONNECT_ERROR ? "Connection lost" : e == OTA_RECEIVE_ERROR ? "Transfer failed"
                    : "Image rejected";
    screen("Update failed", why, -1, 0xE86A5B);
    Serial.printf("ota: failed: %s\n", why);
    delay(2500);
    pushing = active = false;
  });
  Update.onProgress(progress);
  ArduinoOTA.begin();   // also starts mDNS as <host>.local

  if (!web) {
    web = new WebServer(80);
    updater = new HTTPUpdateServer();
    updater->setup(web, "/update", "admin", OTA_PASSWORD);
    web->on("/", rootPage);
  }
  web->begin();
  MDNS.addService("http", "tcp", 80);
  started = true;
  Serial.printf("ota: ready at %s.local (%s)\n", host, WiFi.localIP().toString().c_str());
}

void begin(const char* role, bool startWifi) {
  roleName = role;
  if (sizeof(OTA_HOSTNAME) > 1) snprintf(host, sizeof(host), "%s", OTA_HOSTNAME);
  else snprintf(host, sizeof(host), "tidepool-%s", role);
  if (!haveWifi) {
    Serial.println("ota: off (no Wi-Fi in secrets.h); update over USB");
    return;
  }
  WiFi.setHostname(host);
  if (startWifi) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

void loop() {
  if (!haveWifi) return;
  if (!started) {
    if (WiFi.status() != WL_CONNECTED) return;
    if (!havePass) {
      if (!warned) { Serial.println("ota: off (set OTA_PASSWORD in secrets.h)"); warned = true; }
      return;
    }
    start();
  }
  // Wi-Fi went away (e.g. turned off because Bluetooth is delivering): stop
  // listening, and start again next time it connects.
  if (WiFi.status() != WL_CONNECTED && !active) {
    ArduinoOTA.end();
    web->stop();
    started = false;
    return;
  }
  ArduinoOTA.handle();
  web->handleClient();
  // A browser upload that stalls or fails: give the screen back.
  if (active && !pushing && millis() - lastProgressMs > 5000 && !Update.isRunning()) {
    if (Update.hasError()) { screen("Update failed", Update.errorString(), -1, 0xE86A5B); delay(2500); }
    active = false;
  }
}

}  // namespace ota
