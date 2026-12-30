/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// Guards the touch screen with a PIN: five tries, then a wait that doubles. No Arduino code, so the
// host tests cover it.

#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace wlc {

class ScreenLock {
 public:
  using Load = std::function<uint32_t()>;
  using Save = std::function<void(uint32_t)>;

  // The number of wrong tries is kept over a restart, or pulling the plug would end every wait.
  void begin(Load load, Save save, uint64_t now_ms);

  uint32_t wait_seconds(uint64_t now_ms) const;  // 0: a try is allowed
  // Counts the try before the PIN is checked, so that a restart in between does not hide it.
  bool start_try(uint64_t now_ms);
  void finish_try(bool right, uint64_t now_ms);

  bool unlocked() const { return unlocked_; }
  void lock() { unlocked_ = false; }

  static constexpr uint32_t kFreeTries = 5;
  static constexpr uint32_t kFirstWaitSec = 30;
  static constexpr uint32_t kLongestWaitSec = 3600;

 private:
  void set_wait(uint64_t now_ms);

  Save save_;
  uint32_t wrong_ = 0;
  uint64_t wait_until_ms_ = 0;
  bool unlocked_ = false;
};

}  // namespace wlc
