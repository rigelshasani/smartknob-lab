"""Reboot the knob into the ESP32-S3 ROM bootloader with the 1200-baud touch.

esptool's own reset sequences don't work on the stock firmware's TinyUSB CDC port; this does.
The bootloader re-enumerates on a NEW port: run probe_device.py afterwards to find it.
Nothing is written; to get back to the app, run esptool with --after hard-reset or press RESET.

Usage: python tools/enter_bootloader.py COM3     (Linux: /dev/ttyACM0)
"""
import sys
import time

import serial


def main() -> None:
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        # Windows may report an error while configuring the port because the device
        # drops off the bus mid-call; that still means the reset worked.
        p = serial.Serial(sys.argv[1], 1200)
        p.dtr = True
        time.sleep(0.2)
        p.dtr = False
        time.sleep(0.2)
        p.close()
    except serial.SerialException as e:
        print(f"(port error, usually harmless here: {e})")
    time.sleep(3)
    print("Done. Look for the bootloader's new port with: python tools/probe_device.py")


if __name__ == "__main__":
    main()
