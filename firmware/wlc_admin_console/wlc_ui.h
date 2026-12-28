/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 *
 * Touchscreen UI layer for the ES3C28P 2.8" and ES3C35P 3.5" boards (build
 * with -DWLC_BOARD_ES3C28P=1 or -DWLC_BOARD_ES3C35P=1). On every other target these calls compile to
 * nothing, so the main firmware does not need #if guards around them.
 *
 * Safety rules (docs/es3c28p-ui-decisions.md): the screen shows status and
 * public pairing data only. It never shows or changes keys, passwords,
 * Wi-Fi/mesh secrets or the security tier.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "wlc_platform.h"

#if (defined(WLC_BOARD_ES3C28P) || defined(WLC_BOARD_ES3C35P)) && WLC_TARGET_S3
  #define WLC_HAS_UI 1
#else
  #define WLC_HAS_UI 0
#endif

namespace wlc {
namespace ui {

struct PortRow {
  std::string path;       // "/dev/ttyS1"
  uint32_t baud = 0;
  bool online = false;
  uint64_t rx_bytes = 0;
  uint64_t tx_bytes = 0;
};

// Read-only snapshot the main loop hands to the UI. The UI never reaches
// into config or serial state directly.
struct Snapshot {
  std::string hostname;
  std::string serial;
  std::string security_tier;
  bool provisioned = false;
  bool pending_confirm = false;
  uint32_t confirm_remaining_sec = 0;  // 90 s commit-confirm window
  std::string deployment_mode;
  std::string usb_role;
  std::string usb_ip;            // set when the USB network adapter is up
  std::string network;           // network_summary()
  std::string ssh_fingerprint;   // public host key fingerprint (SHA256:...)
  std::vector<PortRow> ports;
};

// Low-risk actions the screen may trigger.
struct Actions {
  std::function<void(uint32_t ms)> identify;
  std::function<void()> stop_identify;
};

#if WLC_HAS_UI
void begin(const Actions& actions);  // display, touch, LVGL, screens
void update(const Snapshot& snap);   // call about once per second
void poll();                         // call every loop() pass
void find_tone();                    // play the find-me beeps (non-blocking)
void find_tone_stop();               // cut the beeps short
#else
inline void begin(const Actions&) {}
inline void update(const Snapshot&) {}
inline void poll() {}
inline void find_tone() {}
inline void find_tone_stop() {}
#endif

}  // namespace ui
}  // namespace wlc
