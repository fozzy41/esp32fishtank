#pragma once
// Formatting and composite widgets shared by the faces.
#include "ui.h"
#include "fleet.h"

namespace w {

// "2:40" / "14:40" (no am/pm); ampm() gives "AM"/"PM" or "" in 24 h mode.
void hm(uint32_t t, char* out, size_t n);
const char* ampm(uint32_t t);
// "Saturday, November 28"
void longDate(uint32_t t, char* out, size_t n);
// Glucose value / change in the user's units.
void glucose(int mgdl, char* out, size_t n);
void delta(int mgdl, char* out, size_t n);
int glucoseDelta(const fleet::Glucose& g);               // INT16_MIN if unknown
RGB rangeColor(const fleet::Glucose& g, int sgv);
// Age of the newest reading in seconds (0 if unknown).
uint32_t readingAge(const fleet::Glucose& g, uint32_t now);
bool stale(const fleet::Glucose& g, uint32_t now);

// "in 40 min", "2:40 PM", "Tomorrow 9:00 AM", "Fri 9:00 AM", "All day", "Now".
void eventWhen(const fleet::Event& e, uint32_t now, char* out, size_t n);
// "Overdue", "Today 5 PM", "Tomorrow", "Tue", or "".
void todoWhen(const fleet::Todo& t, uint32_t now, char* out, size_t n);
// Minutes until the next event (or -1).
int minutesToNext(const fleet::Snapshot& s, uint32_t now, int* index);

// Smooth glucose line over the last `hours`, with the target range shaded.
void sparkline(float x, float y, float wd, float ht, const fleet::Glucose& g, uint32_t now, float hours, RGB line, RGB band);

// Upcoming events then open reminders, as a list filling the box.
// Returns the y after the last row drawn.
float agenda(float x, float y, float wd, float ht, const fleet::Snapshot& s, uint32_t now, ui::Font title, ui::Font small,
             int maxEvents = 8, int maxTodos = 8, bool todoHeading = true);

}  // namespace w
