"""Find the MaTouch SmartKnob and print what it exposes over USB. Read-only.

Usage: python tools/probe_device.py
"""
import serial.tools.list_ports

VID, PID = 0x303A, 0x1001


def main() -> None:
    ports = [p for p in serial.tools.list_ports.comports() if p.vid == VID and p.pid == PID]
    print("Serial ports:")
    for p in ports:
        # Stock firmware: serial number is the bare MAC. ROM bootloader: colon-separated MAC.
        mode = "ROM bootloader" if p.serial_number and ":" in p.serial_number else "application"
        print(f"  {p.device:15s} serial={p.serial_number} product={p.product} ({mode})")
    if not ports:
        print("  none found; is the knob plugged in and awake (press the button)?")

    try:
        import hid
    except ImportError:
        print("hidapi not installed; skipping HID")
        return
    print("HID interfaces:")
    for d in hid.enumerate(VID, PID):
        print(f"  usage_page=0x{d['usage_page']:02X} usage=0x{d['usage']:02X} "
              f"iface={d['interface_number']} product={d['product_string']!r}")
        try:
            h = hid.device()
            h.open_path(d["path"])
            desc = bytes(h.get_report_descriptor())
            h.close()
            print(f"  report descriptor ({len(desc)} bytes): {desc.hex(' ')}")
        except Exception as e:  # get_report_descriptor needs hidapi >= 0.14
            print(f"  could not read descriptor: {e}")


if __name__ == "__main__":
    main()
