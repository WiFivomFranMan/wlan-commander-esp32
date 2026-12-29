/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// LCDwiki / Hosyond ES3C28P. By slientnight; see docs/es3c28p-hardware.md. GPIO 15 to 18 are touch and 48 is the
// memory card, so the serial ports use the expansion header.

#pragma once

#define WLC_HAS_SCREEN 1
#define WLC_MODEL_NAME "WLAN Commander ESP32-S3 Console (LCDwiki ES3C28P)"

// The only USB-C port is the chip's own USB. It must start as a device, or the computer sees nothing.
#define WLC_DEFAULT_USB_ROLE "device_composite"

#define WLC_BOOT_BTN_GPIO 0
#define WLC_RGB_LED_GPIO 42
#define WLC_UART1_DEFAULT_TX 14
#define WLC_UART1_DEFAULT_RX 21
#define WLC_UART1_DEFAULT_RTS -1
#define WLC_UART1_DEFAULT_CTS -1
#define WLC_UART2_DEFAULT_TX 2
#define WLC_UART2_DEFAULT_RX 3
#define WLC_BATTERY_ADC_GPIO 9
#define WLC_I2S_MCLK 4
#define WLC_I2S_BCLK 5
#define WLC_I2S_WS 7
#define WLC_I2S_DOUT 8
