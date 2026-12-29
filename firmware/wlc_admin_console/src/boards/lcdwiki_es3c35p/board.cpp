/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// LCDwiki / Hosyond ES3C35P, 3.5 inch. See docs/es3c35p-hardware.md.
// Driver by slientnight (github.com/slientnight/wlan-commander-esp32, MIT), moved here from
// wlc_ui.cpp and put behind board::Driver. After the move it was only compiled, not tried on a board.

#include "../wlc_board_pins.h"

#if defined(WLC_BOARD_ES3C35P)

#include <Arduino.h>
#include <LovyanGFX.hpp>

#include "../common/adc_battery.h"
#include "../common/es8311_sound.h"
#include "../wlc_board.h"

namespace wlc {
namespace board {
namespace {

// ---------------------------------------------------------------------------
// LCDWiki / Hosyond ES3C35P 3.5" board. Pins and the ST77922 init sequence
// come from Xiaozhi's open board file (main/boards/lcdwiki-es3c35p, MIT).
// Display: ST77922 over QSPI. Touch is built into the ST77922 (I2C 0x55,
// 16-bit registers). Audio: ES8311 + FM8002E like the 2.8" board.
// ---------------------------------------------------------------------------
constexpr int kScreenW = 320;
constexpr int kScreenH = 480;
constexpr int kI2cSda = 38, kI2cScl = 39, kTouchRst = 48, kTouchInt = 47;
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

constexpr int kAmpEnGpio = 1;  // low = on
constexpr int kCodecAddr = 0x18;

class Es3c35p : public Driver {
 public:
  bool begin() override {
    pinMode(kAmpEnGpio, OUTPUT);
    digitalWrite(kAmpEnGpio, HIGH);
    if (!g_lcd.init()) return false;
    g_lcd.setRotation(0);  // portrait
    g_lcd.setBrightness(0);
    board_touch_init();
    // The codec shares the touch chip's bus, so use the same I2C driver.
    sound_.begin({WLC_I2S_MCLK, WLC_I2S_BCLK, WLC_I2S_WS, WLC_I2S_DOUT}, [](uint8_t reg, uint8_t value) {
      return lgfx::i2c::writeRegister8(0, kCodecAddr, reg, value, 0, 100000).has_value();
    });
    return true;
  }
  Screen screen() const override { return {kScreenW, kScreenH, 4}; }
  void draw(int x, int y, int w, int h, uint16_t* pixels) override {
    g_lcd.startWrite();
    g_lcd.setAddrWindow(x, y, w, h);
    g_lcd.writePixels(reinterpret_cast<lgfx::rgb565_t*>(pixels), w * h);
    g_lcd.endWrite();
  }
  void backlight(uint8_t level) override { g_lcd.setBrightness(level); }
  bool touch(int32_t& x, int32_t& y) override { return touch_raw(x, y); }
  bool touch_present() const override { return wlc::board::touch_present(); }
  bool battery(Battery& out) override { return battery_.read(WLC_BATTERY_ADC_GPIO, out); }
  bool has_sound() const override { return sound_.ready(); }
  void sound_on() override { digitalWrite(kAmpEnGpio, LOW); delay(20); }
  void sound_off() override { digitalWrite(kAmpEnGpio, HIGH); }  // no idle hiss
  void tone(uint32_t hz, uint32_t ms, int16_t amplitude, const volatile bool& stop) override {
    sound_.tone(hz, ms, amplitude, stop);
  }

 private:
  Es8311Sound sound_;
  AdcBattery battery_;
};

Es3c35p g_board;

}  // namespace

Driver* driver() { return &g_board; }

}  // namespace board
}  // namespace wlc

#endif
