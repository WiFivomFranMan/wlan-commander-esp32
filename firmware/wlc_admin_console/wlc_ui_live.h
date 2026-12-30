/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// The live view: what a serial port receives, as text on the screen. It only shows; it never
// sends anything to the port. Part of the touch screen (wlc_ui.h).

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace wlc {
namespace ui {

// Safe from any task. Keeps the last lines of every port, also while no live view is open.
void live_feed(const std::string& port, const uint8_t* data, size_t len);

// These run where LVGL runs.
void live_build(int width, int height);
void live_open(const std::string& port);
void live_close();
bool live_is_open();
void live_set_title(const std::string& settings);  // for example "9600 8N1"
const std::string& live_port();
void live_forget();                           // forgets the text of every port
void live_forget_port(const std::string& port);
void live_keep(bool on);                      // off: nothing is kept, and what was kept is forgotten
void live_poll(bool visible);

}  // namespace ui
}  // namespace wlc
