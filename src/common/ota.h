#pragma once
// Over-the-air updates for every Tidepool build.
//
// Once Wi-Fi is up and OTA_PASSWORD is set, the device accepts new firmware
// in two ways:
//   - PlatformIO / espota push:  pio run -e <env>-ota -t upload
//   - Browser upload:            http://<hostname>.local/update  (user "admin")
// Progress is drawn on the screen and the device reboots into the new build.

namespace ota {
// role names the device on the network: tidepool-<role>.local.
// startWifi: connect to WIFI_SSID here (false if the app manages Wi-Fi itself,
// as the fleet link does: Wi-Fi is on only as a fallback or for updates).
void begin(const char* role, bool startWifi);
// Call every loop iteration.
void loop();
// True while an update is being received; skip drawing so the progress stays visible.
bool busy();
// Network name, e.g. "tidepool-pocket" (valid after begin).
const char* hostname();
}
