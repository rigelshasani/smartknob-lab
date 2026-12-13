# SmartKnob Lab

Working repository for a **Makerfabs MaTouch SmartKnob** (SKU MTKNOB1): an ESP32-S3 haptic
knob with a round touch display. The stock firmware was audited, replaced with our own secure
firmware, and the knob now drives a world-radio app on the PC over USB or Bluetooth.

<p align="center">
  <img src="docs/screens/radio-now-playing.png" width="200" alt="Knob Radio playing a station, with the song on air">
  <img src="docs/screens/radio-countries.png" width="200" alt="Choosing a country">
  <img src="docs/screens/knob-modes-menu.png" width="200" alt="The knob's mode menu">
</p>

- Product page: https://www.makerfabs.com/matouch-smartknob-assembled.html
- Upstream source: https://github.com/Makerfabs/MaTouch_Knob, pinned here as a submodule at
  [`firmware/upstream`](firmware/upstream) (commit `31f84be`)
- Lineage: Scott Bezek's [SmartKnob](https://github.com/scottbez1/smartknob) →
  [superdial](https://gitee.com/coll45/super-dial-motor-knob-screen) → the Makerfabs MaTouch version

The screens in this README are rendered from the firmware's real layout and the radio app's real
output by [`tools/render_screens.py`](tools/render_screens.py); they are not photos.

## What it does

### A haptic knob with its own modes

The knob's motor creates the clicks: their spacing, strength, end stops and springs are all
software. **Long-press** to open the mode menu, turn to choose, click to pick. The menu holds 17
entries: **Radio** (first), haptic demos (Clicky, Ratchet, Fine clicks, Volume 0–100, On/Off,
Selector, Spring, Free spin…), a Windows **Surface Dial**, **Bluetooth pair**, **Forget Bluetooth**
and **Sleep**.

| Mode menu | A haptic mode | Bluetooth pairing |
|:---:|:---:|:---:|
| <img src="docs/screens/knob-modes-menu.png" width="200" alt="Mode menu on Radio"> | <img src="docs/screens/knob-clicky.png" width="200" alt="Clicky mode at position 7"> | <img src="docs/screens/knob-bluetooth-code.png" width="200" alt="Pairing code"> |
| The ring shows where you are in the list | Unbounded modes show a dot that follows the shaft | The knob shows a code to type on the PC (a new one every time) |

Details: [docs/knob-firmware.md](docs/knob-firmware.md).

### Knob Radio: the world's live radio, from the knob

Pick a country, then turn through its stations, most popular first. Each station tunes in when you
stop turning, with a "lock-on" click. While it plays, the screen shows the **song on air**.

| Countries | Now playing | Browsing |
|:---:|:---:|:---:|
| <img src="docs/screens/radio-countries.png" width="200" alt="Country: Argentina, 1231 stations"> | <img src="docs/screens/radio-now-playing.png" width="200" alt="Station 2, playing La Renga - Cuando Vendran"> | <img src="docs/screens/radio-browsing.png" width="200" alt="Station 3, 6.8k votes, 97 plays a day"> |
| Fine 5° clicks to fly through the list | The song or show on air (long text scrolls) | Every station shows its votes and plays per day |

| Radio menu (long press) | Volume | Radio not started yet |
|:---:|:---:|:---:|
| <img src="docs/screens/radio-menu.png" width="200" alt="Radio menu on Knob modes"> | <img src="docs/screens/radio-volume.png" width="200" alt="Volume 50"> | <img src="docs/screens/knob-radio-not-running.png" width="200" alt="Radio not running"> |
| Volume, Countries, Knob modes, Back | Goes back by itself after 4 s | Shown when Radio is picked but the app isn't running |

Station data comes from the free [Radio Browser](https://www.radio-browser.info) database. Details,
controls and troubleshooting: [apps/radio/README.md](apps/radio/README.md).

### Secure by design

- **No Wi-Fi and no over-the-air updates** in our firmware. The stock firmware's unauthenticated
  web updater is gone ([docs/security-review.md](docs/security-review.md)).
- **Bluetooth only with a bond:** every characteristic needs an encrypted, MITM-protected link (LE
  Secure Connections with a passkey). Pairing can only be opened on the knob itself.
- **A good Bluetooth neighbour:** while the knob is plugged into the PC its Bluetooth is off;
  otherwise it advertises slowly, so it doesn't crowd the PC's adapter (which also serves the mouse
  and keyboard).
- **Never stuck:** holding the button 3 s always takes the knob back from an app, and closing the
  app frees it too.

## Status

| Area | State |
|---|---|
| Device identified and enumeration documented | done, see [docs/hardware.md](docs/hardware.md) |
| Full 16 MB flash backup of the stock firmware | done, local only (see [docs/backup-and-flashing.md](docs/backup-and-flashing.md)) |
| Stock firmware behaviour mapped | done, see [docs/stock-firmware.md](docs/stock-firmware.md) |
| Security review | done for the stock firmware; fixes in ours, see [docs/security-review.md](docs/security-review.md) |
| Build from source with pinned toolchain (`tools/build.py`) | done |
| Our firmware: USB + bonded Bluetooth (no Wi-Fi/OTA), haptic modes, Radio entry | done, **running on the device**, see [docs/knob-firmware.md](docs/knob-firmware.md) |
| Host protocol (JSON over USB or Bluetooth) + Python client | done, see [docs/protocol.md](docs/protocol.md), `tools/knob.py` |
| Knob Radio (Radio Browser + ffmpeg): ranking, live song titles, radio menu | working, see [apps/radio/README.md](apps/radio/README.md) |
| Firmware updates over Bluetooth (signed, confirmed on the knob) | planned |
| Feel tuning, rotation direction, touch | waiting on hands-on testing |
| Jetson setup, 7" UI for the radio | next |

## Try it

```bash
python tools/knob.py modes           # list the built-in modes
python tools/knob.py tune            # feel different click settings live
python tools/knob.py monitor         # watch turn/button events
python apps/radio/radio.py --usb     # Knob Radio (needs ffmpeg + apps/radio/requirements.txt)
```

On the knob itself: **long-press** for the mode menu, **hold 3 s** to take the knob back from an app.

## Quick start

```bash
git clone --recurse-submodules https://github.com/rigelshasani/smartknob-lab.git
cd smartknob-lab
python -m venv .venv && .venv/bin/pip install -r tools/requirements.txt   # Windows: .venv\Scripts\pip
python tools/probe_device.py            # find the knob, print USB/HID details
python tools/analyze_dump.py dumps/<dir>/flash_full_16MB.bin
```

Build and flash our firmware (the knob must be plugged in; read
[docs/backup-and-flashing.md](docs/backup-and-flashing.md) first):

```bash
python tools/build.py setup                     # once: pinned toolchain and libraries
python tools/build.py build firmware/knob
python tools/enter_bootloader.py COM3           # prints the bootloader port (Linux: /dev/ttyACM0)
python tools/build.py flash COM4 firmware/knob  # the port it printed
python tools/knob_selftest.py --port COM3       # 9 checks over the protocol
```

## Documentation

| Doc | What's in it |
|---|---|
| [docs/hardware.md](docs/hardware.md) | Chips, pins, USB enumeration |
| [docs/knob-firmware.md](docs/knob-firmware.md) | Our firmware: using the knob, modes, Bluetooth pairing, idle and sleep |
| [docs/protocol.md](docs/protocol.md) | The JSON protocol between the knob and apps (USB and Bluetooth) |
| [apps/radio/README.md](apps/radio/README.md) | Knob Radio: running it, controls, troubleshooting |
| [docs/security-review.md](docs/security-review.md) | Audit of the stock firmware and what ours fixes |
| [docs/backup-and-flashing.md](docs/backup-and-flashing.md) | Backing up and flashing safely |
| [docs/stock-firmware.md](docs/stock-firmware.md) | How the stock firmware behaves |
| [docs/ideas/](docs/ideas) | Ideas for later |

## Hardware on hand

| Item | Role |
|---|---|
| Makerfabs MaTouch SmartKnob | The input device: ESP32-S3-WROOM-1U-N16R8, GC9A01 240×240 round LCD, CST816S touch, 3205B gimbal BLDC, MT6701 encoder |
| NVIDIA Jetson Orin Nano developer kit | Host computer for projects (Linux) |
| Waveshare 7" HDMI LCD | Main display for the host |
| Small round display (model to confirm) | For another project |

## Layout

```
docs/                 Documentation: hardware, firmware, protocol, security, flashing, ideas
docs/screens/         Rendered knob screens used in the docs (tools/render_screens.py)
firmware/knob/        OUR firmware (what the device runs)
firmware/upstream/    Makerfabs source (git submodule, pinned, read-only reference)
apps/radio/           Knob Radio: world radio browser driven by the knob
tools/                knob.py (client + CLI + tuner), build.py, selftest, device/dump tools, screen renderer
dumps/                Local flash dumps. Git-ignored, because they contain pairing keys.
```

## Where the work can run

Device access (USB, serial, flashing) only works on a machine the knob is plugged into:
this Windows PC or the Jetson. A cloud Claude Code session can work on code, docs and
analysis of committed files, but it cannot reach the hardware.
