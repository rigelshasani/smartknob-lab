// Built-in haptic modes. Long-press the knob to open the mode menu; the host can also select
// these by index or send its own KnobConfig.
#pragma once
#include "haptics.h"

enum class ModeKind : uint8_t { DEMO, APP, SURFACE_DIAL, BT_PAIR, BT_FORGET, SLEEP };

struct Mode {
  const char *name;
  const char *hint;
  ModeKind kind;
  KnobConfig config; // num_positions, position, width, detent, endstop, snap, tick
};

#define DEG(x) ((x) * PI / 180.0f)

static const Mode MODES[] = {
    // Apps on the computer. Choosing one sends {"ev":"app","name":...}; the app takes control.
    {"Radio", "Knob Radio on the PC", ModeKind::APP, {0, 0, DEG(12), 2.0f, 1, 1.1f, 2.0f}},
    // The clicky ones: strong detents plus a torque tick on every step.
    {"Clicky", "12 deg, strong + tick", ModeKind::DEMO, {0, 0, DEG(12), 2.0f, 1, 1.1f, 2.0f}},
    {"Ratchet", "24 deg, heavy clunks", ModeKind::DEMO, {0, 0, DEG(24), 3.0f, 1, 1.1f, 3.0f}},
    {"Fine clicks", "5 deg, light ticks", ModeKind::DEMO, {0, 0, DEG(5), 1.2f, 1, 1.1f, 1.2f}},
    {"Volume 0-100", "2 deg steps, end stops", ModeKind::DEMO, {101, 50, DEG(2), 0.8f, 1.5f, 1.1f, 0.8f}},
    {"On / Off", "2-position switch", ModeKind::DEMO, {2, 0, DEG(60), 1.0f, 1, 0.55f, 0}},
    {"Selector 1-8", "8 detents, end stops", ModeKind::DEMO, {8, 0, DEG(30), 2.0f, 1.5f, 1.1f, 2.0f}},
    {"Spring", "returns to centre", ModeKind::DEMO, {1, 0, DEG(60), 0.01f, 0.6f, 1.1f, 0}},
    // SmartKnob's classic demo set.
    {"Free spin", "no detents", ModeKind::DEMO, {0, 0, DEG(10), 0, 1, 1.1f, 0}},
    {"Bounded 0-10", "smooth, end stops", ModeKind::DEMO, {11, 0, DEG(10), 0, 1, 1.1f, 0}},
    {"Fine 0-255", "1 deg detents", ModeKind::DEMO, {256, 127, DEG(1), 1, 1, 1.1f, 0}},
    {"Coarse strong", "32 positions", ModeKind::DEMO, {32, 0, DEG(8.225806452f), 2, 1, 1.1f, 0}},
    {"Coarse weak", "32 positions", ModeKind::DEMO, {32, 0, DEG(8.225806452f), 0.2f, 1, 1.1f, 0}},
    // Utilities.
    {"Surface Dial", "Windows dial over USB", ModeKind::SURFACE_DIAL, {0, 0, DEG(6), 1.0f, 1, 1.1f, 0.8f}},
    {"Bluetooth pair", "pair with a computer", ModeKind::BT_PAIR, {0, 0, DEG(10), 0, 1, 1.1f, 0}},
    {"Forget Bluetooth", "remove all pairings", ModeKind::BT_FORGET, {0, 0, DEG(10), 0, 1, 1.1f, 0}},
    {"Sleep", "power off; press to wake", ModeKind::SLEEP, {0, 0, DEG(10), 0, 1, 1.1f, 0}},
};

static const int NUM_MODES = sizeof(MODES) / sizeof(MODES[0]);

// The mode menu itself: one detent per mode, end stops at both ends.
static KnobConfig menu_config(int current) {
  return {NUM_MODES, current, DEG(20), 1.5f, 2.0f, 1.1f, 1.5f};
}
