#pragma once
#include "data.h"

namespace face {
// Draw the data face (clock, glucose, 3-hour ring, fleet stats) over the canvas.
void draw(const GlucoseData& g, const FleetData& f, const NetStatus& s, uint32_t now, int batteryPct,
          bool hideBottom = false);
// Short label at the bottom of the screen, e.g. the bowl name after switching.
void toast(const char* text, float alpha);
}

// Glucose helpers shared with the alert logic.
int glucoseDelta(const GlucoseData& g);   // mg/dL vs the reading ~5 min earlier, or INT16_MIN
