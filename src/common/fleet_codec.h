#pragma once
// Envelope decryption and snapshot parsing (docs/protocol.md). Kept free of
// Arduino and radio code so it can be tested on a desktop.
#include <stddef.h>
#include <stdint.h>
#include "fleet.h"

namespace fleet {

// Parse a 64-character hex key. Returns false if it's malformed.
bool parseKey(const char* hex, uint8_t key[32]);

// Decrypt an envelope into plaintext JSON (NUL-terminated, caller frees with free()).
// Returns nullptr if the envelope is malformed or fails authentication.
char* openEnvelope(const uint8_t* env, size_t len, const uint8_t key[32], size_t* outLen = nullptr);

// Parse snapshot JSON. seq and tz (48 bytes) are optional outputs.
bool parseSnapshot(const char* json, size_t len, Snapshot& s, uint64_t* seq, char* tz);

// Chunk reassembly for the BLE Snapshot characteristic.
struct Reassembler {
  uint8_t* buf = nullptr;     // 16 KB
  size_t cap = 0;
  uint32_t msgId = 0;
  uint16_t count = 0, got = 0;
  uint16_t chunkSize = 0;     // payload size of chunk 0 (all but the last chunk are equal)
  size_t total = 0;
  uint8_t seen[64];           // bitmap, up to 512 chunks
  bool begin(size_t capacity);
  // Feed one write. Returns true when a message is complete (buf[0..total) holds it).
  bool feed(const uint8_t* data, size_t len);
};

}  // namespace fleet
