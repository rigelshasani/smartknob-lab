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
    # Windows can list the bootloader port a moment before its driver is usable, so wait
    # until it actually opens.
    import serial.tools.list_ports
    deadline = time.time() + 15
    while time.time() < deadline:
        for p in serial.tools.list_ports.comports():
            if p.vid == 0x303A and p.pid == 0x1001 and p.serial_number and ":" in p.serial_number:
                try:
                    serial.Serial(p.device).close()
                except serial.SerialException:
                    continue
                print(p.device)  # last line of output = bootloader port
                return
        time.sleep(0.5)
    sys.exit("bootloader port did not appear; hold BOOT, tap RESET, release BOOT and retry")


if __name__ == "__main__":
    main()
