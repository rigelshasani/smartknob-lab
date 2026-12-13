# Knob ↔ host protocol (firmware `knob`)

Two transports carry the same protocol; events go to both.

- **USB:** the knob's CDC serial port (`303A:1001`, the interface that isn't the HID). The baud rate
  is irrelevant. **The host must assert DTR** (pyserial does by default); the firmware drops output
  while DTR is low.
- **Bluetooth LE:** name `SmartKnob`, service `8f5d0001-3c2a-4e7b-9a61-5b2c7d1e4a90`. Write commands to
  `8f5d0002-…` (RX), subscribe to notifications on `8f5d0003-…` (TX). Lines may be split across
  writes/notifications; reassemble on `\n`. Every characteristic needs an **encrypted, bonded link**,
  so pair first (see [knob-firmware.md](knob-firmware.md#bluetooth)). If a Bluetooth host has taken
  control and disconnects, the knob returns to its own mode.

Framing: one JSON object per line (`\n`), in both directions. Lines that aren't JSON
should be ignored. Python client: `tools/knob.py` (`Knob` class).

## Host → knob

| `cmd` | Fields | Effect |
|---|---|---|
| `hello` (alias `info`) | none | Replies `{"ev":"hello","fw":..,"mode":i,"mode_name":..,"modes":[names],"bt":{"connected":b,"secure":b,"subscribed":b,"bonded":n,"via":"usb"/"ble"}}`. `mode` is −1 while the host is in control. |
| `ping` | none | Replies `{"ev":"pong"}` |
| `mode` | `index` | Switch to built-in mode *index* and give control back to the knob. The Bluetooth pair/forget entries are refused: they only work from the knob itself. |
| `config` | `positions` (0 = unbounded, 1 = spring, N = 0..N−1), `position`, `width_deg`, `detent`, `endstop`, `snap`, `tick`, `title`, `sub`, `hint` | **The host takes control**: sets the haptics and screen text. Every field is optional. Defaults: unbounded, 12°, detent 2.0, end stop 1.5, snap 1.1, tick 1.5. Replies `ok`. |
| `text` | `title`, `sub`, `hint`, `value` | Update the screen text. `value` replaces the big centre number; `"value": null` shows the position again. Replies `ok`. |
| `pulse` | `strength` (0–5, default 2) | Play one haptic click. Replies `ok`. |
| `brightness` | `value` (0–100) | Set and save the backlight level. Replies `ok`. |
| `release` | none | Give control back to the last built-in mode |
| `menu` | none | Give control back and open the knob's mode menu on the current mode (the radio's "Knob modes" uses this) |

Errors reply `{"ev":"error","msg":"..."}` (`unknown cmd`, `bad json`, invalid config).

## Knob → host

| `ev` | Fields | When |
|---|---|---|
| `boot` | `fw` | After start-up (only seen if the port was already open) |
| `turn` | `pos`, `delta` | Each detent crossed. Clockwise is positive, which still needs to be checked by hand; see `KNOB_INVERT_ROTATION` in `firmware/knob/config.h`. Not sent while the mode menu is open. |
| `button` | `type`: `down`, `up`, `click`, `double`, `long` | Push button, or a tap in the centre of the touch screen (no `down`/`up` for touch). `long` reaches the host only while the host is in control; otherwise it opens the mode menu. |
| `mode` | `index`, `name` | A built-in mode was selected (on the device or by `mode`) |
| `menu` | `state`: `open` / `closed` | Mode menu opened, or closed without a change |
| `sleep` | none | About to deep-sleep |
| `released` | `by`: `button` / `usb-close` | The knob took control back from the host: the button was held 3 s, or the USB host closed the port (app exited or was killed). A Bluetooth host that disconnects is released the same way. |
| `app` | `name` (e.g. `radio`) | An app entry was chosen in the mode menu, or clicked while it waits. The matching app on the computer should take control (send `config`). If none does within 4 s, the knob says the app isn't running. |
| `bt` | `state`: `pairing` / `paired` / `forgotten` / `connected` / `encrypted` / `auth-failed` / `disconnected`, plus `reason` on the last two | Bluetooth pairing and link changes |
| `ok` / `error` / `hello` / `pong` | | Replies, see above |

## Haptic parameters, by feel

- `width_deg`: the distance between clicks. 2–5° feels fine and fast, 12° is a "volume knob", 24°+ feels mechanical.
- `detent`: how strongly each click pulls in. 0 is smooth, 1 light, 2 firm, 3+ heavy.
- `tick`: a short torque burst on every click. It adds crispness on top of `detent`. 0 is off, 1–2 is a light tick, 3+ is a clunk.
- `snap`: how far past a click you must turn before it jumps. 1.1 is normal; around 0.55 gives a toggle-switch feel (use it with `positions: 2`).
- `endstop`: wall stiffness at the ends of a bounded range.

Try combinations live with `python tools/knob.py tune`.

## Example

```text
→ {"cmd":"config","positions":8,"width_deg":30,"detent":2,"tick":2,"title":"Scene","sub":"Living room"}
← {"ev":"ok","cmd":"config"}
← {"ev":"turn","pos":1,"delta":1}
← {"ev":"button","type":"down"}
← {"ev":"button","type":"up"}
← {"ev":"button","type":"click"}
→ {"cmd":"text","sub":"Kitchen","value":"2"}
```
