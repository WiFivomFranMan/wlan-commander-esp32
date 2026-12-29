/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_board.h"

#include "wlc_board_pins.h"

#if defined(ARDUINO)
#include <Arduino.h>
#endif

namespace wlc {
namespace board {

#if !WLC_HAS_SCREEN
Driver* driver() { return nullptr; }
#endif

void status_light(uint8_t red, uint8_t green, uint8_t blue) {
#if defined(CONFIG_IDF_TARGET_ESP32C5)
  neopixelWrite(27, red, green, blue);
#elif defined(ARDUINO)
  if (WLC_RGB_LED_GPIO >= 0) neopixelWrite(WLC_RGB_LED_GPIO, red, green, blue);
#else
  (void)red; (void)green; (void)blue;
#endif
}

}  // namespace board
}  // namespace wlc
