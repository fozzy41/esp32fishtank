#include "theme.h"

float gDim = 1;
RGB gDimTo = {0, 0, 0};

static const Theme themes[theme::COUNT] = {
  // Deep water: the default from the design page.
  {"Deep water", hex(0x061A2B), hex(0x020C14), hex(0x0F3047), hex(0xE8F1F5), hex(0x9FB6C4), hex(0x5DD3C0),
   hex(0xF2B35C), hex(0x1B1206), hex(0x4A3714), hex(0x5DD3C0), hex(0xF2B35C), hex(0xE86A5B), hex(0x1C2A36),
   hex(0x000000), 0.5f, false},
  // 90s jet ski: the second theme on the design page.
  {"90s jet ski", hex(0x14052B), hex(0x0A0218), hex(0x2A0F4E), hex(0xF4ECFF), hex(0xB59BD6), hex(0x1FE0D0),
   hex(0xFF2D95), hex(0xFFFFFF), hex(0xFFD1E8), hex(0x1FE0D0), hex(0xFFD23F), hex(0xFF5A5A), hex(0x3C1A6B),
   hex(0x0A0218), 0.55f, false},
  // Midnight: pure black for AMOLED battery life, white text.
  {"Midnight", hex(0x000000), hex(0x000000), hex(0x141414), hex(0xFFFFFF), hex(0x8A8A8A), hex(0xFFFFFF),
   hex(0x1F1F1F), hex(0xFFFFFF), hex(0xA0A0A0), hex(0x7CE0B8), hex(0xFFC857), hex(0xFF6B6B), hex(0x222222),
   hex(0x000000), 0.35f, false},
  // Night: warm red on black for the bedside; no blue light.
  {"Night", hex(0x000000), hex(0x000000), hex(0x1A0604), hex(0xFF6A4D), hex(0xA8442F), hex(0xFF6A4D),
   hex(0x3A0D07), hex(0xFF8A6B), hex(0xC0553D), hex(0xC96A3B), hex(0xFF9A4D), hex(0xFF3B30), hex(0x2A0A06),
   hex(0x000000), 0.22f, false},
  // Paper: light, calm, like the e-ink brain map.
  {"Paper", hex(0xF4F1EA), hex(0xE4DFD3), hex(0xFFFFFF), hex(0x161616), hex(0x5A5A5A), hex(0x0F766E),
   hex(0xF2B35C), hex(0x1B1206), hex(0x4A3714), hex(0x0F766E), hex(0xB45309), hex(0xB91C1C), hex(0xD6D0C2),
   hex(0xFFFFFF), 0.35f, true},
};

static int curIdx = 0;

const Theme& theme::get(int i) { return themes[(i % COUNT + COUNT) % COUNT]; }
const Theme& theme::cur() { return themes[curIdx]; }
int theme::index() { return curIdx; }
void theme::set(int i) {
  curIdx = (i % COUNT + COUNT) % COUNT;
  gDimTo = themes[curIdx].light ? themes[curIdx].bgTop : RGB{0, 0, 0};
}
