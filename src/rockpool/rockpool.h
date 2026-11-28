#pragma once
// Animated rock pool on a tide cycle, drawn into the app's canvas.
namespace rockpool {
void begin();             // (re)build the scene for the current canvas size
void step(float dt);      // advance the simulation
void render();            // draw the whole canvas (honours gDim)
void feed(float x);       // drop food at canvas x
float tideLevel();        // 1 = high tide, 0 = low tide
bool rising();
}
