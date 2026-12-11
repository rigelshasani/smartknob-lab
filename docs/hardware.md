# Hardware: MaTouch SmartKnob

## Components

| Part | Detail |
|---|---|
| MCU module | ESP32-S3-WROOM-1U-N16R8 (chip ESP32-S3 QFN56 rev v0.2, dual core 240 MHz, Wi-Fi + BLE 5) |
| Memory | 16 MB quad SPI flash (manufacturer 0x46, device 0x4018), 8 MB embedded PSRAM |
| Display | 1.28" round IPS, 240×240, GC9A01 driver, SPI |
| Touch | CST816S, I²C address 0x15 |
| Motor | 3205B brushless gimbal motor, 7 pole pairs, hollow shaft (display wiring passes through it) |
| Angle sensor | MT6701 magnetic encoder, read over SPI (14-bit) |
| Power | USB-C 5 V or an internal 3.7 V LiPo, with a charger and a soft power latch |
| Buttons | Function button (GPIO5), plus BOOT and RESET |

Schematics are in `firmware/upstream/hardware/` (`Main_V1.5.pdf`, `Display_V1.2.pdf`).
The 3D-printable case is `firmware/upstream/3dfile/case.stl`.

## Pin map (from the upstream source)

| Function | GPIO |
|---|---|
| LCD SCLK / MOSI / CS / DC / RST / backlight | 11 / 12 / 10 / 14 / 9 / 13 (PWM, LEDC channel 0) |
| Touch SDA / SCL | 6 / 8 |
| MT6701 CLK / data (MISO) / CS | 2 / 1 / 42 |
| Motor phases (3-PWM driver) | 17, 16, 15 (`BLDCDriver3PWM(17, 15, 16)`) |
| Push button | 5 (active low; also the deep-sleep wake source) |
| Power latch (`IO_ON_OFF`) | 18 (held high to stay on) |
| `OFF_PIN` / `OFF_UP_PIN` | 7 / 39 |

To do: confirm these against the schematic, and identify the motor driver IC.

## USB enumeration (Windows, as observed 2026-12-10)

Normal mode (stock firmware, TinyUSB through the Arduino USB-OTG stack):

| | |
|---|---|
| VID:PID | `303A:1001` |
| Product / manufacturer | `ESP32S3_DEV` / `Espressif Systems` (HID interface: `TinyUSB HID`) |
| Serial number | MAC without separators |
| Interface 0 | HID, usage page 0x01, usage 0x0E (System Multi-Axis Controller), so Windows sees a Surface Dial |
| Interface 1 | CDC ACM, shows up as a COM port. Silent, because `Serial` goes to UART0, not USB. |

ROM download mode (after the 1200-baud touch; see [backup-and-flashing.md](backup-and-flashing.md)):
the same VID:PID, but the built-in USB-Serial/JTAG controller enumerates instead. The serial
number is the colon-separated MAC, there's a CDC port with a *new* COM number, and a JTAG interface.

### HID report descriptor (56 bytes)

```
05 01 09 0e a1 01 05 0d 09 21 a1 00 85 0a 05 09 09 01 15 00 25 01 75 01 95 01 81 02
05 01 09 37 16 f0 f1 26 10 0e 36 f0 f1 46 10 0e 55 0f 65 14 75 0f 95 01 81 06 c0 c0
```

This is Microsoft's Radial Controller layout:

- Report ID 10
- Digitizer Puck containing one button bit
- 15-bit **relative** Dial, range ±3600, unit 0.1°

The payload is one little-endian 16-bit word: bit 0 is the button and bits 1–15 are the signed dial
delta in 0.1° units. The firmware only sends four fixed values (`CustomHIDDevice::send` in
`firmware/upstream/example/matouch_knob/interface.h`):

| Constant | Bytes | Meaning |
|---|---|---|
| `DIAL_R` | `C8 00` | +100, i.e. +10° |
| `DIAL_L` | `38 FF` | −100, i.e. −10° |
| `DIAL_PRESS` | `01 00` | button down |
| `DIAL_RELEASE` | `00 00` | button up |

Each haptic detent therefore sends a fixed ±10° step, whatever the physical detent angle.

## Flash layout

| Name | Type | Offset | Size | Contents on our unit |
|---|---|---|---|---|
| (bootloader) | | 0x0 | | ESP-IDF 2nd-stage bootloader |
| (partition table) | | 0x8000 | | |
| nvs | data/nvs | 0x9000 | 20 KB | Used: Arduino EEPROM blob (settings, motor zero angle), Wi-Fi AP state, BLE bonding key, `frist/ffat` flag |
| otadata | data/ota | 0xE000 | 8 KB | |
| app0 | app/ota_0 | 0x10000 | 3 MB | Stock firmware (about 1.99 MB used) |
| app1 | app/ota_1 | 0x310000 | 3 MB | Empty: no OTA has ever been applied |
| ffat | data/fat | 0x610000 | ~9.9 MB | Formatted FAT, no files (no custom images uploaded) |
| coredump | data/coredump | 0xFF0000 | 64 KB | Empty |
