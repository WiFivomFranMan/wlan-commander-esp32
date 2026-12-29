/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// ESP32-S3 N16R8 development board without a screen (Hosyond and alike).

#pragma once

#define WLC_MODEL_NAME "WLAN Commander ESP32-S3 Console (N16R8)"
#define WLC_DEFAULT_USB_ROLE "otg_host_vcp"
#define WLC_BOOT_BTN_GPIO 0
#define WLC_RGB_LED_GPIO 48
#define WLC_UART1_DEFAULT_TX 17
#define WLC_UART1_DEFAULT_RX 18
#define WLC_UART1_DEFAULT_RTS 15
#define WLC_UART1_DEFAULT_CTS 16
#define WLC_UART2_DEFAULT_TX 15
#define WLC_UART2_DEFAULT_RX 16
