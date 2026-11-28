#include "fleet_codec.h"
#include <ArduinoJson.h>
#include <mbedtls/gcm.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
static void* bigAlloc(size_t n) {
  void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(n);
}
#else
static void* bigAlloc(size_t n) { return malloc(n); }
#endif

namespace fleet {

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseKey(const char* hex, uint8_t key[32]) {
  if (!hex || strlen(hex) != 64) return false;
  for (int i = 0; i < 32; ++i) {
    int a = hexval(hex[i * 2]), b = hexval(hex[i * 2 + 1]);
    if (a < 0 || b < 0) return false;
    key[i] = (uint8_t)(a << 4 | b);
  }
  return true;
}

char* openEnvelope(const uint8_t* env, size_t len, const uint8_t key[32], size_t* outLen) {
  static const uint8_t magic[3] = {'T', 'P', '1'};
  if (len < 3 + 12 + 16 || memcmp(env, magic, 3) != 0) return nullptr;
  size_t ctLen = len - 3 - 12 - 16;
  char* out = (char*)bigAlloc(ctLen + 1);
  if (!out) return nullptr;
  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  int rc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256);
  if (rc == 0)
    rc = mbedtls_gcm_auth_decrypt(&gcm, ctLen, env + 3, 12, magic, 3, env + len - 16, 16, env + 15, (unsigned char*)out);
  mbedtls_gcm_free(&gcm);
  if (rc != 0) { free(out); return nullptr; }
  out[ctLen] = 0;
  if (outLen) *outLen = ctLen;
  return out;
}

static void copyStr(char* dst, size_t n, const char* src) {
  snprintf(dst, n, "%s", src ? src : "");
}

bool parseSnapshot(const char* json, size_t len, Snapshot& s, uint64_t* seq, char* tz) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return false;
  if ((doc["v"] | 0) != 1) return false;
  s = Snapshot();
  s.ts = doc["ts"] | 0u;
  s.otaUntil = doc["ota"] | 0u;
  if (seq) *seq = doc["seq"] | (uint64_t)0;
  if (tz) copyStr(tz, 48, doc["tz"] | "");

  JsonObject g = doc["g"];
  if (!g.isNull()) {
    for (JsonArray r : g["sgv"].as<JsonArray>()) {
      if (s.g.n >= 40) break;
      uint32_t t = r[0] | 0u;
      int v = r[1] | 0;
      if (t && v >= 20 && v <= 600) s.g.r[s.g.n++] = {t, (uint16_t)v};
    }
    copyStr(s.g.dir, sizeof(s.g.dir), g["dir"] | "");
    s.g.tir = g["tir"] | -1;
    s.g.iob = g["iob"] | -1.0f;
    s.g.cob = g["cob"] | -1.0f;
    s.g.low = g["low"] | 70;
    s.g.high = g["high"] | 180;
    s.g.valid = s.g.n > 0;
  }

  JsonObject w = doc["w"];
  if (!w.isNull()) {
    s.w.t = w["t"] | 0; s.w.feels = w["feels"] | s.w.t;
    s.w.hi = w["hi"] | 0; s.w.lo = w["lo"] | 0;
    s.w.code = w["code"] | -1; s.w.aqi = w["aqi"] | -1;
    copyStr(s.w.desc, sizeof(s.w.desc), w["desc"] | "");
    s.w.rainAt = w["rain_at"] | 0u;
    s.w.sunset = w["sunset"] | 0u;
    const char* u = w["unit"] | "F";
    s.w.unit = u[0] ? u[0] : 'F';
    s.w.valid = !w["t"].isNull();
  }

  JsonObject l = doc["lab"];
  if (!l.isNull()) {
    s.lab.cpu = l["cpu"] | -1; s.lab.mem = l["mem"] | -1; s.lab.disk = l["disk"] | -1;
    s.lab.temp = l["temp"] | -1; s.lab.gpu = l["gpu"] | -1;
    s.lab.up = l["up"] | -1; s.lab.down = l["down"] | 0;
    for (JsonObject it : l["items"].as<JsonArray>()) {
      if (s.lab.nItems >= 8) break;
      LabItem& li = s.lab.items[s.lab.nItems++];
      copyStr(li.n, sizeof(li.n), it["n"] | "");
      li.ok = it["ok"] | true;
    }
    copyStr(s.lab.note, sizeof(s.lab.note), l["note"] | "");
    s.lab.warn = l["warn"] | false;
    s.lab.valid = true;
  }

  for (JsonObject e : doc["cal"].as<JsonArray>()) {
    if (s.nCal >= 8) break;
    Event& ev = s.cal[s.nCal++];
    ev.s = e["s"] | 0u; ev.e = e["e"] | ev.s;
    copyStr(ev.t, sizeof(ev.t), e["t"] | "");
    copyStr(ev.loc, sizeof(ev.loc), e["loc"] | "");
    ev.all = e["all"] | false;
  }
  for (JsonObject t : doc["todo"].as<JsonArray>()) {
    if (s.nTodo >= 8) break;
    Todo& td = s.todo[s.nTodo++];
    copyStr(td.t, sizeof(td.t), t["t"] | "");
    td.due = t["due"] | 0u;
    td.pri = t["pri"] | 0;
  }
  s.valid = true;
  return true;
}

bool Reassembler::begin(size_t capacity) {
  buf = (uint8_t*)bigAlloc(capacity);
  cap = buf ? capacity : 0;
  return buf != nullptr;
}

bool Reassembler::feed(const uint8_t* d, size_t len) {
  if (!buf || len < 9) return false;
  uint32_t id = d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24;
  uint16_t idx = d[4] | d[5] << 8, cnt = d[6] | d[7] << 8;
  const uint8_t* p = d + 8;
  size_t n = len - 8;
  if (cnt == 0 || cnt > 512 || idx >= cnt) return false;
  if (id != msgId || cnt != count) {               // new message: start over
    msgId = id; count = cnt; got = 0; total = 0; chunkSize = 0;
    memset(seen, 0, sizeof(seen));
  }
  if (idx + 1 < cnt) {
    if (chunkSize == 0) chunkSize = (uint16_t)n;
    if (n != chunkSize) return false;
  } else if (chunkSize == 0 && cnt > 1) {
    return false;                                   // last chunk before any full one: size unknown yet
  }
  size_t off = (size_t)idx * (cnt > 1 ? chunkSize : 0);
  if (off + n > cap) return false;
  if (seen[idx >> 3] & (1 << (idx & 7))) return false;
  memcpy(buf + off, p, n);
  seen[idx >> 3] |= 1 << (idx & 7);
  ++got;
  if (idx + 1 == cnt) total = off + n;
  if (got == count && total) { msgId = 0; count = 0; return true; }
  return false;
}

}  // namespace fleet
