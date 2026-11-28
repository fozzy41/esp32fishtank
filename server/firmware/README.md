# Firmware for the Tab5 flasher

Put firmware here and it shows up on the Tab5's **USB** page under **Flash**.

- **esp-web-tools manifests** (`*.json`) with their `.bin` parts. ESPHome,
  WLED and Tasmota all publish these. Part paths are relative to the manifest.
- **Merged images** (`*.bin`) on their own, flashed at offset 0 to any chip.
  PlatformIO writes one as `.pio/build/<env>/firmware.factory.bin`; for other
  builds, `esptool merge-bin` makes one.

Subfolders are fine. The Tab5 downloads over Wi-Fi from this server and writes
to the board plugged into its USB-A port.
