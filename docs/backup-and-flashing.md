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

## Build and flash upstream (Arduino)

Not done yet. When we do it, the settings are:
- Board "ESP32S3 Dev Module", Arduino-ESP32 core **2.0.17**
- PSRAM: OPI PSRAM
- Flash: 16 MB, partition scheme "16M Flash (3MB APP/9.9MB FATFS)"
- USB Mode: USB-OTG (TinyUSB)
- The library versions listed in `firmware/upstream/README.md`. LVGL and GFX ship as zips in `firmware/upstream/libraries/`.

The plan is to move to a pinned, scriptable build (arduino-cli or PlatformIO) so it can be reproduced
on Windows, the Jetson and in CI.

## eFuses

Read-only check: `python -m espefuse --port COM4 --before no-reset summary`.
Never burn eFuses (flash encryption, secure boot, JTAG disable) without a written plan: it can't be undone.
