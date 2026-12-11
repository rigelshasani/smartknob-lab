# Backup, restore and flashing

## Enter the bootloader

esptool's normal auto-reset (`default-reset`, `usb-reset`) **does not work** on the stock firmware's
TinyUSB CDC port. Use the 1200-baud touch instead:

```bash
python tools/enter_bootloader.py COM3          # Linux/Jetson: /dev/ttyACM0
```

The ROM bootloader then enumerates as a **new** port (COM3 became COM4 on Windows). Pass that port
to esptool with `--before no-reset`.

Hardware fallback: hold **BOOT**, tap **RESET**, release BOOT.

## Back up (read-only)

```bash
python -m esptool --port COM4 --before no-reset --after no-reset --baud 921600 \
    read-flash 0 ALL dumps/<date>/flash_full_16MB.bin
python -m esptool --port COM4 --before no-reset --after hard-reset chip-id   # back to normal firmware
```

A 16 MB read takes about 90 s. Record the SHA-256 in the doc that uses the dump. Dumps stay in
`dumps/`, which git ignores, because NVS holds BLE bonding keys and possibly Wi-Fi credentials.

Existing backup: `dumps/stock-2026-12-10/flash_full_16MB.bin`,
SHA-256 `CD5247D5678FF40F8C624A1B18A034A8AC61B1C6ABB260D81D56AD026CEA6EBD`.

## Restore the stock firmware

**Writes flash. Only do this on purpose.**

```bash
python -m esptool --port COM4 --before no-reset --after hard-reset write-flash 0 dumps/stock-2026-12-10/flash_full_16MB.bin
```

This restores everything, including the old settings and BLE bond.

## Build and flash from source

`tools/build.py` installs a pinned toolchain into `.arduino/` (git-ignored) and builds with arduino-cli:

```bash
python tools/build.py setup                 # once: core esp32 2.0.17 + pinned libraries (~1 GB)
python tools/build.py build                 # default sketch: firmware/upstream/example/matouch_knob
python tools/enter_bootloader.py COM3
python tools/build.py flash COM4            # writes ONLY the app partition at 0x10000
```

The board settings live in `FQBN` in `tools/build.py`:
- ESP32-S3, OPI PSRAM, 16 MB QIO flash, `app3M_fat9M_16MB` partitions
- USB-OTG (TinyUSB) with **CDC on boot**. The stock device has a CDC port that honours the 1200-baud reset, which only happens with CDC on boot.

The generated partition table is byte-identical to the stock one, so app-only flashing is safe.

**Serial log:** the CDC port only prints while DTR is asserted. Most terminals do that; with pyserial, set `dtr=True`.

### Build history

| Date | What | App size | SHA-256 of app image |
|---|---|---|---|
| 2026-12-10 | Upstream `31f84be`, unmodified. Flashed; boots, USB HID and CDC present, motor loop running | 1,955,504 B | `1609DF56104FA526D3BC887832A080F83F38B0C5C0F42958C9C56D908E2FE658` |

Stock factory app for comparison: 1,991,440 B (a different revision; see stock-firmware.md).

## eFuses

Read-only check: `python -m espefuse --port COM4 --before no-reset summary`.
Never burn eFuses (flash encryption, secure boot, JTAG disable) without a written plan: it can't be undone.
