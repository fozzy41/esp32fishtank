#pragma once
#include "../common/fleet.h"

namespace face {

enum Page { GLUCOSE, NEXT, AGENDA, LAB, BOWL, PAGE_COUNT };
const char* pageName(int p);

// Draw a page's data over whatever is already on the canvas (bowl or plain).
void draw(int page, const fleet::Snapshot& s, const fleet::Status& st, uint32_t now, int batteryPct, bool hideBottom);
// Short pill-shaped label near the bottom, e.g. the bowl name after switching.
void toast(const char* text, float alpha);

}  // namespace face
