"""Talk to the SmartKnob over USB (newline-delimited JSON; see docs/protocol.md).

Library:
    from knob import Knob
    with Knob() as k:                       # finds the port automatically
        k.config(positions=0, width_deg=12, detent=2, tick=1.5, title="Hello")
        for ev in k.events():               # {"ev": "turn", "pos": 3, "delta": 1}, ...
            print(ev)

CLI:
    python tools/knob.py monitor            # print every event
    python tools/knob.py modes              # list built-in modes
    python tools/knob.py mode 3             # switch to built-in mode 3
    python tools/knob.py tune               # live haptic tuner (type: w 15 / d 2.5 / t 3 ...)
    python tools/knob.py send '{"cmd":"pulse","strength":3}'
Add --port COMx (Linux: /dev/ttyACM0) if auto-detection picks the wrong device.
"""
from __future__ import annotations

import argparse
import json
import queue
import sys
import threading
import time

import serial
import serial.tools.list_ports

VID, PID = 0x303A, 0x1001


def _answers_as_knob(device: str) -> bool:
    """Other ESP32-S3 boards share Espressif's VID:PID, so ask before trusting a port."""
    try:
        s = serial.Serial()
        s.port, s.baudrate, s.timeout, s.dtr, s.rts = device, 115200, 0.1, True, False
        s.open()
    except serial.SerialException:
        return False
    try:
        s.write(b'{"cmd":"hello"}\n')
        end, buf = time.time() + 1.5, b""
        while time.time() < end:
            buf += s.read(512)
            if b'"fw":"knob' in buf:
                return True
        return False
    finally:
        s.close()


def find_port() -> str:
    for p in serial.tools.list_ports.comports():
        # Application mode reports the bare MAC as serial number; the ROM bootloader uses colons.
        if p.vid == VID and p.pid == PID and p.serial_number and ":" not in p.serial_number:
            if _answers_as_knob(p.device):
                return p.device
    raise RuntimeError("SmartKnob not found (is it plugged in and awake? press the button)")


class Knob:
    def __init__(self, port: str | None = None):
        self.port = port or find_port()
        self.ser = serial.Serial()
        self.ser.port = self.port
        self.ser.baudrate = 115200
        self.ser.timeout = 0.1
        self.ser.dtr = True   # the firmware only sends while DTR is asserted
        self.ser.rts = False
        self.ser.open()
        self._events: queue.Queue = queue.Queue()
        self._stop = threading.Event()
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()

    # -- plumbing --
    def _read_loop(self) -> None:
        buf = b""
        while not self._stop.is_set():
            try:
                buf += self.ser.read(256)
            except serial.SerialException:
                self._events.put({"ev": "disconnected"})
                return
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                line = line.strip()
                if not line:
                    continue
                try:
                    self._events.put(json.loads(line))
                except ValueError:
                    self._events.put({"ev": "log", "text": line.decode(errors="replace")})

    def send(self, cmd: str, **fields) -> None:
        msg = {"cmd": cmd, **{k: v for k, v in fields.items() if v is not None}}
        self.ser.write((json.dumps(msg) + "\n").encode())

    def events(self, timeout: float | None = None):
        """Yield events forever (or until `timeout` seconds pass with none)."""
        while True:
            try:
                yield self._events.get(timeout=timeout)
            except queue.Empty:
                return

    def wait_for(self, ev: str, timeout: float = 2.0) -> dict | None:
        end = time.time() + timeout
        while time.time() < end:
            try:
                e = self._events.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                break
            if e.get("ev") == ev:
                return e
        return None

    # -- commands --
    def hello(self) -> dict | None:
        self.send("hello")
        return self.wait_for("hello")

    def mode(self, index: int) -> None:
        self.send("mode", index=index)

    def config(self, positions=0, position=0, width_deg=12.0, detent=2.0, endstop=1.5,
               snap=1.1, tick=1.5, title=None, sub=None, hint=None) -> None:
        self.send("config", positions=positions, position=position, width_deg=width_deg,
                  detent=detent, endstop=endstop, snap=snap, tick=tick,
                  title=title, sub=sub, hint=hint)

    def text(self, title=None, sub=None, hint=None, value=None, clear_value=False) -> None:
        fields = dict(title=title, sub=sub, hint=hint, value=value)
        msg = {"cmd": "text", **{k: v for k, v in fields.items() if v is not None}}
        if clear_value:
            msg["value"] = None
        self.ser.write((json.dumps(msg) + "\n").encode())

    def pulse(self, strength: float = 2.0) -> None:
        self.send("pulse", strength=strength)

    def brightness(self, percent: int) -> None:
        self.send("brightness", value=percent)

    def release(self) -> None:
        self.send("release")

    def close(self) -> None:
        self._stop.set()
        self._reader.join(timeout=1)
        self.ser.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


# ---------------------------------------------------------------------------- CLI

TUNE_HELP = """Live tuner. Each command re-sends the config; turn the knob to feel it.
  w <deg>    detent width (spacing)        e.g. w 12
  d <x>      detent strength (pull)         e.g. d 2.5
  t <x>      tick: torque pulse per detent  e.g. t 3   (0 = off)
  s <x>      snap point (1.1 normal, 0.55 switch-like)
  p <n>      positions (0 = unbounded, 1 = spring, N = 0..N-1 with end stops)
  e <x>      end-stop strength
  show       print current settings     help     this text     q    quit (gives control back)
"""


def cmd_tune(k: Knob) -> None:
    cfg = dict(positions=0, width_deg=12.0, detent=2.0, tick=1.5, snap=1.1, endstop=1.5)
    keys = {"w": "width_deg", "d": "detent", "t": "tick", "s": "snap", "p": "positions", "e": "endstop"}

    def apply():
        k.config(**cfg, title="Tuner", sub=f"w{cfg['width_deg']:g} d{cfg['detent']:g} t{cfg['tick']:g}",
                 hint=f"snap {cfg['snap']:g}  pos {cfg['positions']}")
        print("  ->", cfg)

    print(TUNE_HELP)
    apply()
    while True:
        try:
            line = input("tune> ").strip()
        except (EOFError, KeyboardInterrupt):
            break
        if not line:
            continue
        if line in ("q", "quit", "exit"):
            break
        if line == "help":
            print(TUNE_HELP)
            continue
        if line == "show":
            print(cfg)
            continue
        parts = line.split()
        if len(parts) == 2 and parts[0] in keys:
            key = keys[parts[0]]
            try:
                cfg[key] = int(parts[1]) if key == "positions" else float(parts[1])
            except ValueError:
                print("  not a number")
                continue
            apply()
        else:
            print("  ? (type help)")
    k.release()
    print("final:", cfg)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("monitor")
    sub.add_parser("modes")
    m = sub.add_parser("mode")
    m.add_argument("index", type=int)
    sub.add_parser("tune")
    s = sub.add_parser("send")
    s.add_argument("json")
    a = ap.parse_args()

    with Knob(a.port) as k:
        if a.cmd == "monitor":
            print(f"listening on {k.port} (Ctrl+C to stop)")
            info = k.hello()
            if info:
                print(info)
            try:
                for ev in k.events():
                    print(ev, flush=True)
            except KeyboardInterrupt:
                pass
        elif a.cmd == "modes":
            info = k.hello()
            if not info:
                sys.exit("no answer: is the knob running the knob firmware?")
            for i, name in enumerate(info["modes"]):
                print(f"{i:2d}  {name}{'   <- active' if i == info.get('mode') else ''}")
        elif a.cmd == "mode":
            k.mode(a.index)
            print(k.wait_for("mode"))
        elif a.cmd == "tune":
            cmd_tune(k)
        elif a.cmd == "send":
            k.ser.write((a.json.strip() + "\n").encode())
            for ev in k.events(timeout=1.0):
                print(ev)


if __name__ == "__main__":
    main()
