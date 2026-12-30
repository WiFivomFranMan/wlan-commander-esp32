/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_live_lock.h"

#include <algorithm>

namespace wlc {

void LiveViewLock::begin(Load load, Save save, uint64_t now_ms) {
  save_ = std::move(save);
  wrong_ = load ? load() : 0;
  unlocked_ = false;
  set_wait(now_ms);
}

void LiveViewLock::set_wait(uint64_t now_ms) {
  wait_until_ms_ = 0;
  if (wrong_ < kFreeTries) return;
  const uint32_t doublings = std::min<uint32_t>(wrong_ - kFreeTries, 12);
  const uint64_t seconds = std::min<uint64_t>(kLongestWaitSec, static_cast<uint64_t>(kFirstWaitSec) << doublings);
  wait_until_ms_ = now_ms + seconds * 1000;
}

uint32_t LiveViewLock::wait_seconds(uint64_t now_ms) const {
  return now_ms >= wait_until_ms_ ? 0 : static_cast<uint32_t>((wait_until_ms_ - now_ms + 999) / 1000);
}

bool LiveViewLock::start_try(uint64_t now_ms) {
  if (wait_seconds(now_ms) > 0) return false;
  if (wrong_ < UINT32_MAX) wrong_++;
  if (save_) save_(wrong_);
  return true;
}

void LiveViewLock::finish_try(bool right, uint64_t now_ms) {
  unlocked_ = right;
  if (right) {
    wrong_ = 0;
    if (save_) save_(0);
  }
  set_wait(now_ms);
}

}  // namespace wlc
