/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// By slientnight (github.com/slientnight/wlan-commander-esp32, MIT), moved here from wlc_ui.cpp.
// The register values follow Espressif's ES8311 driver for 16 kHz with MCLK = 256 x fs.

#include "es8311_sound.h"

#include "../wlc_board_pins.h"

#if WLC_HAS_SCREEN

#include <Arduino.h>
#include <driver/i2s_std.h>

#include <algorithm>
#include <cmath>

namespace wlc {
namespace board {
namespace {
constexpr uint32_t kSampleRate = 16000;
}

bool Es8311Sound::begin(const Pins& pins, const WriteReg& write) {
  i2s_chan_handle_t tx = nullptr;
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  chan_cfg.dma_desc_num = 3;  // small DMA ring: beeps only, and it lives in internal RAM
  chan_cfg.dma_frame_num = 128;
  if (i2s_new_channel(&chan_cfg, &tx, nullptr) != ESP_OK) return false;

  i2s_std_config_t cfg{};
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRate);
  cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = static_cast<gpio_num_t>(pins.mclk);
  cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(pins.bclk);
  cfg.gpio_cfg.ws = static_cast<gpio_num_t>(pins.ws);
  cfg.gpio_cfg.dout = static_cast<gpio_num_t>(pins.dout);
  cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
  // The codec needs its clock running before it is configured.
  if (i2s_channel_init_std_mode(tx, &cfg) != ESP_OK || i2s_channel_enable(tx) != ESP_OK) return false;
  channel_ = tx;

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
    if (!write(r[0], r[1])) return false;
    if (r[0] == 0x00) delay(5);
  }
  ready_ = true;
  return true;
}

void Es8311Sound::tone(uint32_t hz, uint32_t ms, int16_t amplitude, const volatile bool& stop) {
  if (!ready_) return;
  static int16_t buf[256 * 2];  // stereo frames
  const uint32_t total = kSampleRate * ms / 1000;
  uint32_t done = 0;
  float phase = 0.0f;
  const float step = 2.0f * 3.14159265f * hz / kSampleRate;
  while (done < total && !stop) {
    const uint32_t n = std::min<uint32_t>(256, total - done);
    for (uint32_t i = 0; i < n; i++) {
      // short fade in and out to avoid clicks
      const uint32_t pos = done + i;
      float env = 1.0f;
      const uint32_t fade = kSampleRate / 200;  // 5 ms
      if (pos < fade) env = (float)pos / fade;
      if (total - pos < fade) env = (float)(total - pos) / fade;
      const int16_t v = (int16_t)(amplitude * env * sinf(phase));
      buf[i * 2] = v;
      buf[i * 2 + 1] = v;
      phase += step;
      if (phase > 2.0f * 3.14159265f) phase -= 2.0f * 3.14159265f;
    }
    size_t written = 0;
    i2s_channel_write(static_cast<i2s_chan_handle_t>(channel_), buf, n * 2 * sizeof(int16_t), &written, pdMS_TO_TICKS(200));
    done += n;
  }
}

}  // namespace board
}  // namespace wlc

#endif
