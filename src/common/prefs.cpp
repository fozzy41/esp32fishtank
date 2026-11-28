#include "prefs.h"
#ifndef TP_PREVIEW
#include <Preferences.h>
#endif

namespace prefs {

Prefs p;
static const uint32_t SLEEP_S[SLEEP_COUNT] = {10, 20, 60, 300, 0};
static const char* SLEEP_L[SLEEP_COUNT] = {"10 s", "20 s", "1 min", "5 min", "Never"};

void load(const Prefs& d) {
  p = d;
#ifndef TP_PREVIEW
  Preferences st;
  if (st.begin("tp", true)) {
    p.theme = st.getUChar("theme", d.theme);
    p.scene = st.getUChar("scene", d.scene);
    p.bt = st.getUChar("bt", d.bt);
    p.wifi = st.getUChar("wifi", d.wifi);
    p.bright = st.getUChar("bright", d.bright);
    p.sleep = st.getUChar("sleep", d.sleep);
    p.mmol = st.getUChar("mmol", d.mmol);
    p.clock24 = st.getUChar("clk24", d.clock24);
    p.page = st.getUChar("page", d.page);
    p.bowl = st.getUChar("bowl", d.bowl);
    st.end();
  }
#endif
  if (p.sleep >= SLEEP_COUNT) p.sleep = d.sleep;
  if (p.bright > 4) p.bright = d.bright;
  if (p.wifi > 2) p.wifi = d.wifi;
}

void save() {
#ifndef TP_PREVIEW
  Preferences st;
  if (!st.begin("tp", false)) return;
  st.putUChar("theme", p.theme);
  st.putUChar("scene", p.scene);
  st.putUChar("bt", p.bt);
  st.putUChar("wifi", p.wifi);
  st.putUChar("bright", p.bright);
  st.putUChar("sleep", p.sleep);
  st.putUChar("mmol", p.mmol);
  st.putUChar("clk24", p.clock24);
  st.putUChar("page", p.page);
  st.putUChar("bowl", p.bowl);
  st.end();
#endif
}

int brightness() { return 51 + p.bright * 51; }
uint32_t sleepMs() { return SLEEP_S[p.sleep] * 1000u; }
const char* sleepLabel(int i) { return SLEEP_L[i % SLEEP_COUNT]; }

}  // namespace prefs
