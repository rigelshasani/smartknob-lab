// USB HID "System Multi-Axis Controller" (Windows Radial Controller / Surface Dial).
// Same descriptor as upstream: report ID 10, 1 button bit + 15-bit relative dial in 0.1 deg.
#pragma once
#include "USB.h"
#include "USBHID.h"

static USBHID HID;

static const uint8_t dial_report_descriptor[] = {
    0x05, 0x01, 0x09, 0x0e, 0xa1, 0x01, 0x85, 10,   0x05, 0x0d, 0x09, 0x21, 0xa1, 0x00,
    0x05, 0x09, 0x09, 0x01, 0x95, 0x01, 0x75, 0x01, 0x15, 0x00, 0x25, 0x01, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x37, 0x95, 0x01, 0x75, 0x0f, 0x55, 0x0f, 0x65, 0x14, 0x36, 0xf0,
    0xf1, 0x46, 0x10, 0x0e, 0x16, 0xf0, 0xf1, 0x26, 0x10, 0x0e, 0x81, 0x06, 0xc0, 0xc0};

class SurfaceDial : public USBHIDDevice {
 public:
  SurfaceDial() {
    static bool added = false;
    if (!added) {
      added = true;
      HID.addDevice(this, sizeof(dial_report_descriptor));
    }
  }
  void begin() { HID.begin(); }
  uint16_t _onGetDescriptor(uint8_t *buf) override {
    memcpy(buf, dial_report_descriptor, sizeof(dial_report_descriptor));
    return sizeof(dial_report_descriptor);
  }
  // degrees_x10: signed rotation in 0.1 degree units (clockwise positive).
  bool send(bool pressed, int16_t degrees_x10) {
    uint16_t word = ((uint16_t)(degrees_x10 & 0x7FFF) << 1) | (pressed ? 1 : 0);
    uint8_t report[2] = {(uint8_t)(word & 0xFF), (uint8_t)(word >> 8)};
    return HID.SendReport(10, report, 2);
  }
};

static SurfaceDial surface_dial; // constructed before USB starts, so the descriptor is included
