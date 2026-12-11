# Knob firmware (`firmware/knob/`)

Our firmware for the SmartKnob. It reuses the upstream hardware drivers (SimpleFOC + MT6701, GC9A01 +
LVGL, CST816S touch) with new application code: a haptic mode gallery and a host protocol over USB
or **bonded Bluetooth LE**. **No Wi-Fi or OTA are compiled in.**

| File | Contents |
|---|---|
| `config.h` | Pins, feature flags (`KNOB_INVERT_ROTATION`, `KNOB_ALLOW_USB_BOOTLOADER_RESET`), timeouts |
| `haptics.h` | FOC torque loop producing detents, end stops and click pulses (from SmartKnob) |
| `modes.h` | The built-in mode list and the mode-menu config |
| `ui.h` | Display + LVGL: outer ring, big value, title, subtitle, hint |
| `dial_hid.h` | USB Surface Dial HID (same descriptor as stock) |
| `ble_link.h` | Bluetooth LE: the JSON protocol over a private GATT service, passkey pairing, bonds |
| `knob.ino` | Input, mode menu, JSON protocol ([protocol.md](protocol.md)), sleep |
| `knob_font_*.c` | Montserrat 20/48 px copied from LVGL 8.3.11 (MIT), renamed |

Build and flash: `python tools/build.py build firmware/knob`, then `flash <bootloader port> firmware/knob`
(see [backup-and-flashing.md](backup-and-flashing.md)).

## Using it

| Action | Effect |
|---|---|
| **Long press** (button or centre of the screen, about 0.7 s) | Open the **mode menu**. Turn to browse (one click per mode), **click** to choose, long press to cancel. |
| Click / double-click | Sent to the host as events; in the menu, click selects |
| Press | A tactile click is played on every press |
| **Hold 3 s** while an app is in control | Takes the knob back from the app (it also frees itself when the app closes) |

Plugged into a computer, the knob never sleeps: after 2 min idle the screen dims to 10% and any
touch brings it back. On battery alone, the backlight turns off after 60 s idle and the knob deep-sleeps
after 10 min; the button wakes it. Choosing **Sleep** in the menu powers it down at once.

## Bluetooth

The knob can be used without a cable (it needs a battery for that: a 3.7 V LiPo on the battery
connector). It talks the same protocol as over USB, so `tools/knob.py` and the radio use it
automatically when no USB knob is found (`--ble` forces it).

**Pair once:**
1. On the knob: long press > turn to **Bluetooth pair** > click. Pairing stays open for 2 minutes.
2. On Windows: Settings > Bluetooth & devices > **Add device** > Bluetooth > **SmartKnob**.
   (If it isn't listed, set "Bluetooth devices discovery" to **Advanced** on the same page.)
   On Linux: `bluetoothctl`, then `scan on`, `pair <address>`.
3. The knob shows a **6-digit code**; type it on the computer. The knob buzzes and says "paired".

**Security:** nothing can be read or sent without an encrypted, MITM-protected bond (LE Secure
Connections, passkey). New pairings are refused unless pairing was opened on the knob itself, and
never via the protocol. A connection that doesn't encrypt within 20 s is dropped. **Forget
Bluetooth** in the menu removes every pairing. Checked on 2026-12-11 from an unpaired PC: the
service is visible, notify and write fail with "Insufficient Authentication", the link is dropped
after 18 s, and `{"cmd":"mode","index":13}` is refused.

## Built-in modes

| # | Mode | Feel |
|---|---|---|
| 0 | Clicky | 12° detents, strong pull + torque tick: the "satisfying" default |
| 1 | Ratchet | 24°, heavy clunks |
| 2 | Fine clicks | 5°, light ticks |
| 3 | Volume 0-100 | 2° steps, end stops at 0 and 100 |
| 4 | On / Off | Two-position toggle that snaps over centre |
| 5 | Selector 1-8 | 8 positions, 30° apart, end stops |
| 6 | Spring | Springs back to centre; the screen shows the deflection |
| 7 | Free spin | No detents |
| 8 | Bounded 0-10 | Smooth, with end stops |
| 9 | Fine 0-255 | 1° detents |
| 10 | Coarse strong | 32 positions, strong detents |
| 11 | Coarse weak | 32 positions, weak detents |
| 12 | Surface Dial | Windows radial controller over USB: rotate/press in Windows apps (10° per click) |
| 13 | Sleep | Power off; press the button to wake |

The mode you choose is remembered across reboots (NVS namespace `knob`).

## Tuning the feel

Haptic strength comes from three numbers per mode (`detent`, `tick`, `width`; see
[protocol.md](protocol.md#haptic-parameters-by-feel)). Find values you like with
`python tools/knob.py tune`, then copy them into `modes.h` or send them from your app.

## Still to check by hand (2026-12-10)

- Clockwise should increase the value. If not, set `KNOB_INVERT_ROTATION 1`.
- How each mode feels, especially the tick strengths on the Clicky and Ratchet modes.
- Centre-tap on the touch screen counts as the button.
