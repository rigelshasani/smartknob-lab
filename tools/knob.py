"""Talk to the SmartKnob over USB or Bluetooth (newline-delimited JSON; see docs/protocol.md).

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
Uses USB when the knob is plugged in, otherwise Bluetooth (pair it once first; see PAIRING_HELP).
Add --ble to force Bluetooth, or --port COMx (Linux: /dev/ttyACM0) to pick a USB port.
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


BLE_SERVICE = "8f5d0001-3c2a-4e7b-9a61-5b2c7d1e4a90"
BLE_RX = "8f5d0002-3c2a-4e7b-9a61-5b2c7d1e4a90"  # host -> knob
BLE_TX = "8f5d0003-3c2a-4e7b-9a61-5b2c7d1e4a90"  # knob -> host

PAIRING_HELP = (
    "Pair it once first: on the knob, long-press > 'Bluetooth pair'; then on the PC open "
    "Settings > Bluetooth & devices > Add device > Bluetooth, pick SmartKnob and type the "
    "6-digit code the knob shows. (Linux: bluetoothctl, then scan on / pair <address>.)")


class _UsbLink:
    def __init__(self, port: str, on_bytes, on_lost):
        self.name = port
        self.ser = serial.Serial()
        self.ser.port, self.ser.baudrate, self.ser.timeout = port, 115200, 0.1
        self.ser.dtr = True   # the firmware only sends while DTR is asserted
        self.ser.rts = False
        self.ser.open()
        self._stop = threading.Event()
        self._on_bytes, self._on_lost = on_bytes, on_lost
        self._reader = threading.Thread(target=self._loop, daemon=True)
        self._reader.start()

    def _loop(self) -> None:
        while not self._stop.is_set():
            try:
                data = self.ser.read(256)
            except serial.SerialException:
                self._on_lost()
                return
            if data:
                self._on_bytes(data)

    def write(self, data: bytes) -> None:
        self.ser.write(data)

    def close(self) -> None:
        self._stop.set()
        self._reader.join(timeout=1)
        self.ser.close()


class _BleLink:
    """Bluetooth LE via bleak, run on its own asyncio loop in a background thread."""

    def __init__(self, address: str | None, on_bytes, on_lost, scan_timeout: float = 10.0):
        import asyncio
        try:
            import bleak  # noqa: F401
        except ImportError:
            raise RuntimeError("Bluetooth needs bleak: pip install bleak")
        self._asyncio = asyncio
        self._on_bytes, self._on_lost_cb = on_bytes, on_lost
        self._closing = False
        self._lost = False
        self.last_error = ""
        self._loop = asyncio.new_event_loop()
        threading.Thread(target=self._loop.run_forever, daemon=True).start()
        try:
            self._run(self._connect(address, scan_timeout), scan_timeout + 30)
        except Exception:
            self._loop.call_soon_threadsafe(self._loop.stop)
            raise

    def _run(self, coro, timeout: float):
        return self._asyncio.run_coroutine_threadsafe(coro, self._loop).result(timeout)

    async def _connect(self, address, scan_timeout) -> None:
        from bleak import BleakClient, BleakScanner
        if address:
            dev = await BleakScanner.find_device_by_address(address, timeout=scan_timeout)
        else:
            dev = await BleakScanner.find_device_by_filter(
                lambda d, ad: BLE_SERVICE in [u.lower() for u in ad.service_uuids], timeout=scan_timeout)
        if dev is None:
            raise RuntimeError("SmartKnob not found over Bluetooth (is it on and nearby? press the button). "
                               "If it was never paired: " + PAIRING_HELP)
        self.name = f"Bluetooth {dev.address}"
        # Windows can answer from a stale cache and report "connected" without a real link
        # (seen 2026-12-11); always discover services from the device itself.
        self.client = BleakClient(dev, disconnected_callback=lambda _c: self._mark_lost("link dropped"),
                                  winrt={"use_cached_services": False})
        await self._asyncio.wait_for(self.client.connect(), 20)
        try:
            # The knob only allows this on an encrypted, bonded link: it fails if we never paired.
            await self._asyncio.wait_for(
                self.client.start_notify(BLE_TX, lambda _h, data: self._on_bytes(bytes(data))), 10)
        except Exception as e:
            try:
                await self.client.disconnect()
            except Exception:
                pass
            if isinstance(e, self._asyncio.TimeoutError):
                raise RuntimeError("the knob didn't answer over Bluetooth (link timed out); retrying usually helps")
            raise RuntimeError(f"the knob refused the connection ({e}). Not paired yet? " + PAIRING_HELP)
        self._outbox = self._asyncio.Queue()
        self._writer = self._asyncio.ensure_future(self._write_loop())

    def _mark_lost(self, why: str) -> None:
        if self._closing or self._lost:
            return
        self._lost = True
        self.last_error = why
        self._on_lost_cb()

    async def _write_loop(self) -> None:
        """Send queued messages in order. Write-without-response (the link is still encrypted):
        no round trip per message, so a slow moment never blocks the caller."""
        chunk = max(20, getattr(self.client, "mtu_size", 23) - 3)
        while True:
            data = await self._outbox.get()
            try:
                for i in range(0, len(data), chunk):
                    await self._asyncio.wait_for(
                        self.client.write_gatt_char(BLE_RX, data[i:i + chunk], response=False), 5)
            except Exception as e:
                self._mark_lost(f"write failed: {type(e).__name__} {e}".strip())
                return

    def write(self, data: bytes) -> None:
        """Queue a message; never blocks. A failure is reported as a "disconnected" event."""
        if self._lost:
            return
        self._loop.call_soon_threadsafe(self._outbox.put_nowait, data)

    def close(self) -> None:
        self._closing = True

        async def shutdown():
            if getattr(self, "_writer", None):
                self._writer.cancel()
            try:
                if self.client.is_connected:
                    await self.client.disconnect()
            except Exception:
                pass
        try:
            self._run(shutdown(), 5)
        except Exception:
            pass
        self._loop.call_soon_threadsafe(self._loop.stop)


class Knob:
    """A SmartKnob over USB or Bluetooth.

    transport: "auto" (USB if one answers, else Bluetooth), "usb" or "ble".
    port: a serial port for USB, or a Bluetooth address for BLE (optional for both).
    """

    def __init__(self, port: str | None = None, transport: str = "auto"):
        self._events: queue.Queue = queue.Queue()
        self._buf = b""
        if transport == "usb" or (transport == "auto" and port and not _looks_like_ble_address(port)):
            self.link = _UsbLink(port or find_port(), self._on_bytes, self._on_lost)
        elif transport == "ble":
            self.link = _BleLink(port, self._on_bytes, self._on_lost)
        else:
            try:
                usb_port = find_port()
            except RuntimeError:
                usb_port = None
            if usb_port:
                self.link = _UsbLink(usb_port, self._on_bytes, self._on_lost)
            else:
                self.link = _BleLink(port, self._on_bytes, self._on_lost)
        self.port = self.link.name

    # -- plumbing --
    def _on_lost(self) -> None:
        self._events.put({"ev": "disconnected"})

    def _on_bytes(self, data: bytes) -> None:
        self._buf += data
        while b"\n" in self._buf:
            line, self._buf = self._buf.split(b"\n", 1)
            line = line.strip()
            if not line:
                continue
            try:
                self._events.put(json.loads(line))
            except ValueError:
                self._events.put({"ev": "log", "text": line.decode(errors="replace")})

    def _write_msg(self, msg: dict) -> None:
        self.link.write((json.dumps(msg) + "\n").encode())

    def send(self, cmd: str, **fields) -> None:
        self._write_msg({"cmd": cmd, **{k: v for k, v in fields.items() if v is not None}})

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
        for _ in range(2):  # once more: a reply sent while a Bluetooth link settles can be lost
            self.send("hello")
            reply = self.wait_for("hello", timeout=3.0)
            if reply:
                return reply
        return None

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
        self._write_msg(msg)

    def pulse(self, strength: float = 2.0) -> None:
        self.send("pulse", strength=strength)

    def brightness(self, percent: int) -> None:
        self.send("brightness", value=percent)

    def release(self) -> None:
        self.send("release")

    def close(self) -> None:
        self.link.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def _looks_like_ble_address(s: str) -> bool:
    return s.count(":") == 5 or (s.count("-") == 4 and len(s) == 36)  # MAC, or a macOS UUID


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
    ap.add_argument("--port", help="serial port, or a Bluetooth address with --ble")
    ap.add_argument("--ble", action="store_true", help="connect over Bluetooth even if USB is plugged in")
    ap.add_argument("--usb", action="store_true", help="USB only")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("monitor")
    sub.add_parser("modes")
    m = sub.add_parser("mode")
    m.add_argument("index", type=int)
    sub.add_parser("tune")
    s = sub.add_parser("send")
    s.add_argument("json")
    a = ap.parse_args()

    with Knob(a.port, "ble" if a.ble else "usb" if a.usb else "auto") as k:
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
            k.link.write((a.json.strip() + "\n").encode())
            for ev in k.events(timeout=1.0):
                print(ev)


if __name__ == "__main__":
    main()
