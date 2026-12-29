/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// LCDwiki / Hosyond ES3C28P, 2.8 inch. See docs/es3c28p-hardware.md.
// Driver by slientnight (github.com/slientnight/wlan-commander-esp32, MIT), moved here from
// wlc_ui.cpp and put behind board::Driver. After the move it was only compiled, not tried on a board.

#include "../wlc_board_pins.h"

#if defined(WLC_BOARD_ES3C28P)

#include <Arduino.h>
#include <LovyanGFX.hpp>

#include "../common/adc_battery.h"
#include "../common/es8311_sound.h"
#include "../wlc_board.h"

namespace wlc {
namespace board {
namespace {

// ---------------------------------------------------------------------------
// LCDWiki / Hosyond ES3C28P 2.8" board (docs/es3c28p-hardware.md).
// ---------------------------------------------------------------------------
constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kI2cSda = 16, kI2cScl = 15, kTouchRst = 18, kTouchInt = 17;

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

constexpr int kAmpEnGpio = 1;  // low = on
constexpr int kCodecAddr = 0x18;

class Es3c28p : public Driver {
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
  Screen screen() const override { return {kScreenW, kScreenH, 1}; }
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

Es3c28p g_board;

}  // namespace

Driver* driver() { return &g_board; }

}  // namespace board
}  // namespace wlc

#endif
