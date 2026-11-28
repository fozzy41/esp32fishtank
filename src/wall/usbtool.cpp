// USB host serial monitor + ESP flasher for the Tab5's USB-A port.
#ifndef TP_PREVIEW
#include "usbtool.h"
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <esp_http_client.h>
#include <freertos/stream_buffer.h>
#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"
#include "usb/vcp_ch34x.h"
#include "usb/vcp_cp210x.h"
#include "esp_loader.h"
#include "esp32_usb_cdc_acm_port.h"
#include "../common/settings.h"
#include "../common/fleet.h"

namespace usbtool {

static const int MAX_LINES = 600;
static Line* ring = nullptr;          // PSRAM ring of terminal lines
static int head = 0, count = 0;       // next write slot, lines stored
static Line cur;                      // line being received
static int curLen = 0;
static uint8_t curColor = 0;

static SemaphoreHandle_t lock;
static StreamBufferHandle_t rxBuf;
static QueueHandle_t cmdQ;
static Info st;
static cdc_acm_dev_hdl_t dev = nullptr;
static volatile bool devGone = false;
static bool isNativeUsb = false;

static FwItem* fw = nullptr;
static int fwCount = 0;
static volatile bool fwLoading = false;
static char fwErr[64] = "";

enum CmdType : uint8_t { CMD_BAUD, CMD_RESET, CMD_FLASH, CMD_FETCH };
struct Cmd { CmdType t; uint32_t arg; };

// ------------------------------------------------------------ terminal ---

static void pushLineLocked() {
  cur.text[curLen] = 0;
  ring[head] = cur;
  head = (head + 1) % MAX_LINES;
  if (count < MAX_LINES) ++count;
  curLen = 0;
  cur.color = curColor;
}

static void say(uint8_t color, const char* fmt, ...) {
  char msg[LINE_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  xSemaphoreTake(lock, portMAX_DELAY);
  if (curLen) pushLineLocked();
  Line l;
  snprintf(l.text, sizeof(l.text), "%s", msg);
  l.color = color;
  ring[head] = l;
  head = (head + 1) % MAX_LINES;
  if (count < MAX_LINES) ++count;
  cur.color = curColor;
  xSemaphoreGive(lock);
}

// Feed received bytes: split lines, follow ANSI colour codes, drop other escapes.
static void feed(const uint8_t* d, size_t n) {
  static int esc = 0;            // 0 none, 1 got ESC, 2 in CSI
  static int sgr = 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (size_t i = 0; i < n; ++i) {
    uint8_t c = d[i];
    if (esc == 1) { esc = c == '[' ? 2 : 0; sgr = 0; continue; }
    if (esc == 2) {
      if (c >= '0' && c <= '9') { sgr = sgr * 10 + (c - '0'); continue; }
      if (c == ';') { if (sgr >= 30 && sgr <= 37) curColor = sgr - 30 == 7 ? 0 : (uint8_t)(sgr - 30); else if (sgr == 0) curColor = 0; sgr = 0; continue; }
      if (c == 'm') {
        if (sgr >= 30 && sgr <= 37) curColor = sgr - 30 == 7 ? 0 : (uint8_t)(sgr - 30);
        else if (sgr == 0 || sgr == 39) curColor = 0;
        if (curLen == 0) cur.color = curColor;
      }
      esc = 0;
      continue;
    }
    if (c == 0x1B) { esc = 1; continue; }
    if (c == '\n') { pushLineLocked(); continue; }
    if (c == '\r') continue;
    if (c == '\t') c = ' ';
    if (c < 0x20 || c > 0x7E) c = '.';
    if (curLen == 0) cur.color = curColor;
    cur.text[curLen++] = (char)c;
    if (curLen >= LINE_LEN - 1) pushLineLocked();
  }
  st.rxBytes += n;
  xSemaphoreGive(lock);
}

int lines(Line* out, int max, int scrollBack) {
  xSemaphoreTake(lock, portMAX_DELAY);
  int avail = count + (curLen ? 1 : 0);
  int end = avail - scrollBack;          // exclusive, in "age order" 0 = oldest
  if (end < 0) end = 0;
  int start = end - max;
  if (start < 0) start = 0;
  int n = 0;
  for (int i = start; i < end; ++i) {
    if (i == count) {                    // the line still being received
      out[n] = cur;
      out[n].text[curLen] = 0;
    } else {
      out[n] = ring[(head - count + i + MAX_LINES) % MAX_LINES];
    }
    ++n;
  }
  xSemaphoreGive(lock);
  return n;
}

int totalLines() { return count + (curLen ? 1 : 0); }

void clear() {
  xSemaphoreTake(lock, portMAX_DELAY);
  head = count = curLen = 0;
  xSemaphoreGive(lock);
}

Info info() {
  xSemaphoreTake(lock, portMAX_DELAY);
  Info i = st;
  xSemaphoreGive(lock);
  return i;
}

void setPaused(bool p) { st.paused = p; }
void setBaud(uint32_t b) { Cmd c{CMD_BAUD, b}; xQueueSend(cmdQ, &c, 0); }
void resetTarget() { Cmd c{CMD_RESET, 0}; xQueueSend(cmdQ, &c, 0); }
void flash(int item) { Cmd c{CMD_FLASH, (uint32_t)item}; xQueueSend(cmdQ, &c, 0); }
void fetchFirmware() { fwLoading = true; Cmd c{CMD_FETCH, 0}; xQueueSend(cmdQ, &c, 0); }
bool firmwareLoading() { return fwLoading; }
const char* firmwareError() { return fwErr; }
int firmwareCount() { return fwCount; }
bool firmwareItem(int i, FwItem& out) {
  if (i < 0 || i >= fwCount) return false;
  xSemaphoreTake(lock, portMAX_DELAY);
  out = fw[i];
  xSemaphoreGive(lock);
  return true;
}

static void setFlash(int pct, const char* msg) {
  xSemaphoreTake(lock, portMAX_DELAY);
  st.flashPct = pct;
  if (msg) snprintf(st.flashMsg, sizeof(st.flashMsg), "%s", msg);
  xSemaphoreGive(lock);
}

// ---------------------------------------------------------------- usb ---

static void usbLibTask(void*) {
  for (;;) {
    uint32_t flags;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

static bool onData(const uint8_t* data, size_t len, void*) {
  xStreamBufferSend(rxBuf, data, len, 0);
  return true;
}

static void onEvent(const cdc_acm_host_dev_event_data_t* e, void*) {
  if (e->type == CDC_ACM_HOST_DEVICE_DISCONNECTED) {
    cdc_acm_host_close(e->data.cdc_hdl);
    devGone = true;
  }
}

static void applyBaud() {
  if (!dev) return;
  cdc_acm_line_coding_t lc = {};
  lc.dwDTERate = st.baud;
  lc.bCharFormat = 0;
  lc.bParityType = 0;
  lc.bDataBits = 8;
  cdc_acm_host_line_coding_set(dev, &lc);
}

static bool openDevice() {
  cdc_acm_host_device_config_t cfg = {};
  cfg.connection_timeout_ms = 30;
  cfg.out_buffer_size = 256;
  cfg.in_buffer_size = 0;
  cfg.event_cb = onEvent;
  cfg.data_cb = onData;
  const char* name = nullptr;
  isNativeUsb = false;
  if (cdc_acm_host_open_v1_dispatch(ESPRESSIF_VID, ESP_SERIAL_JTAG_PID, 0, &cfg, &dev) == ESP_OK) {
    name = "ESP native USB";
    isNativeUsb = true;
  } else if (cp210x_vcp_open(CP210X_PID_AUTO, 0, &cfg, &dev) == ESP_OK) {
    name = "CP210x";
  } else if (ch34x_vcp_open(CH34X_PID_AUTO, 0, &cfg, &dev) == ESP_OK) {
    name = "CH34x";
  } else if (cdc_acm_host_open_v1_dispatch(CDC_HOST_ANY_VID, CDC_HOST_ANY_PID, 0, &cfg, &dev) == ESP_OK) {
    name = "USB serial";
  }
  if (!name) { dev = nullptr; return false; }
  devGone = false;
  applyBaud();
  if (!isNativeUsb) cdc_acm_host_set_control_line_state(dev, false, false);   // let the board run
  xSemaphoreTake(lock, portMAX_DELAY);
  st.state = CONNECTED;
  snprintf(st.device, sizeof(st.device), "%s", name);
  xSemaphoreGive(lock);
  say(7, "--- %s connected at %u baud ---", name, (unsigned)st.baud);
  return true;
}

static void closeDevice() {
  if (dev && !devGone) cdc_acm_host_close(dev);
  dev = nullptr;
  devGone = false;
}

static void doReset() {
  if (!dev) return;
  cdc_acm_host_set_control_line_state(dev, false, true);   // EN low
  vTaskDelay(pdMS_TO_TICKS(120));
  cdc_acm_host_set_control_line_state(dev, false, false);
  say(7, "--- reset ---");
}

// --------------------------------------------------------------- http ---

static bool waitWifi(uint32_t ms) {
  if (WiFi.status() == WL_CONNECTED) return true;
  fleet::openForUpdates(10);
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    if (WiFi.status() == WL_CONNECTED) return true;
    vTaskDelay(pdMS_TO_TICKS(200));
  }
  return false;
}

static esp_http_client_handle_t httpOpen(const char* path, int64_t* len) {
  String url = String(FLEET_SERVER) + path;
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 4096;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return nullptr;
  if (esp_http_client_open(c, 0) != ESP_OK) { esp_http_client_cleanup(c); return nullptr; }
  *len = esp_http_client_fetch_headers(c);
  if (esp_http_client_get_status_code(c) != 200) { esp_http_client_close(c); esp_http_client_cleanup(c); return nullptr; }
  return c;
}

static void httpClose(esp_http_client_handle_t c) {
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
}

static void doFetch() {
  fwErr[0] = 0;
  if (sizeof(FLEET_SERVER) <= 1) { snprintf(fwErr, sizeof(fwErr), "Set FLEET_SERVER in secrets.h"); fwLoading = false; return; }
  if (!waitWifi(20000)) { snprintf(fwErr, sizeof(fwErr), "Wi-Fi didn't connect"); fwLoading = false; return; }
  int64_t len = 0;
  esp_http_client_handle_t c = httpOpen("/api/firmware", &len);
  if (!c) { snprintf(fwErr, sizeof(fwErr), "Fleet server unreachable"); fwLoading = false; return; }
  size_t cap = len > 0 ? (size_t)len + 1 : 32768, n = 0;
  char* body = (char*)ps_malloc(cap);
  while (body && n + 1 < cap) {
    int r = esp_http_client_read(c, body + n, cap - n - 1);
    if (r <= 0) break;
    n += r;
  }
  httpClose(c);
  if (!body) { snprintf(fwErr, sizeof(fwErr), "Out of memory"); fwLoading = false; return; }
  body[n] = 0;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, n);
  free(body);
  if (err) { snprintf(fwErr, sizeof(fwErr), "Bad firmware list"); fwLoading = false; return; }
  int k = 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (JsonObject it : doc["items"].as<JsonArray>()) {
    if (k >= 24) break;
    FwItem& f = fw[k];
    f = FwItem();
    snprintf(f.name, sizeof(f.name), "%s", (const char*)(it["name"] | "?"));
    snprintf(f.version, sizeof(f.version), "%s", (const char*)(it["version"] | ""));
    for (JsonObject b : it["builds"].as<JsonArray>()) {
      if (f.nBuilds >= 4) break;
      FwBuild& fb = f.builds[f.nBuilds];
      fb = FwBuild();
      snprintf(fb.chip, sizeof(fb.chip), "%s", (const char*)(b["chip"] | ""));
      for (JsonObject p : b["parts"].as<JsonArray>()) {
        if (fb.nParts >= 4) break;
        FwPart& fp = fb.parts[fb.nParts++];
        snprintf(fp.url, sizeof(fp.url), "%s", (const char*)(p["url"] | ""));
        fp.offset = p["offset"] | 0u;
        fp.size = p["size"] | 0u;
      }
      if (fb.nParts) ++f.nBuilds;
    }
    if (f.nBuilds) ++k;
  }
  fwCount = k;
  xSemaphoreGive(lock);
  if (!k) snprintf(fwErr, sizeof(fwErr), "No firmware in the server's firmware folder");
  fwLoading = false;
}

// -------------------------------------------------------------- flash ---

static const char* chipName(target_chip_t c) {
  switch (c) {
    case ESP8266_CHIP: return "ESP8266";
    case ESP32_CHIP: return "ESP32";
    case ESP32S2_CHIP: return "ESP32-S2";
    case ESP32C3_CHIP: return "ESP32-C3";
    case ESP32S3_CHIP: return "ESP32-S3";
    case ESP32C2_CHIP: return "ESP32-C2";
    case ESP32C5_CHIP: return "ESP32-C5";
    case ESP32H2_CHIP: return "ESP32-H2";
    case ESP32C6_CHIP: return "ESP32-C6";
    case ESP32P4_CHIP: return "ESP32-P4";
    case ESP32C61_CHIP: return "ESP32-C61";
    default: return "unknown";
  }
}

static bool flashPart(esp_loader_t* L, const FwPart& p, int partIdx, int nParts) {
  int64_t len = 0;
  esp_http_client_handle_t c = httpOpen(p.url, &len);
  if (!c || len <= 0) { if (c) httpClose(c); say(1, "flasher: can't download %s", p.url); return false; }
  const uint32_t BLOCK = 4096;
  uint32_t size = (uint32_t)len, padded = (size + 3) & ~3u;
  esp_loader_flash_cfg_t cfg = {};
  cfg.offset = p.offset;
  cfg.image_size = padded;
  cfg.block_size = BLOCK;
  if (esp_loader_flash_start(L, &cfg) != ESP_LOADER_SUCCESS) { httpClose(c); say(1, "flasher: flash start failed"); return false; }
  uint8_t* buf = (uint8_t*)malloc(BLOCK);
  uint32_t done = 0;
  bool ok = buf != nullptr;
  while (ok && done < padded) {
    uint32_t want = padded - done < BLOCK ? padded - done : BLOCK, got = 0;
    while (got < want && done + got < size) {
      int r = esp_http_client_read(c, (char*)buf + got, (int)(want - got < size - done - got ? want - got : size - done - got));
      if (r <= 0) break;
      got += r;
    }
    if (done + got < size && got < want) { ok = false; say(1, "flasher: download stopped early"); break; }
    while (got < want) buf[got++] = 0xFF;           // pad the tail to 4 bytes
    if (esp_loader_flash_write(L, &cfg, buf, want) != ESP_LOADER_SUCCESS) { ok = false; say(1, "flasher: write failed at 0x%x", (unsigned)(p.offset + done)); break; }
    done += want;
    int pct = (int)(((float)partIdx + (float)done / padded) * 100 / nParts);
    char msg[48];
    snprintf(msg, sizeof(msg), "Writing %u KB of %u KB", (unsigned)(done / 1024), (unsigned)(padded / 1024));
    setFlash(pct > 99 ? 99 : pct, msg);
  }
  free(buf);
  httpClose(c);
  if (ok && esp_loader_flash_finish(L, &cfg) != ESP_LOADER_SUCCESS) { ok = false; say(1, "flasher: verify (MD5) failed"); }
  return ok;
}

static void doFlash(int item) {
  FwItem f;
  if (!firmwareItem(item, f)) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  st.state = FLASHING;
  st.flashOk = false;
  xSemaphoreGive(lock);
  setFlash(0, "Connecting to the board");
  say(8, "flasher: %s %s", f.name, f.version);
  closeDevice();
  bool wifi = waitWifi(20000);

  esp32_usb_cdc_acm_port_t port = {};
  port.port.ops = &esp32_usb_cdc_acm_ops;
  port.device_vid = USB_VID_PID_AUTO_DETECT;
  port.device_pid = USB_VID_PID_AUTO_DETECT;
  port.connection_timeout_ms = 1000;
  port.out_buffer_size = 4096;
  esp_loader_t L;
  bool ok = false;
  const char* result = "Flash failed";
  do {
    if (!wifi) { result = "Wi-Fi didn't connect"; break; }
    if (esp_loader_init_serial(&L, &port.port) != ESP_LOADER_SUCCESS) { result = "No board on the USB port"; break; }
    esp_loader_connect_args_t args = ESP_LOADER_CONNECT_DEFAULT();
    if (esp_loader_connect_with_stub(&L, &args) != ESP_LOADER_SUCCESS &&
        esp_loader_connect(&L, &args) != ESP_LOADER_SUCCESS) {
      result = "Board didn't enter download mode (hold BOOT and tap RESET)";
      esp_loader_deinit(&L);
      break;
    }
    const char* chip = chipName(esp_loader_get_target(&L));
    say(8, "flasher: found %s", chip);
    const FwBuild* b = nullptr;
    for (int i = 0; i < f.nBuilds; ++i) if (strcasecmp(f.builds[i].chip, chip) == 0) b = &f.builds[i];
    if (!b) for (int i = 0; i < f.nBuilds; ++i) if (!f.builds[i].chip[0]) b = &f.builds[i];
    if (!b) { result = "No build for this chip"; say(1, "flasher: %s has no %s build", f.name, chip); esp_loader_deinit(&L); break; }
    esp_loader_change_transmission_rate(&L, 460800);   // ignored by native USB
    ok = true;
    for (int i = 0; ok && i < b->nParts; ++i) {
      say(8, "flasher: writing %s at 0x%x", b->parts[i].url, (unsigned)b->parts[i].offset);
      ok = flashPart(&L, b->parts[i], i, b->nParts);
    }
    if (ok) {
      esp_loader_reset_target(&L);
      result = "Done. The board is restarting";
    }
    esp_loader_deinit(&L);
  } while (false);
  say(ok ? 2 : 1, "flasher: %s", result);
  xSemaphoreTake(lock, portMAX_DELAY);
  st.state = NO_DEVICE;
  st.device[0] = 0;
  st.flashPct = -1;
  st.flashOk = ok;
  snprintf(st.flashMsg, sizeof(st.flashMsg), "%s", result);
  xSemaphoreGive(lock);
  vTaskDelay(pdMS_TO_TICKS(800));                // let the board re-enumerate
}

// --------------------------------------------------------------- task ---

static void worker(void*) {
  uint32_t lastTry = 0;
  uint8_t chunk[512];
  for (;;) {
    Cmd c;
    while (xQueueReceive(cmdQ, &c, 0) == pdTRUE) {
      if (c.t == CMD_BAUD) { st.baud = c.arg; applyBaud(); if (dev) say(7, "--- %u baud ---", (unsigned)st.baud); }
      else if (c.t == CMD_RESET) doReset();
      else if (c.t == CMD_FETCH) doFetch();
      else if (c.t == CMD_FLASH) doFlash((int)c.arg);
    }
    if (devGone && dev) {
      dev = nullptr;
      devGone = false;
      xSemaphoreTake(lock, portMAX_DELAY);
      st.state = NO_DEVICE;
      st.device[0] = 0;
      xSemaphoreGive(lock);
      say(7, "--- disconnected ---");
    }
    if (!dev && st.state != FLASHING && millis() - lastTry > 1000) {
      lastTry = millis();
      openDevice();
    }
    size_t n;
    while ((n = xStreamBufferReceive(rxBuf, chunk, sizeof(chunk), 0)) > 0) feed(chunk, n);
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}

void begin() {
  lock = xSemaphoreCreateMutex();
  ring = (Line*)ps_malloc(sizeof(Line) * MAX_LINES);
  fw = (FwItem*)ps_malloc(sizeof(FwItem) * 24);
  rxBuf = xStreamBufferCreate(32768, 1);
  cmdQ = xQueueCreate(8, sizeof(Cmd));
  if (!ring || !fw || !rxBuf || !cmdQ) { Serial.println("usbtool: out of memory"); return; }
  cur.color = 0;
  M5.Power.setUsbOutput(true);                    // 5 V on the USB-A port

  usb_host_config_t hc = {};
  hc.skip_phy_setup = false;
  hc.intr_flags = ESP_INTR_FLAG_LEVEL1;
  if (usb_host_install(&hc) != ESP_OK) { say(1, "USB host failed to start"); return; }
  xTaskCreatePinnedToCore(usbLibTask, "usb_lib", 4096, nullptr, 10, nullptr, 1);
  if (cdc_acm_host_install(nullptr) != ESP_OK) { say(1, "USB serial driver failed to start"); return; }
  xTaskCreatePinnedToCore(worker, "usbtool", 8192, nullptr, 3, nullptr, 1);
  say(7, "--- plug a board into the USB-A port ---");
}

}  // namespace usbtool
#endif  // TP_PREVIEW
