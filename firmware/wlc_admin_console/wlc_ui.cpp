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
#include <cstring>
#include <functional>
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

constexpr size_t kBufLines = 30;  // two internal DMA buffers of 30 lines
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
bool g_boot_waiting = false;
bool g_ports_hint_seen = false;  // hide the Ports hint after the first edit
bool g_low_warned = false;
volatile bool g_hold_ask_requested = false;
lv_indev_t* g_indev = nullptr;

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
  g_lcd.setBrightness(st == ScreenState::On ? bright_on() : st == ScreenState::Dim ? kBrightDim : 0);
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
    // A long hold is not a tap: stop it from pressing the button under the finger.
    if (millis() - g_hold_start_ms >= 1500 && g_indev) lv_indev_wait_release(g_indev);
    if (millis() - g_hold_start_ms >= kHoldToCalibrateMs) {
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
  lv_buttonmatrix_set_button_ctrl_all(m, LV_BUTTONMATRIX_CTRL_CHECKABLE);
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
  text += "\n\nPress the button marked BOOT on the board.";
  set_text(g_boot_text, text);
  lv_bar_set_value(g_boot_bar, 100, LV_ANIM_OFF);
  show(g_boot_overlay, true);
  lv_obj_move_foreground(g_boot_overlay);
}

void build_overlays() {
  // toast
  g_toast = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_toast, kScreenW - 20, LV_SIZE_CONTENT);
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
  lv_obj_add_flag(g_toast, LV_OBJ_FLAG_CLICKABLE);  // tap to dismiss
  lv_obj_add_event_cb(g_toast, [](lv_event_t*) { g_toast_until = 0; show(g_toast, false); }, LV_EVENT_CLICKED, nullptr);
  g_toast_msg = make_label(g_toast, &lv_font_montserrat_16, kText, "");
  g_toast_code = make_label(g_toast, &lv_font_montserrat_16, kMuted, "");
  show(g_toast, false);

  // BOOT confirmation
  g_boot_overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_boot_overlay, kScreenW, kScreenH);
  lv_obj_set_pos(g_boot_overlay, 0, 0);
  lv_obj_set_style_radius(g_boot_overlay, 0, 0);
  lv_obj_set_style_border_width(g_boot_overlay, 0, 0);
  lv_obj_set_style_bg_color(g_boot_overlay, kBg, 0);
  lv_obj_set_style_bg_opa(g_boot_overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(g_boot_overlay, 16, 0);
  lv_obj_set_style_pad_row(g_boot_overlay, 14, 0);
  lv_obj_set_flex_flow(g_boot_overlay, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(g_boot_overlay, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_remove_flag(g_boot_overlay, LV_OBJ_FLAG_SCROLLABLE);
  make_label(g_boot_overlay, &lv_font_montserrat_28, kWarn, LV_SYMBOL_WARNING " Confirm");
  g_boot_text = make_label(g_boot_overlay, &lv_font_montserrat_16, kText, "");
  g_boot_bar = lv_bar_create(g_boot_overlay);
  lv_obj_set_size(g_boot_bar, lv_pct(100), 10);
  lv_bar_set_range(g_boot_bar, 0, 100);
  lv_obj_set_style_bg_color(g_boot_bar, kBorder, 0);
  lv_obj_set_style_bg_color(g_boot_bar, kWarn, LV_PART_INDICATOR);
  g_boot_count = make_label(g_boot_overlay, &lv_font_montserrat_16, kMuted, "");
  lv_obj_t* spacer = lv_obj_create(g_boot_overlay);
  lv_obj_set_size(spacer, 10, 24);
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
  set_text(g_qr_countdown, "Closes by itself in 60 s");
  g_qr_opened_ms = millis();
  g_qr_open = true;
  g_lcd.setBrightness(255);  // easier for the phone camera
  show(g_qr_overlay, true);
  lv_obj_move_foreground(g_qr_overlay);
}

void close_qr(lv_event_t* = nullptr) {
  if (g_qr_open) g_lcd.setBrightness(bright_on());
  g_qr_open = false;
  show(g_qr_overlay, false);
}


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

  // Leaves a 20 px quiet zone each side of the code.
  g_qr = lv_qrcode_create(g_qr_overlay);
  lv_qrcode_set_size(g_qr, kScreenH >= 480 ? kScreenW - 40 : kScreenW - 70);
  lv_qrcode_set_dark_color(g_qr, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(g_qr, lv_color_hex(0xFFFFFF));
  lv_obj_align(g_qr, LV_ALIGN_TOP_MID, 0, 12);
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
  lv_obj_align(g_qr_title, LV_ALIGN_TOP_MID, 0, (kScreenH >= 480 ? kScreenW - 40 : kScreenW - 70) + 18);
  g_qr_caption = mk(&lv_font_montserrat_16);
  lv_obj_align(g_qr_caption, LV_ALIGN_TOP_MID, 0, (kScreenH >= 480 ? kScreenW - 40 : kScreenW - 70) + 42);
  g_qr_countdown = mk(&lv_font_montserrat_16);
  lv_obj_set_style_text_color(g_qr_countdown, lv_color_hex(0x505050), 0);
  lv_obj_align(g_qr_countdown, LV_ALIGN_BOTTOM_MID, 0, -62);
  // Only this button closes it, so a bump while scanning does not.
  lv_obj_t* cb = lv_button_create(g_qr_overlay);
  lv_obj_set_size(cb, kScreenW - 40, 48);
  lv_obj_align(cb, LV_ALIGN_BOTTOM_MID, 0, -8);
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

lv_obj_t* open_sub(const char* title) {
  lv_obj_clean(g_sub_body);
  set_text(g_sub_title, title);
  g_sub_refresh = nullptr;
  show(g_sub, true);
  lv_obj_scroll_to_y(g_sub_body, 0, LV_ANIM_OFF);
  return g_sub_body;
}

void build_sub() {
  lv_obj_t* scr = lv_screen_active();
  g_sub = lv_obj_create(scr);
  lv_obj_set_size(g_sub, kScreenW, kScreenH - 32);
  lv_obj_set_pos(g_sub, 0, 32);
  lv_obj_set_style_radius(g_sub, 0, 0);
  lv_obj_set_style_border_width(g_sub, 0, 0);
  lv_obj_set_style_pad_all(g_sub, 0, 0);
  lv_obj_set_style_bg_color(g_sub, kBg, 0);
  lv_obj_set_style_bg_opa(g_sub, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_sub, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* head = lv_obj_create(g_sub);
  lv_obj_set_size(head, kScreenW, 52);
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
  lv_obj_set_width(g_sub_title, kScreenW - 112);
  lv_label_set_long_mode(g_sub_title, LV_LABEL_LONG_DOT);
  lv_obj_align(g_sub_title, LV_ALIGN_LEFT_MID, 104, 0);

  g_sub_body = lv_obj_create(g_sub);
  lv_obj_set_size(g_sub_body, kScreenW, kScreenH - 32 - 52);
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
// Battery. The 2.8" board feeds GPIO9 through a 200k/200k divider (schematic),
// so the pin sees half the battery voltage. The charger's status pin is not
// wired to the ESP32, so charging is inferred from the voltage trend.
// ---------------------------------------------------------------------------
struct Battery {
  float v = 0;           // smoothed volts
  float hist[24] = {0};  // one sample every 5 s, two minutes
  int hist_n = 0;
  uint32_t last_hist_ms = 0;
  int pct = -1;
  bool charging = false;
  bool full_or_none = false;
};
Battery g_bat;

int lipo_pct(float v) {
  static const float tv[] = {3.30f, 3.40f, 3.50f, 3.60f, 3.70f, 3.80f, 3.90f, 4.00f, 4.10f, 4.20f};
  static const int tp[] = {0, 3, 7, 15, 30, 48, 63, 78, 90, 100};
  if (v <= tv[0]) return 0;
  for (int i = 1; i < 10; i++) {
    if (v <= tv[i]) return tp[i - 1] + (int)((v - tv[i - 1]) / (tv[i] - tv[i - 1]) * (tp[i] - tp[i - 1]));
  }
  return 100;
}

void battery_sample(bool usb_present) {
  const float now_v = analogReadMilliVolts(kBatteryAdcGpio) * 2 / 1000.0f;
  g_bat.v = g_bat.v <= 0 ? now_v : g_bat.v * 0.8f + now_v * 0.2f;
  const uint32_t now = millis();
  if (now - g_bat.last_hist_ms >= 5000 || g_bat.hist_n == 0) {
    g_bat.last_hist_ms = now;
    if (g_bat.hist_n < 24) {
      g_bat.hist[g_bat.hist_n++] = g_bat.v;
    } else {
      memmove(g_bat.hist, g_bat.hist + 1, sizeof(float) * 23);
      g_bat.hist[23] = g_bat.v;
    }
  }
  const float rise = g_bat.hist_n >= 6 ? g_bat.hist[g_bat.hist_n - 1] - g_bat.hist[0] : 0;
  g_bat.full_or_none = g_bat.v >= 4.15f && fabsf(rise) < 0.02f && usb_present;
  g_bat.charging = !g_bat.full_or_none && (rise > 0.02f || (usb_present && g_bat.v < 4.15f));
  g_bat.pct = lipo_pct(g_bat.v);
}

std::string battery_text() {
  if (g_bat.pct < 0) return "";
  const char* icon = g_bat.pct > 80 ? LV_SYMBOL_BATTERY_FULL
                     : g_bat.pct > 55 ? LV_SYMBOL_BATTERY_3
                     : g_bat.pct > 30 ? LV_SYMBOL_BATTERY_2
                     : g_bat.pct > 10 ? LV_SYMBOL_BATTERY_1
                                      : LV_SYMBOL_BATTERY_EMPTY;
  char buf[40];
  const char* tag = g_bat.pct < 10 ? "LOW " : g_bat.pct < 20 ? LV_SYMBOL_WARNING " " : "";
  snprintf(buf, sizeof(buf), "%s%s%s %d%%", g_bat.charging || g_bat.full_or_none ? LV_SYMBOL_CHARGE " " : "",
           tag, icon, g_bat.pct);
  return buf;
}

int battery_pct_now() { return g_bat.pct; }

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
  open_qr(pairing_payload(g_last), "Scan in WLAN Commander", g_last.hostname);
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
  snprintf(buf, sizeof(buf), "http://%s:%u/", ip.c_str(), (unsigned)g_last.web_port);
  open_qr(buf, "Browser console", buf);
}

void on_setup_link(lv_event_t*) {
  open_qr(kSetupUrl, "Open on a computer", "Setup page for Chrome or Edge.\nUse only the Provision step.");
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
  g_lcd.setBrightness(bright_on());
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
  std::string bullets = "- The board restarts.\n- Keep the change on Home within 90 s, or the old setting returns.";
  if (std::string(role) == "otg_host_vcp") bullets += "\n- The computer loses its USB link. Bluetooth keeps working.";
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
  std::string bullets = "- Keep the change on Home within 90 s, or the old setting returns.";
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
  char buf[420];
  snprintf(buf, sizeof(buf),
           "Firmware\n  %s\nSerial\n  %s\nName\n  %s\nBoard\n  %s\nUptime\n  %lud %luh %lum\n"
           "Free memory\n  %u KB internal, %u KB PSRAM\nLast restart\n  %s\nBattery\n  %.2f V%s",
           g_last.fw_version.c_str(), g_last.serial.c_str(),
           g_last.hostname.empty() ? "(not set up)" : g_last.hostname.c_str(),
           kScreenW == 320 ? "ES3C35P 3.5 inch" : "ES3C28P 2.8 inch",
           (unsigned long)(up / 86400), (unsigned long)(up / 3600 % 24), (unsigned long)(up / 60 % 60),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           reset_reason_text((int)esp_reset_reason()), g_bat.v,
           g_bat.full_or_none ? ", full or not connected" : g_bat.charging ? ", charging" : "");
  set_text(g_info_lbl, buf);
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
             "Not set up yet.\n\n"
             "1. Plug USB-C into a computer.\n"
             "2. Open the setup page in Chrome or Edge. Tap Show setup link to scan it.\n"
             "3. Run only Provision. Pick the USB role for a laptop or phone (198.18.42.1), not USB host.\n"
             "4. Come back. Tap Show pairing QR.");
  }
}
void open_setup_page(lv_event_t*) {
  lv_obj_t* b = open_sub("Setup and pairing");
  g_setup_text = make_label(b, &lv_font_montserrat_20, kText, "");
  refresh_setup();
  g_sub_refresh = refresh_setup;
  make_label(b, &lv_font_montserrat_16, kMuted, ("Serial " + g_last.serial).c_str());
  if (!g_last.provisioned) make_button(b, "Show setup link", on_setup_link);
  lv_obj_t* q = make_button(b, "Show pairing QR", on_pairing_qr);
  set_button_inactive(q, !g_last.provisioned);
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
  lv_obj_set_width(g_hold_lbl, kScreenW - 40);
  lv_label_set_long_mode(g_hold_lbl, LV_LABEL_LONG_WRAP);
  lv_obj_align(g_hold_lbl, LV_ALIGN_CENTER, 0, 0);
  show(g_hold_lbl, false);

  // Covers the whole screen, so a tap works even when touch is badly off.
  g_hold_ask = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_hold_ask, kScreenW, kScreenH);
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
  lv_obj_set_width(g_host_lbl, kScreenW - 110);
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
  g_conn_web_qr_btn = make_button(conn, "Browser console QR", on_web_qr);

  // More
  style_page(more);
  make_row(more, LV_SYMBOL_IMAGE "  Display and sound", open_display_page);
  make_row(more, LV_SYMBOL_USB "  USB mode", open_usb_page);
  make_row(more, LV_SYMBOL_WIFI "  Connection mode", open_mode_page);
  make_row(more, LV_SYMBOL_BLUETOOTH "  Bluetooth range", open_ble_page);
  make_row(more, LV_SYMBOL_EYE_OPEN "  Status light", open_led_page);
  make_row(more, LV_SYMBOL_LIST "  Device info", open_info_page);
  make_row(more, LV_SYMBOL_SETTINGS "  Setup and pairing", open_setup_page);
  make_row(more, LV_SYMBOL_EDIT "  Calibrate touch", on_calibrate);
  make_label(more, &lv_font_montserrat_16, kMuted,
             "If taps land in the wrong place, hold a finger on the screen for 8 seconds.");
  make_row(more, LV_SYMBOL_REFRESH "  Restart", on_reboot);

  build_sub();

  g_pend_strip = lv_button_create(scr);
  lv_obj_set_size(g_pend_strip, kScreenW, 34);
  lv_obj_set_pos(g_pend_strip, 0, 32);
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

  build_qr_overlay();
  build_overlays();
  build_hold_ui();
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
  chan_cfg.dma_desc_num = 3;    // small DMA ring: beeps only, and it lives in internal RAM
  chan_cfg.dma_frame_num = 128;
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
    play_tone(1500, 150, g_tone_amp);
    play_tone(2000, 150, g_tone_amp);
    play_tone(2600, 220, g_tone_amp);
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

namespace {
void tone_start() {
  if (!g_audio_ok || g_tone_busy || g_tone_amp == 0) return;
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
  prefs_load();
  touch_i2c_probe();
  g_lcd.init();
  board_touch_init();
  ui_log(true, "ui: touch %s\n", touch_present() ? "ready" : "missing");
  audio_init();
  g_lcd.setRotation(0);  // portrait
  g_lcd.setBrightness(bright_on());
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
  g_indev = indev;
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);

  build_ui();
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
  const bool busy = g_qr_open || g_last.pending_confirm || g_boot_waiting;
  if (busy) g_last_activity_ms = now;
  const uint32_t idle = now - g_last_activity_ms;
  if (g_off_after_ms && idle >= g_off_after_ms) {
    set_screen(ScreenState::Off);
  } else if (idle >= dim_after_ms()) {
    set_screen(ScreenState::Dim);
  } else if (g_screen != ScreenState::On && !g_swallow_touch) {
    set_screen(ScreenState::On);
  }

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

void find_tone() { tone_start(); }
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
  char buf[240];

  // Status bar
  set_text(g_host_lbl, s.hostname.empty() ? "wlc-console" : s.hostname);
  battery_sample(s.usb_connected);
  set_text(g_batt_lbl, battery_text());
  if (g_bat.pct >= 0 && g_bat.pct < 10 && !g_bat.charging && !g_low_warned) {
    g_low_warned = true;
    toast("Battery low. Charge soon.", ToastKind::Warn);
  }
  if (g_bat.pct >= 15) g_low_warned = false;
  lv_obj_set_style_text_color(g_batt_lbl, g_bat.pct >= 0 && g_bat.pct < 10 ? kBad
                                          : g_bat.pct >= 0 && g_bat.pct < 20 ? kWarn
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

  // Conn (public information only)
  set_text(g_conn_ble, (s.hostname.empty() ? std::string("on") : s.hostname) + (s.ble_long_range ? "\nlong range" : ""));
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
