// MaTouch SmartKnob firmware: haptic mode gallery + USB host protocol.
// Host link over USB or bonded Bluetooth LE; no Wi-Fi or OTA (see config.h). Protocol: docs/protocol.md.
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
#if KNOB_ENABLE_BLE
#include "ble_link.h"
#endif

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
static bool host_via_ble = false;   // the host that took control is on Bluetooth
static bool cmd_from_ble = false;   // source of the command being handled
static bool pairing_ui = false;     // pairing screen is showing
static volatile bool usb_host_closed = false; // the USB host dropped DTR (app closed or killed)
static bool escape_done = false;    // this long press already took control back
static uint32_t app_asked_at = 0;   // when an APP mode asked the computer to take over
static uint32_t pairing_ui_close_at = 0;

static int32_t last_position = INT32_MIN;
static float last_sub = 0;
static uint32_t last_ui_update = 0;
static bool ui_dirty = true;

static OneButton button(PIN_BUTTON, true, true);
static OneButton touch_button; // driven from the touch panel (tap in the centre)

// ---- Host output -------------------------------------------------------------------------
static void emit(JsonDocument &doc) {
  char buf[600];
  size_t n = serializeJson(doc, buf, sizeof(buf) - 1);
  buf[n++] = '\n';
  Serial.write((const uint8_t *)buf, n);
#if KNOB_ENABLE_BLE
  ble_send(buf, n);
#endif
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

static void start_pairing_ui();
static void request_app(int i);
static void forget_bluetooth_ui();

static void select_mode(int i, bool announce = true) {
  i = constrain(i, 0, NUM_MODES - 1);
  in_menu = false;
  host_mode = false;
  if (MODES[i].kind == ModeKind::SLEEP) {
    go_to_sleep();
    return;
  }
  if (MODES[i].kind == ModeKind::BT_PAIR) {
    start_pairing_ui();
    return;
  }
  if (MODES[i].kind == ModeKind::BT_FORGET) {
    forget_bluetooth_ui();
    return;
  }
  mode_index = i;
  prefs.putInt("mode", i);
  if (MODES[i].kind == ModeKind::APP) {
    // Ask the app on the computer to take over. Only when chosen (announce), not when an app
    // hands control back, or the app would grab it straight back again.
    ui_set_text(MODES[i].name, announce ? "starting..." : "paused on the knob", "hold: modes | click: open");
    app_asked_at = 0;
  } else {
    ui_set_text(MODES[i].name, MODES[i].hint, "hold: modes");
  }
  apply_config(MODES[i].config);
  if (announce && MODES[i].kind == ModeKind::APP) request_app(i);
  if (announce) {
    JsonDocument d;
    d["ev"] = "mode";
    d["index"] = i;
    d["name"] = MODES[i].name;
    emit(d);
  }
}

static void request_app(int i) {
  JsonDocument d;
  d["ev"] = "app";
  d["name"] = "radio"; // the only app so far; MODES[i].name is "Radio"
  emit(d);
  ui_set_text(MODES[i].name, "starting...", "hold: modes");
  app_asked_at = millis();
  if (!app_asked_at) app_asked_at = 1;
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
  if (pairing_ui) {
#if KNOB_ENABLE_BLE
    if (ble_passkey) snprintf(buf, n, "%06lu", (unsigned long)ble_passkey);
    else snprintf(buf, n, "%s", ble_ev_paired ? "OK" : "...");
#endif
  } else if (in_menu) {
    snprintf(buf, n, "%d", pos + 1);
  } else if (host_mode && host_value_set) {
    snprintf(buf, n, "%s", host_value.c_str());
  } else if (!host_mode && MODES[mode_index].kind == ModeKind::APP) {
    snprintf(buf, n, "%s", "");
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
    if (pairing_ui) {
      // turning does nothing on the pairing screen
    } else if (in_menu) {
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
static void end_pairing_ui();

static void on_click() {
  activity();
  if (pairing_ui) {
    end_pairing_ui();
    return;
  }
  if (in_menu) {
    select_mode(constrain(last_position, 0, NUM_MODES - 1));
    return;
  }
  if (!host_mode && MODES[mode_index].kind == ModeKind::APP) {
    request_app(mode_index);
    return;
  }
  emit_simple("button", "type", "click");
}

static void on_double_click() {
  activity();
  if (!in_menu && !pairing_ui) emit_simple("button", "type", "double");
}

static void on_long_press() {
  activity();
  haptics_pulse(2.5f);
  if (pairing_ui) {
    end_pairing_ui();
  } else if (in_menu) {
    close_menu_without_change();
  } else if (host_mode) {
    emit_simple("button", "type", "long"); // the host owns the knob; let it decide
  } else {
    open_menu();
  }
}

// Holding the button for KNOB_ESCAPE_HOLD_MS takes the knob back from any app, so a crashed or
// killed host can never leave it stuck.
static void during_long_press() {
  if (!host_mode || escape_done || button.getPressedMs() < KNOB_ESCAPE_HOLD_MS) return;
  escape_done = true;
  haptics_pulse(3.0f);
  emit_simple("released", "by", "button");
  select_mode(mode_index, false);
}

static bool button_was_down = false;
static void poll_button_edges() {
  bool down = digitalRead(PIN_BUTTON) == LOW;
  if (down == button_was_down) return;
  button_was_down = down;
  if (down) escape_done = false;
  activity();
  if (down) haptics_pulse(2.0f); // tactile "press" click
  if (!in_menu && !pairing_ui) {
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
    out["mode_name"] = MODES[mode_index].name;
    JsonArray m = out["modes"].to<JsonArray>();
    for (int i = 0; i < NUM_MODES; i++) m.add(MODES[i].name);
#if KNOB_ENABLE_BLE
    JsonObject bt = out["bt"].to<JsonObject>();
    bt["connected"] = (bool)ble_connected;
    bt["secure"] = (bool)ble_secure;
    bt["subscribed"] = ble_tx_cccd && ble_tx_cccd->getNotifications();
    bt["bonded"] = ble_bonded_count();
    bt["via"] = cmd_from_ble ? "ble" : "usb";
#endif
    emit(out);
  } else if (!strcmp(cmd, "ping")) {
    emit_simple("pong");
  } else if (!strcmp(cmd, "mode")) {
    int i = constrain(ji(in["index"], mode_index), 0, NUM_MODES - 1);
    if (MODES[i].kind == ModeKind::BT_PAIR || MODES[i].kind == ModeKind::BT_FORGET) {
      emit_simple("error", "msg", "bluetooth pairing is only allowed from the knob itself");
      return;
    }
    select_mode(i);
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
    if (pairing_ui) end_pairing_ui();
    host_mode = true;
    host_via_ble = cmd_from_ble;
    app_asked_at = 0;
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
  } else if (!strcmp(cmd, "menu")) {
    select_mode(mode_index, false); // the host hands control back and opens the mode menu
    open_menu();
  } else {
    emit_simple("error", "msg", "unknown cmd");
  }
}

static void handle_line(String &line, bool from_ble) {
  JsonDocument in;
  cmd_from_ble = from_ble;
  if (deserializeJson(in, line) == DeserializationError::Ok) {
    handle_command(in);
  } else {
    emit_simple("error", "msg", "bad json");
  }
  cmd_from_ble = false;
  line = "";
}

static void feed_char(String &line, char c, bool from_ble) {
  if (c == '\n' || c == '\r') {
    if (line.length()) handle_line(line, from_ble);
  } else if (line.length() < 512) {
    line += c;
  }
}

static String usb_line, ble_line;
static void poll_serial() {
  while (Serial.available()) feed_char(usb_line, Serial.read(), false);
#if KNOB_ENABLE_BLE
  for (int c; (c = ble_read_byte()) >= 0;) feed_char(ble_line, (char)c, true);
#endif
}

// ---- Bluetooth pairing screen -----------------------------------------------------------
static void start_pairing_ui() {
#if KNOB_ENABLE_BLE
  in_menu = false;
  host_mode = false;
  pairing_ui = true;
  pairing_ui_close_at = 0;
  ble_open_pairing();
  ble_set_wanted(true);
  ui_set_text("Bluetooth", "on PC: add device", "SmartKnob | click: cancel");
  apply_config({0, 0, DEG(10), 0, 1, 1.1f, 0});
  emit_simple("bt", "state", "pairing");
#else
  select_mode(mode_index, false);
#endif
}

static void end_pairing_ui() {
#if KNOB_ENABLE_BLE
  ble_close_pairing();
#endif
  pairing_ui = false;
  select_mode(mode_index, false);
}

static void forget_bluetooth_ui() {
#if KNOB_ENABLE_BLE
  int n = ble_forget_all();
  char sub[32];
  snprintf(sub, sizeof(sub), "removed %d pairing%s", n, n == 1 ? "" : "s");
  ui_set_text("Bluetooth", sub, "");
  ui_set_value("");
  haptics_pulse(2.0f);
  emit_simple("bt", "state", "forgotten");
  delay(1500);
#endif
  select_mode(mode_index, false);
}

static void poll_usb_host() {
  if (!usb_host_closed) return;
  usb_host_closed = false;
  if (host_mode && !host_via_ble) {
    emit_simple("released", "by", "usb-close");
    select_mode(mode_index, false);
  }
}

static void poll_bluetooth() {
#if KNOB_ENABLE_BLE
  // Off the air while a computer has us on USB, except while pairing (opened by hand).
  static uint32_t usb_change_at = 0;
  static bool last_on_usb = false;
  const bool on_usb = (bool)USB;
  if (on_usb != last_on_usb) {
    last_on_usb = on_usb;
    usb_change_at = millis();
  }
  if (millis() - usb_change_at > 3000) ble_set_wanted(!on_usb || ble_pairing); // debounce
  ble_poll();
  // Link diagnostics for the host (USB and, if still up, Bluetooth).
  if (ble_ev_connected) {
    ble_ev_connected = false;
    emit_simple("bt", "state", "connected");
  }
  if (ble_ev_auth) {
    ble_ev_auth = false;
    JsonDocument d;
    d["ev"] = "bt";
    d["state"] = ble_last_auth_ok ? "encrypted" : "auth-failed";
    if (!ble_last_auth_ok) d["reason"] = ble_last_auth_reason;
    emit(d);
  }
  if (ble_ev_disconnected) {
    JsonDocument d;
    d["ev"] = "bt";
    d["state"] = "disconnected";
    d["reason"] = ble_disconnect_reason;
    emit(d);
    ble_ev_disconnected = false;
    if (host_mode && host_via_ble) select_mode(mode_index, false); // its app went away
  }
  if (!pairing_ui) return;
  activity(); // keep the screen bright while pairing
  if (ble_ev_passkey) {
    ble_ev_passkey = false;
    ui_set_text(nullptr, "type this code on the PC", "click: cancel");
    haptics_pulse(2.0f);
    ui_dirty = true;
  }
  if (ble_ev_paired && !pairing_ui_close_at) {
    ble_close_pairing();
    ble_passkey = 0;
    ui_set_text("Bluetooth", "paired", "");
    haptics_pulse(3.0f);
    emit_simple("bt", "state", "paired");
    ui_dirty = true;
    pairing_ui_close_at = millis() + 2000;
  }
  if (ble_ev_pair_failed && !pairing_ui_close_at) {
    ble_ev_pair_failed = false;
    ble_passkey = 0;
    ui_set_text("Bluetooth", "pairing failed", "try again from the menu");
    ui_dirty = true;
    pairing_ui_close_at = millis() + 2500;
  }
  if (!ble_pairing && !pairing_ui_close_at) pairing_ui_close_at = millis(); // window timed out
  if (pairing_ui_close_at && (int32_t)(millis() - pairing_ui_close_at) > 0) end_pairing_ui();
#endif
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
  Serial.onEvent(ARDUINO_USB_CDC_LINE_STATE_EVENT, [](void *, esp_event_base_t, int32_t, void *data) {
    auto *e = (arduino_usb_cdc_event_data_t *)data;
    if (!e->line_state.dtr) usb_host_closed = true; // port closed: the app is gone
  });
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
  button.attachDuringLongPress(during_long_press);
  touch_button.attachClick(on_click);
  touch_button.attachDoubleClick(on_double_click);
  touch_button.attachLongPressStart(on_long_press);
  touch_button.setPressMs(700);

  haptics_begin();
#if KNOB_ENABLE_BLE
  ble_begin();
#endif
  select_mode(mode_index, false);
  last_activity = millis();
  emit_simple("boot", "fw", KNOB_FW_VERSION);
}

void loop() {
  static uint32_t last_touch_poll = 0;
  handle_knob_state();
  poll_serial();
  poll_bluetooth();
  poll_usb_host();
  if (app_asked_at && !host_mode && millis() - app_asked_at > 4000) {
    app_asked_at = 0;
    ui_set_text(nullptr, "not running on the PC", "start Knob Radio | click: retry");
  }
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
