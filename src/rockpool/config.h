#pragma once
// Rock pool scene settings. Override with -D flags in platformio.ini.

// Seconds for one full tide cycle (high -> low -> high).
// 300 s is a demo-friendly pace; 44712 is a real 12 h 25 min tide.
#ifndef TP_TIDE_PERIOD_S
#define TP_TIDE_PERIOD_S 300
#endif

// Seed for the layout of rocks, kelp and anemones.
#ifndef TP_SEED
#define TP_SEED 0x7ADE9001u
#endif
