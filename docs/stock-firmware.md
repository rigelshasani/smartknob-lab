# Stock firmware

What the factory firmware does, from the upstream source
(`firmware/upstream/example/matouch_knob/`) cross-checked against the flash dump.

## Provenance

- Build path embedded in the binary: `D:\foc\MaTouch_Knob-main\example\matouch_knob\matouch_knob.ino`
- Toolchain: Arduino-ESP32 **2.0.17** (ESP-IDF v4.4.7)
- Libraries (per upstream README): SimpleFOC 2.3.2, LVGL 8.3.11, GFX Library for Arduino 1.3.1,
  OneButton 2.5.0, AsyncTCP 1.1.4, ESPAsyncWebSrv 1.2.7, ArduinoJson 7.0.4
- **The binary differs from upstream HEAD (`31f84be`).** It contains UI strings that aren't in the repo:
  `ANGLE  deg`, `STEPS`, `POS 1/8  ANGLE deg`, `COMING SOON`, `dial`, `%+ld`. It is a different
  revision, probably a factory build, so the source describes most of the binary but not all of it.

## Architecture

`setup()` mounts FFat, loads EEPROM (1000 bytes kept in NVS), creates two queues, then starts three
FreeRTOS tasks and deletes itself:

| Task | Core / priority | Job |
|---|---|---|
| `motor_task` (`motor_task.h`) | 1 / 1 | SimpleFOC torque loop. Builds virtual detents and end stops from a `KnobConfig`, publishes `KnobState` every 20 ms, plays haptic "clicks" on request |
| `interface_run` (`interface.h`) | 1 / 2 | Reads the button and touch, runs the page state machine, sends HID/BLE dial reports, handles the sleep timer and watchdog |
| `display_run` (`display_task.h`) | 0 / 0 | LVGL on a GC9A01. Full-screen double buffer in PSRAM |

The haptics come from SmartKnob: `KnobConfig {num_positions, position, position_width_radians,
detent_strength_unit, endstop_strength_unit, snap_point}`. The motor pulls the shaft towards the
nearest detent centre (a PID on angle error) and moves the centre once you push past `snap_point`.
`num_positions > 0` adds hard end stops. Nine presets live in `configs[]` in `interface.h`.

## Using it

The input is the push button (GPIO5) **or** a tap in the centre of the touch screen (60–180 px box).
Gestures: click, double-click (within 500 ms), long press (over 1 s).

**Main page (page 0).** Four quadrants, 90° detents. Rotate to select one, then **double-click** to open it:

| Quadrant | Opens | Notes |
|---|---|---|
| 0 | **Surface Dial** (page 1) | 3° detents. Rotation sends dial ±, the button sends dial press/release. Over **BLE as "Super DIAL"** if a host is connected, otherwise **USB HID**. Double-click to leave; this stops BLE. |
| 1 | **Settings** (page 2) | Click cycles **Feedback** (detent strength), **Angle** (detent spacing) and **Brightness**. Rotate to adjust. Double-click saves to EEPROM and returns. |
| 2 | **Power off** | Deep sleep. The button wakes it. |
| 3 | **Wi-Fi / web** (page 3) | Saves the motor zero angle, then starts Wi-Fi (below). Double-click: Wi-Fi off, back to main. **Long press: clears the motor calibration and reboots.** |

Other behaviour:
- The backlight goes off after about 30 s idle, and the device deep-sleeps after about 5 min idle.
- Dial reports are only sent on page 1. On other pages the knob sends nothing to the host.

## Wi-Fi web page

Started only from page 3.
- Saved SSID present: connect as a station (on failure the saved SSID is deleted).
- Otherwise: an **open access point** named `ESP32-XXXXXX`.

The IP is shown on screen. The mDNS name is `dial`, so the page is at `http://dial.local`. The UI is in Chinese:

| Endpoint | Purpose |
|---|---|
| `GET /` | Config page, plus file list and storage usage |
| `POST /wifi_data` | Save `wifi_name` / `wifi_code` to NVS (`frist` namespace) |
| `POST /upload` | Upload `img1` (main page background), `img2` (dial page background) or `pointer` (32×32), PNG/JPG up to 200 KB, stored in FFat. Takes effect after a reboot. |
| `POST /update` | **Firmware update over the air** (`Update` library) |

## Settings storage (EEPROM blob in NVS)

| Offset | Type | Meaning | Default |
|---|---|---|---|
| 0 | float | Motor zero electrical angle (≥100 or NaN forces recalibration) | n/a |
| 4 | u8 | Feedback strength (`power_scale`, 0–100) | 50 |
| 8 | u8 | Detent angle scale (`angle_scale`, 0–100) | 75 |
| 12 | u8 | Press haptic strength (`push_scale`, 0–5) | 3 |
| 16 | u8 | Screen brightness (0–100) | 50 |

## Known bugs in upstream

- `wifi_server_begin`: `char mac_tmp[6]` receives a 12-character `sprintf`, overrunning the stack buffer.
- `BleKeyboard::end()` calls `BLEDevice::deinit()`. Re-initialising BLE after deinit is known to be unreliable on Arduino-ESP32 2.x.
- `playHaptic(push_scale)` passes a `uint8_t` into a `bool press` field, so every non-zero value plays the strong click.
- `motor_task_init` ignores the saved zero angle and recalibrates (`initFOC()`) on every boot. The comments mark this as a deliberate change.
