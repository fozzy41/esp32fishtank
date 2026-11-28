#pragma once
// Color themes, selectable in Settings on every display.
#include "gfx.h"

struct Theme {
  const char* name;
  RGB bgTop, bgBottom;   // page background gradient
  RGB panel;             // cards / tiles
  RGB ink, ink2;         // primary and secondary text
  RGB accent;            // progress bars, highlights
  RGB hot, hotInk, hotInk2;   // the glucose card
  RGB ok, warn, bad;     // in range / high-ish / low, services up / warn / down
  RGB track;             // empty part of rings and bars
  RGB shadow;            // text shadow over scenes
  float sceneDim;        // brightness of fish / rock pool behind data (0..1)
  bool light;            // light background: scenes fade toward paper, not black
};

namespace theme {
static const int COUNT = 5;
const Theme& get(int i);
const Theme& cur();
int index();
void set(int i);
}

// Shorthand for the current theme.
#define TH (theme::cur())
