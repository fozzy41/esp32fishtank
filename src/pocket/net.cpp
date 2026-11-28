// Network task: Wi-Fi, clock sync, Nightscout and the optional fleet server.
// Runs on core 0 so slow HTTPS requests never stall the animation.
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <ArduinoJson.h>
#include "config.h"
#include "data.h"
#include "demo.h"

static SemaphoreHandle_t lock;
static GlucoseData gShared;
static FleetData fShared;
static NetStatus sShared;

static const bool haveWifi = sizeof(WIFI_SSID) > 1;
static const bool haveNs = sizeof(NIGHTSCOUT_URL) > 1;
static const bool haveFleet = sizeof(FLEET_URL) > 1;

uint32_t nowEpoch() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)t : 0;
}

static void setError(const char* msg) {
  xSemaphoreTake(lock, portMAX_DELAY);
  snprintf(sShared.error, sizeof(sShared.error), "%s", msg);
  xSemaphoreGive(lock);
  Serial.printf("net: %s\n", msg);
}

// GET a URL into a PSRAM buffer. Certificates are checked against the
// ESP-IDF root bundle, so the Nightscout token is never sent to an impostor.
static char* httpGet(const char* url, int* status) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 12000;
  cfg.buffer_size = 2048;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return nullptr;
  esp_http_client_set_header(c, "Accept", "application/json");
  char* buf = nullptr;
  *status = 0;
  if (esp_http_client_open(c, 0) == ESP_OK) {
    int64_t len = esp_http_client_fetch_headers(c);
    *status = esp_http_client_get_status_code(c);
    size_t cap = len > 0 ? (size_t)len + 1 : 16384, n = 0;
    buf = (char*)ps_malloc(cap);
    while (buf) {
      if (n + 1024 >= cap) {
        cap *= 2;
        char* nb = (char*)ps_realloc(buf, cap);
        if (!nb) { free(buf); buf = nullptr; break; }
        buf = nb;
      }
      int r = esp_http_client_read(c, buf + n, cap - n - 1);
      if (r <= 0) break;
      n += r;
    }
    if (buf) buf[n] = 0;
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  return buf;
}

static void fetchNightscout() {
  // 288 readings = 24 h, enough for time in range; the ring uses the newest 36.
  String url = String(NIGHTSCOUT_URL) + "/api/v1/entries/sgv.json?count=288";
  if (sizeof(NIGHTSCOUT_TOKEN) > 1) url += String("&token=") + NIGHTSCOUT_TOKEN;
  int status;
  char* body = httpGet(url.c_str(), &status);
  if (!body || status != 200) {
    char msg[40];
    snprintf(msg, sizeof(msg), status == 401 ? "Nightscout: bad token" : "Nightscout: HTTP %d", status);
    setError(msg);
    free(body);
    return;
  }

  JsonDocument filter;
  filter[0]["sgv"] = true;
  filter[0]["date"] = true;
  filter[0]["direction"] = true;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  free(body);
  if (err || !doc.is<JsonArray>()) { setError("Nightscout: bad JSON"); return; }

  GlucoseData g;
  JsonArray arr = doc.as<JsonArray>();
  uint32_t newest = 0;
  int inRange = 0, total = 0;
  for (JsonObject e : arr) {
    int sgv = e["sgv"] | 0;
    uint32_t t = (uint32_t)((e["date"] | (uint64_t)0) / 1000);
    if (sgv < 20 || sgv > 600 || t == 0) continue;
    if (newest == 0) {
      newest = t;
      snprintf(g.direction, sizeof(g.direction), "%s", (const char*)(e["direction"] | ""));
    }
    if (newest - t <= 86400) {
      ++total;
      if (sgv >= TP_LOW && sgv <= TP_HIGH) ++inRange;
    }
    if (g.n < MAX_READINGS) g.r[g.n++] = {t, (uint16_t)sgv};
  }
  if (g.n == 0) { setError("Nightscout: no readings"); return; }
  g.tirPct = total ? (inRange * 100 + total / 2) / total : -1;
  g.valid = true;

  xSemaphoreTake(lock, portMAX_DELAY);
  gShared = g;
  sShared.error[0] = 0;
  xSemaphoreGive(lock);
  Serial.printf("net: glucose %d (%s), %d readings, TIR %d%%\n", g.r[0].sgv, g.direction, total, g.tirPct);
}

static void fetchFleet() {
  int status;
  char* body = httpGet(FLEET_URL, &status);
  if (!body || status != 200) { free(body); setError("Fleet server unreachable"); return; }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  free(body);
  if (err) { setError("Fleet: bad JSON"); return; }
  FleetData f;
  f.cpu = doc["cpu"] | -1;
  f.temp = doc["temp"] | -1;
  f.disk = doc["disk"] | -1;
  f.mem = doc["mem"] | -1;
  f.servicesUp = doc["services_up"] | -1;
  f.servicesDown = doc["services_down"] | 0;
  f.weatherF = doc["weather_f"] | -999;
  snprintf(f.note, sizeof(f.note), "%s", (const char*)(doc["note"] | ""));
  f.noteWarn = strcmp(doc["note_level"] | "", "warn") == 0;
  f.valid = true;
  xSemaphoreTake(lock, portMAX_DELAY);
  fShared = f;
  xSemaphoreGive(lock);
}

static void netTask(void*) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTzTime(TP_TZ, "pool.ntp.org", "time.nist.gov");

  uint32_t lastPoll = 0;
  bool polled = false;
  for (;;) {
    bool up = WiFi.status() == WL_CONNECTED;
    xSemaphoreTake(lock, portMAX_DELAY);
    sShared.wifiUp = up;
    sShared.timeSynced = nowEpoch() != 0;
    xSemaphoreGive(lock);

    if (up && (!polled || millis() - lastPoll >= TP_POLL_S * 1000u)) {
      polled = true;
      lastPoll = millis();
      if (haveNs) fetchNightscout();
      if (haveFleet) fetchFleet();
    }
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

void dataBegin() {
  lock = xSemaphoreCreateMutex();
  sShared.wifiConfigured = haveWifi;
  sShared.demo = !(haveWifi && haveNs);
  if (haveWifi) xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 1, nullptr, 0);
}

void dataSnapshot(GlucoseData& g, FleetData& f, NetStatus& s) {
  xSemaphoreTake(lock, portMAX_DELAY);
  g = gShared;
  f = fShared;
  s = sShared;
  xSemaphoreGive(lock);
  if (s.demo) {
    FleetData df;
    demoFill(g, df, nowEpoch());
    if (!haveFleet) f = df;
  }
}
