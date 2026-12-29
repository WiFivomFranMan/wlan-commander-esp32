/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "../wlc_board.h"

namespace wlc {
namespace board {

// Battery level from a voltage divider (half the battery voltage) on an ADC pin. The charger's
// status is not wired on these boards, so charging is inferred from the voltage trend.
// By slientnight (github.com/slientnight/wlan-commander-esp32, MIT), moved here from wlc_ui.cpp.
class AdcBattery {
 public:
  bool read(int gpio, Battery& out);

 private:
  float volts_ = 0;           // smoothed
  float history_[24] = {0};   // one sample every 5 s, two minutes
  int samples_ = 0;
  uint32_t last_sample_ms_ = 0;
};

}  // namespace board
}  // namespace wlc
