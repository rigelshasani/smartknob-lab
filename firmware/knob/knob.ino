// MaTouch SmartKnob firmware: haptic mode gallery + USB host protocol.
// USB only: no Wi-Fi, Bluetooth or OTA (see config.h). Protocol: docs/protocol.md.
#include <Wire.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <OneButton.h>
#include "driver/rtc_io.h"
#include "USB.h"
#include "config.h"
#include "haptics.h"
#include "modes.h"
#include "ui.h"
#include "dial_hid.h"

// ---- State -------------------------------------------------------------------------------
static Preferences prefs;
static int mode_index = 0;          // active built-in mode (when !host_mode)
static bool in_menu = false;
static int menu_return_mode = 0;
static bool host_mode = false;      // host has taken control with a "config" command
static KnobConfig active_config;
static String host_title, host_sub, host_hint, host_value;
static bool host_value_set = false;
static uint8_t brightness = DEFAULT_BRIGHTNESS;
static uint32_t last_activity = 0;
static bool dimmed = false;

static int32_t last_position = INT32_MIN;
static float last_sub = 0;
static uint32_t last_ui_update = 0;
static bool ui_dirty = true;

static OneButton button(PIN_BUTTON, true, true);
static OneButton touch_button; // driven from the touch panel (tap in the centre)

// ---- Host output -------------------------------------------------------------------------
static void emit(JsonDocument &doc) {
  serializeJson(doc, Serial);
  Serial.print('\n');
}

static void emit_simple(const char *ev, const char *key = nullptr, const char *val = nullptr) {
  JsonDocument d;
  d["ev"] = ev;
  if (key) d[key] = val;
  emit(d);
}

// ---- Activity / power --------------------------------------------------------------------
static void activity() {
  last_activity = millis();
  if (dimmed) {
    dimmed = false;
    display_set_brightness(brightness);
  }
}

static void go_to_sleep() {
  emit_simple("sleep");
  Serial.flush();
  ui_set_text("", "Sleeping", "press to wake");
  ui_set_value("");
  delay(400);
  haptics_enabled = false;
  delay(20);
  motor.disable();
  display_set_brightness(0);
  while (digitalRead(PIN_BUTTON) == LOW) delay(10); // don't wake straight back up
  digitalWrite(PIN_POWER_HOLD, LOW);                 // on battery this powers off entirely
  rtc_gpio_init((gpio_num_t)PIN_TFT_BLK);
  rtc_gpio_pullup_dis((gpio_num_t)PIN_TFT_BLK);
  rtc_gpio_pulldown_en((gpio_num_t)PIN_TFT_BLK);
  rtc_gpio_init((gpio_num_t)PIN_BUTTON);
  rtc_gpio_pullup_en((gpio_num_t)PIN_BUTTON);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BUTTON);
  gpio_deep_sleep_hold_en();
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BUTTON, 0);
  esp_deep_sleep_start();
}

// ---- Modes -------------------------------------------------------------------------------
static void apply_config(const KnobConfig &c) {
  active_config = c;
  last_position = INT32_MIN;
  haptics_set_config(c);
  ui_dirty = true;
}

static void select_mode(int i, bool announce = true) {
  i = constrain(i, 0, NUM_MODES - 1);
  in_menu = false;
  host_mode = false;
  if (MODES[i].kind == ModeKind::SLEEP) {
    go_to_sleep();
    return;
  }
  mode_index = i;
  prefs.putInt("mode", i);
  ui_set_text(MODES[i].name, MODES[i].hint, "hold: modes");
  apply_config(MODES[i].config);
  if (announce) {
    JsonDocument d;
    d["ev"] = "mode";
    d["index"] = i;
    d["name"] = MODES[i].name;
    emit(d);
  }
}

static void open_menu() {
  in_menu = true;
  menu_return_mode = mode_index;
  ui_set_text("Modes", MODES[mode_index].name, MODES[mode_index].hint);
  apply_config(menu_config(mode_index));
  emit_simple("menu", "state", "open");
}

static void close_menu_without_change() {
  emit_simple("menu", "state", "closed");
  select_mode(menu_return_mode, false);
}

// ---- Display value text -----------------------------------------------------------------
static void format_value(char *buf, size_t n, int32_t pos, float sub) {
  if (in_menu) {
    snprintf(buf, n, "%d", pos + 1);
  } else if (host_mode && host_value_set) {
    snprintf(buf, n, "%s", host_value.c_str());
  } else if (!host_mode && strcmp(MODES[mode_index].name, "On / Off") == 0) {
    snprintf(buf, n, "%s", pos ? "ON" : "OFF");
  } else if (active_config.num_positions == 1) {
    snprintf(buf, n, "%+d\xC2\xB0", (int)lroundf(degrees(sub * active_config.position_width_radians)));
  } else {
    snprintf(buf, n, "%ld", (long)pos);
  }
}

// ---- Knob state -> events, HID, UI -------------------------------------------------------
static void handle_knob_state() {
  KnobState s;
  if (xQueueReceive(knob_state_queue, &s, 0) != pdTRUE) return;

  if (last_position != INT32_MIN && s.current_position != last_position) {
    int32_t delta = s.current_position - last_position;
    activity();
    if (in_menu) {
      int i = constrain(s.current_position, 0, NUM_MODES - 1);
      ui_set_text(nullptr, MODES[i].name, MODES[i].hint);
    } else {
      JsonDocument d;
      d["ev"] = "turn";
      d["pos"] = s.current_position;
      d["delta"] = delta;
      emit(d);
      if (!host_mode && MODES[mode_index].kind == ModeKind::SURFACE_DIAL) {
        surface_dial.send(digitalRead(PIN_BUTTON) == LOW, (int16_t)(delta * 100)); // 10 deg per detent
      }
    }
  }
  if (fabsf(s.sub_position_unit - last_sub) > 0.05f) activity();

  bool changed = s.current_position != last_position || fabsf(s.sub_position_unit - last_sub) > 0.02f;
  last_position = s.current_position;
  last_sub = s.sub_position_unit;

  if ((changed || ui_dirty) && millis() - last_ui_update > 33) {
    char buf[32];
    format_value(buf, sizeof(buf), s.current_position, s.sub_position_unit);
    ui_set_value(buf);
    ui_set_ring(s.current_position, s.sub_position_unit, s.config.num_positions, s.config.position_width_radians);
    last_ui_update = millis();
    ui_dirty = false;
  }
}

// ---- Buttons -----------------------------------------------------------------------------
static void on_click() {
  activity();
  if (in_menu) {
    select_mode(constrain(last_position, 0, NUM_MODES - 1));
    return;
  }
  emit_simple("button", "type", "click");
}

static void on_double_click() {
  activity();
  if (!in_menu) emit_simple("button", "type", "double");
}

static void on_long_press() {
  activity();
  haptics_pulse(2.5f);
  if (in_menu) {
    close_menu_without_change();
  } else if (host_mode) {
    emit_simple("button", "type", "long"); // the host owns the knob; let it decide
  } else {
    open_menu();
  }
}

static bool button_was_down = false;
static void poll_button_edges() {
  bool down = digitalRead(PIN_BUTTON) == LOW;
  if (down == button_was_down) return;
  button_was_down = down;
  activity();
  if (down) haptics_pulse(2.0f); // tactile "press" click
  if (!in_menu) {
    emit_simple("button", "type", down ? "down" : "up");
    if (!host_mode && MODES[mode_index].kind == ModeKind::SURFACE_DIAL) surface_dial.send(down, 0);
  }
}

static bool touch_centre_pressed() {
  uint8_t d[7];
  Wire.beginTransmission(TOUCH_I2C_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission(true) != 0) return false;
  if (Wire.requestFrom((uint16_t)TOUCH_I2C_ADDR, (size_t)7, true) != 7) return false;
  for (auto &b : d) b = Wire.read();
  if ((d[1] >> 6) != 2) return false; // event 2 = contact
  int x = d[2] + (d[1] & 0x0f) * 256;
  int y = d[4] + (d[3] & 0x0f) * 256;
  return x > 60 && x < 180 && y > 60 && y < 180;
}

// ---- Host protocol (newline-delimited JSON over USB CDC) --------------------------------
static float jf(JsonVariantConst v, float def) { return v.is<float>() ? v.as<float>() : def; }
static int32_t ji(JsonVariantConst v, int32_t def) { return v.is<int32_t>() ? v.as<int32_t>() : def; }

static void handle_command(JsonDocument &in) {
  const char *cmd = in["cmd"] | "";
  JsonDocument out;
  if (!strcmp(cmd, "hello") || !strcmp(cmd, "info")) {
    out["ev"] = "hello";
    out["fw"] = KNOB_FW_VERSION;
    out["mode"] = host_mode ? -1 : mode_index;
    JsonArray m = out["modes"].to<JsonArray>();
    for (int i = 0; i < NUM_MODES; i++) m.add(MODES[i].name);
    emit(out);
  } else if (!strcmp(cmd, "ping")) {
    emit_simple("pong");
  } else if (!strcmp(cmd, "mode")) {
    select_mode(ji(in["index"], mode_index));
  } else if (!strcmp(cmd, "config")) {
    // Host takes control. Unspecified fields default to a pleasant clicky unbounded knob.
    KnobConfig c;
    c.num_positions = ji(in["positions"], 0);
    c.position = ji(in["position"], 0);
    c.position_width_radians = radians(jf(in["width_deg"], 12));
    c.detent_strength_unit = jf(in["detent"], 2.0f);
    c.endstop_strength_unit = jf(in["endstop"], 1.5f);
    c.snap_point = jf(in["snap"], 1.1f);
    c.tick_strength = jf(in["tick"], 1.5f);
    if (c.position_width_radians <= 0 || c.snap_point <= 0) {
      emit_simple("error", "msg", "width_deg and snap must be > 0");
      return;
    }
    in_menu = false;
    host_mode = true;
    if (in["title"].is<const char *>()) host_title = in["title"].as<const char *>();
    if (in["sub"].is<const char *>()) host_sub = in["sub"].as<const char *>();
    if (in["hint"].is<const char *>()) host_hint = in["hint"].as<const char *>();
    ui_set_text(host_title.c_str(), host_sub.c_str(), host_hint.c_str());
    apply_config(c);
    emit_simple("ok", "cmd", "config");
  } else if (!strcmp(cmd, "text")) {
    if (in["title"].is<const char *>()) host_title = in["title"].as<const char *>();
    if (in["sub"].is<const char *>()) host_sub = in["sub"].as<const char *>();
    if (in["hint"].is<const char *>()) host_hint = in["hint"].as<const char *>();
    if (in["value"].is<const char *>()) {
      host_value = in["value"].as<const char *>();
      host_value_set = true;
    } else if (in["value"].isNull() && in.containsKey("value")) {
      host_value_set = false; // "value": null -> show the position again
    }
    if (host_mode) ui_set_text(host_title.c_str(), host_sub.c_str(), host_hint.c_str());
    ui_dirty = true;
    activity();
    emit_simple("ok", "cmd", "text");
  } else if (!strcmp(cmd, "pulse")) {
    haptics_pulse(constrain(jf(in["strength"], 2.0f), 0.0f, 5.0f));
    emit_simple("ok", "cmd", "pulse");
  } else if (!strcmp(cmd, "brightness")) {
    brightness = constrain(ji(in["value"], brightness), 0, 100);
    prefs.putUChar("bright", brightness);
    display_set_brightness(brightness);
    emit_simple("ok", "cmd", "brightness");
  } else if (!strcmp(cmd, "release")) {
    select_mode(mode_index); // give control back to the on-device mode
  } else {
    emit_simple("error", "msg", "unknown cmd");
  }
}

static String rx_line;
static void poll_serial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (rx_line.length()) {
        JsonDocument in;
        if (deserializeJson(in, rx_line) == DeserializationError::Ok) {
          handle_command(in);
        } else {
          emit_simple("error", "msg", "bad json");
        }
        rx_line = "";
      }
    } else if (rx_line.length() < 512) {
      rx_line += c;
    }
  }
}

// ---- Setup / main loop -------------------------------------------------------------------
void setup() {
  // Deep sleep (ours or the stock firmware's) leaves the backlight and button pins switched to
  // the RTC domain, and that survives a software reset (e.g. after flashing). Reclaim them
  // explicitly, or the backlight stays dark and the button reads nothing.
  const gpio_num_t rtc_pins[] = {(gpio_num_t)PIN_TFT_BLK, (gpio_num_t)PIN_BUTTON};
  for (gpio_num_t p : rtc_pins) {
    rtc_gpio_hold_dis(p);
    rtc_gpio_deinit(p);
    gpio_hold_dis(p);
  }
  gpio_deep_sleep_hold_dis();
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  pinMode(PIN_POWER_HOLD, OUTPUT);
  digitalWrite(PIN_POWER_HOLD, HIGH); // hold power on (battery)
  pinMode(PIN_OFF_UP, OUTPUT);
  digitalWrite(PIN_OFF_UP, LOW);
  pinMode(PIN_OFF, OUTPUT);
  digitalWrite(PIN_OFF, LOW);

  Serial.begin(115200);
  Serial.setTxTimeoutMs(5); // never stall the UI on a host that isn't reading
  Serial.enableReboot(KNOB_ALLOW_USB_BOOTLOADER_RESET);
  surface_dial.begin();

  prefs.begin("knob");
  brightness = prefs.getUChar("bright", DEFAULT_BRIGHTNESS);
  mode_index = constrain(prefs.getInt("mode", 0), 0, NUM_MODES - 1);
  if (MODES[mode_index].kind == ModeKind::SLEEP) mode_index = 0;

  display_begin(brightness);
  ui_set_text("SmartKnob", "calibrating...", "hands off for a moment");

  Wire.begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL);
  button.attachClick(on_click);
  button.attachDoubleClick(on_double_click);
  button.attachLongPressStart(on_long_press);
  button.setPressMs(700);
  touch_button.attachClick(on_click);
  touch_button.attachDoubleClick(on_double_click);
  touch_button.attachLongPressStart(on_long_press);
  touch_button.setPressMs(700);

  haptics_begin();
  select_mode(mode_index, false);
  last_activity = millis();
  emit_simple("boot", "fw", KNOB_FW_VERSION);
}

void loop() {
  static uint32_t last_touch_poll = 0;
  handle_knob_state();
  poll_serial();
  poll_button_edges();
  button.tick();
  if (millis() - last_touch_poll >= 20) {
    last_touch_poll = millis();
    touch_button.tick(touch_centre_pressed());
  }

  // USB is true while a computer has enumerated the knob. Don't use Serial here: it is only
  // true when the host sets both DTR and RTS, which our tools don't, so a running app such as
  // the radio would not have kept the knob awake.
  const bool on_usb = (bool)USB;
  const uint32_t idle = millis() - last_activity;
  if (!dimmed && idle > (on_usb ? IDLE_DIM_MS : IDLE_BATTERY_OFF_MS)) {
    dimmed = true;
    display_set_brightness(on_usb ? min<uint8_t>(IDLE_DIM_PERCENT, brightness) : 0);
  }
  if (!on_usb && idle > IDLE_SLEEP_MS) go_to_sleep();
  delay(2);
}
