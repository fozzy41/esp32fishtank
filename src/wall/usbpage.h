#pragma once
// The Tab5's USB page: serial monitor and flasher UI over usbtool.
namespace usbpage {
void draw(float k);                 // k = canvas width / 1280
bool tap(float x, float y);         // returns true if the tap was used
void drag(float dy);                // scroll the terminal (canvas pixels)
bool modal();                       // a dialog is open (don't change page on swipe)
}
