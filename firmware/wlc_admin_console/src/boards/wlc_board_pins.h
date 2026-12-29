/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// The only place that picks a board. A new board adds one line here, one folder beside this file
// and one target in build.sh.

#pragma once

#if defined(WLC_BOARD_WAVESHARE_S3_TOUCH_LCD_35)
  #include "waveshare_s3_touch_lcd_35/pins.h"
#elif defined(WLC_BOARD_ES3C28P)
  #include "lcdwiki_es3c28p/pins.h"
#elif defined(WLC_BOARD_ES3C35P)
  #include "lcdwiki_es3c35p/pins.h"
#else
  #include "generic_s3_n16r8_pins.h"
#endif

#ifndef WLC_HAS_SCREEN
  #define WLC_HAS_SCREEN 0
#endif
