/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace wlc {

// The physical BOOT button: a short press opens the 60 s USB provisioning window, a 10 s hold
// factory-wipes the board.
//
// Power-up guard: the button is ignored until it has read released for kArmReleasedMs without
// a break. A pin already low at boot is never counted as a press, so it cannot open the window
// or start the wipe countdown.
//
// Why: GPIO0 is also the auto-reset circuit's IO0 line, driven by the USB-serial chip's DTR/RTS.
// On 2026-12-19 an under-powered hub let the host's line state hold GPIO0 low. Each board
// counted 10 s, wiped itself, and restarted. A software restart does not re-sample strapping
// pins, so the firmware came straight back up with GPIO0 still low, counted another 10 s and
// wiped again, every boot. The first wipe is indistinguishable from a person holding BOOT and
// still happens; the guard stops the repeats. (A power-on or EN reset with GPIO0 low enters the
// ROM download mode instead, so the firmware never runs in that case.)
class BootButton {
 public:
  static constexpr uint64_t kArmReleasedMs = 200;
  static constexpr uint64_t kShortPressMinMs = 40;
  static constexpr uint64_t kShortPressMaxMs = 2500;
  static constexpr uint64_t kWipeWarningMs = 3000;
  static constexpr uint64_t kWipeHoldMs = 10000;

  enum class Event {
    None,
    HeldAtPowerUp,  // reported once: the pin was low on the first poll, so the button is disarmed
    Armed,          // reported once: released long enough after a held-at-boot start
    ShortPress,     // released after 40 ms to 2.5 s: open the provisioning window
    WipeWarning,    // every poll from 3 s of holding until the wipe
    Wipe,           // held 10 s: factory wipe now (reported once per press)
  };

  // Call every loop with the raw pin state (true = pressed, i.e. LOW).
  Event update(bool pressed, uint64_t now_ms);

  bool armed() const { return armed_; }

 private:
  bool started_ = false;
  bool armed_ = false;
  bool held_at_power_up_ = false;
  bool released_seen_ = false;
  uint64_t released_since_ms_ = 0;
  bool down_ = false;
  bool wipe_fired_ = false;
  uint64_t down_since_ms_ = 0;
};

}  // namespace wlc
