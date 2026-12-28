/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ui.h"
#include "wlc_usb_s3.h"

#if WLC_HAS_UI

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include <Wire.h>
#include <driver/i2s_std.h>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

// Board pins: docs/es3c28p-hardware.md and docs/es3c35p-hardware.md.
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

#if defined(WLC_BOARD_ES3C35P)
// ---------------------------------------------------------------------------
// LCDWiki / Hosyond ES3C35P 3.5" board. Pins and the ST77922 init sequence
// come from Xiaozhi's open board file (main/boards/lcdwiki-es3c35p, MIT).
// Display: ST77922 over QSPI. Touch is built into the ST77922 (I2C 0x55,
// 16-bit registers). Audio: ES8311 + FM8002E like the 2.8" board.
// ---------------------------------------------------------------------------
constexpr int kScreenW = 320;
constexpr int kScreenH = 480;
constexpr int kBatteryAdcGpio = 8;
constexpr int kI2cSda = 38, kI2cScl = 39, kTouchRst = 48, kTouchInt = 47;
constexpr gpio_num_t kI2sMclk = GPIO_NUM_17, kI2sBclk = GPIO_NUM_18, kI2sWs = GPIO_NUM_21, kI2sDout = GPIO_NUM_15;
constexpr bool kNeedsX4Align = true;  // ST77922 needs 4-pixel aligned x windows
constexpr int kTouchAddr = 0x55;

// Same Sitronix QSPI protocol as the ST77916 (0x02 command frames, 0x32 color
// frames), with the ST77922 vendor init list.
struct Panel_ST77922 : public lgfx::Panel_ST77916 {
  Panel_ST77922() {
    _cfg.panel_width = _cfg.memory_width = 320;
    _cfg.panel_height = _cfg.memory_height = 480;
  }
  bool init(bool use_reset) override {
    if (!lgfx::Panel_Device::init(use_reset)) return false;
    static constexpr uint8_t D = CMD_INIT_DELAY;
    static const uint8_t list[] = {
        0x01, 0 + D, 120,  // software reset (no reset pin on this board)
        0xF1, 1, 0x00,
        0x60, 3, 0x00, 0x00, 0x00,
        0x65, 1, 0x80,
        0x79, 1, 0x06,
        0x7B, 3, 0x00, 0x08, 0x08,
        0x80, 11, 0x55, 0x62, 0x2F, 0x17, 0xF0, 0x52, 0x70, 0xD2, 0x52, 0x62, 0xEA,
        0x81, 4, 0x26, 0x52, 0x72, 0x27,
        0x84, 2, 0x92, 0x25,
        0x87, 6, 0x10, 0x10, 0x58, 0x00, 0x02, 0x3A,
        0x88, 15, 0x00, 0x00, 0x2C, 0x10, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x06,
        0x89, 3, 0x00, 0x00, 0x00,
        0x8A, 11, 0x13, 0x00, 0x2C, 0x00, 0x00, 0x2C, 0x10, 0x10, 0x00, 0x3E, 0x19,
        0x8B, 9, 0x15, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x97, 0x8E,
        0x8C, 13, 0x1D, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x50, 0x0F, 0x01, 0xC5, 0x12, 0x09,
        0x8D, 1, 0x0C,
        0x8E, 6, 0x33, 0x01, 0x0C, 0x13, 0x01, 0x01,
        0xB3, 2, 0x00, 0x30,
        0xF1, 1, 0x00,
        0x71, 1, 0xD0,
        0x66, 2, 0x02, 0x3F,
        0xBE, 3, 0x26, 0x00, 0x9D,
        0x70, 12, 0x01, 0xA0, 0x11, 0x40, 0xE0, 0x00, 0x11, 0x69, 0x11, 0x00, 0x00, 0x1A,
        0x90, 9, 0x04, 0x04, 0x55, 0x74, 0x00, 0x40, 0x43, 0x27, 0x27,
        0x91, 9, 0x04, 0x04, 0x55, 0x75, 0x00, 0x40, 0x42, 0x27, 0x27,
        0x92, 10, 0x04, 0x44, 0x55, 0xC0, 0x06, 0x00, 0x07, 0x05, 0x90, 0x27,
        0x93, 10, 0x04, 0x43, 0x11, 0x00, 0x00, 0x00, 0x00, 0x05, 0x90, 0x27,
        0x94, 6, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x95, 5, 0x96, 0x16, 0x00, 0x00, 0xFF,
        0x96, 12, 0x44, 0x53, 0x03, 0x12, 0x23, 0x24, 0x06, 0x05, 0x94, 0x27, 0x00, 0x44,
        0x97, 12, 0x44, 0x53, 0x47, 0x56, 0x20, 0x20, 0x02, 0x01, 0x94, 0x27, 0x00, 0x44,
        0xBA, 5, 0x55, 0x94, 0x2D, 0x94, 0x27,
        0x9A, 7, 0x40, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00,
        0x9B, 7, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00,
        0x9C, 13, 0x5C, 0x12, 0x00, 0x00, 0x10, 0x12, 0x00, 0x00, 0x10, 0x02, 0x00, 0x00, 0x00,
        0x9D, 8, 0x8A, 0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01,
        0x9E, 7, 0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01,
        0xB4, 12, 0x1D, 0x1C, 0x1E, 0x0B, 0x14, 0x02, 0x13, 0x09, 0x1E, 0x00, 0x1E, 0x10,
        0xB5, 12, 0x1D, 0x1C, 0x1E, 0x0A, 0x15, 0x03, 0x11, 0x08, 0x1E, 0x01, 0x1E, 0x12,
        0xB6, 7, 0x77, 0x77, 0x00, 0x0A, 0xFF, 0x0A, 0xFF,
        0x86, 14, 0xCD, 0x04, 0xB1, 0x02, 0x58, 0x12, 0x58, 0x0C, 0x13, 0x01, 0xA5, 0x00, 0xA5, 0xA5,
        0xB7, 16, 0x07, 0x0A, 0x0E, 0x06, 0x05, 0x03, 0x2B, 0x03, 0x03, 0x42, 0x07, 0x10, 0x10, 0x2E, 0x3F, 0x0D,
        0xB8, 16, 0x07, 0x0A, 0x0D, 0x05, 0x05, 0x02, 0x2B, 0x02, 0x03, 0x42, 0x06, 0x10, 0x0F, 0x2E, 0x3F, 0x0D,
        0xB9, 2, 0x23, 0x23,
        0xBF, 6, 0x10, 0x14, 0x14, 0x0B, 0x0B, 0x0B,
        0xF2, 1, 0x00,
        0x73, 5, 0x04, 0xDA, 0x12, 0x54, 0x47,
        0x77, 5, 0x6B, 0x5B, 0xFD, 0xC3, 0xC5,
        0x7A, 2, 0x15, 0x27,
        0x7B, 2, 0x04, 0x57,
        0x7E, 2, 0x01, 0x0E,
        0xBF, 1, 0x36,
        0xE3, 2, 0x40, 0x40,
        0xF0, 1, 0x00,
        0xD0, 1, 0x00,
        0x2A, 4, 0x00, 0x00, 0x01, 0x3F,
        0x2B, 4, 0x00, 0x00, 0x01, 0xDF,
        0x11, 0 + D, 120,
        0x29, 0,
        0x3A, 1, 0x01,  // pixel format as used by the vendor init (Xiaozhi)
        0x35, 1 + D, 0x01, 20,
        0xFF, 0xFF,
    };
    command_list(list);
    update_madctl();
    _write_depth = _read_depth = lgfx::rgb565_2Byte;
    _write_bits = _read_bits = 16;
    _invert = _cfg.invert;
    return true;
  }
  // Keep the vendor pixel-format value instead of the ST77916 default.
  lgfx::color_depth_t setColorDepth(lgfx::color_depth_t depth) override {
    _write_depth = _read_depth = lgfx::rgb565_2Byte;
    _write_bits = _read_bits = 16;
    (void)depth;
    return _write_depth;
  }
};

class Display : public lgfx::LGFX_Device {
  Panel_ST77922 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;

 public:
  Display() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = true;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = 12;
      cfg.pin_io0 = 11;
      cfg.pin_io1 = 13;
      cfg.pin_io2 = 14;
      cfg.pin_io3 = 9;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs = 10;
      cfg.pin_rst = -1;  // shared with chip EN
      cfg.pin_busy = -1;
      cfg.panel_width = cfg.memory_width = kScreenW;
      cfg.panel_height = cfg.memory_height = kScreenH;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits = 1;
      cfg.readable = false;
      cfg.invert = false;     // Xiaozhi: DISPLAY_INVERT_COLOR false
      cfg.rgb_order = false;  // Xiaozhi: BGR panel. Flip if red and blue swap.
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      panel_.config(cfg);
    }
    {
      auto cfg = light_.config();
      cfg.pin_bl = 41;
      cfg.invert = false;
      cfg.freq = 44100;
      cfg.pwm_channel = 7;
      light_.config(cfg);
      panel_.setLight(&light_);
    }
    setPanel(&panel_);
  }
};

Display g_lcd;
bool g_touch_ok = false;
uint8_t g_touch_points = 1;

bool touch_read_reg(uint16_t reg, uint8_t* data, size_t len) {
  const uint8_t w[2] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF)};
  return lgfx::i2c::transactionWriteRead(0, kTouchAddr, w, 2, data, len, 400000).has_value();
}

void board_touch_init() {
  lgfx::i2c::init(0, kI2cSda, kI2cScl);
  pinMode(kTouchRst, OUTPUT);
  digitalWrite(kTouchRst, LOW);
  delay(10);
  digitalWrite(kTouchRst, HIGH);
  delay(100);
  uint8_t pts = 0;
  if (touch_read_reg(0x0009, &pts, 1)) {
    g_touch_ok = true;
    if (pts >= 1 && pts <= 5) g_touch_points = pts;
  }
}

bool touch_present() { return g_touch_ok; }

bool touch_raw(int32_t& x, int32_t& y) {
  if (!g_touch_ok) return false;
  uint8_t info = 0;
  if (!touch_read_reg(0x0010, &info, 1) || !(info & 0x08)) return false;
  uint8_t buf[7 * 5];
  // The controller wants all points read at once to clear its buffer.
  if (!touch_read_reg(0x0014, buf, 7 * g_touch_points)) return false;
  for (int i = 0; i < g_touch_points; i++) {
    if (buf[i * 7] & 0x80) {
      x = ((buf[i * 7] & 0x3F) << 8) | buf[i * 7 + 1];
      y = ((buf[i * 7 + 2] & 0x3F) << 8) | buf[i * 7 + 3];
      return true;
    }
  }
  return false;
}

#else
// ---------------------------------------------------------------------------
// LCDWiki / Hosyond ES3C28P 2.8" board (docs/es3c28p-hardware.md).
// ---------------------------------------------------------------------------
constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kBatteryAdcGpio = 9;  // battery voltage input
constexpr int kI2cSda = 16, kI2cScl = 15, kTouchRst = 18, kTouchInt = 17;
constexpr gpio_num_t kI2sMclk = GPIO_NUM_4, kI2sBclk = GPIO_NUM_5, kI2sWs = GPIO_NUM_7, kI2sDout = GPIO_NUM_8;
constexpr bool kNeedsX4Align = false;

class Display : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;
  lgfx::Touch_FT5x06 touch_;  // FT6336G is register compatible

 public:
  Display() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI3_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = 12;
      cfg.pin_mosi = 11;
      cfg.pin_miso = 13;
      cfg.pin_dc = 46;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs = 10;
      cfg.pin_rst = -1;  // shared with chip EN
      cfg.pin_busy = -1;
      cfg.panel_width = kScreenW;
      cfg.panel_height = kScreenH;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.readable = false;
      cfg.invert = true;  // [unverified] IPS ILI9341 panels usually need this
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      panel_.config(cfg);
    }
    {
      auto cfg = light_.config();
      cfg.pin_bl = 45;
      cfg.invert = false;
      cfg.freq = 44100;
      cfg.pwm_channel = 7;
      light_.config(cfg);
      panel_.setLight(&light_);
    }
    {
      auto cfg = touch_.config();
      cfg.x_min = 0;
      cfg.x_max = kScreenW - 1;
      cfg.y_min = 0;
      cfg.y_max = kScreenH - 1;
      cfg.pin_int = 17;
      cfg.pin_rst = 18;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.i2c_port = 0;
      cfg.i2c_addr = 0x38;
      cfg.pin_sda = 16;
      cfg.pin_scl = 15;
      cfg.freq = 400000;
      touch_.config(cfg);
      panel_.setTouch(&touch_);
    }
    setPanel(&panel_);
  }
};

Display g_lcd;

void board_touch_init() {}
bool touch_present() { return g_lcd.touch() != nullptr; }
bool touch_raw(int32_t& x, int32_t& y) { return g_lcd.getTouchRaw(&x, &y); }

#endif  // board

// Full-screen canvas for the calibration screens, pushed in one aligned block
// (needed on the ST77922, harmless on the ILI9341).
LGFX_Sprite g_cv(&g_lcd);

void x4_rounder_cb(lv_event_t* e) {
  lv_area_t* a = static_cast<lv_area_t*>(lv_event_get_param(e));
  a->x1 = (a->x1 >> 2) << 2;
  a->x2 = ((a->x2 >> 2) << 2) + 3;
}
lv_display_t* g_disp = nullptr;
lv_obj_t* g_tabs = nullptr;

constexpr size_t kBufLines = 40;
alignas(4) uint8_t* g_buf1 = nullptr;
alignas(4) uint8_t* g_buf2 = nullptr;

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
const lv_color_t kOff = lv_color_hex(0x707070);
const lv_color_t kBorder = lv_color_hex(0x3A3D42);

constexpr int kTabHome = 0;
constexpr int kTabSetup = 3;
constexpr uint32_t kFindMs = 10000;
constexpr uint32_t kDimAfterMs = 30000;
constexpr uint32_t kOffAfterMs = 120000;
constexpr uint8_t kBrightOn = 255;
constexpr uint8_t kBrightDim = 40;
constexpr uint32_t kQrGraceMs = 1000;
constexpr uint32_t kQrAutoCloseMs = 60000;
const char* kSetupUrl = "https://wlancommander.com/sensors/esp32-s3/flash/";

wlc::ui::Actions g_actions;
wlc::ui::Snapshot g_last;

// Status bar
lv_obj_t* g_host_lbl = nullptr;
lv_obj_t* g_batt_lbl = nullptr;
// Home
lv_obj_t* g_confirm_banner = nullptr;
lv_obj_t* g_home_state = nullptr;
lv_obj_t* g_home_setup_link = nullptr;
lv_obj_t* g_home_rows = nullptr;
lv_obj_t* g_find_btn = nullptr;
lv_obj_t* g_find_btn_lbl = nullptr;
lv_obj_t* g_find_status = nullptr;
uint32_t g_find_until_ms = 0;
uint32_t g_find_done_ms = 0;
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
lv_obj_t* g_conn_ssh = nullptr;
lv_obj_t* g_conn_qr_note = nullptr;
lv_obj_t* g_conn_qr_btn = nullptr;
// Setup
lv_obj_t* g_setup_text = nullptr;
lv_obj_t* g_setup_serial = nullptr;
lv_obj_t* g_setup_qr_note = nullptr;
lv_obj_t* g_setup_qr_btn = nullptr;
lv_obj_t* g_setup_link_btn = nullptr;
// QR overlay
lv_obj_t* g_qr_overlay = nullptr;
lv_obj_t* g_qr = nullptr;
lv_obj_t* g_qr_title = nullptr;
lv_obj_t* g_qr_caption = nullptr;
lv_obj_t* g_qr_countdown = nullptr;
uint32_t g_qr_opened_ms = 0;
bool g_qr_open = false;

// Screen power
enum class ScreenState { On, Dim, Off };
ScreenState g_screen = ScreenState::On;
uint32_t g_last_activity_ms = 0;
bool g_swallow_touch = false;  // first touch on a dim or dark screen only wakes it

void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  const int32_t w = area->x2 - area->x1 + 1;
  const int32_t h = area->y2 - area->y1 + 1;
  g_lcd.startWrite();
  g_lcd.setAddrWindow(area->x1, area->y1, w, h);
  // LVGL 9 RGB565 is native 16-bit on this CPU, so use rgb565_t (not swap565_t).
  g_lcd.writePixels(reinterpret_cast<lgfx::rgb565_t*>(px_map), w * h);
  g_lcd.endWrite();
  lv_display_flush_ready(disp);
}

void set_screen(ScreenState st) {
  if (st == g_screen) return;
  g_screen = st;
  g_lcd.setBrightness(st == ScreenState::On ? kBrightOn : st == ScreenState::Dim ? kBrightDim : 0);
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
  x = std::max<int32_t>(0, std::min<int32_t>(kScreenW - 1, x));
  y = std::max<int32_t>(0, std::min<int32_t>(kScreenH - 1, y));
}

void cal_draw_target(int x, int y, int step, int total, const char* msg) {
  g_cv.fillScreen(TFT_BLACK);
  g_cv.setTextColor(TFT_WHITE, TFT_BLACK);
  g_cv.setTextDatum(textdatum_t::middle_center);
  g_cv.setTextSize(2);
  g_cv.drawString("Touch setup", kScreenW / 2, kScreenH / 2 - 30);
  g_cv.setTextSize(1);
  g_cv.drawString(msg, kScreenW / 2, kScreenH / 2);
  char buf[24];
  snprintf(buf, sizeof(buf), "Point %d of %d", step, total);
  g_cv.drawString(buf, kScreenW / 2, kScreenH / 2 + 20);
  g_cv.drawFastHLine(x - 14, y, 29, TFT_YELLOW);
  g_cv.drawFastVLine(x, y - 14, 29, TFT_YELLOW);
  g_cv.drawCircle(x, y, 8, TFT_YELLOW);
  g_cv.pushSprite(0, 0);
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
    if (touch_raw(x, y)) clear_since = millis();
    if (millis() - t0 > timeout_ms) return 0;
    delay(10);
  }

  // 2. Wait for a steady press: 3 readings in a row.
  int hits = 0;
  while (hits < 3) {
    hits = touch_raw(x, y) ? hits + 1 : 0;
    if (millis() - t0 > timeout_ms) return 0;
    delay(10);
  }

  // 3. Collect until the finger has really lifted (120 ms of no contact).
  int64_t sx = 0, sy = 0;
  int n = 0;
  const uint32_t t1 = millis();
  uint32_t last_contact = millis();
  while (millis() - last_contact < 120) {
    if (touch_raw(x, y)) {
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
  g_cv.fillCircle(x, y, 10, TFT_GREEN);
  g_cv.pushSprite(0, 0);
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

// Blocking. Draws straight to the panel, outside LVGL. Returns true if a new
// calibration was saved.
bool run_touch_calibration() {
  const int32_t tx[4] = {30, kScreenW - 30, 30, kScreenW - 30};
  const int32_t ty[4] = {30, 30, kScreenH - 30, kScreenH - 30};
  const uint8_t prev_bright = g_lcd.getBrightness();
  g_lcd.setBrightness(255);
  g_cv.setColorDepth(16);
  g_cv.setPsram(true);
  if (!g_cv.createSprite(kScreenW, kScreenH)) {
    ui_log(true, "ui: calibration canvas alloc failed\n");
    return false;
  }
  bool saved = false;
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
    g_cal = c;
    cal_save(c);
    saved = true;
  }
  g_cv.fillScreen(TFT_BLACK);
  g_cv.setTextColor(TFT_WHITE, TFT_BLACK);
  g_cv.setTextDatum(textdatum_t::middle_center);
  g_cv.setTextSize(2);
  g_cv.drawString(saved ? "Touch saved" : "Touch not changed", kScreenW / 2, kScreenH / 2);
  if (!saved) {
    g_cv.setTextSize(1);
    g_cv.drawString(timed_out ? "No tap for 30 s" : "Taps did not line up", kScreenW / 2, kScreenH / 2 + 26);
  }
  g_cv.pushSprite(0, 0);
  delay(saved ? 800 : 2000);
  g_cv.deleteSprite();
  g_lcd.setBrightness(prev_bright ? prev_bright : 255);
  return saved;
}

void touch_cb(lv_indev_t*, lv_indev_data_t* data) {
  int32_t rx = 0, ry = 0, x = 0, y = 0;
  const bool pressed = touch_raw(rx, ry);
  if (pressed) cal_map(rx, ry, x, y);
  // Holding anywhere for 8 s starts calibration, even if taps land in the
  // wrong place.
  if (pressed) {
    if (!g_hold_start_ms) g_hold_start_ms = millis();
    if (millis() - g_hold_start_ms >= kHoldToCalibrateMs) {
      g_cal_requested = true;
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

lv_obj_t* make_button(lv_obj_t* parent, const char* text, lv_event_cb_t cb, lv_obj_t** label_out = nullptr) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_size(b, lv_pct(100), 52);
  lv_obj_set_style_bg_color(b, kAccent, 0);
  lv_obj_set_style_bg_color(b, kPressed, LV_STATE_PRESSED);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(l, kBg, 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  if (label_out) *label_out = l;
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

void style_page(lv_obj_t* page) {
  lv_obj_set_style_bg_color(page, kBg, 0);
  lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(page, 10, 0);
  lv_obj_set_style_pad_row(page, 8, 0);
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
  // Always show a thin scrollbar so content below the fold is discoverable.
  lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_style_width(page, 3, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(page, kMuted, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(page, LV_OPA_COVER, LV_PART_SCROLLBAR);
}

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

std::string pairing_payload(const wlc::ui::Snapshot& s) {
  return std::string("{\"v\":1,\"serial\":\"") + json_escape(s.serial) +
         "\",\"hostname\":\"" + json_escape(s.hostname) +
         "\",\"ssh_fingerprint\":\"" + json_escape(s.ssh_fingerprint) +
         "\",\"deployment_mode\":\"" + json_escape(s.deployment_mode) + "\"}";
}

void open_qr(const std::string& payload, const std::string& title, const std::string& caption) {
  if (!g_qr_overlay) return;
  lv_qrcode_update(g_qr, payload.data(), payload.size());
  set_text(g_qr_title, title);
  set_text(g_qr_caption, caption);
  set_text(g_qr_countdown, "Tap to close");
  g_qr_opened_ms = millis();
  g_qr_open = true;
  show(g_qr_overlay, true);
}

void close_qr() {
  g_qr_open = false;
  show(g_qr_overlay, false);
}

void on_qr_tap(lv_event_t*) {
  // Grace period so a bump while aiming the phone does not close it.
  if (millis() - g_qr_opened_ms < kQrGraceMs) return;
  close_qr();
}

void on_pairing_qr(lv_event_t*) {
  if (!g_last.provisioned) {
    lv_tabview_set_active(g_tabs, kTabSetup, LV_ANIM_OFF);
    return;
  }
  open_qr(pairing_payload(g_last), "Scan in WLAN Commander", g_last.hostname);
}

void on_setup_link(lv_event_t*) {
  open_qr(kSetupUrl, "Open on a computer", "Setup page for Chrome or Edge.\nUse only the Provision step.");
}

void on_go_setup(lv_event_t*) { lv_tabview_set_active(g_tabs, kTabSetup, LV_ANIM_OFF); }

void on_find(lv_event_t*) {
  if (g_find_until_ms && millis() < g_find_until_ms) {
    // Running: this press is Stop.
    if (g_actions.stop_identify) g_actions.stop_identify();
    g_find_until_ms = 0;
    g_find_done_ms = 0;
    return;
  }
  if (g_actions.identify) g_actions.identify(kFindMs);
  g_find_until_ms = millis() + kFindMs;
  g_find_done_ms = 0;
}

void refresh_find_ui() {
  const uint32_t now = millis();
  if (g_find_until_ms && now < g_find_until_ms) {
    char buf[40];
    snprintf(buf, sizeof(buf), "Blinking... %lu s", (unsigned long)((g_find_until_ms - now + 999) / 1000));
    set_text(g_find_status, buf);
    set_text(g_find_btn_lbl, "Stop");
    lv_obj_set_style_bg_color(g_find_btn, kWarn, 0);
    show(g_find_status, true);
    return;
  }
  if (g_find_until_ms) {  // just finished
    g_find_until_ms = 0;
    g_find_done_ms = now;
  }
  set_text(g_find_btn_lbl, "Find this device");
  lv_obj_set_style_bg_color(g_find_btn, kAccent, 0);
  if (g_find_done_ms && now - g_find_done_ms < 3000) {
    set_text(g_find_status, LV_SYMBOL_OK " Done");
    show(g_find_status, true);
  } else {
    g_find_done_ms = 0;
    show(g_find_status, false);
  }
}

void on_calibrate(lv_event_t*) { g_cal_requested = true; }

void build_qr_overlay() {
  g_qr_overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_qr_overlay, kScreenW, kScreenH);
  lv_obj_set_pos(g_qr_overlay, 0, 0);
  lv_obj_set_style_radius(g_qr_overlay, 0, 0);
  lv_obj_set_style_border_width(g_qr_overlay, 0, 0);
  lv_obj_set_style_pad_all(g_qr_overlay, 0, 0);
  lv_obj_set_style_bg_color(g_qr_overlay, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(g_qr_overlay, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_qr_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_qr_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_qr_overlay, on_qr_tap, LV_EVENT_CLICKED, nullptr);

  // Leaves a 20 px quiet zone each side of the code.
  g_qr = lv_qrcode_create(g_qr_overlay);
  lv_qrcode_set_size(g_qr, kScreenW - 40);
  lv_qrcode_set_dark_color(g_qr, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(g_qr, lv_color_hex(0xFFFFFF));
  lv_obj_align(g_qr, LV_ALIGN_TOP_MID, 0, 20);
  lv_obj_remove_flag(g_qr, LV_OBJ_FLAG_CLICKABLE);  // taps fall through to close

  auto mk = [](const lv_font_t* f) {
    lv_obj_t* l = lv_label_create(g_qr_overlay);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, kScreenW - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, "");
    return l;
  };
  g_qr_title = mk(&lv_font_montserrat_20);
  lv_obj_align(g_qr_title, LV_ALIGN_TOP_MID, 0, kScreenW - 10);
  g_qr_caption = mk(&lv_font_montserrat_16);
  lv_obj_align(g_qr_caption, LV_ALIGN_TOP_MID, 0, kScreenW + 16);
  g_qr_countdown = mk(&lv_font_montserrat_16);
  lv_obj_set_style_text_color(g_qr_countdown, lv_color_hex(0x505050), 0);
  lv_obj_align(g_qr_countdown, LV_ALIGN_BOTTOM_MID, 0, -6);

  show(g_qr_overlay, false);
}

lv_obj_t* make_port_card(lv_obj_t* parent, PortCard& pc) {
  pc.card = lv_obj_create(parent);
  lv_obj_set_width(pc.card, lv_pct(100));
  lv_obj_set_height(pc.card, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(pc.card, kPanel, 0);
  lv_obj_set_style_border_color(pc.card, kBorder, 0);
  lv_obj_set_style_border_width(pc.card, 1, 0);
  lv_obj_set_style_radius(pc.card, 6, 0);
  lv_obj_set_style_pad_all(pc.card, 8, 0);
  lv_obj_set_style_pad_row(pc.card, 2, 0);
  lv_obj_set_flex_flow(pc.card, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(pc.card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* row = lv_obj_create(pc.card);
  lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_set_style_pad_column(row, 8, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

  pc.dot = lv_obj_create(row);
  lv_obj_set_size(pc.dot, 12, 12);
  lv_obj_set_style_radius(pc.dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(pc.dot, 0, 0);

  pc.name = lv_label_create(row);
  lv_obj_set_style_text_font(pc.name, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(pc.name, kText, 0);
  lv_obj_set_flex_grow(pc.name, 1);

  pc.state = lv_label_create(row);
  lv_obj_set_style_text_font(pc.state, &lv_font_montserrat_16, 0);

  pc.baud = make_label(pc.card, &lv_font_montserrat_16, kText, "");
  pc.counters = make_label(pc.card, &lv_font_montserrat_16, kMuted, "");
  return pc.card;
}

void build_ui() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, kBg, 0);
  lv_obj_set_style_text_color(scr, kText, 0);
  lv_obj_set_style_text_font(scr, &lv_font_montserrat_20, 0);

  // Status bar (32 px)
  lv_obj_t* bar = lv_obj_create(scr);
  lv_obj_set_size(bar, kScreenW, 32);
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
  lv_obj_set_width(g_host_lbl, 150);
  lv_label_set_long_mode(g_host_lbl, LV_LABEL_LONG_DOT);  // never push the battery off
  lv_label_set_text(g_host_lbl, "");
  lv_obj_align(g_host_lbl, LV_ALIGN_LEFT_MID, 0, 0);
  g_batt_lbl = lv_label_create(bar);
  lv_obj_set_style_text_font(g_batt_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_batt_lbl, kText, 0);
  lv_label_set_text(g_batt_lbl, "");
  lv_obj_align(g_batt_lbl, LV_ALIGN_RIGHT_MID, 0, 0);

  // Tabs with a 56 px bottom bar, icon above label
  g_tabs = lv_tabview_create(scr);
  lv_obj_set_size(g_tabs, kScreenW, kScreenH - 32);
  lv_obj_set_pos(g_tabs, 0, 32);
  lv_tabview_set_tab_bar_position(g_tabs, LV_DIR_BOTTOM);
  lv_tabview_set_tab_bar_size(g_tabs, 56);
  lv_obj_set_style_bg_color(g_tabs, kBg, 0);

  lv_obj_t* home = lv_tabview_add_tab(g_tabs, LV_SYMBOL_HOME "\nHome");
  lv_obj_t* ports = lv_tabview_add_tab(g_tabs, LV_SYMBOL_LIST "\nPorts");
  lv_obj_t* conn = lv_tabview_add_tab(g_tabs, LV_SYMBOL_BLUETOOTH "\nConn");
  lv_obj_t* setup = lv_tabview_add_tab(g_tabs, LV_SYMBOL_SETTINGS "\nSetup");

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
  g_confirm_banner = make_label(home, &lv_font_montserrat_20, kWarn, "");
  lv_obj_set_style_border_color(g_confirm_banner, kWarn, 0);
  lv_obj_set_style_border_width(g_confirm_banner, 2, 0);
  lv_obj_set_style_radius(g_confirm_banner, 6, 0);
  lv_obj_set_style_pad_all(g_confirm_banner, 6, 0);
  show(g_confirm_banner, false);
  g_home_state = make_label(home, &lv_font_montserrat_28, kWarn, "Starting");
  g_home_setup_link = make_link(home, "Tap Setup for steps", on_go_setup);
  show(g_home_setup_link, false);
  g_home_rows = make_label(home, &lv_font_montserrat_20, kText, "");
  g_find_btn = make_button(home, "Find this device", on_find, &g_find_btn_lbl);
  g_find_status = make_label(home, &lv_font_montserrat_16, kText, "");
  show(g_find_status, false);

  // Ports
  style_page(ports);
  g_ports_page = ports;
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
  make_heading(conn, "SSH");
  g_conn_ssh = make_label(conn, &lv_font_montserrat_20, kText, "");
  g_conn_qr_note = make_label(conn, &lv_font_montserrat_16, kWarn, "Set up first. See the Setup tab.");
  g_conn_qr_btn = make_button(conn, "Show pairing QR", on_pairing_qr);

  // Setup
  style_page(setup);
  g_setup_text = make_label(setup, &lv_font_montserrat_20, kText, "");
  g_setup_serial = make_label(setup, &lv_font_montserrat_16, kMuted, "");
  g_setup_link_btn = make_button(setup, "Show setup link", on_setup_link);
  g_setup_qr_note = make_label(setup, &lv_font_montserrat_16, kWarn, "Finish the steps above first.");
  g_setup_qr_btn = make_button(setup, "Show pairing QR", on_pairing_qr);
  make_button(setup, "Calibrate touch", on_calibrate);
  make_label(setup, &lv_font_montserrat_16, kMuted,
             "If taps land in the wrong place, hold a finger anywhere on the screen for 8 seconds.");

  build_qr_overlay();
}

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

void update_ports(const std::vector<wlc::ui::PortRow>& ports) {
  show(g_ports_empty, ports.empty());
  if (g_port_cards.size() != ports.size()) {
    for (auto& pc : g_port_cards) lv_obj_delete(pc.card);
    g_port_cards.clear();
    for (size_t i = 0; i < ports.size(); i++) {
      PortCard pc{};
      make_port_card(g_ports_page, pc);
      g_port_cards.push_back(pc);
    }
  }
  char buf[64];
  for (size_t i = 0; i < ports.size(); i++) {
    const auto& p = ports[i];
    auto& pc = g_port_cards[i];
    std::string name = p.path.rfind("/dev/", 0) == 0 ? p.path.substr(5) : p.path;
    set_text(pc.name, name);
    set_text(pc.state, p.online ? "ONLINE" : "OFFLINE");
    lv_obj_set_style_text_color(pc.state, p.online ? kGood : kMuted, 0);
    lv_obj_set_style_bg_color(pc.dot, p.online ? kGood : kOff, 0);
    snprintf(buf, sizeof(buf), "%lu baud", (unsigned long)p.baud);
    set_text(pc.baud, buf);
    if (p.online) {
      set_text(pc.counters, "Rx " + fmt_bytes(p.rx_bytes) + "   Tx " + fmt_bytes(p.tx_bytes));
    } else {
      set_text(pc.counters, "Rx --   Tx --");
    }
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Find tone: ESP32-S3 I2S -> ES8311 codec (I2C 0x18 on the touch bus) ->
// FM8002E speaker amp (enable on GPIO1, low = on). Pins from the LCDWiki
// ES3C28P page; register values follow Espressif's ES8311 driver for
// 16 kHz with MCLK = 256 x fs. Not yet verified on the board.
// ---------------------------------------------------------------------------
namespace {

constexpr int kAmpEnGpio = 1;
constexpr int kCodecAddr = 0x18;
constexpr uint32_t kSampleRate = 16000;

i2s_chan_handle_t g_i2s_tx = nullptr;
bool g_audio_ok = false;
volatile bool g_tone_busy = false;
volatile bool g_tone_abort = false;

bool codec_write(uint8_t reg, uint8_t val) {
  // Use LovyanGFX's I2C on port 0 (already set up for touch) instead of
  // Wire, so the two drivers do not fight over the same bus.
  return lgfx::i2c::writeRegister8(0, kCodecAddr, reg, val, 0, 100000).has_value();
}

bool codec_init() {
  static const uint8_t seq[][2] = {
      {0x00, 0x1F}, {0x00, 0x00}, {0x00, 0x80},  // reset, then power on as I2S slave
      {0x01, 0x3F},                              // all clocks on, MCLK from pin
      {0x02, 0x00},                              // pre-divide 1, multiply 1 (256 fs)
      {0x03, 0x10}, {0x04, 0x10},                // ADC / DAC oversampling
      {0x05, 0x00},                              // ADC / DAC clock divide 1
      {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},  // BCLK / LRCK dividers
      {0x09, 0x0C}, {0x0A, 0x0C},                // serial in / out: I2S, 16 bit
      {0x0B, 0x00}, {0x0C, 0x00},
      {0x0D, 0x01}, {0x0E, 0x02},                // analog power up
      {0x12, 0x00}, {0x13, 0x10},                // DAC on, output driver on
      {0x1C, 0x6A}, {0x37, 0x08},                // bypass DAC equalizer
      {0x31, 0x00},                              // DAC unmuted
      {0x32, 0xB4},                              // DAC volume (0xBF = 0 dB)
  };
  for (const auto& r : seq) {
    if (!codec_write(r[0], r[1])) return false;
    if (r[0] == 0x00) delay(5);
  }
  return true;
}

bool i2s_init() {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  if (i2s_new_channel(&chan_cfg, &g_i2s_tx, nullptr) != ESP_OK) return false;

  i2s_std_config_t cfg{};
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRate);
  cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = kI2sMclk;
  cfg.gpio_cfg.bclk = kI2sBclk;
  cfg.gpio_cfg.ws = kI2sWs;
  cfg.gpio_cfg.dout = kI2sDout;
  cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(g_i2s_tx, &cfg) != ESP_OK) return false;
  return i2s_channel_enable(g_i2s_tx) == ESP_OK;
}

void play_tone(uint32_t freq_hz, uint32_t ms, int16_t amp) {
  static int16_t buf[256 * 2];  // stereo frames
  const uint32_t total = kSampleRate * ms / 1000;
  uint32_t done = 0;
  float phase = 0.0f;
  const float step = 2.0f * 3.14159265f * freq_hz / kSampleRate;
  while (done < total && !g_tone_abort) {
    const uint32_t n = std::min<uint32_t>(256, total - done);
    for (uint32_t i = 0; i < n; i++) {
      // short fade in and out to avoid clicks
      const uint32_t pos = done + i;
      float env = 1.0f;
      const uint32_t fade = kSampleRate / 200;  // 5 ms
      if (pos < fade) env = (float)pos / fade;
      if (total - pos < fade) env = (float)(total - pos) / fade;
      const int16_t v = (int16_t)(amp * env * sinf(phase));
      buf[i * 2] = v;
      buf[i * 2 + 1] = v;
      phase += step;
      if (phase > 2.0f * 3.14159265f) phase -= 2.0f * 3.14159265f;
    }
    size_t written = 0;
    i2s_channel_write(g_i2s_tx, buf, n * 2 * sizeof(int16_t), &written, pdMS_TO_TICKS(200));
    done += n;
  }
}

void tone_task(void*) {
  digitalWrite(kAmpEnGpio, LOW);  // amp on
  delay(20);
  // Three rising chirps, twice: about 2.5 s of sound in total.
  for (int round = 0; round < 2 && !g_tone_abort; round++) {
    play_tone(1500, 150, 9000);
    play_tone(2000, 150, 9000);
    play_tone(2600, 220, 9000);
    play_tone(1, 600, 0);  // silence
  }
  digitalWrite(kAmpEnGpio, HIGH);  // amp off (no idle hiss)
  g_tone_busy = false;
  vTaskDelete(nullptr);
}

void audio_init() {
  pinMode(kAmpEnGpio, OUTPUT);
  digitalWrite(kAmpEnGpio, HIGH);  // keep the amp off until needed
  if (!i2s_init()) {  // codec needs MCLK running before it is configured
    ui_log(true, "ui: audio i2s init failed\n");
    return;
  }
  if (!codec_init()) {
    ui_log(true, "ui: audio codec ES8311 not answering at 0x18\n");
    return;
  }
  g_audio_ok = true;
  ui_log(true, "ui: audio ready\n");
}

}  // namespace

namespace wlc {
namespace ui {

// Debug aid: release the touch controller from reset and list I2C devices on
// the touch bus. FT6336G should answer at 0x38.
static void touch_i2c_probe() {
  pinMode(kTouchRst, OUTPUT);
  digitalWrite(kTouchRst, LOW);
  delay(10);
  digitalWrite(kTouchRst, HIGH);
  delay(100);
  pinMode(kTouchInt, INPUT_PULLUP);
  Wire.begin(kI2cSda, kI2cScl, 100000);
  int found = 0;
  for (uint8_t a = 0x08; a < 0x78; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      ui_log(true, "ui: i2c device at 0x%02X\n", a);
      found++;
    }
  }
  if (!found) ui_log(true, "ui: i2c scan found no devices on the touch bus\n");
  Wire.end();
}

void begin(const Actions& actions) {
  g_actions = actions;
  touch_i2c_probe();
  g_lcd.init();
  board_touch_init();
  ui_log(true, "ui: touch %s\n", touch_present() ? "ready" : "missing");
  audio_init();
  g_lcd.setRotation(0);  // portrait
  g_lcd.setBrightness(kBrightOn);
  cal_load();
  if (!g_cal.valid && touch_present()) {
    run_touch_calibration();  // first boot
  }

  lv_init();
  lv_tick_set_cb(tick_cb);

  const size_t buf_bytes = kScreenW * kBufLines * sizeof(uint16_t);
  g_buf1 = static_cast<uint8_t*>(heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  g_buf2 = static_cast<uint8_t*>(heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (!g_buf1 || !g_buf2) {
    ui_log(true, "ui: display buffer alloc failed\n");
    return;
  }

  g_disp = lv_display_create(kScreenW, kScreenH);
  lv_display_set_color_format(g_disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_disp, g_buf1, g_buf2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_disp, flush_cb);
  if (kNeedsX4Align) lv_display_add_event_cb(g_disp, x4_rounder_cb, LV_EVENT_INVALIDATE_AREA, nullptr);

  // Dark default theme first, then our own high-contrast styles on top.
  lv_theme_t* th = lv_theme_default_init(g_disp, kAccent, kGood, true, &lv_font_montserrat_20);
  lv_display_set_theme(g_disp, th);

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);

  build_ui();
  g_last_activity_ms = millis();
}

void poll() {
  if (!g_disp) return;
  if (g_cal_requested) {
    g_cal_requested = false;
    close_qr();
    run_touch_calibration();
    set_screen(ScreenState::On);
    g_lcd.setBrightness(kBrightOn);
    g_swallow_touch = true;  // the last calibration tap must not press a button
    g_last_activity_ms = millis();
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
  }
  const uint32_t now = millis();

  // Stay awake while something needs the user's eyes.
  const bool busy = g_qr_open || g_last.pending_confirm || (g_find_until_ms && now < g_find_until_ms);
  if (busy) g_last_activity_ms = now;
  const uint32_t idle = now - g_last_activity_ms;
  if (idle >= kOffAfterMs) {
    set_screen(ScreenState::Off);
  } else if (idle >= kDimAfterMs) {
    set_screen(ScreenState::Dim);
  } else if (g_screen != ScreenState::On && !g_swallow_touch) {
    set_screen(ScreenState::On);
  }

  static uint32_t last_sec = 0;
  if (now - last_sec >= 250) {
    last_sec = now;
    refresh_find_ui();
    if (g_qr_open) {
      const uint32_t open_ms = now - g_qr_opened_ms;
      if (open_ms >= kQrAutoCloseMs) {
        close_qr();
      } else {
        char buf[48];
        snprintf(buf, sizeof(buf), "Tap to close. Closing in %lu s",
                 (unsigned long)((kQrAutoCloseMs - open_ms + 999) / 1000));
        set_text(g_qr_countdown, buf);
      }
    }
  }
  lv_timer_handler();
}

void find_tone() {
  if (!g_audio_ok || g_tone_busy) return;
  g_tone_busy = true;
  g_tone_abort = false;
  if (xTaskCreate(tone_task, "wlc_tone", 4096, nullptr, 3, nullptr) != pdPASS) {
    g_tone_busy = false;
  }
}

void find_tone_stop() { g_tone_abort = true; }

void update(const Snapshot& s) {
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
  if (!g_disp) return;
  g_last = s;
  char buf[192];

  // Status bar
  set_text(g_host_lbl, s.hostname.empty() ? "wlc-console" : s.hostname);
  // [unverified] assumes a 1:2 divider on the battery sense line; check the
  // schematic before showing a percentage.
  const uint32_t mv = analogReadMilliVolts(kBatteryAdcGpio) * 2;
  snprintf(buf, sizeof(buf), "%lu.%02lu V", (unsigned long)(mv / 1000), (unsigned long)((mv % 1000) / 10));
  set_text(g_batt_lbl, buf);

  // Home
  if (s.pending_confirm) {
    snprintf(buf, sizeof(buf), "Config change pending. Confirm in WLAN Commander within %lu:%02lu or it rolls back.",
             (unsigned long)(s.confirm_remaining_sec / 60), (unsigned long)(s.confirm_remaining_sec % 60));
    set_text(g_confirm_banner, buf);
  }
  show(g_confirm_banner, s.pending_confirm);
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
  snprintf(buf, sizeof(buf), "Ports online: %u of %u\nUSB: %s\nSecurity: %s",
           (unsigned)online, (unsigned)s.ports.size(), usb_role_text(s.usb_role).c_str(),
           s.security_tier == "gobag_rescue" ? "rescue" : "keys only");
  set_text(g_home_rows, buf);

  // Ports
  update_ports(s.ports);

  // Conn (public information only)
  set_text(g_conn_ble, s.hostname.empty() ? "off" : s.hostname);
  set_text(g_conn_usb, usb_role_text(s.usb_role) + (s.usb_ip.empty() ? "" : "\n" + s.usb_ip));
  if (s.provisioned) {
    set_text(g_conn_ssh, "Port 22\nKey fingerprint\n" + short_fp(s.ssh_fingerprint));
  } else {
    set_text(g_conn_ssh, "Off until set up");
  }
  show(g_conn_qr_note, !s.provisioned);
  set_button_inactive(g_conn_qr_btn, !s.provisioned);

  // Setup
  if (s.provisioned) {
    set_text(g_setup_text, LV_SYMBOL_OK " Set up.\n\nTo add it to the app, tap Show pairing QR and scan it.");
  } else {
    set_text(g_setup_text,
             "Not set up yet.\n\n"
             "1. Plug USB-C into a computer.\n"
             "2. Open the setup page in Chrome or Edge. Tap Show setup link to scan it.\n"
             "3. Run only Provision. Add your SSH key.\n"
             "4. Come back. Tap Show pairing QR.");
  }
  set_text(g_setup_serial, "Serial " + s.serial);
  show(g_setup_link_btn, !s.provisioned);
  show(g_setup_qr_note, !s.provisioned);
  set_button_inactive(g_setup_qr_btn, !s.provisioned);
}

}  // namespace ui
}  // namespace wlc

#endif  // WLC_HAS_UI
