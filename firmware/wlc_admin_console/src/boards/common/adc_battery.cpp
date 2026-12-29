/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "../wlc_board_pins.h"

#if defined(WLC_BATTERY_ADC_GPIO)

#include "adc_battery.h"

#include <Arduino.h>

#include <cmath>
#include <cstring>

namespace wlc {
namespace board {
namespace {

int lipo_percent(float v) {
  static const float tv[] = {3.30f, 3.40f, 3.50f, 3.60f, 3.70f, 3.80f, 3.90f, 4.00f, 4.10f, 4.20f};
  static const int tp[] = {0, 3, 7, 15, 30, 48, 63, 78, 90, 100};
  if (v <= tv[0]) return 0;
  for (int i = 1; i < 10; i++) {
    if (v <= tv[i]) return tp[i - 1] + (int)((v - tv[i - 1]) / (tv[i] - tv[i - 1]) * (tp[i] - tp[i - 1]));
  }
  return 100;
}

}  // namespace

bool AdcBattery::read(int gpio, Battery& out) {
  const float now_v = analogReadMilliVolts(gpio) * 2 / 1000.0f;
  volts_ = volts_ <= 0 ? now_v : volts_ * 0.8f + now_v * 0.2f;
  const uint32_t now = millis();
  if (now - last_sample_ms_ >= 5000 || samples_ == 0) {
    last_sample_ms_ = now;
    if (samples_ < 24) {
      history_[samples_++] = volts_;
    } else {
      std::memmove(history_, history_ + 1, sizeof(float) * 23);
      history_[23] = volts_;
    }
  }
  const float rise = samples_ >= 6 ? history_[samples_ - 1] - history_[0] : 0;
  out = Battery{};
  out.present = true;  // cannot be told from a full one here
  out.millivolts = static_cast<uint16_t>(volts_ * 1000);
  out.percent = lipo_percent(volts_);
  out.full = volts_ >= 4.15f && std::fabs(rise) < 0.02f;
  out.charging = !out.full && rise > 0.02f;
  return true;
}

}  // namespace board
}  // namespace wlc

#endif
