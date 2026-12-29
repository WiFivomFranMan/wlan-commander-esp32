/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// LCDwiki / Hosyond ES3C35P. By slientnight; see docs/es3c35p-hardware.md. Only GPIO 45 and 46 are free: one
// serial port, RX on 46 and TX on 45, so the MAX3232 never drives strapping pin 45 at power-up.

#pragma once

#define WLC_HAS_SCREEN 1
#define WLC_MODEL_NAME "WLAN Commander ESP32-S3 Console (LCDwiki ES3C35P)"

// The only USB-C port is the chip's own USB. It must start as a device, or the computer sees nothing.
#define WLC_DEFAULT_USB_ROLE "device_composite"

#define WLC_BOOT_BTN_GPIO 0
#define WLC_RGB_LED_GPIO 40
#define WLC_UART1_DEFAULT_TX 45
#define WLC_UART1_DEFAULT_RX 46
#define WLC_UART1_DEFAULT_RTS -1
#define WLC_UART1_DEFAULT_CTS -1
#define WLC_UART2_DEFAULT_TX -1
#define WLC_UART2_DEFAULT_RX -1
#define WLC_BATTERY_ADC_GPIO 8
#define WLC_I2S_MCLK 17
#define WLC_I2S_BCLK 18
#define WLC_I2S_WS 21
#define WLC_I2S_DOUT 15
