/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 *
 * Touchscreen UI layer for the ES3C28P 2.8" board (build with
 * -DWLC_BOARD_ES3C28P=1). On every other target these calls compile to
 * nothing, so the main firmware does not need #if guards around them.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "wlc_platform.h"

#if defined(WLC_BOARD_ES3C28P) && WLC_TARGET_S3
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
  std::string security_tier;
  bool provisioned = false;
  std::string deployment_mode;
  std::vector<PortRow> ports;
};

#if WLC_HAS_UI
void begin();                      // display, touch, LVGL, tab bar
void update(const Snapshot& snap); // call about once per second
void poll();                       // call every loop() pass
#else
inline void begin() {}
inline void update(const Snapshot&) {}
inline void poll() {}
#endif

}  // namespace ui
}  // namespace wlc
