#pragma once
// On-device Settings screen, shared by every display. Works with touch
// (tap a row to change it), two buttons (next / change) or one button
// (click = next, hold = change).

namespace menu {

enum Action { M_NONE, M_NEXT, M_PREV, M_CHANGE, M_BACK };

void open();
bool isOpen();
void close();
// Feed an action, or a tap at canvas coordinates (tap: x >= 0).
void input(Action a, float tapX = -1, float tapY = -1);
// Draw the menu over the whole canvas.
void draw();
// Set when a setting changed that the app should re-apply (brightness, theme...).
bool takeChanged();

}  // namespace menu
