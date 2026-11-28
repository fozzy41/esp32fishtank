// Fleet data link on the device: Bluetooth LE first, Wi-Fi as the fallback.
#include "fleet.h"
#include <Arduino.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <ArduinoJson.h>
#include <sys/time.h>
#include <time.h>
#include "settings.h"
#include "prefs.h"
#include "ota.h"
#include "fleet_codec.h"
#include "fleet_demo.h"

namespace fleet {

#define TP_SERVICE_UUID "7d1a0001-5c3b-4f2a-9e57-1d0c7a7e7001"
#define TP_SNAPSHOT_UUID "7d1a0002-5c3b-4f2a-9e57-1d0c7a7e7001"
#define TP_STATUS_UUID "7d1a0003-5c3b-4f2a-9e57-1d0c7a7e7001"

static const uint32_t BLE_STALE_MS = 180000;   // fall back to Wi-Fi after 3 min of silence
static const uint32_t BOOT_GRACE_MS = 30000;   // give Bluetooth this long after boot
static const uint32_t POLL_MS = 60000;
static const uint32_t WIFI_MIN_ON_MS = 60000;

static SemaphoreHandle_t lock;
static Snapshot shared;
static Status status;
static uint8_t key[32];
static bool haveKey = false;
static uint64_t lastSeq = 0;
static int battery = -1;
static const char* roleName = "";

static const bool haveWifiCfg = sizeof(WIFI_SSID) > 1;
static const bool haveServer = sizeof(FLEET_SERVER) > 1;
static const bool haveNs = sizeof(NIGHTSCOUT_URL) > 1;
static const bool tzFixed = sizeof(TP_TZ) > 1;

// Completed BLE message waiting to be decrypted by the fleet task.
static Reassembler rx;
static uint8_t* pending = nullptr;
static volatile size_t pendingLen = 0;

static BLEServer* bleServer = nullptr;

// PSRAM when the board has it (StopWatch, Tab5), internal RAM otherwise (Cardputer).
static void* pmalloc(size_t n) { void* p = ps_malloc(n); return p ? p : malloc(n); }
static void* prealloc(void* q, size_t n) { void* p = ps_realloc(q, n); return p ? p : realloc(q, n); }
static BLECharacteristic* statusChar = nullptr;
static bool bleStarted = false;

uint32_t now() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)t : 0;
}

const char* sourceName(Source s) {
  switch (s) {
    case SRC_BLE: return "Bluetooth";
    case SRC_WIFI: return "Wi-Fi";
    case SRC_NIGHTSCOUT: return "Nightscout";
    case SRC_DEMO: return "Demo";
    default: return "None";
  }
}

void setBattery(int pct) { battery = pct; }

static void setError(const char* msg) {
  xSemaphoreTake(lock, portMAX_DELAY);
  snprintf(status.error, sizeof(status.error), "%s", msg);
  xSemaphoreGive(lock);
  if (msg[0]) Serial.printf("fleet: %s\n", msg);
}

// ------------------------------------------------------------- apply ---

static void setClock(uint32_t ts) {
  uint32_t n = now();
  if (ts > 1700000000 && (n == 0 || (n > ts ? n - ts : ts - n) > 30)) {
    struct timeval tv = {(time_t)ts, 0};
    settimeofday(&tv, nullptr);
  }
}

static void applyTz(const char* tz) {
  if (tzFixed || !tz || !tz[0]) return;
  const char* curTz = getenv("TZ");
  if (curTz && strcmp(curTz, tz) == 0) return;
  setenv("TZ", tz, 1);
  tzset();
}

// Decrypt + parse an envelope and make it current. Returns true if accepted.
static bool acceptEnvelope(const uint8_t* env, size_t len, Source src) {
  if (!haveKey) return false;
  size_t jl = 0;
  char* json = openEnvelope(env, len, key, &jl);
  if (!json) { setError("Snapshot failed authentication"); return false; }
  Snapshot s;
  uint64_t seq = 0;
  char tz[48];
  bool ok = parseSnapshot(json, jl, s, &seq, tz);
  free(json);
  if (!ok) { setError("Snapshot JSON invalid"); return false; }
  if (seq <= lastSeq) return false;                       // replay or duplicate
  uint32_t n = now();
  if (n && s.ts + 1800 < n) { setError("Snapshot too old"); return false; }
  lastSeq = seq;
  setClock(s.ts);
  applyTz(tz);
  s.receivedMs = millis();
  xSemaphoreTake(lock, portMAX_DELAY);
  shared = s;
  status.source = src;
  status.timeSet = now() != 0;
  if (src == SRC_BLE) status.lastBleMs = millis();
  else status.lastWifiMs = millis();
  status.error[0] = 0;
  xSemaphoreGive(lock);

  if (statusChar) {
    char js[200];
    snprintf(js, sizeof(js), "{\"host\":\"%s\",\"role\":\"%s\",\"fw\":\"%s %s\",\"bat\":%d,\"seq\":%llu,\"wifi\":%s}",
             ota::hostname(), roleName, __DATE__, __TIME__, battery, (unsigned long long)seq,
             WiFi.status() == WL_CONNECTED ? "true" : "false");
    statusChar->setValue((uint8_t*)js, strlen(js));
  }
  return true;
}

// ------------------------------------------------------------ bluetooth --

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { status.bleConnected = true; }
  void onDisconnect(BLEServer*) override {
    status.bleConnected = false;
    if (prefs::p.bt) BLEDevice::startAdvertising();
  }
};

class SnapshotCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    if (pendingLen) return;                         // previous one still being processed
    if (rx.feed(c->getData(), c->getLength())) {
      memcpy(pending, rx.buf, rx.total);
      pendingLen = rx.total;
    }
  }
};

static void bleStart() {
  if (!haveKey) return;
  if (!bleStarted) {
    char name[40];
    snprintf(name, sizeof(name), "TP-%s", ota::hostname());
    BLEDevice::init(name);
    BLEDevice::setMTU(517);
    bleServer = BLEDevice::createServer();
    bleServer->setCallbacks(new ServerCb());
    BLEService* svc = bleServer->createService(TP_SERVICE_UUID);
    BLECharacteristic* snap = svc->createCharacteristic(
        TP_SNAPSHOT_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
    snap->setCallbacks(new SnapshotCb());
    statusChar = svc->createCharacteristic(TP_STATUS_UUID, BLECharacteristic::PROPERTY_READ);
    statusChar->setValue("{}");
    svc->start();
    BLEAdvertising* adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(TP_SERVICE_UUID);
    adv->setScanResponse(true);
    bleStarted = true;
    Serial.printf("fleet: Bluetooth advertising as %s\n", name);
  }
  BLEDevice::startAdvertising();
  status.bleOn = true;
}

static void bleStop() {
  if (!bleStarted) return;
  BLEDevice::stopAdvertising();
  if (bleServer)
    for (auto& kv : bleServer->getPeerDevices(false)) bleServer->disconnect(kv.first);
  status.bleOn = false;
}

// ------------------------------------------------------------------ http --

static uint8_t* httpGet(const char* url, int* statusCode, size_t* outLen) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 12000;
  cfg.buffer_size = 2048;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return nullptr;
  uint8_t* buf = nullptr;
  size_t n = 0;
  *statusCode = 0;
  if (esp_http_client_open(c, 0) == ESP_OK) {
    int64_t len = esp_http_client_fetch_headers(c);
    *statusCode = esp_http_client_get_status_code(c);
    size_t cap = len > 0 ? (size_t)len + 1 : 16384;
    buf = (uint8_t*)pmalloc(cap);
    while (buf) {
      if (n + 1024 >= cap) {
        uint8_t* nb = (uint8_t*)prealloc(buf, cap * 2);
        if (!nb) { free(buf); buf = nullptr; break; }
        buf = nb;
        cap *= 2;
      }
      int r = esp_http_client_read(c, (char*)buf + n, cap - n - 1);
      if (r <= 0) break;
      n += r;
    }
    if (buf) buf[n] = 0;
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  if (outLen) *outLen = n;
  return buf;
}

static bool pollServer() {
  if (!haveServer || !haveKey) return false;
  String url = String(FLEET_SERVER) + "/api/snapshot.bin";
  int code;
  size_t len;
  uint8_t* body = httpGet(url.c_str(), &code, &len);
  bool ok = body && code == 200 && acceptEnvelope(body, len, SRC_WIFI);
  if (!ok && !(body && code == 200)) setError("Fleet server unreachable");
  free(body);
  return ok;
}

// Last resort: glucose straight from Nightscout (other sections keep their last values).
static bool pollNightscout() {
  if (!haveNs) return false;
  String url = String(NIGHTSCOUT_URL) + "/api/v1/entries/sgv.json?count=288";
  if (sizeof(NIGHTSCOUT_TOKEN) > 1) url += String("&token=") + NIGHTSCOUT_TOKEN;
  int code;
  size_t len;
  char* body = (char*)httpGet(url.c_str(), &code, &len);
  if (!body || code != 200) {
    free(body);
    setError(code == 401 ? "Nightscout: bad token" : "Nightscout unreachable");
    return false;
  }
  JsonDocument filter;
  filter[0]["sgv"] = true;
  filter[0]["date"] = true;
  filter[0]["direction"] = true;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, len, DeserializationOption::Filter(filter));
  free(body);
  if (err) { setError("Nightscout: bad JSON"); return false; }
  Glucose g;
  uint32_t newest = 0;
  int in = 0, total = 0;
  for (JsonObject e : doc.as<JsonArray>()) {
    int v = e["sgv"] | 0;
    uint32_t t = (uint32_t)((e["date"] | (uint64_t)0) / 1000);
    if (v < 20 || v > 600 || !t) continue;
    if (!newest) { newest = t; snprintf(g.dir, sizeof(g.dir), "%s", (const char*)(e["direction"] | "")); }
    if (newest - t <= 86400) { ++total; if (v >= 70 && v <= 180) ++in; }
    if (g.n < 40) g.r[g.n++] = {t, (uint16_t)v};
  }
  if (!g.n) { setError("Nightscout: no readings"); return false; }
  g.tir = total ? (in * 100 + total / 2) / total : -1;
  g.valid = true;
  xSemaphoreTake(lock, portMAX_DELAY);
  shared.g = g;
  shared.valid = true;
  shared.receivedMs = millis();
  status.source = SRC_NIGHTSCOUT;
  status.lastWifiMs = millis();
  status.error[0] = 0;
  xSemaphoreGive(lock);
  return true;
}

// ------------------------------------------------------------------ task --

static bool wifiStarted = false;
static uint32_t wifiOnSince = 0;
static bool ntpStarted = false;

static void wifiOn() {
  if (wifiStarted || !haveWifiCfg) return;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  wifiStarted = true;
  wifiOnSince = millis();
  Serial.println("fleet: Wi-Fi on");
}

static void wifiOff() {
  if (!wifiStarted) return;
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  wifiStarted = false;
  Serial.println("fleet: Wi-Fi off (Bluetooth is delivering)");
}

static void task(void*) {
  uint32_t lastPoll = 0;
  bool polledOnce = false;
  uint32_t lastDemo = 0;
  for (;;) {
    if (pendingLen) {
      acceptEnvelope(pending, pendingLen, SRC_BLE);
      pendingLen = 0;
    }

    uint32_t ms = millis();
    bool bleStale = !prefs::p.bt || !haveKey ||
                    (status.lastBleMs == 0 ? ms > BOOT_GRACE_MS : ms - status.lastBleMs > BLE_STALE_MS);
    bool otaWindow = (shared.otaUntil && now() && now() < shared.otaUntil) ||
                     (status.updatesUntilMs && (int32_t)(status.updatesUntilMs - ms) > 0);
    bool want = otaWindow || prefs::p.wifi == 1 || (prefs::p.wifi == 0 && bleStale);
    if (ota::busy()) want = true;
    if (want) wifiOn();
    else if (wifiStarted && ms - wifiOnSince > WIFI_MIN_ON_MS) wifiOff();

    bool up = wifiStarted && WiFi.status() == WL_CONNECTED;
    if (up && !ntpStarted) {
      configTzTime(tzFixed ? TP_TZ : (getenv("TZ") ? getenv("TZ") : "EST5EDT,M3.2.0,M11.1.0"), "pool.ntp.org", "time.nist.gov");
      ntpStarted = true;
    }
    if (up && (bleStale || prefs::p.wifi == 1) && (!polledOnce || ms - lastPoll >= POLL_MS)) {
      polledOnce = true;
      lastPoll = ms;
      if (!pollServer()) pollNightscout();
    }

    if (!haveKey && !haveNs && ms - lastDemo > 30000) {
      lastDemo = ms;
      Snapshot s;
      demoSnapshot(s, now());
      s.receivedMs = ms;
      xSemaphoreTake(lock, portMAX_DELAY);
      shared = s;
      status.source = SRC_DEMO;
      xSemaphoreGive(lock);
    }

    xSemaphoreTake(lock, portMAX_DELAY);
    status.wifiOn = wifiStarted;
    status.wifiUp = up;
    status.timeSet = now() != 0;
    if (up) snprintf(status.ip, sizeof(status.ip), "%s", WiFi.localIP().toString().c_str());
    else status.ip[0] = 0;
    xSemaphoreGive(lock);
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

// ---------------------------------------------------------------- public --

void begin(const char* role) {
  roleName = role;
  lock = xSemaphoreCreateMutex();
  haveKey = parseKey(FLEET_KEY, key);
  if (sizeof(FLEET_KEY) > 1 && !haveKey) Serial.println("fleet: FLEET_KEY must be 64 hex characters");
  if (tzFixed) { setenv("TZ", TP_TZ, 1); tzset(); }
  else if (!getenv("TZ")) { setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1); tzset(); }
  // Boards without PSRAM (Cardputer) take snapshots up to 8 KB; the server's
  // usual snapshot is 2-4 KB.
  size_t cap = psramFound() ? 16384 : 8192;
  rx.begin(cap);
  pending = (uint8_t*)pmalloc(cap);
  ota::begin(role, false);
  if (prefs::p.bt) bleStart();
  if (!haveKey && !haveNs) {
    Snapshot s;
    demoSnapshot(s, now());
    s.receivedMs = millis();
    shared = s;
    status.source = SRC_DEMO;
  }
  xTaskCreatePinnedToCore(task, "fleet", 16384, nullptr, 1, nullptr, 0);
}

void applyPrefs() {
  if (prefs::p.bt) bleStart();
  else bleStop();
}

void openForUpdates(uint32_t minutes) {
  xSemaphoreTake(lock, portMAX_DELAY);
  status.updatesUntilMs = millis() + minutes * 60000u;
  xSemaphoreGive(lock);
}

void get(Snapshot& s, Status& st) {
  xSemaphoreTake(lock, portMAX_DELAY);
  s = shared;
  st = status;
  xSemaphoreGive(lock);
}

}  // namespace fleet
