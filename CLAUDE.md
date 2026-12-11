# Notes for Claude

Repo for hacking on a Makerfabs MaTouch SmartKnob (ESP32-S3 haptic knob with round LCD).
Read README.md first, then the doc relevant to the task in docs/.

## Facts that are easy to get wrong
- Chip: ESP32-S3R8, 16 MB flash (Arduino partition scheme "16M Flash (3MB APP/9.9MB FATFS)").
  Stock firmware was built with Arduino-ESP32 core 2.0.17 (ESP-IDF 4.4.7), LVGL 8.3.11, SimpleFOC 2.3.2.
- USB in normal mode: VID 303A, PID 1001, product "ESP32S3_DEV": a TinyUSB HID (Surface Dial descriptor,
  report ID 10) plus CDC serial. The CDC port prints nothing; `Serial` goes to UART0.
- esptool's default reset does not reach the bootloader. Open the CDC port at 1200 baud and drop DTR
  (`tools/enter_bootloader.py`). The ROM bootloader then enumerates as a *different* COM/tty port.
- The flashed stock build is NOT identical to `firmware/upstream` HEAD: it has screens ("STEPS",
  "POS 1/8", "COMING SOON") that the repo lacks. Don't assume the source fully describes the binary.
- The device runs OUR firmware `firmware/knob` (since 2026-12-10). It talks over USB and, since
  2026-12-11 (user's decision), bonded Bluetooth LE (`ble_link.h`): keep every characteristic
  encrypted+MITM and pairing knob-initiated only. Don't add Wi-Fi/OTA without authentication and an
  explicit decision. The CDC port carries the JSON
  protocol (docs/protocol.md), so never print debug text to `Serial`. Output flows only while DTR is set.
- After a firmware change: `python tools/build.py build firmware/knob`, `tools/enter_bootloader.py`
  (prints the bootloader port), `build.py flash <port> firmware/knob`, then `tools/knob_selftest.py`.
- `firmware/upstream` is a pinned reference submodule. Don't edit it; copy what we change into our own tree.

## Rules
- Never write to the device's flash, erase it, or burn eFuses without the user's explicit go-ahead.
  Reading (esptool read-flash, espefuse summary) is fine, but it reboots the device.
- Never commit anything under dumps/. Flash dumps contain the NVS partition (BLE bonding keys,
  possibly Wi-Fi credentials).
- Cloud sessions cannot reach the hardware. Say so instead of pretending to test on the device.
- Device-side tools must run on Windows and Linux (the Jetson), so take the port as an argument.
