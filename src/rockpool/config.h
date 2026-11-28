#pragma once
// Tunables for the tide pool. Override any of these with -D flags in platformio.ini.

// Longest side of the off-screen canvas, in pixels. The scene is drawn at
// (display / scale) and zoomed up to the panel, so a smaller value means a
// faster, chunkier picture.
#ifndef TP_MAX_CANVAS
#define TP_MAX_CANVAS 320
#endif

// Seconds for one full tide cycle (high -> low -> high).
// 300 s is a demo-friendly pace; set to 44712 for a real 12 h 25 min tide.
#ifndef TP_TIDE_PERIOD_S
#define TP_TIDE_PERIOD_S 300
#endif

// Display brightness, 0-255.
#ifndef TP_BRIGHTNESS
#define TP_BRIGHTNESS 160
#endif

// Show the tide gauge at startup (toggle with a long press).
#ifndef TP_SHOW_HUD
#define TP_SHOW_HUD 1
#endif

// Seed for the layout of rocks, kelp and anemones.
#ifndef TP_SEED
#define TP_SEED 0x7ADE9001u
#endif
