/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>

namespace wlc {
namespace board {

// Beeps through an ES8311 codec on I2S. The board supplies the I2C write and the pins.
class Es8311Sound {
 public:
  struct Pins { int mclk, bclk, ws, dout; };
  using WriteReg = std::function<bool(uint8_t reg, uint8_t value)>;

  bool begin(const Pins& pins, const WriteReg& write);
  bool ready() const { return ready_; }
  void tone(uint32_t hz, uint32_t ms, int16_t amplitude, const volatile bool& stop);

 private:
  void* channel_ = nullptr;
  bool ready_ = false;
};

}  // namespace board
}  // namespace wlc
