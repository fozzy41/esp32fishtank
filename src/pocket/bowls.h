#pragma once
// Six keychain aquariums. Each is simulated in a 240x240 design space and
// scaled to the canvas, so they look the same as the design page.

namespace bowls {
static const int COUNT = 6;
const char* name(int i);
void select(int i);          // switch bowl (re-seeds it)
int current();
void tick(float dt);         // advance time by dt seconds (call before draw)
void draw();                 // draw the current bowl over the whole canvas
void feed(float x, float y); // drop food at canvas coordinates
}
