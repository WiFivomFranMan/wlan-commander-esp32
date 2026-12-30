/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 *
 * Written by slientnight (github.com/slientnight/wlan-commander-esp32, MIT) for the LCDwiki
 * boards; then moved onto board::Driver, with a landscape layout and a live view of the ports.
 */

#include "wlc_ui.h"
#include "src/boards/wlc_board.h"
#include "wlc_screen_lock.h"
#include "wlc_ui_live.h"
#include "wlc_usb_s3.h"

#if WLC_HAS_UI

#include <Arduino.h>
#include <Preferences.h>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <functional>
#include <cstdio>
#include <string>
#include <vector>

namespace {


// Debug lines go to UART0 and, when active, the USB CDC port. Boot-time
// probe results are also kept and repeated every 5 s, because the USB port
// re-enumerates on reset and a terminal usually misses the first lines.
std::string g_boot_summary;

void ui_log(bool keep, const char* fmt, ...) {
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.print(buf);
  wlc::usb_cdc_log(buf);
  if (keep) g_boot_summary += buf;
}

wlc::board::Driver* g_board = nullptr;
int g_w = 0, g_h = 0;  // the screen in pixels
bool landscape() { return g_w > g_h; }
uint8_t g_backlight = 0;
bool g_upside_down = false;

void set_backlight(uint8_t level) {
  g_backlight = level;
  g_board->backlight(level);
}

// Some panels only accept redraw areas on a grid.
void align_cb(lv_event_t* e) {
  lv_area_t* a = static_cast<lv_area_t*>(lv_event_get_param(e));
  const int32_t n = g_board->screen().x_align;
  a->x1 = a->x1 / n * n;
  a->x2 = a->x2 / n * n + n - 1;
}
lv_display_t* g_disp = nullptr;
lv_obj_t* g_tabs = nullptr;

constexpr size_t kBufLines = 20;  // in internal RAM, which is scarce: Bluetooth and USB need it
uint8_t* g_buf = nullptr;  // one is enough, because Driver::draw() waits
#if WLC_SCREEN_DEBUG
uint16_t* g_shadow = nullptr;  // a copy of the picture, for the dump over USB
#endif

// High-contrast palette. Pure black background and bright text read best on
// this IPS panel indoors and in a dim rack room.
const lv_color_t kBg = lv_color_hex(0x000000);
const lv_color_t kPanel = lv_color_hex(0x16181C);
const lv_color_t kText = lv_color_hex(0xFFFFFF);
const lv_color_t kTabText = lv_color_hex(0xE0E0E0);
const lv_color_t kMuted = lv_color_hex(0xB0B0B0);
const lv_color_t kAccent = lv_color_hex(0x3FA9F5);
const lv_color_t kPressed = lv_color_hex(0x2B7FBF);
const lv_color_t kGood = lv_color_hex(0x4CD964);
const lv_color_t kWarn = lv_color_hex(0xFFC107);
const lv_color_t kBad = lv_color_hex(0xFF5A5A);
const lv_color_t kOff = lv_color_hex(0x707070);
const lv_color_t kBorder = lv_color_hex(0x3A3D42);

constexpr int kTabHome = 0;
constexpr int kTabMore = 3;
constexpr uint8_t kBrightDim = 40;
constexpr uint32_t kQrGraceMs = 1000;
constexpr uint32_t kQrAutoCloseMs = 60000;
constexpr uint32_t kBootWaitMs = 30000;
const char* kSetupUrl = "https://wlancommander.com/sensors/esp32-s3/flash/";

wlc::ui::Actions g_actions;
wlc::ui::Snapshot g_last;

// User display and sound settings (NVS "wlc_ui")
uint8_t g_bright_level = 2;                // 0 low, 1 medium, 2 high
uint32_t g_off_after_ms = 120000;          // 0 = never
uint8_t g_volume = 2;                      // 0 off, 1 low, 2 medium, 3 high
volatile int16_t g_tone_amp = 6000;        // read by the tone task
const uint8_t kBrightValues[3] = {90, 170, 255};
const int16_t kVolumeAmps[4] = {0, 2500, 6000, 12000};

uint8_t bright_on() { return kBrightValues[g_bright_level % 3]; }
uint32_t dim_after_ms() {
  if (g_off_after_ms == 0) return 30000;
  return std::min<uint32_t>(30000, g_off_after_ms / 2);
}

// Screen power
enum class ScreenState { On, Dim, Off };
ScreenState g_screen = ScreenState::On;
uint32_t g_last_activity_ms = 0;
bool g_swallow_touch = false;  // first touch on a dim or dark screen only wakes it
bool g_qr_open = false;
bool g_side_dark = false;  // switched off with the side button
bool g_boot_waiting = false;
bool g_ports_hint_seen = false;  // hide the Ports hint after the first edit
bool g_low_warned = false;
volatile bool g_hold_ask_requested = false;
lv_indev_t* g_indev = nullptr;

void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  const int32_t w = area->x2 - area->x1 + 1;
  const int32_t h = area->y2 - area->y1 + 1;
#if WLC_SCREEN_DEBUG
  if (g_shadow) {
    for (int32_t y = 0; y < h; y++) memcpy(g_shadow + (area->y1 + y) * g_w + area->x1, px_map + y * w * 2, w * 2);
  }
#endif
  g_board->draw(area->x1, area->y1, w, h, reinterpret_cast<uint16_t*>(px_map));
  lv_display_flush_ready(disp);
}

void set_screen(ScreenState st) {
  if (st == g_screen) return;
  g_screen = st;
  set_backlight(st == ScreenState::On ? bright_on() : st == ScreenState::Dim ? kBrightDim : 0);
}

// ---------------------------------------------------------------------------
// Touch calibration. Maps raw controller coordinates to screen pixels with an
// affine transform (handles offset, scale, mirroring and swapped axes).
// Saved in NVS namespace "wlc_ui". Runs on first boot, from the Setup tab,
// or by holding a finger anywhere on the screen for 8 seconds.
// ---------------------------------------------------------------------------
struct TouchCal {
  float a = 1, b = 0, c = 0;  // x = a*rx + b*ry + c
  float d = 0, e = 1, f = 0;  // y = d*rx + e*ry + f
  bool valid = false;
};
TouchCal g_cal;
volatile bool g_cal_requested = false;
bool g_cal_unkept = false;  // made at the locked screen, not stored yet
bool screen_locked();
void hold_ask_close();
uint32_t g_hold_start_ms = 0;
constexpr uint32_t kHoldToCalibrateMs = 8000;

void cal_load() {
  Preferences p;
  if (!p.begin("wlc_ui", true)) return;
  TouchCal c;
  if (p.getBytesLength("tcal") == sizeof(float) * 6) {
    float v[6];
    p.getBytes("tcal", v, sizeof(v));
    c.a = v[0]; c.b = v[1]; c.c = v[2]; c.d = v[3]; c.e = v[4]; c.f = v[5];
    c.valid = true;
    g_cal = c;
  }
  p.end();
}

void cal_save(const TouchCal& c) {
  Preferences p;
  if (!p.begin("wlc_ui", false)) return;
  const float v[6] = {c.a, c.b, c.c, c.d, c.e, c.f};
  p.putBytes("tcal", v, sizeof(v));
  p.end();
}

void cal_map(int32_t rx, int32_t ry, int32_t& x, int32_t& y) {
  if (!g_cal.valid) {
    x = rx;
    y = ry;
  } else {
    x = (int32_t)lroundf(g_cal.a * rx + g_cal.b * ry + g_cal.c);
    y = (int32_t)lroundf(g_cal.d * rx + g_cal.e * ry + g_cal.f);
  }
  x = std::max<int32_t>(0, std::min<int32_t>(g_w - 1, x));
  y = std::max<int32_t>(0, std::min<int32_t>(g_h - 1, y));
}

// The calibration page: LVGL objects on the top layer, drawn at once with lv_refr_now().
lv_obj_t* g_cal_page = nullptr;
lv_obj_t* g_cal_title = nullptr;
lv_obj_t* g_cal_msg = nullptr;
lv_obj_t* g_cal_mark = nullptr;

void cal_page_text(const char* title, const std::string& msg) {
  lv_label_set_text(g_cal_title, title);
  lv_obj_align(g_cal_title, LV_ALIGN_CENTER, 0, -30);
  lv_label_set_text(g_cal_msg, msg.c_str());
  lv_obj_align(g_cal_msg, LV_ALIGN_CENTER, 0, 16);
}

void cal_page_open() {
  auto plain = [](lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
  };
  g_cal_page = plain(lv_layer_top());
  lv_obj_set_size(g_cal_page, g_w, g_h);
  lv_obj_set_style_bg_color(g_cal_page, kBg, 0);
  g_cal_title = lv_label_create(g_cal_page);
  lv_obj_set_style_text_font(g_cal_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(g_cal_title, kText, 0);
  g_cal_msg = lv_label_create(g_cal_page);
  lv_obj_set_style_text_font(g_cal_msg, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_cal_msg, kText, 0);
  lv_obj_set_style_text_align(g_cal_msg, LV_TEXT_ALIGN_CENTER, 0);
  g_cal_mark = plain(g_cal_page);  // a cross, 29 pixels wide
  lv_obj_set_size(g_cal_mark, 29, 29);
  lv_obj_set_style_bg_opa(g_cal_mark, LV_OPA_TRANSP, 0);
  for (int i = 0; i < 2; i++) {
    lv_obj_t* bar = plain(g_cal_mark);
    lv_obj_set_size(bar, i ? 3 : 29, i ? 29 : 3);
    lv_obj_center(bar);
    lv_obj_set_style_bg_color(bar, kWarn, 0);
  }
}

void cal_page_close() {
  lv_obj_delete(g_cal_page);
  g_cal_page = nullptr;
}

void cal_draw_target(int x, int y, int step, int total, const char* msg) {
  char buf[96];
  snprintf(buf, sizeof(buf), "%s\nPoint %d of %d", msg, step, total);
  cal_page_text("Touch setup", buf);
  for (int i = 0; i < 2; i++) lv_obj_set_style_bg_color(lv_obj_get_child(g_cal_mark, i), kWarn, 0);
  lv_obj_set_pos(g_cal_mark, x - 14, y - 14);
  lv_refr_now(g_disp);
}

// Waits for one deliberate tap and returns its averaged raw position.
// Touch chips drop single readings while a finger is down, so a press only
// counts as ended after 120 ms with no contact, and only starts after 3
// readings in a row. Result: 1 = got a tap, 0 = timed out.
int cal_wait_tap(int32_t& rx, int32_t& ry, uint32_t timeout_ms) {
  const uint32_t t0 = millis();
  int32_t x = 0, y = 0;

  // 1. Finger must be off the glass for 200 ms (ends any earlier press).
  uint32_t clear_since = millis();
  while (millis() - clear_since < 200) {
    if (g_board->touch(x, y)) clear_since = millis();
    if (millis() - t0 > timeout_ms) return 0;
    delay(10);
  }

  // 2. Wait for a steady press: 3 readings in a row.
  int hits = 0;
  while (hits < 3) {
    hits = g_board->touch(x, y) ? hits + 1 : 0;
    if (millis() - t0 > timeout_ms) return 0;
    delay(10);
  }

  // 3. Collect until the finger has really lifted (120 ms of no contact).
  int64_t sx = 0, sy = 0;
  int n = 0;
  const uint32_t t1 = millis();
  uint32_t last_contact = millis();
  while (millis() - last_contact < 120) {
    if (g_board->touch(x, y)) {
      last_contact = millis();
      if (millis() - t1 < 500) {  // average the first half second
        sx += x;
        sy += y;
        n++;
      }
    }
    if (millis() - t1 > 10000) break;  // finger left resting on the glass
    delay(10);
  }
  if (n == 0) return 0;
  rx = (int32_t)(sx / n);
  ry = (int32_t)(sy / n);
  return 1;
}

void cal_mark_done(int x, int y) {
  (void)x;
  (void)y;
  for (int i = 0; i < 2; i++) lv_obj_set_style_bg_color(lv_obj_get_child(g_cal_mark, i), kGood, 0);
  lv_refr_now(g_disp);
  delay(250);
}

bool cal_solve(const int32_t rx[3], const int32_t ry[3], const int32_t sx[3], const int32_t sy[3], TouchCal& out) {
  // Cramer's rule on [rx ry 1] * [a b c]^T = sx (and the same for y).
  const double det = (double)rx[0] * (ry[1] - ry[2]) - (double)ry[0] * (rx[1] - rx[2]) +
                     ((double)rx[1] * ry[2] - (double)rx[2] * ry[1]);
  if (fabs(det) < 1.0) return false;
  auto solve = [&](const int32_t v[3], float& p, float& q, float& r) {
    p = (float)(((double)v[0] * (ry[1] - ry[2]) - (double)ry[0] * (v[1] - v[2]) +
                 ((double)v[1] * ry[2] - (double)v[2] * ry[1])) / det);
    q = (float)(((double)rx[0] * (v[1] - v[2]) - (double)v[0] * (rx[1] - rx[2]) +
                 ((double)rx[1] * v[2] - (double)rx[2] * v[1])) / det);
    r = (float)(((double)rx[0] * ((double)ry[1] * v[2] - (double)ry[2] * v[1]) -
                 (double)ry[0] * ((double)rx[1] * v[2] - (double)rx[2] * v[1]) +
                 (double)v[0] * ((double)rx[1] * ry[2] - (double)rx[2] * ry[1])) / det);
  };
  solve(sx, out.a, out.b, out.c);
  solve(sy, out.d, out.e, out.f);
  out.valid = true;
  return true;
}

// Blocking. Returns true if a new
// calibration was saved.
bool run_touch_calibration() {
  const int32_t tx[4] = {30, g_w - 30, 30, g_w - 30};
  const int32_t ty[4] = {30, 30, g_h - 30, g_h - 30};
  const uint8_t prev_bright = g_backlight;
  set_backlight(255);
  cal_page_open();
  bool saved = false, unkept = false;
  bool timed_out = false;
  const char* msg = "Tap the center of the cross";
  for (int attempt = 0; attempt < 3 && !saved && !timed_out; attempt++) {
    int32_t rx[4], ry[4];
    for (int i = 0; i < 4; i++) {
      cal_draw_target(tx[i], ty[i], i + 1, 4, msg);
      if (!cal_wait_tap(rx[i], ry[i], 30000)) {
        timed_out = true;
        break;
      }
      ui_log(true, "ui: touch cal point %d raw x=%ld y=%ld\n", i + 1, (long)rx[i], (long)ry[i]);
      cal_mark_done(tx[i], ty[i]);
    }
    if (timed_out) break;  // nobody tapped for 30 s: keep the old calibration
    TouchCal c;
    const int32_t rx3[3] = {rx[0], rx[1], rx[2]}, ry3[3] = {ry[0], ry[1], ry[2]};
    const int32_t sx3[3] = {tx[0], tx[1], tx[2]}, sy3[3] = {ty[0], ty[1], ty[2]};
    if (!cal_solve(rx3, ry3, sx3, sy3, c)) {
      ui_log(true, "ui: touch cal points too close together, retrying\n");
      msg = "Taps were too close. Try again";
      continue;
    }
    // Check the fourth point.
    const float ex = c.a * rx[3] + c.b * ry[3] + c.c - tx[3];
    const float ey = c.d * rx[3] + c.e * ry[3] + c.f - ty[3];
    const float err = sqrtf(ex * ex + ey * ey);
    ui_log(true, "ui: touch cal check error %.1f px\n", err);
    if (err > 30.0f) {
      msg = "Last tap was off. Try again";
      continue;
    }
    // At the locked screen a new calibration is only a help for typing the PIN: it is stored when the
    // PIN is right and gone when the screen goes dark.
    unkept = g_cal.valid && screen_locked();
    g_cal = c;
    if (unkept) g_cal_unkept = true;
    else cal_save(c);
    saved = true;
  }
  lv_obj_add_flag(g_cal_mark, LV_OBJ_FLAG_HIDDEN);
  cal_page_text(unkept ? "Now enter the PIN" : saved ? "Touch saved" : "Touch not changed",
                saved ? "" : timed_out ? "No tap for 30 s" : "Taps did not line up");
  lv_refr_now(g_disp);
  delay(saved ? 800 : 2000);
  cal_page_close();
  set_backlight(prev_bright ? prev_bright : 255);
  return saved;
}

lv_obj_t* g_pressed_choice = nullptr;
bool more_bar_at(int32_t x, int32_t y);
void more_bar_tapped();

#if WLC_SCREEN_DEBUG
struct FakeTouch { int x1, y1, x2, y2; uint32_t start, ms; };
FakeTouch g_fake{};
bool g_fake_active = false;
#endif

void touch_cb(lv_indev_t*, lv_indev_data_t* data) {
  int32_t rx = 0, ry = 0, x = 0, y = 0;
  bool pressed = g_board->touch(rx, ry);
  if (pressed) cal_map(rx, ry, x, y);
  // Touch chips miss single readings while a finger is down. Without this a gap is a tap, and
  // scrolling opens whatever is under the finger.
  static uint32_t contact_ms = 0;
  static int32_t contact_x = 0, contact_y = 0;
  static bool in_contact = false;
  if (pressed) {
    contact_ms = millis();
    contact_x = x;
    contact_y = y;
    in_contact = true;
  } else if (in_contact && millis() - contact_ms < 60) {
    pressed = true;
    x = contact_x;
    y = contact_y;
  } else {
    in_contact = false;
  }
#if WLC_SCREEN_DEBUG
  if (g_fake_active) {
    const uint32_t t = millis() - g_fake.start;
    pressed = t < g_fake.ms;
    const int f = std::min<int>(t, g_fake.ms);
    x = g_fake.x1 + (g_fake.x2 - g_fake.x1) * f / (int)g_fake.ms;
    y = g_fake.y1 + (g_fake.y2 - g_fake.y1) * f / (int)g_fake.ms;
    if (!pressed) g_fake_active = false;
  }
#endif
  // Holding still for 8 s starts calibration, even if taps land in the wrong place. A finger that
  // moves is scrolling: it must never be cut off, however slow it is.
  static int32_t hold_x = 0, hold_y = 0;
  const bool may_hold = !g_board->touch_is_calibrated();
  if (pressed && may_hold) {
    if (!g_hold_start_ms || std::abs(x - hold_x) > 12 || std::abs(y - hold_y) > 12) {
      g_hold_start_ms = millis();
      hold_x = x;
      hold_y = y;
    }
    // A long hold is not a tap: stop it from pressing the button under the finger.
    const bool scrolling = g_indev && lv_indev_get_scroll_obj(g_indev);
    if (!scrolling && millis() - g_hold_start_ms >= 1500 && g_indev) lv_indev_wait_release(g_indev);
    if (!scrolling && millis() - g_hold_start_ms >= kHoldToCalibrateMs) {
      g_hold_ask_requested = true;
      g_hold_start_ms = 0;
    }
  } else {
    g_hold_start_ms = 0;
  }
  if (pressed) {
    g_last_activity_ms = millis();
    if (g_screen != ScreenState::On) {
      set_screen(ScreenState::On);
      g_swallow_touch = true;
    }
  }
  if (g_swallow_touch) {
    if (!pressed) g_swallow_touch = false;
    data->state = LV_INDEV_STATE_RELEASED;
    return;
  }
  // A finger that has travelled is never a tap, also where nothing is left to scroll. LVGL starts
  // scrolling after 10 pixels; in the live view the drag itself is the action.
  static int32_t down_x = 0, down_y = 0;
  static bool was_down = false, travelled = false, on_more = false;
  if (pressed && !was_down) {
    down_x = x;
    down_y = y;
    travelled = false;
    on_more = more_bar_at(x, y);
    g_pressed_choice = nullptr;
  } else if (pressed && !travelled && std::abs(x - down_x) + std::abs(y - down_y) > 24) {
    travelled = true;
    // Choice buttons take the lifted finger as a choice even after scrolling: tell them it is off.
    if (g_pressed_choice) lv_obj_send_event(g_pressed_choice, LV_EVENT_PRESS_LOST, nullptr);
    g_pressed_choice = nullptr;
    if (!wlc::ui::live_is_open() && g_indev && !lv_indev_get_scroll_obj(g_indev)) lv_indev_wait_release(g_indev);
  } else if (!pressed && was_down && on_more && !travelled) {
    if (g_indev) lv_indev_wait_release(g_indev);  // nothing below the bar gets this tap
    more_bar_tapped();
  }
  was_down = pressed;
  if (pressed) {
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = x;
    data->point.y = y;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

uint32_t tick_cb() { return millis(); }

void set_text(lv_obj_t* lbl, const std::string& text) {
  if (!lbl) return;
  const char* cur = lv_label_get_text(lbl);
  if (cur && text == cur) return;  // avoid needless redraws
  lv_label_set_text(lbl, text.c_str());
}

void show(lv_obj_t* o, bool visible) {
  if (!o) return;
  if (visible) {
    lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, text);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}

lv_obj_t* make_heading(lv_obj_t* parent, const char* text) {
  return make_label(parent, &lv_font_montserrat_16, kAccent, text);
}

lv_obj_t* make_button(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* user = nullptr,
                      lv_obj_t** label_out = nullptr) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_size(b, lv_pct(100), 52);
  lv_obj_set_style_bg_color(b, kAccent, 0);
  lv_obj_set_style_bg_color(b, kPressed, LV_STATE_PRESSED);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(l, kBg, 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  if (label_out) *label_out = l;
  return b;
}

lv_obj_t* make_button_outline(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* user = nullptr) {
  lv_obj_t* b = make_button(parent, text, cb, user);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_color(b, kPanel, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_border_color(b, kAccent, 0);
  lv_obj_set_style_border_width(b, 2, 0);
  lv_obj_set_style_text_color(lv_obj_get_child(b, 0), kAccent, 0);
  return b;
}

// Segmented choice (2 to 5 options), one always selected.
lv_obj_t* make_segment(lv_obj_t* parent, const char* const* map, uint32_t selected, lv_event_cb_t cb) {
  lv_obj_t* m = lv_buttonmatrix_create(parent);
  lv_buttonmatrix_set_map(m, map);
  // CLICK_TRIG: chosen when the finger lifts. At the first touch, scrolling would change settings.
  lv_buttonmatrix_set_button_ctrl_all(m, (lv_buttonmatrix_ctrl_t)(LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_CLICK_TRIG));
  lv_buttonmatrix_set_one_checked(m, true);
  lv_buttonmatrix_set_button_ctrl(m, selected, LV_BUTTONMATRIX_CTRL_CHECKED);
  lv_obj_set_size(m, lv_pct(100), 52);
  lv_obj_set_style_pad_all(m, 2, 0);
  lv_obj_set_style_pad_column(m, 4, 0);
  lv_obj_set_style_bg_color(m, kBg, 0);
  lv_obj_set_style_border_width(m, 0, 0);
  lv_obj_set_style_text_font(m, &lv_font_montserrat_16, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(m, kPanel, LV_PART_ITEMS);
  lv_obj_set_style_text_color(m, kText, LV_PART_ITEMS);
  lv_obj_set_style_border_color(m, kBorder, LV_PART_ITEMS);
  lv_obj_set_style_border_width(m, 1, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(m, kAccent, LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(m, kBg, LV_PART_ITEMS | LV_STATE_CHECKED);
  if (cb) lv_obj_add_event_cb(m, cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(m, [](lv_event_t* e) { g_pressed_choice = (lv_obj_t*)lv_event_get_target(e); }, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(m, [](lv_event_t*) { g_pressed_choice = nullptr; }, LV_EVENT_DELETE, nullptr);
  return m;
}

uint32_t segment_selected(lv_obj_t* m) {
  for (uint32_t i = 0; i < 8; i++) {
    if (lv_buttonmatrix_has_button_ctrl(m, i, LV_BUTTONMATRIX_CTRL_CHECKED)) return i;
  }
  return 0;
}

// A full-width row used for menus and choices: dark fill, white text.
lv_obj_t* make_row(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* user = nullptr) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_size(b, lv_pct(100), 52);
  lv_obj_set_style_bg_color(b, kPanel, 0);
  lv_obj_set_style_bg_color(b, kPressed, LV_STATE_PRESSED);
  lv_obj_set_style_border_color(b, kBorder, 0);
  lv_obj_set_style_border_width(b, 1, 0);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_pad_hor(b, 12, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(l, kText, 0);
  lv_label_set_text(l, text);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  return b;
}

// Looks disabled but still takes taps, so a tap can explain or redirect.
void set_button_inactive(lv_obj_t* b, bool inactive) {
  if (!b) return;
  lv_obj_set_style_bg_color(b, inactive ? kBorder : kAccent, 0);
  lv_obj_t* l = lv_obj_get_child(b, 0);
  if (l) lv_obj_set_style_text_color(l, inactive ? kMuted : kBg, 0);
}

lv_obj_t* make_link(lv_obj_t* parent, const char* text, lv_event_cb_t cb) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_size(b, lv_pct(100), 48);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_color(b, kPanel, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(l, kAccent, 0);
  lv_obj_set_style_text_decor(l, LV_TEXT_DECOR_UNDERLINE, 0);
  lv_label_set_text(l, text);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  return b;
}

lv_obj_t* make_dropdown(lv_obj_t* parent, const char* options, uint32_t selected) {
  lv_obj_t* dd = lv_dropdown_create(parent);
  lv_obj_set_width(dd, lv_pct(100));
  lv_obj_set_height(dd, 48);
  lv_obj_set_style_text_font(dd, &lv_font_montserrat_20, 0);
  lv_obj_set_style_bg_color(dd, kPanel, 0);
  lv_obj_set_style_text_color(dd, kText, 0);
  lv_obj_set_style_border_color(dd, kBorder, 0);
  lv_dropdown_set_options(dd, options);
  lv_dropdown_set_selected(dd, selected);
  lv_obj_t* list = lv_dropdown_get_list(dd);
  lv_obj_set_style_text_font(list, &lv_font_montserrat_20, 0);
  lv_obj_set_style_bg_color(list, kPanel, 0);
  lv_obj_set_style_text_color(list, kText, 0);
  return dd;
}

lv_obj_t* make_switch_row(lv_obj_t* parent, const char* text, bool on, lv_event_cb_t cb) {
  lv_obj_t* row = lv_obj_create(parent);
  lv_obj_set_size(row, lv_pct(100), 56);
  lv_obj_set_style_bg_color(row, kPanel, 0);
  lv_obj_set_style_border_color(row, kBorder, 0);
  lv_obj_set_style_border_width(row, 1, 0);
  lv_obj_set_style_radius(row, 8, 0);
  lv_obj_set_style_pad_hor(row, 12, 0);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* l = lv_label_create(row);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(l, kText, 0);
  lv_label_set_text(l, text);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t* sw = lv_switch_create(row);
  lv_obj_set_size(sw, 64, 34);
  lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_t* word = lv_label_create(row);
  lv_obj_set_style_text_font(word, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(word, kMuted, 0);
  lv_label_set_text(word, on ? "On" : "Off");
  lv_obj_align(word, LV_ALIGN_RIGHT_MID, -72, 0);
  lv_obj_add_event_cb(sw, [](lv_event_t* e) {
    lv_obj_t* s = (lv_obj_t*)lv_event_get_target(e);
    lv_obj_t* w = (lv_obj_t*)lv_event_get_user_data(e);
    lv_label_set_text(w, lv_obj_has_state(s, LV_STATE_CHECKED) ? "On" : "Off");
  }, LV_EVENT_VALUE_CHANGED, word);
  return sw;
}

void style_page(lv_obj_t* page) {
  lv_obj_set_style_bg_color(page, kBg, 0);
  lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(page, 10, 0);
  lv_obj_set_style_pad_row(page, 8, 0);
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
  // Always show a thin scrollbar so content below the fold is discoverable.
  lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_scroll_dir(page, LV_DIR_VER);
  lv_obj_set_style_width(page, 3, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(page, kMuted, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(page, LV_OPA_COVER, LV_PART_SCROLLBAR);
}

// ---------------------------------------------------------------------------
// UI settings storage
// ---------------------------------------------------------------------------
void prefs_load() {
  Preferences p;
  if (!p.begin("wlc_ui", true)) return;
  g_bright_level = std::min<uint8_t>(2, p.getUChar("bri", 2));
  g_off_after_ms = p.getULong("off", 120000);
  g_volume = std::min<uint8_t>(3, p.getUChar("vol", 2));
  g_ports_hint_seen = p.getBool("phint", false);
  g_upside_down = p.getBool("flip", false);
  p.end();
  g_tone_amp = kVolumeAmps[g_volume];
}

void prefs_save() {
  Preferences p;
  if (!p.begin("wlc_ui", false)) return;
  p.putUChar("bri", g_bright_level);
  p.putULong("off", g_off_after_ms);
  p.putUChar("vol", g_volume);
  p.putBool("phint", g_ports_hint_seen);
  p.putBool("flip", g_upside_down);
  p.end();
  g_tone_amp = kVolumeAmps[g_volume];
}

// ---------------------------------------------------------------------------
// Toast and BOOT-press confirmation (risky settings)
// ---------------------------------------------------------------------------
lv_obj_t* g_toast = nullptr;
lv_obj_t* g_toast_msg = nullptr;
lv_obj_t* g_toast_code = nullptr;
uint32_t g_toast_until = 0;

enum class ToastKind { Ok, Info, Warn, Fail };

void toast(const std::string& text, ToastKind kind = ToastKind::Info, const std::string& code = "") {
  if (!g_toast) return;
  const lv_color_t c = kind == ToastKind::Ok ? kGood : kind == ToastKind::Warn ? kWarn
                       : kind == ToastKind::Fail ? kBad : kAccent;
  const char* icon = kind == ToastKind::Ok ? LV_SYMBOL_OK " " : kind == ToastKind::Warn ? LV_SYMBOL_WARNING " "
                     : kind == ToastKind::Fail ? LV_SYMBOL_CLOSE " " : "";
  lv_obj_set_style_border_color(g_toast, c, 0);
  lv_label_set_text(g_toast_msg, (std::string(icon) + text).c_str());
  lv_label_set_text(g_toast_code, code.empty() ? "" : ("code: " + code).c_str());
  show(g_toast_code, !code.empty());
  show(g_toast, true);
  lv_obj_move_foreground(g_toast);
  g_toast_until = millis() + (kind == ToastKind::Fail || kind == ToastKind::Warn ? 6000 : 3000);
}

// Plain-language reasons for ConfigStore error codes.
std::string err_text(const std::string& code) {
  if (code == "invalid_baud") return "That speed isn't supported.";
  if (code == "invalid_data_bits" || code == "invalid_parity" || code == "invalid_stop_bits")
    return "That port format isn't supported.";
  if (code == "hotspot_requires_ssid_and_12char_psk") return "The hotspot isn't set up yet.";
  if (code == "lan_oob_requires_sta_ssid") return "No Wi-Fi network is saved.";
  if (code.rfind("eap_", 0) == 0) return "The Wi-Fi sign-in details are incomplete.";
  if (code == "high_permanent_requires_authorized_key" || code == "gobag_requires_key_or_admin_password")
    return "This needs a login key or password from setup.";
  if (code == "nvs_stage_failed" || code == "nvs_write_failed" || code == "nvs_commit_failed")
    return "The setting couldn't be saved.";
  return "The setting couldn't be applied.";
}

lv_obj_t* g_boot_overlay = nullptr;
lv_obj_t* g_boot_text = nullptr;
lv_obj_t* g_boot_count = nullptr;
uint32_t g_boot_until = 0;
volatile bool g_boot_go = false;
std::function<void()> g_boot_action;

void boot_cancel(lv_event_t* = nullptr) {
  g_boot_waiting = false;
  g_boot_action = nullptr;
  show(g_boot_overlay, false);
}

lv_obj_t* g_boot_bar = nullptr;
int battery_pct_now();

// Risky changes run only after someone presses the physical BOOT button,
// which proves they are holding the device.
void require_boot(const std::string& what, const std::string& bullets, std::function<void()> action) {
  g_boot_action = std::move(action);
  g_boot_until = millis() + kBootWaitMs;
  g_boot_go = false;
  g_boot_waiting = true;
  std::string text = what + "\n" + bullets;
  const int pct = battery_pct_now();
  if (pct >= 0 && pct < 5) text += "\n- Battery is very low. The board may switch off.";
  text += "\nPress the button marked BOOT on the board.";
  set_text(g_boot_text, text);
  lv_bar_set_value(g_boot_bar, 100, LV_ANIM_OFF);
  show(g_boot_overlay, true);
  lv_obj_move_foreground(g_boot_overlay);
}

void build_overlays() {
  // toast
  g_toast = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_toast, g_w - 20, LV_SIZE_CONTENT);
  lv_obj_align(g_toast, LV_ALIGN_BOTTOM_MID, 0, -66);
  lv_obj_set_style_bg_color(g_toast, kPanel, 0);
  lv_obj_set_style_border_color(g_toast, kAccent, 0);
  lv_obj_set_style_border_width(g_toast, 2, 0);
  lv_obj_set_style_radius(g_toast, 8, 0);
  lv_obj_set_style_pad_all(g_toast, 10, 0);
  lv_obj_remove_flag(g_toast, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_border_side(g_toast, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(g_toast, 6, 0);
  lv_obj_set_flex_flow(g_toast, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(g_toast, 2, 0);
  lv_obj_remove_flag(g_toast, LV_OBJ_FLAG_CLICKABLE);  // it goes by itself and must not stop a finger
  g_toast_msg = make_label(g_toast, &lv_font_montserrat_16, kText, "");
  g_toast_code = make_label(g_toast, &lv_font_montserrat_16, kMuted, "");
  show(g_toast, false);

  // BOOT confirmation
  g_boot_overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_boot_overlay, g_w, g_h);
  lv_obj_set_pos(g_boot_overlay, 0, 0);
  lv_obj_set_style_radius(g_boot_overlay, 0, 0);
  lv_obj_set_style_border_width(g_boot_overlay, 0, 0);
  lv_obj_set_style_bg_color(g_boot_overlay, kBg, 0);
  lv_obj_set_style_bg_opa(g_boot_overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(g_boot_overlay, landscape() ? 12 : g_h < 480 ? 6 : 16, 0);
  lv_obj_set_style_pad_row(g_boot_overlay, landscape() ? 8 : g_h < 480 ? 5 : 14, 0);
  lv_obj_set_flex_flow(g_boot_overlay, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(g_boot_overlay, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_remove_flag(g_boot_overlay, LV_OBJ_FLAG_SCROLLABLE);
  const bool small = landscape() || g_h < 480;
  make_label(g_boot_overlay, small ? &lv_font_montserrat_20 : &lv_font_montserrat_28, kWarn, LV_SYMBOL_WARNING " Confirm");
  g_boot_text = make_label(g_boot_overlay, &lv_font_montserrat_16, kText, "");
  g_boot_bar = lv_bar_create(g_boot_overlay);
  lv_obj_set_size(g_boot_bar, lv_pct(100), 10);
  lv_bar_set_range(g_boot_bar, 0, 100);
  lv_obj_set_style_bg_color(g_boot_bar, kBorder, 0);
  lv_obj_set_style_bg_color(g_boot_bar, kWarn, LV_PART_INDICATOR);
  g_boot_count = make_label(g_boot_overlay, &lv_font_montserrat_16, kMuted, "");
  lv_obj_t* spacer = lv_obj_create(g_boot_overlay);
  lv_obj_set_size(spacer, 10, small ? 1 : 24);
  lv_obj_set_style_bg_opa(spacer, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(spacer, 0, 0);
  make_button_outline(g_boot_overlay, "Cancel", boot_cancel);
  show(g_boot_overlay, false);
}

// ---------------------------------------------------------------------------
// Pairing / login QR overlay
// ---------------------------------------------------------------------------
lv_obj_t* g_qr_overlay = nullptr;
lv_obj_t* g_qr = nullptr;
lv_obj_t* g_qr_title = nullptr;
lv_obj_t* g_qr_caption = nullptr;
lv_obj_t* g_qr_countdown = nullptr;
uint32_t g_qr_opened_ms = 0;

// Same compact payload the browser provisioner puts in its pairing QR
// (web-installer/scripts/wlc-s3-provision.mjs buildCompactPairingPayload).
// Every field is public: no keys or secrets.
std::string json_escape(const std::string& in) {
  std::string out;
  for (char c : in) {
    if (c == '"' || c == '\\') out.push_back('\\');
    if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
  }
  return out;
}

// The name for people: "Console 1122" until somebody gives the board a name, as in the app. The
// board's own name stays what it was, because the app finds the board by it.
std::string shown_name(const wlc::ui::Snapshot& s) {
  const std::string& id = s.serial;
  bool made = s.hostname.empty();
  if (!made && id.size() >= 6) {
    std::string low = s.hostname;
    for (char& c : low) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    const std::string six = id.substr(id.size() - 6);
    made = low == "wlc-console-" + six || low == "wc-console-" + six;
  }
  if (!made) return s.hostname;
  return id.size() >= 4 ? "Console " + id.substr(id.size() - 4) : "Console";
}

std::string pairing_payload(const wlc::ui::Snapshot& s) {
  return std::string("{\"v\":1,\"serial\":\"") + json_escape(s.serial) +
         "\",\"hostname\":\"" + json_escape(s.hostname) +
         "\",\"ssh_fingerprint\":\"" + json_escape(s.ssh_fingerprint) +
         "\",\"deployment_mode\":\"" + json_escape(s.deployment_mode) + "\"}";
}

void open_qr(const std::string& payload, const std::string& title, const std::string& caption) {
  if (!g_qr_overlay || screen_locked()) return;
  lv_qrcode_update(g_qr, payload.data(), payload.size());
  set_text(g_qr_title, title);
  set_text(g_qr_caption, caption);
  set_text(g_qr_countdown, "Closes by itself in 60 s");
  g_qr_opened_ms = millis();
  g_qr_open = true;
  set_backlight(255);  // easier for the phone camera
  show(g_qr_overlay, true);
  lv_obj_move_foreground(g_qr_overlay);
}

void close_qr(lv_event_t* = nullptr) {
  if (g_qr_open) set_backlight(bright_on());
  g_qr_open = false;
  show(g_qr_overlay, false);
}


void build_qr_overlay() {
  g_qr_overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_qr_overlay, g_w, g_h);
  lv_obj_set_pos(g_qr_overlay, 0, 0);
  lv_obj_set_style_radius(g_qr_overlay, 0, 0);
  lv_obj_set_style_border_width(g_qr_overlay, 0, 0);
  lv_obj_set_style_pad_all(g_qr_overlay, 0, 0);
  lv_obj_set_style_bg_color(g_qr_overlay, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(g_qr_overlay, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_qr_overlay, LV_OBJ_FLAG_SCROLLABLE);

  // Leaves a 20 px quiet zone each side of the code.
  g_qr = lv_qrcode_create(g_qr_overlay);
  const int qr_px = landscape() ? g_h - 40 : g_h >= 480 ? g_w - 40 : g_w - 70;
  const int text_w = landscape() ? g_w - qr_px - 48 : g_w - 16;
  lv_qrcode_set_size(g_qr, qr_px);
  lv_qrcode_set_dark_color(g_qr, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(g_qr, lv_color_hex(0xFFFFFF));
  if (landscape()) lv_obj_align(g_qr, LV_ALIGN_LEFT_MID, 20, 0);
  else lv_obj_align(g_qr, LV_ALIGN_TOP_MID, 0, 12);
  lv_obj_remove_flag(g_qr, LV_OBJ_FLAG_CLICKABLE);  // taps fall through to close

  auto mk = [text_w](const lv_font_t* f) {
    lv_obj_t* l = lv_label_create(g_qr_overlay);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, text_w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, "");
    return l;
  };
  g_qr_title = mk(&lv_font_montserrat_20);
  g_qr_caption = mk(&lv_font_montserrat_16);
  g_qr_countdown = mk(&lv_font_montserrat_16);
  lv_obj_set_style_text_color(g_qr_countdown, lv_color_hex(0x505050), 0);
  if (landscape()) {
    lv_obj_align(g_qr_title, LV_ALIGN_TOP_RIGHT, -14, 28);
    lv_obj_align(g_qr_caption, LV_ALIGN_TOP_RIGHT, -14, 92);
    lv_obj_align(g_qr_countdown, LV_ALIGN_BOTTOM_RIGHT, -14, -80);
  } else {
    lv_obj_align(g_qr_title, LV_ALIGN_TOP_MID, 0, qr_px + 18);
    lv_obj_align(g_qr_caption, LV_ALIGN_TOP_MID, 0, qr_px + 42);
    lv_obj_align(g_qr_countdown, LV_ALIGN_BOTTOM_MID, 0, -62);
  }
  // Only this button closes it, so a bump while scanning does not.
  lv_obj_t* cb = lv_button_create(g_qr_overlay);
  lv_obj_set_size(cb, landscape() ? text_w : g_w - 40, 48);
  lv_obj_align(cb, landscape() ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_MID, landscape() ? -14 : 0, landscape() ? -20 : -8);
  lv_obj_set_style_bg_color(cb, lv_color_hex(0x000000), 0);
  lv_obj_set_style_shadow_width(cb, 0, 0);
  lv_obj_add_event_cb(cb, close_qr, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* cl = lv_label_create(cb);
  lv_obj_set_style_text_font(cl, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(cl, lv_color_hex(0xFFFFFF), 0);
  lv_label_set_text(cl, "Close");
  lv_obj_center(cl);

  show(g_qr_overlay, false);
}

// ---------------------------------------------------------------------------
// Sub-pages (opened from More and from port cards). Cover the tabs, keep the
// status bar, and have a Back button.
// ---------------------------------------------------------------------------
lv_obj_t* g_sub = nullptr;
lv_obj_t* g_sub_title = nullptr;
lv_obj_t* g_sub_body = nullptr;
void (*g_sub_refresh)() = nullptr;

void close_sub(lv_event_t* = nullptr) {
  g_sub_refresh = nullptr;
  show(g_sub, false);
}

// A bar at the bottom while a page goes on below the edge. Tapping it turns to the next part, so
// that nobody has to find out that the page can be moved.
lv_obj_t* g_more_bar = nullptr;

lv_obj_t* page_shown() {
  if (g_sub && !lv_obj_has_flag(g_sub, LV_OBJ_FLAG_HIDDEN)) return g_sub_body;
  return g_tabs ? lv_obj_get_child(lv_tabview_get_content(g_tabs), lv_tabview_get_tab_active(g_tabs)) : nullptr;
}

void build_more_bar() {
  g_more_bar = lv_obj_create(lv_screen_active());
  lv_obj_set_style_radius(g_more_bar, 0, 0);
  lv_obj_set_style_border_width(g_more_bar, 0, 0);
  lv_obj_set_style_bg_color(g_more_bar, kBorder, 0);
  // Not clickable: a finger that starts here must be able to move the page. touch_cb() sees the taps.
  lv_obj_remove_flag(g_more_bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(g_more_bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* l = lv_label_create(g_more_bar);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(l, kText, 0);
  lv_label_set_text(l, "More " LV_SYMBOL_DOWN);
  lv_obj_center(l);
  show(g_more_bar, false);
}

bool more_bar_at(int32_t x, int32_t y) {
  if (!g_more_bar || lv_obj_has_flag(g_more_bar, LV_OBJ_FLAG_HIDDEN)) return false;
  if (g_qr_open || g_boot_waiting || screen_locked()) return false;  // something covers it
  lv_area_t a;
  lv_obj_get_coords(g_more_bar, &a);
  return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

void more_bar_tapped() {
  lv_obj_t* page = page_shown();
  if (!page) return;
  const int32_t step = std::min<int32_t>(lv_obj_get_scroll_bottom(page), lv_obj_get_height(page) - 60);
  if (step > 0) lv_obj_scroll_by(page, 0, -step, LV_ANIM_ON);
}

void poll_more_bar() {
  lv_obj_t* page = page_shown();
  const bool more = page && lv_obj_get_scroll_bottom(page) > 4 && !wlc::ui::live_is_open();
  if (more) {
    lv_area_t a;
    lv_obj_get_coords(page, &a);
    lv_obj_set_size(g_more_bar, lv_area_get_width(&a), 30);
    lv_obj_set_pos(g_more_bar, a.x1, a.y2 - 29);
    if (lv_obj_has_flag(g_more_bar, LV_OBJ_FLAG_HIDDEN)) {
      show(g_more_bar, true);
      lv_obj_move_foreground(g_more_bar);
    }
  } else {
    show(g_more_bar, false);
  }
}

lv_obj_t* open_sub(const char* title) {
  lv_obj_clean(g_sub_body);
  set_text(g_sub_title, title);
  g_sub_refresh = nullptr;
  show(g_sub, true);
  lv_obj_scroll_to_y(g_sub_body, 0, LV_ANIM_OFF);
  show(g_more_bar, false);  // comes back above this page
  return g_sub_body;
}

void build_sub() {
  lv_obj_t* scr = lv_screen_active();
  g_sub = lv_obj_create(scr);
  lv_obj_set_size(g_sub, g_w, g_h - 32);
  lv_obj_set_pos(g_sub, 0, 32);
  lv_obj_set_style_radius(g_sub, 0, 0);
  lv_obj_set_style_border_width(g_sub, 0, 0);
  lv_obj_set_style_pad_all(g_sub, 0, 0);
  lv_obj_set_style_bg_color(g_sub, kBg, 0);
  lv_obj_set_style_bg_opa(g_sub, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_sub, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* head = lv_obj_create(g_sub);
  lv_obj_set_size(head, g_w, 52);
  lv_obj_set_pos(head, 0, 0);
  lv_obj_set_style_radius(head, 0, 0);
  lv_obj_set_style_border_width(head, 0, 0);
  lv_obj_set_style_pad_all(head, 4, 0);
  lv_obj_set_style_bg_color(head, kPanel, 0);
  lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* back = lv_button_create(head);
  lv_obj_set_size(back, 96, 44);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_set_style_bg_color(back, kAccent, 0);
  lv_obj_set_style_bg_color(back, kPressed, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(back, 0, 0);
  lv_obj_add_event_cb(back, close_sub, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* bl = lv_label_create(back);
  lv_obj_set_style_text_font(bl, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(bl, kBg, 0);
  lv_label_set_text(bl, LV_SYMBOL_LEFT " Back");
  lv_obj_center(bl);
  g_sub_title = lv_label_create(head);
  lv_obj_set_style_text_font(g_sub_title, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(g_sub_title, kText, 0);
  lv_obj_set_size(g_sub_title, g_w - 112, 24);
  lv_label_set_long_mode(g_sub_title, LV_LABEL_LONG_DOT);
  lv_obj_align(g_sub_title, LV_ALIGN_LEFT_MID, 104, 0);

  g_sub_body = lv_obj_create(g_sub);
  lv_obj_set_size(g_sub_body, g_w, g_h - 32 - 52);
  lv_obj_set_pos(g_sub_body, 0, 52);
  lv_obj_set_style_radius(g_sub_body, 0, 0);
  lv_obj_set_style_border_width(g_sub_body, 0, 0);
  style_page(g_sub_body);
  show(g_sub, false);
}

// ---------------------------------------------------------------------------
// Formatting helpers
// ---------------------------------------------------------------------------
std::string short_fp(const std::string& fp) {
  // First and last 8 characters of the SHA256 fingerprint.
  const std::string pfx = "SHA256:";
  std::string body = fp.compare(0, pfx.size(), pfx) == 0 ? fp.substr(pfx.size()) : fp;
  if (body.size() > 18) body = body.substr(0, 8) + "..." + body.substr(body.size() - 8);
  return body;
}

std::string usb_role_text(const std::string& role) {
  if (role == "device_composite") return "network + serial";
  if (role == "device_hid_kvm") return "keyboard + serial";
  if (role == "otg_host_vcp") return "host for console cables";
  return role;
}

std::string mode_text(const std::string& m) {
  if (m == "usb_ble") return "Bluetooth and cable";
  if (m == "hotspot") return "Own hotspot";
  if (m == "lan_oob") return "Joined Wi-Fi";
  if (m == "mesh") return "Linked boards";
  return m;
}

std::string fmt_bytes(uint64_t b) {
  char buf[24];
  if (b >= 1024ULL * 1024ULL) {
    snprintf(buf, sizeof(buf), "%.1f MB", b / (1024.0 * 1024.0));
  } else if (b >= 1024ULL) {
    snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
  } else {
    snprintf(buf, sizeof(buf), "%lu B", (unsigned long)b);
  }
  return buf;
}

std::string port_short(const std::string& path) {
  return path.rfind("/dev/", 0) == 0 ? path.substr(5) : path;
}

const char* reset_reason_text(int r) {
  switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart by firmware";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "low power (brownout)";
    case ESP_RST_DEEPSLEEP: return "wake from sleep";
    case ESP_RST_USB: return "USB reset";
    case ESP_RST_EXT: return "reset button";
    default: return "other";
  }
}

// ---------------------------------------------------------------------------
// Battery: measured by the board.
// ---------------------------------------------------------------------------
wlc::board::Battery g_bat;

std::string battery_text(bool percent = true) {
  if (!g_bat.present || g_bat.percent < 0) return g_bat.external_power ? LV_SYMBOL_USB : "";
  const char* icon = g_bat.percent > 80 ? LV_SYMBOL_BATTERY_FULL
                     : g_bat.percent > 55 ? LV_SYMBOL_BATTERY_3
                     : g_bat.percent > 30 ? LV_SYMBOL_BATTERY_2
                     : g_bat.percent > 10 ? LV_SYMBOL_BATTERY_1
                                      : LV_SYMBOL_BATTERY_EMPTY;
  if (!percent) return std::string(g_bat.charging || g_bat.full ? LV_SYMBOL_CHARGE " " : "") + icon;
  char buf[40];
  const char* tag = g_bat.percent < 10 ? "LOW " : g_bat.percent < 20 ? LV_SYMBOL_WARNING " " : "";
  snprintf(buf, sizeof(buf), "%s%s%s %d%%", g_bat.charging || g_bat.full ? LV_SYMBOL_CHARGE " " : "",
           tag, icon, g_bat.percent);
  return buf;
}

int battery_pct_now() { return g_bat.percent; }

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------
// Status bar
lv_obj_t* g_host_lbl = nullptr;
lv_obj_t* g_batt_lbl = nullptr;
// Home
lv_obj_t* g_confirm_box = nullptr;
lv_obj_t* g_confirm_text = nullptr;
lv_obj_t* g_keep_btn = nullptr;
lv_obj_t* g_undo_btn = nullptr;
lv_obj_t* g_confirm_bar = nullptr;
lv_obj_t* g_pend_strip = nullptr;
lv_obj_t* g_pend_strip_lbl = nullptr;
lv_obj_t* g_home_state = nullptr;
lv_obj_t* g_home_setup_link = nullptr;
lv_obj_t* g_home_rows = nullptr;
// Ports
lv_obj_t* g_ports_page = nullptr;
lv_obj_t* g_ports_empty = nullptr;
struct PortCard {
  lv_obj_t* card;
  lv_obj_t* dot;
  lv_obj_t* name;
  lv_obj_t* state;
  lv_obj_t* baud;
  lv_obj_t* counters;
};
std::vector<PortCard> g_port_cards;
// Conn
lv_obj_t* g_conn_ble = nullptr;
lv_obj_t* g_conn_usb = nullptr;
lv_obj_t* g_conn_net = nullptr;
lv_obj_t* g_conn_ssh = nullptr;
lv_obj_t* g_conn_qr_note = nullptr;
lv_obj_t* g_conn_qr_btn = nullptr;
lv_obj_t* g_conn_ssh_qr_btn = nullptr;
lv_obj_t* g_conn_web_qr_btn = nullptr;

void on_go_more(lv_event_t*) {
  close_sub();
  lv_tabview_set_active(g_tabs, kTabMore, LV_ANIM_OFF);
}

std::string login_ip(const wlc::ui::Snapshot& s) {
  if (!s.usb_ip.empty()) return s.usb_ip;
  return s.active_ip;
}

void on_pairing_qr(lv_event_t*) {
  if (!g_last.provisioned) return;  // inert until set up; the note beside it explains
  open_qr(pairing_payload(g_last), "Scan in WLAN Commander", shown_name(g_last));
}

void on_ssh_qr(lv_event_t*) {
  const std::string ip = login_ip(g_last);
  if (!g_last.provisioned || ip.empty()) return;
  char buf[96];
  snprintf(buf, sizeof(buf), "ssh://admin@%s:%u", ip.c_str(), (unsigned)g_last.ssh_port);
  char cap[96];
  snprintf(cap, sizeof(cap), "ssh admin@%s -p %u", ip.c_str(), (unsigned)g_last.ssh_port);
  open_qr(buf, "SSH login", cap);
}

void on_web_qr(lv_event_t*) {
  const std::string ip = login_ip(g_last);
  if (!g_last.provisioned || ip.empty() || !g_last.web_console_enabled) return;
  char buf[96];
  snprintf(buf, sizeof(buf), "https://%s/", ip.c_str());
  open_qr(buf, "Web page", std::string(buf) + "\nYour browser warns you once. Compare the fingerprint: More > Device info.");
}

void on_setup_link(lv_event_t*) {
  open_qr(kSetupUrl, "Open on a computer", "Setup page for Chrome or Edge.\nStep 2: Set up the board.");
}

void on_keep(lv_event_t*) {
  if (g_actions.confirm && g_actions.confirm()) {
    toast("Change kept", ToastKind::Ok);
  } else {
    toast("Could not keep it. Confirm it in WLAN Commander.", ToastKind::Warn);
  }
}

void on_undo(lv_event_t*) {
  if (g_actions.rollback && g_actions.rollback()) {
    toast("Change undone", ToastKind::Info);
  }
}

// Stage a setting. Low-risk ones are confirmed straight away.
bool stage(const std::string& patch, bool auto_confirm, const char* done_msg) {
  if (!g_actions.stage) return false;
  std::string err;
  if (!g_actions.stage(patch, auto_confirm, err)) {
    toast("Not changed. " + err_text(err), ToastKind::Fail, err);
    return false;
  }
  if (done_msg) toast(done_msg, ToastKind::Ok);
  return true;
}

// ----- Port editor -----
// Common console speeds first.
const uint32_t kBauds[] = {9600, 115200, 19200, 38400, 57600, 1200, 2400, 4800, 230400, 460800, 921600};
const char* kBaudOpts = "9600\n115200\n19200\n38400\n57600\n1200\n2400\n4800\n230400\n460800\n921600";
const char* const kBitsMap[] = {"8", "7", "6", "5", ""};
const char* const kParityMap[] = {"None", "Even", "Odd", ""};
const char* const kStopMap[] = {"1", "2", ""};
struct PortEdit {
  std::string path;
  lv_obj_t* baud;
  lv_obj_t* bits;
  lv_obj_t* parity;
  lv_obj_t* stop;
  lv_obj_t* will;
  uint32_t suggested;
};
PortEdit g_pe;

uint32_t baud_index(uint32_t b) {
  for (uint32_t i = 0; i < sizeof(kBauds) / sizeof(kBauds[0]); i++) if (kBauds[i] == b) return i;
  return 1;  // 115200
}

void pe_read(uint32_t& baud, uint8_t& bits, char& parity, uint8_t& stop) {
  baud = kBauds[lv_dropdown_get_selected(g_pe.baud)];
  bits = (uint8_t)(8 - segment_selected(g_pe.bits));
  parity = "NEO"[segment_selected(g_pe.parity) % 3];
  stop = (uint8_t)(1 + segment_selected(g_pe.stop));
}

void pe_update_will(lv_event_t* = nullptr) {
  uint32_t baud; uint8_t bits; char parity; uint8_t stop;
  pe_read(baud, bits, parity, stop);
  char buf[48];
  snprintf(buf, sizeof(buf), "Will set: %lu %u%c%u", (unsigned long)baud, bits, parity, stop);
  set_text(g_pe.will, buf);
}

void on_pe_apply(lv_event_t*) {
  uint32_t baud; uint8_t bits; char parity; uint8_t stop;
  pe_read(baud, bits, parity, stop);
  if (g_actions.port_live && g_actions.port_live(g_pe.path, baud, bits, parity, stop)) {
    char buf[72];
    snprintf(buf, sizeof(buf), "%s now %lu %u%c%u until restart", port_short(g_pe.path).c_str(),
             (unsigned long)baud, bits, parity, stop);
    toast(buf, ToastKind::Ok);
  } else {
    toast("Not changed. The port didn't accept that setting.", ToastKind::Fail);
  }
}

void on_pe_save(lv_event_t*) {
  uint32_t baud; uint8_t bits; char parity; uint8_t stop;
  pe_read(baud, bits, parity, stop);
  char patch[200];
  snprintf(patch, sizeof(patch),
           "{\"ports\":{\"%s\":{\"baud\":%lu,\"data_bits\":%u,\"parity\":\"%c\",\"stop_bits\":%u}}}",
           json_escape(g_pe.path).c_str(), (unsigned long)baud, bits, parity, stop);
  stage(patch, true, "Applied and saved. Also used after restart.");
}

void on_pe_suggest(lv_event_t*) {
  if (g_pe.suggested) {
    lv_dropdown_set_selected(g_pe.baud, baud_index(g_pe.suggested));
    pe_update_will();
  }
}

void open_port_editor(size_t idx) {
  if (idx >= g_last.ports.size()) return;
  const auto& p = g_last.ports[idx];
  if (!g_ports_hint_seen) {
    g_ports_hint_seen = true;
    prefs_save();
  }
  lv_obj_t* b = open_sub(port_short(p.path).c_str());
  g_pe.path = p.path;
  g_pe.suggested = p.suggested_baud;
  make_heading(b, "BAUD RATE");
  g_pe.baud = make_dropdown(b, kBaudOpts, baud_index(p.baud));
  lv_obj_add_event_cb(g_pe.baud, pe_update_will, LV_EVENT_VALUE_CHANGED, nullptr);
  if (p.suggested_baud && p.suggested_baud != p.baud) {
    char buf[48];
    snprintf(buf, sizeof(buf), "Use detected %lu", (unsigned long)p.suggested_baud);
    make_button_outline(b, buf, on_pe_suggest);
    snprintf(buf, sizeof(buf), "Detected %lu on this port.", (unsigned long)p.suggested_baud);
    make_label(b, &lv_font_montserrat_16, kMuted, buf);
  }
  make_heading(b, "DATA BITS");
  g_pe.bits = make_segment(b, kBitsMap, (uint32_t)(8 - std::max<int>(5, std::min<int>(8, p.data_bits))), pe_update_will);
  make_heading(b, "PARITY");
  g_pe.parity = make_segment(b, kParityMap, p.parity == 'E' ? 1 : p.parity == 'O' ? 2 : 0, pe_update_will);
  make_heading(b, "STOP BITS");
  g_pe.stop = make_segment(b, kStopMap, p.stop_bits == 2 ? 1 : 0, pe_update_will);
  g_pe.will = make_label(b, &lv_font_montserrat_20, kText, "");
  pe_update_will();
  make_label(b, &lv_font_montserrat_16, kMuted,
             "Apply until restart changes the port now. Apply and keep also saves it for after a restart.");
  make_button_outline(b, "Apply until restart", on_pe_apply);
  make_button(b, "Apply and keep", on_pe_save);
}

void on_port_card(lv_event_t* e) {
  open_port_editor((size_t)(uintptr_t)lv_event_get_user_data(e));
}

// ----- The lock of the screen -----
// Everything a person can read or change here is behind one PIN. Two barriers, so that a page nobody
// thought of stays shut: a page on the top layer covers all others, and g_actions refuse (guarded()).
wlc::ScreenLock g_lock;
bool g_seen = false;                // the settings of the board have arrived
size_t g_lock_stamp = 0;            // as last seen in the settings
std::string g_pin;                  // digits typed so far
volatile int g_pin_result = 0;      // 0 nothing, 1 checking, 2 right, 3 wrong
size_t g_pin_stamp = 0;             // the lock whose PIN is being checked
bool g_pin_was_wrong = false;
uint32_t g_dark_since = 0;
constexpr uint32_t kForgetAfterDarkMs = 10 * 60 * 1000;
constexpr uint32_t kLockWhenNeverDarkMs = 10 * 60 * 1000;

lv_obj_t* g_find = nullptr;         // "Here I am"
lv_obj_t* g_lock_page = nullptr;    // covers the screen while it is locked
lv_obj_t* g_lock_front = nullptr;   // name, state and Unlock
lv_obj_t* g_lock_name = nullptr;
lv_obj_t* g_lock_state = nullptr;
lv_obj_t* g_lock_note = nullptr;
lv_obj_t* g_lock_btn = nullptr;
lv_obj_t* g_lock_pad = nullptr;     // the PIN page
lv_obj_t* g_pin_text = nullptr;
lv_obj_t* g_bar_lock_btn = nullptr; // "Lock" in the status bar
lv_obj_t* g_more_lock_row = nullptr;

bool has_pin_lock() { return g_last.provisioned && g_last.screen_lock == "pin"; }

bool screen_locked() {
  if (!g_seen) return true;
  if (!g_last.provisioned || g_last.screen_lock == "none") return false;
  return !(g_last.screen_lock == "pin" && g_lock.unlocked());
}

// The second barrier: whatever page asks, nothing is changed from a locked screen.
void guard_actions(wlc::ui::Actions& a) {
  a.stage = [f = a.stage](const std::string& patch, bool auto_confirm, std::string& err) {
    if (screen_locked()) err = "screen_locked";
    return !screen_locked() && f && f(patch, auto_confirm, err);
  };
  a.confirm = [f = a.confirm]() { return !screen_locked() && f && f(); };
  a.rollback = [f = a.rollback]() { return !screen_locked() && f && f(); };
  a.port_live = [f = a.port_live](const std::string& path, uint32_t baud, uint8_t bits, char parity, uint8_t stop) {
    return !screen_locked() && f && f(path, baud, bits, parity, stop);
  };
  a.reboot = [f = a.reboot]() { if (!screen_locked() && f) f(); };
}

void pin_wipe() {
  std::fill(g_pin.begin(), g_pin.end(), '0');
  g_pin.clear();
}

void refresh_pin() {
  char buf[80];
  if (const uint32_t wait = g_lock.wait_seconds(wlc::monotonic_ms())) {
    snprintf(buf, sizeof(buf), "Wrong PIN.\nWait %lu:%02lu.", (unsigned long)(wait / 60), (unsigned long)(wait % 60));
    set_text(g_pin_text, buf);
  } else if (g_pin_result == 1) {
    set_text(g_pin_text, "Checking...");
  } else {
    set_text(g_pin_text, !g_pin.empty()    ? std::string(g_pin.size(), '*')
                         : g_pin_was_wrong ? std::string("Wrong PIN. Try again.")
                                           : std::string("Enter the PIN"));
  }
}

void on_pin_key(lv_event_t* e) {
  lv_obj_t* m = (lv_obj_t*)lv_event_get_target(e);
  const uint32_t id = lv_buttonmatrix_get_selected_button(m);
  const char* key = id == LV_BUTTONMATRIX_BUTTON_NONE ? nullptr : lv_buttonmatrix_get_button_text(m, id);
  if (!key || g_pin_result == 1) return;
  if (g_lock.wait_seconds(wlc::monotonic_ms())) {  // digits typed now would be part of the next try
    pin_wipe();
    refresh_pin();
    return;
  }
  if (key[0] >= '0' && key[0] <= '9') {
    if (g_pin.size() < 8) g_pin += key[0];
  } else if (!strcmp(key, LV_SYMBOL_BACKSPACE)) {
    if (!g_pin.empty()) g_pin.pop_back();
  } else if (g_pin.size() >= 4 && g_lock.start_try(wlc::monotonic_ms())) {
    // The check takes a while on purpose, so it must not hold up the serial ports.
    g_pin_result = 1;
    g_pin_stamp = g_lock_stamp;
    auto* pin = new std::string(g_pin);
    pin_wipe();
    if (xTaskCreate([](void* p) {
          auto* pin = static_cast<std::string*>(p);
          const bool right = g_actions.check_screen_pin && g_actions.check_screen_pin(*pin);
          std::fill(pin->begin(), pin->end(), '0');
          delete pin;
          g_pin_result = right ? 2 : 3;
          vTaskDelete(nullptr);
        }, "wlc_pin", 6144, pin, 1, nullptr) != pdPASS) {
      delete pin;
      g_pin_result = 3;
    }
  }
  refresh_pin();
}

void lock_show_front(lv_event_t* = nullptr) {
  pin_wipe();
  g_pin_was_wrong = false;
  show(g_lock_pad, false);
  show(g_lock_front, true);
}

void lock_show_pad(lv_event_t*) {
  if (!has_pin_lock()) return;
  pin_wipe();
  g_pin_was_wrong = false;
  refresh_pin();
  show(g_lock_front, false);
  show(g_lock_pad, true);
}

// What a stranger may know: the name, whether the board works, and how its owner gets in.
void refresh_lock_front() {
  const wlc::ui::Snapshot& s = g_last;
  if (!g_seen) return;
  set_text(g_lock_name, shown_name(s));
  size_t online = 0;
  for (const auto& p : s.ports) online += p.online ? 1 : 0;
  char buf[160];
  const bool wifi = s.deployment_mode == "hotspot" || s.deployment_mode == "lan_oob";
  const char* net = wifi ? (s.active_ip.empty() ? "Network: not connected" : "Network: connected")
                         : s.usb_connected ? "Network: over USB" : "Network: off";
  const std::string battery = g_bat.present && g_bat.percent >= 0 ? battery_text() : "";
  snprintf(buf, sizeof(buf), "Ports online: %u of %u\n%s%s%s", (unsigned)online, (unsigned)s.ports.size(), net,
           battery.empty() ? "" : "\n", battery.c_str());
  set_text(g_lock_state, buf);
  std::string note;
  if (!has_pin_lock()) {
    note = "No PIN is set. The owner sets it in the WLAN Commander app, or over SSH: press Ctrl-] and then v.";
  } else if (s.pending_confirm && s.pending_mine) {
    snprintf(buf, sizeof(buf), LV_SYMBOL_WARNING " A change is waiting. Unlock to keep it: %lu:%02lu",
             (unsigned long)(s.confirm_remaining_sec / 60), (unsigned long)(s.confirm_remaining_sec % 60));
    note = buf;
  }
  set_text(g_lock_note, note);
  show(g_lock_note, !note.empty());
  show(g_lock_btn, has_pin_lock());
}

lv_obj_t* make_lock_part() {
  lv_obj_t* p = lv_obj_create(g_lock_page);
  lv_obj_set_size(p, g_w, g_h);
  lv_obj_set_pos(p, 0, 0);
  lv_obj_set_style_radius(p, 0, 0);
  lv_obj_set_style_border_width(p, 0, 0);
  lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0);
  lv_obj_set_style_pad_all(p, g_h < 480 ? 10 : 16, 0);
  lv_obj_set_style_pad_row(p, 8, 0);
  lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
  return p;
}

void build_lock_page() {
  g_lock_page = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_lock_page, g_w, g_h);
  lv_obj_set_pos(g_lock_page, 0, 0);
  lv_obj_set_style_radius(g_lock_page, 0, 0);
  lv_obj_set_style_border_width(g_lock_page, 0, 0);
  lv_obj_set_style_pad_all(g_lock_page, 0, 0);
  lv_obj_set_style_bg_color(g_lock_page, kBg, 0);
  lv_obj_set_style_bg_opa(g_lock_page, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_lock_page, LV_OBJ_FLAG_SCROLLABLE);

  g_lock_front = make_lock_part();
  make_label(g_lock_front, &lv_font_montserrat_16, kMuted, "Locked");
  g_lock_name = make_label(g_lock_front, &lv_font_montserrat_28, kText, "Starting");
  lv_obj_set_style_max_height(g_lock_name, 66, 0);  // two lines, a longer name ends in dots
  lv_label_set_long_mode(g_lock_name, LV_LABEL_LONG_DOT);
  g_lock_state = make_label(g_lock_front, &lv_font_montserrat_20, kText, "");
  g_lock_note = make_label(g_lock_front, &lv_font_montserrat_16, kWarn, "");
  lv_obj_t* space = lv_obj_create(g_lock_front);  // pushes the button to the lower edge
  lv_obj_set_size(space, 1, 1);
  lv_obj_set_style_bg_opa(space, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(space, 0, 0);
  lv_obj_set_flex_grow(space, 1);
  g_lock_btn = make_button(g_lock_front, "Unlock", lock_show_pad);
  show(g_lock_note, false);
  show(g_lock_btn, false);

  static const char* const keys[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n",
                                     LV_SYMBOL_BACKSPACE, "0", "OK", ""};
  g_lock_pad = make_lock_part();
  lv_obj_t* head = lv_obj_create(g_lock_pad);
  lv_obj_set_size(head, lv_pct(100), 44);
  lv_obj_set_style_bg_opa(head, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(head, 0, 0);
  lv_obj_set_style_pad_all(head, 0, 0);
  lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* back = make_button_outline(head, LV_SYMBOL_LEFT, lock_show_front);
  lv_obj_set_size(back, 56, 44);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  g_pin_text = make_label(head, &lv_font_montserrat_20, kText, "");
  lv_obj_set_width(g_pin_text, g_w - 56 - 12 - 2 * (g_h < 480 ? 10 : 16));
  lv_obj_align(g_pin_text, LV_ALIGN_LEFT_MID, 68, 0);
  lv_obj_t* m = lv_buttonmatrix_create(g_lock_pad);
  lv_buttonmatrix_set_map(m, keys);
  lv_obj_set_width(m, lv_pct(100));
  lv_obj_set_flex_grow(m, 1);
  lv_obj_set_style_max_height(m, 320, 0);
  lv_obj_set_style_text_font(m, &lv_font_montserrat_28, 0);
  lv_obj_set_style_pad_all(m, 0, 0);
  lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(m, 0, 0);
  lv_obj_set_style_bg_color(m, kPanel, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(m, kPressed, static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_PRESSED));
  lv_obj_set_style_text_color(m, kText, LV_PART_ITEMS);
  lv_obj_add_event_cb(m, on_pin_key, LV_EVENT_VALUE_CHANGED, nullptr);
  show(g_lock_pad, false);
}

void lock_now(lv_event_t* = nullptr) {
  if (has_pin_lock()) g_lock.lock();  // sync_lock_page() closes everything before the next picture
}

// Shows or hides the lock page. Whatever is open when the screen locks is closed, not only covered.
void sync_lock_page() {
  static bool shown = true;  // build_lock_page() leaves it open: nothing is shown before the settings are known
  const bool locked = screen_locked();
  if (locked == shown) return;
  shown = locked;
  if (locked) {
    close_qr();
    boot_cancel();
    hold_ask_close();
    g_cal_requested = false;
    wlc::ui::live_close();
    close_sub();
    lv_obj_clean(g_sub_body);  // also ends an open list of choices
    lv_tabview_set_active(g_tabs, kTabHome, LV_ANIM_OFF);
    lv_obj_scroll_to_y(lv_obj_get_child(lv_tabview_get_content(g_tabs), kTabHome), 0, LV_ANIM_OFF);
    g_toast_until = 0;
    show(g_toast, false);
    lock_show_front();
    refresh_lock_front();
  } else if (g_cal_unkept) {
    g_cal_unkept = false;
    cal_save(g_cal);
  }
  show(g_lock_page, locked);
  if (locked) lv_obj_move_foreground(g_lock_page);
  if (locked) lv_obj_move_foreground(g_find);  // "Here I am" and the warning before a wipe stay on top
  // A finger that is down now belongs to the page that was there before.
  lv_indev_reset(g_indev, nullptr);
  g_swallow_touch = true;
}

void request_live(const std::string& port) {
  if (!screen_locked()) wlc::ui::live_open(port);
}

// Every pass: the answer of the PIN check, and when the screen locks by itself.
void poll_lock(uint32_t now) {
  if (g_pin_result >= 2) {
    const bool right = g_pin_result == 2;
    g_pin_result = 0;
    g_lock.finish_try(right, wlc::monotonic_ms());
    if (g_pin_stamp != g_lock_stamp) g_lock.lock();  // the owner changed the PIN meanwhile
    g_pin_was_wrong = !right;
    refresh_pin();
  }
  if (g_screen != ScreenState::Off) {
    g_dark_since = 0;
    if (!g_off_after_ms && now - g_last_activity_ms >= kLockWhenNeverDarkMs) g_lock.lock();
  } else {
    g_lock.lock();
    if (!g_dark_since) {
      g_dark_since = std::max<uint32_t>(1, now);
      lock_show_front();
      if (g_cal_unkept) {
        g_cal_unkept = false;
        cal_load();
      }
    } else if (g_dark_since != UINT32_MAX && now - g_dark_since >= kForgetAfterDarkMs) {
      g_dark_since = UINT32_MAX;
      wlc::ui::live_forget();
    }
  }
  sync_lock_page();
}

// Once a second, with the settings of the board.
void sync_lock(const wlc::ui::Snapshot& s) {
  const size_t stamp = s.screen_lock_stamp * 2 + (s.provisioned ? 1 : 0);
  if (!g_seen || stamp != g_lock_stamp) {
    g_lock_stamp = stamp;
    g_lock.lock();
    wlc::ui::live_close();
    wlc::ui::live_forget();
    wlc::ui::live_keep(!s.provisioned || !s.screen_lock.empty());
  }
  g_seen = true;
  static std::vector<std::string> online;
  std::vector<std::string> next;
  for (const auto& p : s.ports) if (p.online) next.push_back(p.path);
  for (const auto& path : online) {
    if (std::find(next.begin(), next.end(), path) == next.end()) wlc::ui::live_forget_port(path);
  }
  online = next;
  show(g_bar_lock_btn, has_pin_lock());
  lv_obj_set_width(g_host_lbl, g_w - (!has_pin_lock() ? 110 : g_w >= 320 ? 178 : 130));
  show(g_more_lock_row, has_pin_lock());
  refresh_lock_front();
  refresh_pin();  // the wait counts down
  sync_lock_page();
}

void on_port_live(lv_event_t* e) {
  const size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
  if (idx < g_last.ports.size()) request_live(g_last.ports[idx].path);
}

lv_obj_t* make_port_card(lv_obj_t* parent, PortCard& pc, size_t idx) {
  pc.card = lv_obj_create(parent);
  lv_obj_set_width(pc.card, lv_pct(100));
  lv_obj_set_height(pc.card, LV_SIZE_CONTENT);
  lv_obj_set_style_min_height(pc.card, 76, 0);
  lv_obj_set_style_bg_color(pc.card, kPanel, 0);
  lv_obj_set_style_bg_color(pc.card, kPressed, LV_STATE_PRESSED);
  lv_obj_set_style_border_color(pc.card, kBorder, 0);
  lv_obj_set_style_border_width(pc.card, 1, 0);
  lv_obj_set_style_radius(pc.card, 6, 0);
  lv_obj_set_style_pad_all(pc.card, 8, 0);
  lv_obj_set_style_pad_row(pc.card, 2, 0);
  lv_obj_set_flex_flow(pc.card, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(pc.card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(pc.card, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(pc.card, on_port_card, LV_EVENT_CLICKED, (void*)(uintptr_t)idx);

  lv_obj_t* row = lv_obj_create(pc.card);
  lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_set_style_pad_column(row, 8, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);

  pc.dot = lv_obj_create(row);
  lv_obj_set_size(pc.dot, 12, 12);
  lv_obj_set_style_radius(pc.dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(pc.dot, 0, 0);
  lv_obj_remove_flag(pc.dot, LV_OBJ_FLAG_CLICKABLE);

  pc.name = lv_label_create(row);
  lv_obj_set_style_text_font(pc.name, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(pc.name, kText, 0);
  lv_obj_set_flex_grow(pc.name, 1);

  pc.state = lv_label_create(row);
  lv_obj_set_style_text_font(pc.state, &lv_font_montserrat_20, 0);

  lv_obj_t* live = make_button_outline(row, landscape() ? LV_SYMBOL_EYE_OPEN " Live view" : LV_SYMBOL_EYE_OPEN, on_port_live,
                                       (void*)(uintptr_t)idx);
  lv_obj_set_size(live, landscape() ? 150 : 52, 44);
  pc.baud = make_label(pc.card, &lv_font_montserrat_16, kText, "");
  pc.counters = make_label(pc.card, &lv_font_montserrat_16, kMuted, "");
  return pc.card;
}

void update_ports(const std::vector<wlc::ui::PortRow>& ports) {
  show(g_ports_empty, ports.empty());
  if (g_port_cards.size() != ports.size()) {
    for (auto& pc : g_port_cards) lv_obj_delete(pc.card);
    g_port_cards.clear();
    for (size_t i = 0; i < ports.size(); i++) {
      PortCard pc{};
      make_port_card(g_ports_page, pc, i);
      g_port_cards.push_back(pc);
    }
  }
  char buf[64];
  for (size_t i = 0; i < ports.size(); i++) {
    const auto& p = ports[i];
    auto& pc = g_port_cards[i];
    set_text(pc.name, port_short(p.path));
    set_text(pc.state, p.online ? "ON " LV_SYMBOL_RIGHT : "OFF " LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_color(pc.state, p.online ? kGood : kMuted, 0);
    lv_obj_set_style_bg_color(pc.dot, p.online ? kGood : kOff, 0);
    snprintf(buf, sizeof(buf), "%lu %u%c%u", (unsigned long)p.baud, p.data_bits, p.parity ? p.parity : 'N',
             p.stop_bits);
    set_text(pc.baud, buf);
    if (p.online) {
      set_text(pc.counters, "Rx " + fmt_bytes(p.rx_bytes) + "  Tx " + fmt_bytes(p.tx_bytes) + " since start");
    } else {
      set_text(pc.counters, "Rx --   Tx --");
    }
  }
}

// ----- More: Display and sound -----
const char* const kBrightMap[] = {"Low", "Medium", "High", ""};
const char* const kVolMap[] = {"Off", "Low", "Med", "High", ""};
void on_bright(lv_event_t* e) {
  g_bright_level = (uint8_t)segment_selected((lv_obj_t*)lv_event_get_target(e));
  prefs_save();
  set_backlight(bright_on());
  toast("Saved", ToastKind::Ok);
}
const uint32_t kOffOpts[] = {60000, 120000, 300000, 600000, 0};
void on_off_after(lv_event_t* e) {
  g_off_after_ms = kOffOpts[lv_dropdown_get_selected((lv_obj_t*)lv_event_get_target(e))];
  prefs_save();
  toast(g_off_after_ms ? "Saved" : "Saved. Never uses more battery.", g_off_after_ms ? ToastKind::Ok : ToastKind::Warn);
}
void on_volume(lv_event_t* e) {
  g_volume = (uint8_t)segment_selected((lv_obj_t*)lv_event_get_target(e));
  prefs_save();
  toast("Saved", ToastKind::Ok);
}
void tone_now();
void on_test_beep(lv_event_t*) { tone_now(); }

void on_turn(lv_event_t*) {
  g_upside_down = !g_upside_down;
  g_board->set_upside_down(g_upside_down);
  if (g_board->touch_is_calibrated() && g_cal.valid) {  // was made for the other way round
    g_cal = TouchCal{};
    Preferences p;
    if (p.begin("wlc_ui", false)) {
      p.remove("tcal");
      p.end();
    }
  }
  prefs_save();
  g_swallow_touch = true;
  lv_obj_invalidate(lv_screen_active());
  lv_obj_invalidate(lv_layer_top());
}

void open_display_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Display and sound");
  make_heading(b, "BRIGHTNESS");
  make_segment(b, kBrightMap, g_bright_level, on_bright);
  make_heading(b, "SCREEN OFF AFTER");
  uint32_t sel = 4;
  for (uint32_t i = 0; i < 5; i++) if (kOffOpts[i] == g_off_after_ms) sel = i;
  lv_obj_t* d = make_dropdown(b, "1 minute\n2 minutes\n5 minutes\n10 minutes\nNever (uses more battery)", sel);
  lv_obj_add_event_cb(d, on_off_after, LV_EVENT_VALUE_CHANGED, nullptr);
  make_label(b, &lv_font_montserrat_16, kMuted, "The screen dims first. The first tap only wakes it.");
  if (has_pin_lock()) {
    make_label(b, &lv_font_montserrat_16, kMuted, "It locks when it goes dark, and with Never 10 minutes after the last touch.");
  }
  if (g_board->set_upside_down(g_upside_down)) {
    make_button_outline(b, LV_SYMBOL_REFRESH " Turn the screen", on_turn);
  }
  if (!g_board->has_sound()) return;
  make_heading(b, "FIND-ME BEEP");
  make_segment(b, kVolMap, g_volume, on_volume);
  make_label(b, &lv_font_montserrat_16, kMuted, "Plays when the app asks the board to identify itself.");
  make_button_outline(b, "Test beep", on_test_beep);
}

// ----- More: USB mode (protected, reboots) -----
void pick_usb(const char* role, const char* label) {
  if (g_last.usb_role == role) {
    toast("Already in that mode");
    return;
  }
  std::string what = std::string("Switch USB to ") + label + ".";
  std::string bullets = "- The board restarts.\n- Then tap Keep on Home within 90 s, or it goes back.";
  if (std::string(role) == "otg_host_vcp") bullets += "\n- The USB link to the computer ends. Bluetooth stays.";
  std::string patch = std::string("{\"usb_role\":\"") + role + "\"}";
  require_boot(what, bullets, [patch]() {
    if (stage(patch, false, "Restarting to switch USB mode...")) close_sub();
  });
}
void on_usb_device(lv_event_t*) { pick_usb("device_composite", "computer or phone"); }
void on_usb_host(lv_event_t*) { pick_usb("otg_host_vcp", "console cables"); }

void open_usb_page(lv_event_t*) {
  lv_obj_t* b = open_sub("USB mode");
  const bool dev = g_last.usb_role == "device_composite";
  make_row(b, dev ? LV_SYMBOL_OK " Computer or phone" : "Computer or phone", on_usb_device);
  make_label(b, &lv_font_montserrat_16, kMuted, "The PC or phone gets a serial port and a network link (198.18.42.1). Also powers and charges the board.");
  make_row(b, g_last.usb_role == "otg_host_vcp" ? LV_SYMBOL_OK " Console cables" : "Console cables", on_usb_host);
  make_label(b, &lv_font_montserrat_16, kWarn, "USB console cables plug in here. The computer loses its USB link. Bluetooth keeps working.");
  make_label(b, &lv_font_montserrat_16, kMuted, "Needs a BOOT button press. The board restarts.");
}

// ----- More: Connection mode (protected) -----
void pick_mode(const char* mode, const char* label) {
  if (g_last.deployment_mode == mode) {
    toast("Already in that mode");
    return;
  }
  std::string what = std::string("Switch to ") + label + ".";
  std::string bullets = "- Then tap Keep on Home within 90 s, or it goes back.";
  if (std::string(mode) != "usb_ble") bullets += "\n- Wi-Fi turns on and shares the radio with Bluetooth.";
  std::string patch = std::string("{\"deployment_mode\":\"") + mode + "\"}";
  require_boot(what, bullets, [patch]() {
    if (stage(patch, false, nullptr)) {
      close_sub();
      lv_tabview_set_active(g_tabs, kTabHome, LV_ANIM_OFF);
    }
  });
}
void on_mode_ble(lv_event_t*) { pick_mode("usb_ble", "Bluetooth and cable only"); }
void on_mode_hotspot(lv_event_t*) {
  if (!g_last.hotspot_ready) { toast("Set up the hotspot on the setup page first", ToastKind::Warn); return; }
  pick_mode("hotspot", "its own hotspot");
}
void on_mode_wifi(lv_event_t*) {
  if (!g_last.wifi_ready) { toast("Add a Wi-Fi network on the setup page first", ToastKind::Warn); return; }
  pick_mode("lan_oob", "your Wi-Fi");
}

void open_setup_page(lv_event_t*);

void open_mode_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Connection mode");
  make_label(b, &lv_font_montserrat_16, kMuted,
             "Wi-Fi names and passwords are set on the setup page, not here. Changes need a BOOT button press.");
  const std::string& m = g_last.deployment_mode;
  make_row(b, m == "usb_ble" ? LV_SYMBOL_OK " Bluetooth and cable" : "Bluetooth and cable", on_mode_ble);
  make_label(b, &lv_font_montserrat_16, kMuted, "Wi-Fi off.");
  std::string hs = std::string(m == "hotspot" ? LV_SYMBOL_OK " " : "") + "Own hotspot";
  make_row(b, hs.c_str(), g_last.hotspot_ready ? on_mode_hotspot : open_setup_page);
  if (g_last.hotspot_ready) {
    make_label(b, &lv_font_montserrat_16, kMuted, ("Network " + g_last.ap_ssid).c_str());
  } else {
    make_label(b, &lv_font_montserrat_16, kWarn, "Not set up yet. Set it up on a computer. Tap for steps.");
  }
  std::string wf = std::string(m == "lan_oob" ? LV_SYMBOL_OK " " : "") + "Join Wi-Fi";
  make_row(b, wf.c_str(), g_last.wifi_ready ? on_mode_wifi : open_setup_page);
  if (g_last.wifi_ready) {
    make_label(b, &lv_font_montserrat_16, kMuted, ("Network " + g_last.sta_ssid).c_str());
  } else {
    make_label(b, &lv_font_montserrat_16, kWarn, "Not set up yet. Set it up on a computer. Tap for steps.");
  }
}

// ----- More: Bluetooth range and status light (low risk) -----
void on_long_range(lv_event_t* e) {
  const bool on = lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED);
  stage(on ? "{\"ble_long_range\":true}" : "{\"ble_long_range\":false}", true,
        on ? "Long range on. Applies to the next connection." : "Long range off");
}
void open_ble_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Bluetooth range");
  make_switch_row(b, "Long range", g_last.ble_long_range, on_long_range);
  make_label(b, &lv_font_montserrat_16, kMuted,
             "Long range reaches further but is slower. The phone must support Bluetooth Coded PHY.");
}

void on_led(lv_event_t* e) {
  const bool on = lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED);
  stage(on ? "{\"stealth_led\":false}" : "{\"stealth_led\":true}", true,
        on ? "Status light on" : "Status light off");
}
void open_led_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Status light");
  make_switch_row(b, "Status light", !g_last.stealth_led, on_led);
  make_label(b, &lv_font_montserrat_16, kMuted, "When off, the LED stays dark except when the app asks the board to identify itself.");
}

// ----- More: Device info -----
lv_obj_t* g_info_lbl = nullptr;
void refresh_info() {
  if (!g_info_lbl) return;
  const uint32_t up = millis() / 1000;
  char buf[480];
  const std::string name = shown_name(g_last);
  std::string battery = "none";
  if (g_bat.present) {
    snprintf(buf, sizeof(buf), "%.2f V%s", g_bat.millivolts / 1000.0,
             g_bat.full ? ", full" : g_bat.charging ? ", charging" : "");
    battery = buf;
  }
  snprintf(buf, sizeof(buf),
           "Firmware\n  %s\nSerial\n  %s\nName\n  %s\nBoard\n  %s\nUptime\n  %lud %luh %lum\n"
           "Free memory\n  %u KB internal, %u KB PSRAM\nLast restart\n  %s\nBattery\n  %s",
           g_last.fw_version.c_str(), g_last.serial.c_str(),
           name.c_str(),
           WLC_MODEL_NAME,
           (unsigned long)(up / 86400), (unsigned long)(up / 3600 % 24), (unsigned long)(up / 60 % 60),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           reset_reason_text((int)esp_reset_reason()), battery.c_str());
  std::string text = buf;
  if (!g_last.web_certificate.empty()) {
    text += "\nWeb page: fingerprint of the certificate (SHA-256)\n ";
    for (size_t i = 0; i < g_last.web_certificate.size(); i += 4) text += " " + g_last.web_certificate.substr(i, 4);
  }
  set_text(g_info_lbl, text);
}
void open_info_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Device info");
  g_info_lbl = make_label(b, &lv_font_montserrat_20, kText, "");
  refresh_info();
  g_sub_refresh = refresh_info;
}

// ----- More: Setup and pairing -----
lv_obj_t* g_setup_text = nullptr;
void refresh_setup() {
  if (!g_setup_text) return;
  if (g_last.provisioned) {
    set_text(g_setup_text, LV_SYMBOL_OK " Set up.\n\nTo add it to the app, tap Show pairing QR and scan it.");
  } else {
    set_text(g_setup_text,
             "Not set up yet.\n"
             "1. Connect USB-C to a computer.\n"
             "2. Open the setup page in Chrome or Edge.\n"
             "3. There: step 2, Set up the board.\n"
             "4. Come back here for the pairing code.");
  }
}
void open_setup_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Setup and pairing");
  g_setup_text = make_label(b, &lv_font_montserrat_20, kText, "");
  refresh_setup();
  g_sub_refresh = refresh_setup;
  if (g_last.provisioned) make_button(b, "Show pairing QR", on_pairing_qr);
  else make_button(b, "Show setup link", on_setup_link);
}

// ----- More: Calibrate, Reboot -----
void on_calibrate(lv_event_t*) { g_cal_requested = true; }

void on_reboot(lv_event_t*) {
  require_boot("Restart the board.", "- Console sessions drop for about 10 seconds.", []() {
    toast("Restarting...");
    if (g_actions.reboot) g_actions.reboot();
  });
}


// ----- Hold-to-calibrate feedback and confirm -----
lv_obj_t* g_hold_lbl = nullptr;
lv_obj_t* g_hold_ask = nullptr;
uint32_t g_hold_ask_since = 0;

void hold_ask_close() {
  show(g_hold_ask, false);
  g_hold_ask_since = 0;
}

void build_hold_ui() {
  g_hold_lbl = lv_label_create(lv_layer_top());
  lv_obj_set_style_text_font(g_hold_lbl, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(g_hold_lbl, kBg, 0);
  lv_obj_set_style_bg_color(g_hold_lbl, kWarn, 0);
  lv_obj_set_style_bg_opa(g_hold_lbl, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(g_hold_lbl, 10, 0);
  lv_obj_set_style_radius(g_hold_lbl, 8, 0);
  lv_obj_set_width(g_hold_lbl, g_w - 40);
  lv_label_set_long_mode(g_hold_lbl, LV_LABEL_LONG_WRAP);
  lv_obj_align(g_hold_lbl, LV_ALIGN_CENTER, 0, 0);
  show(g_hold_lbl, false);

  // Covers the whole screen, so a tap works even when touch is badly off.
  g_hold_ask = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_hold_ask, g_w, g_h);
  lv_obj_set_pos(g_hold_ask, 0, 0);
  lv_obj_set_style_radius(g_hold_ask, 0, 0);
  lv_obj_set_style_border_width(g_hold_ask, 0, 0);
  lv_obj_set_style_bg_color(g_hold_ask, kBg, 0);
  lv_obj_set_style_bg_opa(g_hold_ask, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_hold_ask, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_hold_ask, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_hold_ask, [](lv_event_t*) {
    if (millis() - g_hold_ask_since < 800) return;  // ignore the end of the long hold
    hold_ask_close();
    g_cal_requested = true;
  }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* l = make_label(g_hold_ask, &lv_font_montserrat_20, kText,
                           "Recalibrate touch?\n\nTap anywhere to start.\n\nDo nothing to cancel.");
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
  show(g_hold_ask, false);
}

void hold_feedback() {
  const uint32_t now = millis();
  if (g_hold_ask_requested) {
    g_hold_ask_requested = false;
    show(g_hold_lbl, false);
    g_hold_ask_since = now;
    show(g_hold_ask, true);
    lv_obj_move_foreground(g_hold_ask);
  }
  if (g_hold_ask_since && now - g_hold_ask_since > 10000) hold_ask_close();
  const uint32_t held = g_hold_start_ms ? now - g_hold_start_ms : 0;
  if (held >= 2000 && held < kHoldToCalibrateMs) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Keep holding to recalibrate touch: %lu s",
             (unsigned long)((kHoldToCalibrateMs - held + 999) / 1000));
    lv_label_set_text(g_hold_lbl, buf);
    if (lv_obj_has_flag(g_hold_lbl, LV_OBJ_FLAG_HIDDEN)) {
      show(g_hold_lbl, true);
      lv_obj_move_foreground(g_hold_lbl);
    }
  } else {
    show(g_hold_lbl, false);
  }
}

// ----- Find me and the wipe warning: the whole screen is the signal -----
lv_obj_t* g_find_lbl = nullptr;
uint32_t g_find_until = 0;
uint32_t g_wipe_until = 0;

void build_find_me() {
  g_find = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_find, g_w, g_h);
  lv_obj_set_pos(g_find, 0, 0);
  lv_obj_set_style_radius(g_find, 0, 0);
  lv_obj_set_style_border_width(g_find, 0, 0);
  lv_obj_set_style_bg_opa(g_find, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_find, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(g_find, [](lv_event_t*) {
    if (g_wipe_until) return;
    g_find_until = 0;
    if (g_actions.stop_identify) g_actions.stop_identify();
  }, LV_EVENT_CLICKED, nullptr);
  g_find_lbl = make_label(g_find, &lv_font_montserrat_28, kBg, "");
  lv_obj_set_style_text_align(g_find_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(g_find_lbl);
  show(g_find, false);
}

// Returns true while it keeps the screen on.
bool poll_find_me(uint32_t now) {
  if (g_find_until && (int32_t)(now - g_find_until) >= 0) g_find_until = 0;
  if (g_wipe_until && (int32_t)(now - g_wipe_until) >= 0) g_wipe_until = 0;
  const bool active = g_find_until || g_wipe_until;
  if (!active) {
    if (!lv_obj_has_flag(g_find, LV_OBJ_FLAG_HIDDEN)) show(g_find, false);
    return false;
  }
  const bool on = now / 400 % 2 == 0;
  lv_obj_set_style_bg_color(g_find, g_wipe_until ? kBad : on ? kAccent : kText, 0);
  set_text(g_find_lbl, g_wipe_until ? "Keep holding BOOT to erase all settings.\n\nLet go to keep them."
                                    : "Here I am\n\n" + shown_name(g_last));
  if (lv_obj_has_flag(g_find, LV_OBJ_FLAG_HIDDEN)) {
    show(g_find, true);
    lv_obj_move_foreground(g_find);
  }
  return true;
}

void build_ui() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, kBg, 0);
  lv_obj_set_style_text_color(scr, kText, 0);
  lv_obj_set_style_text_font(scr, &lv_font_montserrat_20, 0);

  // Status bar (32 px)
  lv_obj_t* bar = lv_obj_create(scr);
  lv_obj_set_size(bar, g_w, 32);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_radius(bar, 0, 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_pad_hor(bar, 8, 0);
  lv_obj_set_style_pad_ver(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, kPanel, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  g_host_lbl = lv_label_create(bar);
  lv_obj_set_style_text_font(g_host_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_host_lbl, kText, 0);
  lv_obj_set_size(g_host_lbl, g_w - 110, 20);  // one line: long names end in dots
  lv_label_set_long_mode(g_host_lbl, LV_LABEL_LONG_DOT);  // never push the battery off
  lv_label_set_text(g_host_lbl, "");
  lv_obj_align(g_host_lbl, LV_ALIGN_LEFT_MID, 0, 0);
  g_batt_lbl = lv_label_create(bar);
  lv_obj_set_style_text_font(g_batt_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_batt_lbl, kText, 0);
  lv_label_set_text(g_batt_lbl, "");
  lv_obj_align(g_batt_lbl, LV_ALIGN_RIGHT_MID, 0, 0);
  g_bar_lock_btn = lv_button_create(bar);
  lv_obj_set_size(g_bar_lock_btn, 58, 28);
  lv_obj_align(g_bar_lock_btn, LV_ALIGN_RIGHT_MID, g_w >= 320 ? -98 : -50, 0);
  lv_obj_set_style_shadow_width(g_bar_lock_btn, 0, 0);
  lv_obj_set_style_radius(g_bar_lock_btn, 6, 0);
  lv_obj_set_style_bg_color(g_bar_lock_btn, kBorder, 0);
  lv_obj_set_style_bg_color(g_bar_lock_btn, kPressed, LV_STATE_PRESSED);
  lv_obj_add_event_cb(g_bar_lock_btn, lock_now, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* lock_lbl = lv_label_create(g_bar_lock_btn);
  lv_obj_set_style_text_font(lock_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(lock_lbl, kText, 0);
  lv_label_set_text(lock_lbl, "Lock");
  lv_obj_center(lock_lbl);
  show(g_bar_lock_btn, false);

  // Tabs, icon above label: at the bottom, or at the left on a wide screen
  g_tabs = lv_tabview_create(scr);
  lv_obj_set_size(g_tabs, g_w, g_h - 32);
  lv_obj_set_pos(g_tabs, 0, 32);
  lv_tabview_set_tab_bar_position(g_tabs, landscape() ? LV_DIR_LEFT : LV_DIR_BOTTOM);
  lv_tabview_set_tab_bar_size(g_tabs, landscape() ? 72 : 56);
  lv_obj_set_style_bg_color(g_tabs, kBg, 0);

  lv_obj_t* home = lv_tabview_add_tab(g_tabs, LV_SYMBOL_HOME "\nHome");
  lv_obj_t* ports = lv_tabview_add_tab(g_tabs, LV_SYMBOL_LIST "\nPorts");
  lv_obj_t* conn = lv_tabview_add_tab(g_tabs, LV_SYMBOL_BLUETOOTH "\nConn");
  lv_obj_t* more = lv_tabview_add_tab(g_tabs, LV_SYMBOL_SETTINGS "\nMore");

  lv_obj_t* tab_bar = lv_tabview_get_tab_bar(g_tabs);
  lv_obj_set_style_bg_color(tab_bar, kPanel, 0);
  lv_obj_set_style_bg_opa(tab_bar, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(tab_bar, 0, 0);
  lv_obj_set_style_pad_column(tab_bar, 0, 0);
  for (uint32_t i = 0; i < lv_obj_get_child_count(tab_bar); i++) {
    lv_obj_t* b = lv_obj_get_child(tab_bar, i);
    lv_obj_set_style_text_font(b, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(b, kTabText, 0);
    lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, kPressed, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, kAccent, LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_text_color(b, kBg, LV_STATE_CHECKED);
    lv_obj_set_style_border_width(b, 0, LV_STATE_CHECKED);
  }

  // Home
  style_page(home);
  g_confirm_box = lv_obj_create(home);
  lv_obj_set_size(g_confirm_box, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(g_confirm_box, kPanel, 0);
  lv_obj_set_style_border_color(g_confirm_box, kWarn, 0);
  lv_obj_set_style_border_width(g_confirm_box, 2, 0);
  lv_obj_set_style_radius(g_confirm_box, 6, 0);
  lv_obj_set_style_pad_all(g_confirm_box, 8, 0);
  lv_obj_set_style_pad_row(g_confirm_box, 12, 0);
  lv_obj_set_flex_flow(g_confirm_box, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(g_confirm_box, LV_OBJ_FLAG_SCROLLABLE);
  g_confirm_text = make_label(g_confirm_box, &lv_font_montserrat_16, kWarn, "");
  g_confirm_bar = lv_bar_create(g_confirm_box);
  lv_obj_set_size(g_confirm_bar, lv_pct(100), 10);
  lv_bar_set_range(g_confirm_bar, 0, 90);
  lv_obj_set_style_bg_color(g_confirm_bar, kBorder, 0);
  lv_obj_set_style_bg_color(g_confirm_bar, kWarn, LV_PART_INDICATOR);
  g_keep_btn = make_button(g_confirm_box, "Keep change", on_keep);
  lv_obj_set_style_bg_color(g_keep_btn, kGood, 0);
  g_undo_btn = make_button_outline(g_confirm_box, "Undo now", on_undo);
  lv_obj_set_style_border_color(g_undo_btn, kWarn, 0);
  lv_obj_set_style_text_color(lv_obj_get_child(g_undo_btn, 0), kWarn, 0);
  show(g_confirm_box, false);
  g_home_state = make_label(home, &lv_font_montserrat_28, kWarn, "Starting");
  g_home_setup_link = make_row(home, "Tap for setup steps " LV_SYMBOL_RIGHT, open_setup_page);
  lv_obj_set_style_text_color(lv_obj_get_child(g_home_setup_link, 0), kWarn, 0);
  show(g_home_setup_link, false);
  g_home_rows = make_label(home, &lv_font_montserrat_20, kText, "");

  // Ports
  style_page(ports);
  g_ports_page = ports;
  lv_obj_t* hint = make_label(ports, &lv_font_montserrat_16, kMuted, "Tap a port to change its settings.");
  show(hint, !g_ports_hint_seen);
  g_ports_empty = make_label(ports, &lv_font_montserrat_20, kText,
                             "No serial ports found.\nCheck the cable and the console adapter.");
  show(g_ports_empty, false);

  // Conn
  style_page(conn);
  make_label(conn, &lv_font_montserrat_20, kText, "Connections");
  make_heading(conn, "BLUETOOTH");
  g_conn_ble = make_label(conn, &lv_font_montserrat_20, kText, "");
  make_heading(conn, "USB");
  g_conn_usb = make_label(conn, &lv_font_montserrat_20, kText, "");
  make_heading(conn, "WI-FI");
  g_conn_net = make_label(conn, &lv_font_montserrat_20, kText, "");
  make_heading(conn, "SSH");
  g_conn_ssh = make_label(conn, &lv_font_montserrat_20, kText, "");
  g_conn_qr_note = make_row(conn, "Set up first. Open setup steps " LV_SYMBOL_RIGHT, open_setup_page);
  lv_obj_set_style_text_color(lv_obj_get_child(g_conn_qr_note, 0), kWarn, 0);
  lv_obj_set_style_text_font(lv_obj_get_child(g_conn_qr_note, 0), &lv_font_montserrat_16, 0);
  g_conn_qr_btn = make_button(conn, "Show pairing QR", on_pairing_qr);
  g_conn_ssh_qr_btn = make_button(conn, "SSH login QR", on_ssh_qr);
  g_conn_web_qr_btn = make_button(conn, "Web page QR", on_web_qr);

  // More
  style_page(more);
  g_more_lock_row = make_row(more, LV_SYMBOL_EYE_CLOSE "  Lock the screen", lock_now);
  show(g_more_lock_row, false);
  make_row(more, LV_SYMBOL_IMAGE "  Display and sound", open_display_page);
  make_row(more, LV_SYMBOL_USB "  USB mode", open_usb_page);
  make_row(more, LV_SYMBOL_WIFI "  Connection mode", open_mode_page);
  make_row(more, LV_SYMBOL_BLUETOOTH "  Bluetooth range", open_ble_page);
  if (WLC_RGB_LED_GPIO >= 0) make_row(more, LV_SYMBOL_EYE_OPEN "  Status light", open_led_page);
  make_row(more, LV_SYMBOL_LIST "  Device info", open_info_page);
  make_row(more, LV_SYMBOL_SETTINGS "  Setup and pairing", open_setup_page);
  make_row(more, LV_SYMBOL_EDIT "  Calibrate touch", on_calibrate);
  if (!g_board->touch_is_calibrated()) {
    make_label(more, &lv_font_montserrat_16, kMuted,
               "If taps land in the wrong place, hold a finger still on the screen for 8 seconds.");
  }
  make_row(more, LV_SYMBOL_REFRESH "  Restart", on_reboot);

  build_sub();

  g_pend_strip = lv_button_create(scr);
  lv_obj_set_size(g_pend_strip, g_w, 32);  // over the status bar: below it would cover Back
  lv_obj_set_pos(g_pend_strip, 0, 0);
  lv_obj_set_style_radius(g_pend_strip, 0, 0);
  lv_obj_set_style_shadow_width(g_pend_strip, 0, 0);
  lv_obj_set_style_bg_color(g_pend_strip, kWarn, 0);
  lv_obj_add_event_cb(g_pend_strip, [](lv_event_t*) {
    close_sub();
    lv_tabview_set_active(g_tabs, kTabHome, LV_ANIM_OFF);
  }, LV_EVENT_CLICKED, nullptr);
  g_pend_strip_lbl = lv_label_create(g_pend_strip);
  lv_obj_set_style_text_font(g_pend_strip_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_pend_strip_lbl, kBg, 0);
  lv_obj_center(g_pend_strip_lbl);
  show(g_pend_strip, false);

  build_more_bar();
  wlc::ui::live_build(g_w, g_h);
  build_qr_overlay();
  build_overlays();
  build_hold_ui();
  build_find_me();
  build_lock_page();
}

}  // namespace

// ---------------------------------------------------------------------------
// Find-me beeps
// ---------------------------------------------------------------------------
namespace {

volatile bool g_tone_busy = false;
volatile bool g_tone_abort = false;

void tone_task(void*) {
  g_board->sound_on();
  // Three rising chirps, twice: about 2.5 s of sound in total.
  for (int round = 0; round < 2 && !g_tone_abort; round++) {
    g_board->tone(1500, 150, g_tone_amp, g_tone_abort);
    g_board->tone(2000, 150, g_tone_amp, g_tone_abort);
    g_board->tone(2600, 220, g_tone_amp, g_tone_abort);
    g_board->tone(1, 600, 0, g_tone_abort);  // silence
  }
  g_board->sound_off();
  g_tone_busy = false;
  vTaskDelete(nullptr);
}

}  // namespace

namespace {
void tone_start() {
  if (!g_board->has_sound() || g_tone_busy || g_tone_amp == 0) return;
  g_tone_busy = true;
  g_tone_abort = false;
  if (xTaskCreate(tone_task, "wlc_tone", 4096, nullptr, 3, nullptr) != pdPASS) {
    g_tone_busy = false;
  }
}
void tone_now() {
  if (g_tone_amp == 0) {
    toast("The beep is off. Pick a volume first.", ToastKind::Warn);
    return;
  }
  tone_start();
}
}  // namespace

namespace wlc {
namespace ui {

void begin(const Actions& actions) {
  g_actions = actions;
  guard_actions(g_actions);
  prefs_load();
  g_board = wlc::board::driver();
  if (!g_board || !g_board->begin()) {
    ui_log(true, "ui: the board's screen did not start\n");
    if (!g_board) return;
  }
  if (g_upside_down) g_upside_down = g_board->set_upside_down(true);
  g_w = g_board->screen().width;
  g_h = g_board->screen().height;
  ui_log(true, "ui: touch %s, sound %s\n", g_board->touch_present() ? "ready" : "missing",
         g_board->has_sound() ? "ready" : "missing");
  cal_load();

  lv_init();
  lv_tick_set_cb(tick_cb);

  const size_t buf_bytes = g_w * kBufLines * sizeof(uint16_t);
  g_buf = static_cast<uint8_t*>(heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (!g_buf) {
    ui_log(true, "ui: display buffer alloc failed\n");
    return;
  }
#if WLC_SCREEN_DEBUG
  g_shadow = static_cast<uint16_t*>(heap_caps_calloc(g_w * g_h, sizeof(uint16_t), MALLOC_CAP_SPIRAM));
#endif

  g_disp = lv_display_create(g_w, g_h);
  lv_display_set_color_format(g_disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_disp, g_buf, nullptr, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_disp, flush_cb);
  if (g_board->screen().x_align > 1) lv_display_add_event_cb(g_disp, align_cb, LV_EVENT_INVALIDATE_AREA, nullptr);

  // Dark default theme first, then our own high-contrast styles on top.
  lv_theme_t* th = lv_theme_default_init(g_disp, kAccent, kGood, true, &lv_font_montserrat_20);
  lv_display_set_theme(g_disp, th);

  lv_indev_t* indev = lv_indev_create();
  g_indev = indev;
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);

  g_lock.begin(
      []() -> uint32_t {
        Preferences p;
        if (!p.begin("wlc_ui", true)) return 0;
        const uint32_t n = p.getULong("pinbad", 0);
        p.end();
        return n;
      },
      [](uint32_t n) {
        Preferences p;
        if (!p.begin("wlc_ui", false)) return;
        p.putULong("pinbad", n);
        p.end();
      },
      monotonic_ms());
  build_ui();
  lv_refr_now(g_disp);  // no flash of an empty panel: light it when there is a picture
  set_backlight(bright_on());
  if (!g_cal.valid && !g_board->touch_is_calibrated() && g_board->touch_present()) {
    run_touch_calibration();  // first boot
  }
  g_last_activity_ms = millis();
}

bool consume_boot_press() {
  if (!g_boot_waiting) return false;
  g_boot_go = true;
  return true;
}

void poll() {
  if (!g_disp) return;
  hold_feedback();
  if (g_cal_requested) {
    g_cal_requested = false;
    close_qr();
    run_touch_calibration();
    g_screen = ScreenState::Off;  // force a brightness refresh
    set_screen(ScreenState::On);
    g_swallow_touch = true;  // the last calibration tap must not press a button
    g_last_activity_ms = millis();
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
  }
  const uint32_t now = millis();

  // BOOT-press confirmation for risky settings
  if (g_boot_waiting) {
    g_last_activity_ms = now;
    if (g_boot_go) {
      auto action = g_boot_action;
      boot_cancel();
      set_screen(ScreenState::On);
      toast("BOOT pressed.", ToastKind::Ok);
      if (action) action();
    } else if (now >= g_boot_until) {
      boot_cancel();
      toast("Timed out. Nothing changed.", ToastKind::Warn);
    }
  }

  // Stay awake while something needs the user's eyes.
  const bool finding = poll_find_me(now);
  poll_more_bar();
  wlc::ui::live_poll(g_screen != ScreenState::Off);

  // The side button wakes the screen, or switches it off.
  static bool side_was = false;
  static uint32_t side_ms = 0;
  if (now - side_ms >= 50) {
    side_ms = now;
    const bool side = g_board->side_button();
    if (side && !side_was) {
      if (g_screen == ScreenState::On && g_off_after_ms) {
        g_last_activity_ms = now - g_off_after_ms;
        g_side_dark = true;
      } else {
        if (g_screen == ScreenState::On) lock_now();  // a screen that never goes dark locks all the same
        g_last_activity_ms = now;
        g_side_dark = false;
      }
    }
    side_was = side;
  }

  // On the charger the live view stays lit; on the battery it goes dark like everything else.
  // With a PIN it always goes dark: that is what locks the screen again.
  const bool watching = live_is_open() && !has_pin_lock() && g_bat.external_power && !g_side_dark;
  const bool busy = finding || watching || g_qr_open || g_last.pending_confirm || g_boot_waiting;
  if (busy) g_last_activity_ms = now;
  if (g_side_dark && now - g_last_activity_ms < g_off_after_ms) g_side_dark = false;
  const uint32_t idle = now - g_last_activity_ms;
  if (g_off_after_ms && idle >= g_off_after_ms) {
    set_screen(ScreenState::Off);
  } else if (idle >= dim_after_ms()) {
    set_screen(ScreenState::Dim);
  } else if (g_screen != ScreenState::On && !g_swallow_touch) {
    set_screen(ScreenState::On);
  }
  poll_lock(now);

  static uint32_t last_tick = 0;
  if (now - last_tick >= 250) {
    last_tick = now;
    if (g_toast_until && now >= g_toast_until) {
      g_toast_until = 0;
      show(g_toast, false);
    }
    if (g_boot_waiting) {
      char buf[48];
      const uint32_t left = g_boot_until > now ? g_boot_until - now : 0;
      snprintf(buf, sizeof(buf), "Cancels in %lu s", (unsigned long)((left + 999) / 1000));
      set_text(g_boot_count, buf);
      lv_bar_set_value(g_boot_bar, (int32_t)(left * 100 / kBootWaitMs), LV_ANIM_OFF);
    }
    if (g_qr_open) {
      const uint32_t open_ms = now - g_qr_opened_ms;
      if (open_ms >= kQrAutoCloseMs) {
        close_qr();
      } else {
        char buf[48];
        snprintf(buf, sizeof(buf), "Closes by itself in %lu s",
                 (unsigned long)((kQrAutoCloseMs - open_ms + 999) / 1000));
        set_text(g_qr_countdown, buf);
      }
    }
  }
  lv_timer_handler();
}

void find_me(uint32_t ms) {
  if (!g_disp) return;
  g_find_until = ms ? std::max<uint32_t>(1, millis() + ms) : 0;
  if (ms) tone_start();
  else g_tone_abort = true;
}

void notice(const char* text) {
  if (!g_disp) return;
  g_last_activity_ms = millis();
  toast(text);
}

void wipe_warning() {
  if (g_disp) g_wipe_until = std::max<uint32_t>(1, millis() + 400);
}

bool debug_line(const std::string& line, const std::function<void(const std::string&)>& reply) {
#if WLC_SCREEN_DEBUG
  int x = 0, y = 0, x2 = 0, y2 = 0, ms = 80;
  if (line == "WLCSHOT") {
    if (!g_shadow) return false;
    lv_refr_now(g_disp);
    reply("WLCSHOT " + std::to_string(g_w) + " " + std::to_string(g_h));
    // Runs of equal pixels: count (1 byte), colour (2 bytes).
    std::vector<uint8_t> out;
    const size_t n = (size_t)g_w * g_h;
    for (size_t i = 0; i < n;) {
      size_t k = 1;
      while (k < 255 && i + k < n && g_shadow[i + k] == g_shadow[i]) k++;
      out.push_back((uint8_t)k);
      out.push_back((uint8_t)g_shadow[i]);
      out.push_back((uint8_t)(g_shadow[i] >> 8));
      i += k;
      if (out.size() >= 1500 || i >= n) {
        reply("WLCPIX " + base64_encode(out.data(), out.size()));
        out.clear();
      }
    }
    reply("WLCEND");
    return true;
  }
  if (line == "WLCDARK") {
    g_last_activity_ms = millis() - g_off_after_ms;
    g_side_dark = true;
    reply("WLCOK");
    return true;
  }
  if (sscanf(line.c_str(), "WLCTAP %d %d", &x, &y) == 2) {
    g_fake = {x, y, x, y, millis(), 80};
    g_fake_active = true;
    reply("WLCOK");
    return true;
  }
  if (sscanf(line.c_str(), "WLCDRAG %d %d %d %d %d", &x, &y, &x2, &y2, &ms) == 5) {
    g_fake = {x, y, x2, y2, millis(), (uint32_t)std::max(1, ms)};
    g_fake_active = true;
    reply("WLCOK");
    return true;
  }
#else
  (void)line;
  (void)reply;
#endif
  return false;
}

void update(const Snapshot& s) {
#if WLC_SCREEN_DEBUG
  static uint32_t last_summary = 0;
  if (millis() - last_summary >= 5000) {
    last_summary = millis();
    wlc::usb_cdc_log("ui: --- boot probe ---\n");
    {
      char hb[120];
      snprintf(hb, sizeof(hb), "ui: up %lus, last reset reason %d, free heap internal %u largest %u\n",
               (unsigned long)(millis() / 1000), (int)esp_reset_reason(),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      wlc::usb_cdc_log(hb);
    }
    wlc::usb_cdc_log(g_boot_summary.c_str());
  }
#endif
  if (!g_disp) return;
  g_last = s;
  char buf[240];

  // Status bar
  set_text(g_host_lbl, shown_name(s));
  if (!g_board->battery(g_bat)) g_bat = {};
  set_text(g_batt_lbl, battery_text(!has_pin_lock() || g_w >= 320));  // a narrow screen needs the room for "Lock"
  if (g_bat.percent >= 0 && g_bat.percent < 10 && !g_bat.charging && !g_low_warned) {
    g_low_warned = true;
    toast("Battery low. Charge soon.", ToastKind::Warn);
  }
  if (g_bat.percent >= 15) g_low_warned = false;
  sync_lock(s);
  lv_obj_set_style_text_color(g_batt_lbl, g_bat.percent >= 0 && g_bat.percent < 10 ? kBad
                                          : g_bat.percent >= 0 && g_bat.percent < 20 ? kWarn
                                                                             : kText, 0);

  // Home: pending change
  if (s.pending_confirm) {
    const unsigned m = s.confirm_remaining_sec / 60, sec = s.confirm_remaining_sec % 60;
    if (s.pending_mine) {
      snprintf(buf, sizeof(buf), "Check the change works. If you do nothing, the old setting returns in %u:%02u.", m, sec);
    } else {
      snprintf(buf, sizeof(buf), "A change from the app is waiting. Confirm it in WLAN Commander within %u:%02u. Doing nothing also undoes it.", m, sec);
    }
    set_text(g_confirm_text, buf);
    lv_bar_set_value(g_confirm_bar, (int32_t)std::min<uint32_t>(90, s.confirm_remaining_sec), LV_ANIM_OFF);
    show(g_keep_btn, s.pending_mine);
    snprintf(buf, sizeof(buf), LV_SYMBOL_WARNING " Change pending %u:%02u. Tap to keep or undo.", m, sec);
    set_text(g_pend_strip_lbl, buf);
  }
  show(g_confirm_box, s.pending_confirm);
  {
    const bool on_home = lv_tabview_get_tab_active(g_tabs) == kTabHome && lv_obj_has_flag(g_sub, LV_OBJ_FLAG_HIDDEN);
    show(g_pend_strip, s.pending_confirm && !on_home);
    if (s.pending_confirm) lv_obj_move_foreground(g_pend_strip);
    lv_obj_t* tab_bar = lv_tabview_get_tab_bar(g_tabs);
    lv_obj_t* home_btn = lv_obj_get_child(tab_bar, kTabHome);
    lv_obj_t* home_lbl = home_btn ? lv_obj_get_child(home_btn, 0) : nullptr;
    if (home_lbl) set_text(home_lbl, s.pending_confirm ? LV_SYMBOL_HOME "\nHome " LV_SYMBOL_WARNING : LV_SYMBOL_HOME "\nHome");
  }

  // Home: status
  if (s.provisioned) {
    set_text(g_home_state, LV_SYMBOL_OK " Ready");
    lv_obj_set_style_text_color(g_home_state, kGood, 0);
  } else {
    set_text(g_home_state, LV_SYMBOL_WARNING " Not set up");
    lv_obj_set_style_text_color(g_home_state, kWarn, 0);
  }
  show(g_home_setup_link, !s.provisioned);
  size_t online = 0;
  for (const auto& p : s.ports) online += p.online ? 1 : 0;
  snprintf(buf, sizeof(buf), "Ports online: %u of %u\nUSB: %s\nMode: %s\nSecurity: %s",
           (unsigned)online, (unsigned)s.ports.size(), usb_role_text(s.usb_role).c_str(),
           mode_text(s.deployment_mode).c_str(), s.security_tier == "gobag_rescue" ? "rescue" : "keys only");
  set_text(g_home_rows, buf);

  // Ports
  update_ports(s.ports);
  for (const auto& p : s.ports) {
    if (p.path != live_port()) continue;
    snprintf(buf, sizeof(buf), "%lu %u%c%u%s", (unsigned long)p.baud, p.data_bits, p.parity ? p.parity : 'N', p.stop_bits,
             p.online ? "" : ", not connected");
    live_set_title(buf);
  }

  // Conn (public information only)
  set_text(g_conn_ble, shown_name(s) + (s.ble_long_range ? "\nlong range" : ""));
  set_text(g_conn_usb, usb_role_text(s.usb_role) + (s.usb_ip.empty() ? "" : "\n" + s.usb_ip));
  if (s.deployment_mode == "hotspot") {
    set_text(g_conn_net, "Hotspot " + s.ap_ssid + (s.active_ip.empty() ? "" : "\n" + s.active_ip));
  } else if (s.deployment_mode == "lan_oob") {
    set_text(g_conn_net, s.sta_ssid + (s.active_ip.empty() ? "\nconnecting..." : "\n" + s.active_ip));
  } else {
    set_text(g_conn_net, "off");
  }
  if (s.provisioned) {
    snprintf(buf, sizeof(buf), "Port %u\nKey fingerprint\n%s", (unsigned)s.ssh_port, short_fp(s.ssh_fingerprint).c_str());
    set_text(g_conn_ssh, buf);
  } else {
    set_text(g_conn_ssh, "Off until set up");
  }
  show(g_conn_qr_note, !s.provisioned);
  set_button_inactive(g_conn_qr_btn, !s.provisioned);
  const bool have_ip = s.provisioned && !login_ip(s).empty();
  show(g_conn_ssh_qr_btn, have_ip);
  show(g_conn_web_qr_btn, have_ip && s.web_console_enabled);

  if (g_sub_refresh && !lv_obj_has_flag(g_sub, LV_OBJ_FLAG_HIDDEN)) g_sub_refresh();
}

}  // namespace ui
}  // namespace wlc

#endif  // WLC_HAS_UI
