// Build configuration and pin map for the MaTouch SmartKnob.
#pragma once
#include <Arduino.h>

#define KNOB_FW_VERSION "knob 0.1.0"

// ---- Security posture -----------------------------------------------------------------
// This firmware talks to its host over USB only. Wi-Fi, Bluetooth and over-the-air updates
// are not compiled in at all, so there is no network service to attack or password to leak.
// (The upstream web server / OTA / BLE code is intentionally not ported. If wireless is ever
// needed, add it behind authentication: see docs/security-review.md.)

// Keep the 1200-baud "touch" that reboots into the USB bootloader. Physical USB access can
// always reflash an ESP32 without secure boot (BOOT + RESET buttons), so disabling this only
// costs convenience. Set to 0 to require the buttons.
#define KNOB_ALLOW_USB_BOOTLOADER_RESET 1

// Upstream counted positions *down* for positive shaft rotation, and its Surface Dial mapping
// implies positive shaft rotation is clockwise. haptics.h counts *up* for positive rotation,
// so clockwise should increase the value. Not yet verified by hand: if a clockwise turn
// counts down on your unit, set this to 1.
#define KNOB_INVERT_ROTATION 0

// ---- Pins (from the upstream source; see docs/hardware.md) ------------------------------
#define PIN_TFT_SCLK 11
#define PIN_TFT_MOSI 12
#define PIN_TFT_CS 10
#define PIN_TFT_DC 14
#define PIN_TFT_RST 9
#define PIN_TFT_BLK 13

#define PIN_TOUCH_SDA 6
#define PIN_TOUCH_SCL 8
#define TOUCH_I2C_ADDR 0x15

#define PIN_MT6701_SCK 2
#define PIN_MT6701_MISO 1
#define PIN_MT6701_CS 42

#define PIN_MOTOR_A 17
#define PIN_MOTOR_B 15
#define PIN_MOTOR_C 16
#define MOTOR_POLE_PAIRS 7

#define PIN_BUTTON 5      // active low; deep-sleep wake source
#define PIN_POWER_HOLD 18 // must be driven HIGH to stay powered on battery
#define PIN_OFF 7
#define PIN_OFF_UP 39

// ---- Behaviour --------------------------------------------------------------------------
#define BACKLIGHT_LEDC_CHANNEL 0
#define DEFAULT_BRIGHTNESS 60          // percent
#define IDLE_DIM_MS (60UL * 1000)      // backlight off after this long without input
#define IDLE_SLEEP_MS (10UL * 60000)   // deep sleep after this long, only when USB is not connected
