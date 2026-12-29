/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// Waveshare ESP32-S3-Touch-LCD-3.5 (ST7796 panel; not the 3.5B). See boards/waveshare-s3-touch-lcd-3.5.
// Source: Waveshare's schematic of the board.

#pragma once

#define WLC_HAS_SCREEN 1
#define WLC_MODEL_NAME "WLAN Commander ESP32-S3 Console (Waveshare Touch LCD 3.5)"

// The only USB-C port is the chip's own USB. As a USB host it would hide the board from the
// computer that sets it up, and it cannot feed 5 V to a console cable.
#define WLC_DEFAULT_USB_ROLE "device_composite"

#define WLC_BOOT_BTN_GPIO 0   // also the motion sensor's INT1, which the driver keeps off
#define WLC_RGB_LED_GPIO -1   // no status light

// 2x16 header, shared with the camera socket: no camera may be fitted.
#define WLC_UART1_DEFAULT_TX 17   // header pin 16
#define WLC_UART1_DEFAULT_RX 18   // header pin 18
#define WLC_UART1_DEFAULT_RTS 40  // header pin 11
#define WLC_UART1_DEFAULT_CTS 41  // header pin 13
#define WLC_UART2_DEFAULT_TX 47   // header pin 21
#define WLC_UART2_DEFAULT_RX 48   // header pin 23

namespace wlc {
namespace board {
namespace waveshare35 {
constexpr int kLcdMosi = 1, kLcdMiso = 2, kLcdDc = 3, kLcdClk = 5, kLcdBacklight = 6;
constexpr int kI2cSda = 8, kI2cScl = 7;
constexpr int kI2sMclk = 12, kI2sBclk = 13, kI2sWs = 15, kI2sDout = 16;
// I2C addresses
constexpr int kExpander = 0x20, kPower = 0x34, kTouch = 0x38, kCodec = 0x18, kMotion = 0x6B;
// Pins of the TCA9554 expander
constexpr int kExpReset = 1, kExpPowerButton = 6, kExpAmplifier = 7;
}  // namespace waveshare35
}  // namespace board
}  // namespace wlc
