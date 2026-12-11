# SmartKnob Lab

Working repository for a **Makerfabs MaTouch SmartKnob** (SKU MTKNOB1): an ESP32-S3 haptic
knob with a round touch display. The aim is to audit and harden its firmware, extend it,
and use it as an input device in other projects.

- Product page: https://www.makerfabs.com/matouch-smartknob-assembled.html
- Upstream source: https://github.com/Makerfabs/MaTouch_Knob, pinned here as a submodule at
  [`firmware/upstream`](firmware/upstream) (commit `31f84be`)
- Lineage: Scott Bezek's [SmartKnob](https://github.com/scottbez1/smartknob) →
  [superdial](https://gitee.com/coll45/super-dial-motor-knob-screen) → the Makerfabs MaTouch version

## Status

| Area | State |
|---|---|
| Device identified and enumeration documented | done, see [docs/hardware.md](docs/hardware.md) |
| Full 16 MB flash backup of the stock firmware | done, local only (see [docs/backup-and-flashing.md](docs/backup-and-flashing.md)) |
| Stock firmware behaviour mapped | done, see [docs/stock-firmware.md](docs/stock-firmware.md) |
| Security review | preliminary, see [docs/security-review.md](docs/security-review.md) |
| Build from source with pinned toolchain (`tools/build.py`) | done: upstream builds and is **running on the device** (2026-12-10) |
| Hardened firmware (security fixes) | next |
| Host-side protocol (knob ↔ computer/Jetson) | not started |
| Radio knob project | idea stage, see [docs/ideas/radio-knob.md](docs/ideas/radio-knob.md) |

## Hardware on hand

| Item | Role |
|---|---|
| Makerfabs MaTouch SmartKnob | The input device: ESP32-S3-WROOM-1U-N16R8, GC9A01 240×240 round LCD, CST816S touch, 3205B gimbal BLDC, MT6701 encoder |
| NVIDIA Jetson Orin developer kit (exact model to confirm) | Host computer for projects (Linux) |
| Waveshare 7" HDMI LCD | Main display for the host |
| Small round display (model to confirm) | For another project |

## Layout

```
docs/                 Documentation: hardware, stock firmware, security, flashing, ideas
firmware/upstream/    Makerfabs source (git submodule, pinned, read-only reference)
tools/                Python helpers: probe the device, analyse a flash dump, enter bootloader
dumps/                Local flash dumps. Git-ignored, because they contain pairing keys.
```

Our own firmware will live in `firmware/` next to `upstream/` once we start changing it.

## Quick start

```bash
git clone --recurse-submodules https://github.com/rigelshasani/smartknob-lab.git
cd smartknob-lab
python -m venv .venv && .venv/bin/pip install -r tools/requirements.txt   # Windows: .venv\Scripts\pip
python tools/probe_device.py            # find the knob, print USB/HID details
python tools/analyze_dump.py dumps/<dir>/flash_full_16MB.bin
```

## Where the work can run

Device access (USB, serial, flashing) only works on a machine the knob is plugged into:
this Windows PC or the Jetson. A cloud Claude Code session can work on code, docs and
analysis of committed files, but it cannot reach the hardware.
