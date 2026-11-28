#pragma once
// Smooth text and small widgets. All text uses Outfit, pre-rendered at exact
// pixel sizes (see tools/mkfont.py), so nothing is scaled and nothing is jagged.
#include "gfx.h"
#include "theme.h"

namespace ui {

enum Font : uint8_t {
  TEXT11, TEXT13, TEXT15, TEXT17, TEXT20, TEXT23, TEXT26, TEXT32,
  NUM22, NUM34, NUM48, NUM134,
  LIGHT40, LIGHT46, LIGHT154,
  MONO18,   // Roboto Mono, for the Tab5's serial terminal
  FONT_COUNT
};

void begin();                                  // load fonts (call once)
void font(Font f);                             // select font on the canvas
// Pick the text font closest to px (for layouts that scale with the screen).
Font textFont(float px);

float width(Font f, const char* s);
int height(Font f);

// Draw text. align: 0 = left, 1 = centre, 2 = right; y is the top of the text.
// Returns the width drawn.
float text(Font f, const char* s, float x, float y, RGB c, int align = 0, bool shadow = false);
// Text clipped with "..." to fit maxW.
float textFit(Font f, const char* s, float x, float y, float maxW, RGB c, int align = 0, bool shadow = false);

// Rounded card / tile in the theme's panel color.
void panel(float x, float y, float w, float h, float r, RGB c);
// Horizontal progress bar.
void bar(float x, float y, float w, float h, float frac, RGB fill, RGB track);
// Small filled status dot.
void dot(float x, float y, float r, RGB c);
// Trend arrow for a Nightscout direction; returns false if there is none.
bool trendArrow(const char* dir, float x, float cy, float size, RGB c);
// Weather glyph for a WMO code, centred at (x, y).
void weatherIcon(int code, float x, float y, float size, RGB c);
// Wi-Fi and Bluetooth glyphs.
void wifiIcon(float x, float y, float s, RGB c);
void btIcon(float x, float y, float s, RGB c);

// Page background: the theme gradient.
void background();

}  // namespace ui
