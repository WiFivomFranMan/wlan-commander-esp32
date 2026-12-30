/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 *
 * Written by slientnight (github.com/slientnight/wlan-commander-esp32, MIT).
 *
 * Touchscreen UI for boards whose pins.h sets WLC_HAS_SCREEN; it reaches the hardware only through
 * board::Driver. On every other target these calls compile to nothing, so the main firmware does not
 * need #if guards around them.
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

#if WLC_TARGET_S3 && WLC_HAS_SCREEN
  #define WLC_HAS_UI 1
#else
  #define WLC_HAS_UI 0
#endif

// Development only: answers WLCSHOT (the picture), WLCTAP and WLCDRAG on the USB serial port and
// repeats the start-up log there. Anyone with a cable could read the screen: never in a release.
#ifndef WLC_SCREEN_DEBUG
  #define WLC_SCREEN_DEBUG 0
#endif

namespace wlc {
namespace ui {

struct PortRow {
  std::string path;       // "/dev/ttyS1"
  uint32_t baud = 0;
  uint8_t data_bits = 8;
  char parity = 'N';
  uint8_t stop_bits = 1;
  uint32_t suggested_baud = 0;  // auto-baud guess, 0 if none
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
  // Settings the screen shows or changes (no secrets)
  bool pending_mine = false;        // the pending change was made on this screen
  bool stealth_led = false;
  bool ble_long_range = false;
  bool hotspot_ready = false;       // hotspot name and password already saved
  bool wifi_ready = false;          // a Wi-Fi network already saved
  std::string ap_ssid;
  std::string sta_ssid;
  std::string active_ip;            // hotspot or Wi-Fi address, if any
  bool web_console_enabled = false;
  std::string web_certificate;      // SHA-256 as hex, empty while the web page is off
  uint16_t ssh_port = 22;
  bool usb_connected = false;       // a USB host has the device enumerated
  std::string fw_version;
  std::string screen_lock;          // pin | none, empty: never chosen
  size_t screen_lock_stamp = 0;     // another number after every change of the lock or its PIN
};

// Low-risk actions the screen may trigger.
struct Actions {
  std::function<void(uint32_t ms)> identify;
  std::function<void()> stop_identify;
  // Stage a config patch (JSON). auto_confirm commits it at once; otherwise
  // the 90 s commit-confirm window applies.
  std::function<bool(const std::string& patch, bool auto_confirm, std::string& err)> stage;
  std::function<bool()> confirm;   // keep a change this screen staged
  std::function<bool()> rollback;  // undo any pending change
  std::function<bool(const std::string& path, uint32_t baud, uint8_t bits, char parity, uint8_t stop)> port_live;
  std::function<void()> reboot;
  std::function<bool(const std::string& pin)> check_screen_pin;  // slow: called from a task of its own
};

#if WLC_HAS_UI
void begin(const Actions& actions);  // display, touch, LVGL, screens
void update(const Snapshot& snap);   // call about once per second
void poll();                         // call every loop() pass
void find_me(uint32_t ms);           // flash the screen and beep; 0 stops both
void notice(const char* text);       // a short message for the person at the board
void wipe_warning();                 // call while BOOT is held long enough to become a wipe
bool debug_line(const std::string& line, const std::function<void(const std::string&)>& reply);
bool consume_boot_press();           // true if the screen was waiting for BOOT
#else
inline void begin(const Actions&) {}
inline void update(const Snapshot&) {}
inline void poll() {}
inline void find_me(uint32_t) {}
inline void notice(const char*) {}
inline void wipe_warning() {}
inline bool debug_line(const std::string&, const std::function<void(const std::string&)>&) { return false; }
inline bool consume_boot_press() { return false; }
#endif

}  // namespace ui
}  // namespace wlc
