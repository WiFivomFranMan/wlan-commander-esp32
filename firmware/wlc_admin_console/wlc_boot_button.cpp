/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_boot_button.h"

namespace wlc {

BootButton::Event BootButton::update(bool pressed, uint64_t now_ms) {
  Event ev = Event::None;
  if (!started_) {
    started_ = true;
    if (pressed) {
      held_at_power_up_ = true;
      ev = Event::HeldAtPowerUp;
    }
  }

  if (!armed_) {
    if (pressed) {
      released_seen_ = false;
      return ev;
    }
    if (!released_seen_) {
      released_seen_ = true;
      released_since_ms_ = now_ms;
    }
    if (now_ms - released_since_ms_ >= kArmReleasedMs) {
      armed_ = true;
      if (held_at_power_up_) ev = Event::Armed;
    }
    return ev;
  }

  if (pressed && !down_) {
    down_ = true;
    wipe_fired_ = false;
    down_since_ms_ = now_ms;
    return Event::None;
  }
  if (pressed && down_) {
    const uint64_t held = now_ms - down_since_ms_;
    if (held >= kWipeHoldMs) {
      if (wipe_fired_) return Event::None;
      wipe_fired_ = true;
      return Event::Wipe;
    }
    if (held >= kWipeWarningMs) return Event::WipeWarning;
    return Event::None;
  }
  if (!pressed && down_) {
    down_ = false;
    const uint64_t held = now_ms - down_since_ms_;
    if (held >= kShortPressMinMs && held < kShortPressMaxMs) return Event::ShortPress;
  }
  return Event::None;
}

}  // namespace wlc
