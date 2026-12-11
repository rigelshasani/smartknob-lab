// Build configuration and pin map for the MaTouch SmartKnob.
#pragma once
#include <Arduino.h>

#define KNOB_FW_VERSION "knob 0.2.0"

// ---- Security posture -----------------------------------------------------------------
// Hosts talk to the knob over USB, or over Bluetooth LE with a bonded, encrypted link (see
// ble_link.h): new pairings are only accepted from the knob's own menu, with a 6-digit code
// shown on its screen. Wi-Fi and over-the-air updates are not compiled in at all.
// Set KNOB_ENABLE_BLE to 0 for a USB-only build.
#define KNOB_ENABLE_BLE 1

// Screen orientation: 0 = upstream default (text upright with the USB plug at the top),
// 2 = turned 180 degrees so the plug points away from the hand holding it.
#define KNOB_DISPLAY_ROTATION 2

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
// Idle behaviour. Plugged into a computer (USB enumerated), the knob never sleeps and the screen
// only dims, so it stays usable. On battery alone it turns the backlight off, then deep-sleeps.
#define KNOB_ESCAPE_HOLD_MS 3000        // hold the button this long to take the knob back from an app
#define IDLE_DIM_MS (2UL * 60000)        // on USB: dim the screen after this long without input
#define IDLE_DIM_PERCENT 10              // on USB: dimmed brightness, still readable
#define IDLE_BATTERY_OFF_MS (60UL * 1000) // on battery: backlight off after this long
#define IDLE_SLEEP_MS (10UL * 60000)     // on battery: deep sleep after this long
