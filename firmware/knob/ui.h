// Round 240x240 display (GC9A01 over SPI) + LVGL 8 UI.
// Layout: outer ring = position, centre = big value, title above, subtitle and hint below.
#pragma once
#include <lvgl.h>
#include <Arduino_GFX_Library.h>
#include <esp_heap_caps.h>
#include "config.h"

LV_FONT_DECLARE(knob_font_20);
LV_FONT_DECLARE(knob_font_48);

static SemaphoreHandle_t lvgl_mutex;
#define LVGL_LOCK() xSemaphoreTakeRecursive(lvgl_mutex, portMAX_DELAY)
#define LVGL_UNLOCK() xSemaphoreGiveRecursive(lvgl_mutex)

static Arduino_DataBus *tft_bus =
    new Arduino_HWSPI(PIN_TFT_DC, PIN_TFT_CS, PIN_TFT_SCLK, PIN_TFT_MOSI, GFX_NOT_DEFINED);
static Arduino_GC9A01 *gfx = new Arduino_GC9A01(tft_bus, PIN_TFT_RST, KNOB_DISPLAY_ROTATION, true /*IPS*/);

static lv_disp_draw_buf_t draw_buf;
static lv_disp_drv_t disp_drv;

static lv_obj_t *ui_ring, *ui_title, *ui_value, *ui_sub, *ui_hint;

static void flush_cb(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *px) {
  uint32_t w = area->x2 - area->x1 + 1, h = area->y2 - area->y1 + 1;
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)&px->full, w, h);
  lv_disp_flush_ready(disp);
}

// Every label is exactly one line high. LVGL only shortens text to fit a label with a fixed height;
// with the default (grow to fit) a long station name wraps onto 2-3 lines and runs into the labels
// above and below it. Long text either ends in "..." or scrolls sideways, per label.
static lv_obj_t *make_label(const lv_font_t *font, lv_color_t color, int y, int width,
                            lv_label_long_mode_t long_mode) {
  lv_obj_t *l = lv_label_create(lv_scr_act());
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_size(l, width, lv_font_get_line_height(font));
  lv_label_set_long_mode(l, long_mode);
  lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
  lv_label_set_text(l, "");
  return l;
}

static void ui_build() {
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  ui_ring = lv_arc_create(scr);
  lv_obj_set_size(ui_ring, 232, 232);
  lv_obj_center(ui_ring);
  lv_obj_remove_style(ui_ring, nullptr, LV_PART_KNOB);
  lv_obj_clear_flag(ui_ring, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(ui_ring, 8, LV_PART_MAIN);
  lv_obj_set_style_arc_width(ui_ring, 8, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(ui_ring, lv_color_hex(0x222222), LV_PART_MAIN);
  lv_obj_set_style_arc_color(ui_ring, lv_color_hex(0xFF8A00), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(ui_ring, true, LV_PART_INDICATOR);

  ui_title = make_label(&knob_font_20, lv_color_hex(0xFF8A00), -62, 160, LV_LABEL_LONG_DOT);
  ui_value = make_label(&knob_font_48, lv_color_white(), -4, 180, LV_LABEL_LONG_DOT);
  // Widths keep each line inside the ring (the screen is round). Station names and song titles
  // are often long: the subtitle and hint scroll instead of being cut off.
  ui_sub = make_label(&knob_font_20, lv_color_hex(0xCCCCCC), 44, 180, LV_LABEL_LONG_SCROLL_CIRCULAR);
  ui_hint = make_label(&lv_font_montserrat_14, lv_color_hex(0x777777), 80, 132, LV_LABEL_LONG_SCROLL_CIRCULAR);
}

static void display_task(void *) {
  for (;;) {
    LVGL_LOCK();
    lv_timer_handler();
    LVGL_UNLOCK();
    vTaskDelay(5);
  }
}

static void display_set_brightness(uint8_t percent) {
  ledcWrite(BACKLIGHT_LEDC_CHANNEL, map(constrain(percent, 0, 100), 0, 100, 0, 1023));
}

static void display_begin(uint8_t brightness) {
  lvgl_mutex = xSemaphoreCreateRecursiveMutex();

  gfx->begin();
  gfx->fillScreen(BLACK);

  // The backlight must be set up AFTER gfx->begin(). The display bus has no MISO, and the
  // ESP32-S3 core then substitutes its default MISO pin (GPIO13 = the backlight) and makes it
  // an input, which turns the backlight off. Upstream only worked because of this ordering.
  pinMode(PIN_TFT_BLK, OUTPUT);
  ledcSetup(BACKLIGHT_LEDC_CHANNEL, 5000, 10);
  ledcAttachPin(PIN_TFT_BLK, BACKLIGHT_LEDC_CHANNEL);
  display_set_brightness(0);

  lv_init();
  const uint32_t n = 240 * 240;
  auto *b1 = (lv_color_t *)heap_caps_malloc(n * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  auto *b2 = (lv_color_t *)heap_caps_malloc(n * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  lv_disp_draw_buf_init(&draw_buf, b1, b2, n);
  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res = 240;
  disp_drv.ver_res = 240;
  disp_drv.flush_cb = flush_cb;
  disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register(&disp_drv);
  ui_build();
  display_set_brightness(brightness);
  xTaskCreatePinnedToCore(display_task, "display", 12288, nullptr, 0, nullptr, 0);
}

// ---- Updates (call from any task; they take the LVGL lock) -----------------------------

static void ui_set_text(const char *title, const char *sub, const char *hint) {
  LVGL_LOCK();
  // Only touch labels whose text changed: setting a scrolling label restarts its scroll.
  if (title && strcmp(lv_label_get_text(ui_title), title)) lv_label_set_text(ui_title, title);
  if (sub && strcmp(lv_label_get_text(ui_sub), sub)) lv_label_set_text(ui_sub, sub);
  if (hint && strcmp(lv_label_get_text(ui_hint), hint)) lv_label_set_text(ui_hint, hint);
  LVGL_UNLOCK();
}

static void ui_set_value(const char *value) {
  LVGL_LOCK();
  lv_label_set_text(ui_value, value);
  LVGL_UNLOCK();
}

// Ring: bounded configs fill a 270-degree gauge; unbounded ones show a dot that follows the shaft.
static void ui_set_ring(int32_t position, float sub_position, int32_t num_positions, float width_rad) {
  LVGL_LOCK();
  if (num_positions > 1) {
    float frac = constrain((position + sub_position) / (float)(num_positions - 1), 0.0f, 1.0f);
    lv_arc_set_bg_angles(ui_ring, 135, 45);
    lv_arc_set_angles(ui_ring, 135, 135 + (uint16_t)(frac * 270));
  } else {
    float deg = degrees((position + sub_position) * width_rad);
    int a = ((int)lroundf(deg) % 360 + 360 + 270) % 360; // 0 at 12 o'clock
    lv_arc_set_bg_angles(ui_ring, 0, 360);
    lv_arc_set_angles(ui_ring, (a + 354) % 360, (a + 6) % 360);
  }
  LVGL_UNLOCK();
}
