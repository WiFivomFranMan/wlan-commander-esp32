/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// Waveshare ESP32-S3-Touch-LCD-3.5: ST7796 panel on SPI, FT6336 touch, AXP2101 power chip,
// TCA9554 expander, ES8311 codec. Written from Waveshare's schematic and the chips' datasheets.
// The panel's start-up values are those of Waveshare's example (esp_lcd_st7796.c, Copyright
// Espressif Systems, Apache-2.0, github.com/waveshareteam/ESP32-S3-Touch-LCD-3.5).

#include "../wlc_board_pins.h"

#if defined(WLC_BOARD_WAVESHARE_S3_TOUCH_LCD_35)

#include <Arduino.h>
#include <Wire.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>
#include <esp_system.h>
#include <freertos/semphr.h>

#include "../common/es8311_sound.h"
#include "../wlc_board.h"

namespace wlc {
namespace board {
namespace {

using namespace waveshare35;

constexpr int kWidth = 480, kHeight = 320;  // landscape
constexpr uint32_t kSpiHz = 80000000;       // as in Waveshare's example

bool i2c_write(int addr, uint8_t reg, uint8_t value) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool i2c_read(int addr, uint8_t reg, uint8_t* out, size_t len) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, static_cast<int>(len)) != len) return false;
  for (size_t i = 0; i < len; i++) out[i] = Wire.read();
  return true;
}

bool i2c_update(int addr, uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t v = 0;
  return i2c_read(addr, reg, &v, 1) && i2c_write(addr, reg, (v & ~mask) | (value & mask));
}

struct InitCmd { uint8_t cmd; uint8_t len; uint8_t delay_ms; uint8_t data[14]; };
const InitCmd kPanelInit[] = {
    {0x11, 0, 120, {}},                       // sleep out
    {0x3A, 1, 0, {0x05}},                     // 16 bits per pixel
    {0xF0, 1, 0, {0xC3}}, {0xF0, 1, 0, {0x96}},  // open the vendor registers
    {0xB4, 1, 0, {0x01}},
    {0xB7, 1, 0, {0xC6}},
    {0xC0, 2, 0, {0x80, 0x45}},
    {0xC1, 1, 0, {0x13}},
    {0xC2, 1, 0, {0xA7}},
    {0xC5, 1, 0, {0x0A}},
    {0xE8, 8, 0, {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33}},
    {0xE0, 14, 0, {0xD0, 0x08, 0x0F, 0x06, 0x06, 0x33, 0x30, 0x33, 0x47, 0x17, 0x13, 0x13, 0x2B, 0x31}},
    {0xE1, 14, 0, {0xD0, 0x0A, 0x11, 0x0B, 0x09, 0x07, 0x2F, 0x33, 0x47, 0x38, 0x15, 0x16, 0x2C, 0x32}},
    {0xF0, 1, 0, {0x3C}}, {0xF0, 1, 120, {0x69}},  // close them
    {0x21, 0, 0, {}},                         // inverted: this is an IPS panel
    {0x29, 0, 0, {}},                         // display on
};

class Waveshare35 : public Driver {
 public:
  bool begin() override {
    pinMode(kLcdBacklight, OUTPUT);
    digitalWrite(kLcdBacklight, LOW);
    Wire.begin(kI2cSda, kI2cScl, 400000);
    Wire.setTimeOut(20);

    // A restart does not cut the motion sensor's power. Its INT1 shares the BOOT pin, and a pin
    // held low for 10 s wipes the settings, so put the sensor back to "interrupt pins off".
    i2c_write(kMotion, 0x60, 0xB0);

    // Expander: amplifier off and both resets high before the pins become outputs.
    expander_out_ = (1 << kExpReset);
    const bool expander = i2c_write(kExpander, 0x01, expander_out_) &&
                          i2c_write(kExpander, 0x03, static_cast<uint8_t>(~((1 << kExpReset) | (1 << kExpAmplifier))));
    power_ok_ = begin_power();
    if (expander) {  // one line resets the panel and the touch chip
      expander_bit(kExpReset, false);
      delay(100);  // as in Waveshare's factory firmware
      expander_bit(kExpReset, true);
      delay(150);
    }
    if (!begin_panel()) return false;
    uint8_t v = 0;
    for (int i = 0; i < 20 && !touch_ok_; i++) {
      touch_ok_ = i2c_read(kTouch, 0x02, &v, 1);
      if (!touch_ok_) delay(20);
    }
    ledcAttach(kLcdBacklight, 20000, 8);
    ledcWrite(kLcdBacklight, 0);
    if (power_ok_) {
      sound_.begin({kI2sMclk, kI2sBclk, kI2sWs, kI2sDout},
                   [](uint8_t reg, uint8_t value) { return i2c_write(kCodec, reg, value); });
    }
    return expander;
  }

  Screen screen() const override { return {kWidth, kHeight, 1}; }

  void draw(int x, int y, int w, int h, uint16_t* pixels) override {
    if (!io_ || w <= 0 || h <= 0) return;
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; i++) pixels[i] = __builtin_bswap16(pixels[i]);
    const int x2 = x + w - 1, y2 = y + h - 1;
    const uint8_t col[4] = {uint8_t(x >> 8), uint8_t(x), uint8_t(x2 >> 8), uint8_t(x2)};
    const uint8_t row[4] = {uint8_t(y >> 8), uint8_t(y), uint8_t(y2 >> 8), uint8_t(y2)};
    esp_lcd_panel_io_tx_param(io_, 0x2A, col, 4);
    esp_lcd_panel_io_tx_param(io_, 0x2B, row, 4);
    if (esp_lcd_panel_io_tx_color(io_, 0x2C, pixels, n * 2) == ESP_OK) {
      xSemaphoreTake(drawn_, pdMS_TO_TICKS(500));
    }
  }

  void backlight(uint8_t level) override { ledcWrite(kLcdBacklight, level); }

  void panel_sleep(bool asleep) override {
    if (!io_) return;
    esp_lcd_panel_io_tx_param(io_, asleep ? 0x10 : 0x11, nullptr, 0);
    delay(asleep ? 5 : 120);
  }

  bool set_upside_down(bool on) override {
    upside_down_ = on;
    // Row/column swap and BGR order; upside down also mirrors both.
    const uint8_t madctl = on ? 0xE8 : 0x28;
    return io_ && esp_lcd_panel_io_tx_param(io_, 0x36, &madctl, 1) == ESP_OK;
  }

  bool touch(int32_t& x, int32_t& y) override {
    uint8_t d[5];
    if (!touch_ok_ || !i2c_read(kTouch, 0x02, d, sizeof(d))) return false;
    const int points = d[0] & 0x0F;
    if (points < 1 || points > 2) return false;
    const int32_t px = ((d[1] & 0x0F) << 8) | d[2];  // portrait: 0..319
    const int32_t py = ((d[3] & 0x0F) << 8) | d[4];  // portrait: 0..479
    x = upside_down_ ? kWidth - 1 - py : py;
    y = upside_down_ ? px : kHeight - 1 - px;
    return true;
  }
  bool touch_present() const override { return touch_ok_; }
  bool touch_is_calibrated() const override { return true; }

  bool battery(Battery& out) override {
    uint8_t st[2], mv[2], pct = 0;
    if (!power_ok_ || !i2c_read(kPower, 0x00, st, 2)) return false;
    out = Battery{};
    out.present = st[0] & (1 << 3);
    out.external_power = (st[0] & (1 << 5)) && !(st[1] & (1 << 3));
    out.charging = (st[1] >> 5) == 1;
    if (out.present) {
      if (i2c_read(kPower, 0x34, mv, 2)) out.millivolts = ((mv[0] & 0x1F) << 8) | mv[1];
      if (i2c_read(kPower, 0xA4, &pct, 1) && pct <= 100) out.percent = pct;
      out.full = out.external_power && (st[1] & 0x07) == 4;
    }
    return true;
  }

  bool has_sound() const override { return sound_.ready(); }
  void sound_on() override { expander_bit(kExpAmplifier, true); delay(20); }
  void sound_off() override { expander_bit(kExpAmplifier, false); }
  void tone(uint32_t hz, uint32_t ms, int16_t amplitude, const volatile bool& stop) override {
    sound_.tone(hz, ms, amplitude, stop);
  }

  bool side_button() override {
    uint8_t in = 0;
    return i2c_read(kExpander, 0x00, &in, 1) && (in & (1 << kExpPowerButton));
  }

  esp_lcd_panel_io_handle_t panel_io() const { return io_; }

 private:
  bool begin_power() {
    uint8_t id = 0;
    if (!i2c_read(kPower, 0x03, &id, 1) || id != 0x4A) return false;
    bool ok = i2c_write(kPower, 0x92, (3300 - 500) / 100);  // ALDO1, the codec's supply: 3.3 V
    ok &= i2c_update(kPower, 0x90, 0x31, 0x01);             // ALDO1 on; the camera's BLDO1 and 2 off
    // Charging as in Waveshare's firmware: gentle, for a battery of unknown size.
    ok &= i2c_update(kPower, 0x30, 0x03, 0x01);  // measure the battery; its socket has no sensor wire
    ok &= i2c_update(kPower, 0x61, 0x03, 0x02);  // pre-charge 50 mA
    ok &= i2c_update(kPower, 0x62, 0x1F, 0x08);  // charge 200 mA
    ok &= i2c_update(kPower, 0x64, 0x07, 0x02);  // up to 4.1 V
    ok &= i2c_update(kPower, 0x68, 0x01, 0x01);  // notice when a battery is plugged in
    ok &= i2c_update(kPower, 0x27, 0x0C, 0x00);  // PWR held for 4 s switches off
    ok &= i2c_update(kPower, 0x81, 0x04, 0x04);  // steady 3.3 V: no flicker on a dim screen
    return ok;
  }

  bool begin_panel() {
    drawn_ = xSemaphoreCreateBinary();
    spi_bus_config_t bus{};
    bus.sclk_io_num = kLcdClk;
    bus.mosi_io_num = kLcdMosi;
    bus.miso_io_num = -1;  // write only, as in Waveshare's factory firmware
    bus.quadwp_io_num = bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 32768;
    if (!drawn_ || spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;
    esp_lcd_panel_io_spi_config_t cfg{};
    cfg.cs_gpio_num = static_cast<gpio_num_t>(-1);  // tied low on the board
    cfg.dc_gpio_num = static_cast<gpio_num_t>(kLcdDc);
    cfg.pclk_hz = kSpiHz;
    cfg.trans_queue_depth = 10;
    cfg.lcd_cmd_bits = cfg.lcd_param_bits = 8;
    cfg.user_ctx = drawn_;
    cfg.on_color_trans_done = [](esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
      BaseType_t woken = pdFALSE;
      xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(ctx), &woken);
      return woken == pdTRUE;
    };
    if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &cfg, &io_) != ESP_OK) return false;
    // why: after a power-on the panel stays black (backlight on, no picture) on at least one board.
    // Waveshare's factory firmware restarts once at this point after a power-on (soft_reset_once),
    // then resets the panel by command before its setup. Do the same.
    if (esp_reset_reason() == ESP_RST_POWERON) {
      delay(50);
      esp_restart();
    }
    esp_lcd_panel_io_tx_param(io_, 0x01, nullptr, 0);  // software reset
    delay(120);
    for (const auto& c : kPanelInit) {
      if (esp_lcd_panel_io_tx_param(io_, c.cmd, c.data, c.len) != ESP_OK) return false;
      if (c.delay_ms) delay(c.delay_ms);
    }
    return set_upside_down(false);
  }

  bool expander_bit(int bit, bool on) {
    expander_out_ = on ? expander_out_ | (1 << bit) : expander_out_ & ~(1 << bit);
    return i2c_write(kExpander, 0x01, expander_out_);
  }

  esp_lcd_panel_io_handle_t io_ = nullptr;
  SemaphoreHandle_t drawn_ = nullptr;
  Es8311Sound sound_;
  uint8_t expander_out_ = 0;
  bool power_ok_ = false, touch_ok_ = false, upside_down_ = false;
};

Waveshare35 g_board;

}  // namespace

Driver* driver() { return &g_board; }

}  // namespace board
}  // namespace wlc

#endif
