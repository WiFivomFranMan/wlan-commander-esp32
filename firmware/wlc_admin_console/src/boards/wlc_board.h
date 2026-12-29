/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// What the shared code may ask of a board: screen, touch, battery, sound and a second button.
// Each board implements Driver in its own folder. Boards with a screen set WLC_HAS_SCREEN in
// their pins.h; every other build gets driver() == nullptr and no display code.

#pragma once

#include <cstdint>

namespace wlc {
namespace board {

struct Screen {
  uint16_t width = 0;   // as drawn, after the board's own rotation
  uint16_t height = 0;
  uint8_t x_align = 1;  // redraw areas must start and end on this many pixels
};

struct Battery {
  bool present = false;
  int percent = -1;  // -1: unknown
  uint16_t millivolts = 0;
  bool charging = false;
  bool full = false;
  bool external_power = false;
};

class Driver {
 public:
  virtual ~Driver() = default;

  // Called once, early in setup(). The backlight stays off until backlight() is called.
  virtual bool begin() = 0;
  virtual Screen screen() const = 0;

  // Draws RGB565 pixels in the CPU's byte order. The buffer is free again when this returns, and
  // the board may have changed its contents.
  virtual void draw(int x, int y, int w, int h, uint16_t* pixels) = 0;
  virtual void backlight(uint8_t level) = 0;  // 0 = off, 255 = brightest
  virtual void panel_sleep(bool asleep) { (void)asleep; }
  // Turns the picture and the touch coordinates by 180 degrees. False: this board cannot.
  virtual bool set_upside_down(bool on) { (void)on; return false; }

  // True while a finger is down. Without calibration, x and y are screen pixels when
  // touch_is_calibrated() is true, and raw controller values otherwise.
  virtual bool touch(int32_t& x, int32_t& y) = 0;
  virtual bool touch_present() const = 0;
  virtual bool touch_is_calibrated() const { return false; }

  virtual bool battery(Battery& out) { (void)out; return false; }

  // Sound. tone() blocks and is called from a task of its own, between sound_on() and sound_off().
  virtual bool has_sound() const { return false; }
  virtual void sound_on() {}
  virtual void sound_off() {}
  virtual void tone(uint32_t hz, uint32_t ms, int16_t amplitude, const volatile bool& stop) {
    (void)hz; (void)ms; (void)amplitude; (void)stop;
  }

  // A button other than BOOT, held right now. The screen uses it to wake and to go dark.
  virtual bool side_button() { return false; }
};

Driver* driver();  // nullptr on boards without a screen

// The status light. Does nothing on boards that have none.
void status_light(uint8_t red, uint8_t green, uint8_t blue);

}  // namespace board
}  // namespace wlc
