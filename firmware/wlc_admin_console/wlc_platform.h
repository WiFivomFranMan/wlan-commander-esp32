/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

#ifndef WLC_FW_GIT
#define WLC_FW_GIT "nogit"
#endif

#define WLC_FW_VERSION_PREFIX "2026.12.19"
#define WLC_FW_VERSION WLC_FW_VERSION_PREFIX "+" WLC_FW_GIT

// WLC_PRODUCT_NAME is how the app and other programs recognise a console: esp32-s3-console or
// esp32-c5-console, also on boards with a screen. A board's own pins.h names its model, never the
// product. Never change these two texts.
#if defined(WLC_HOST_TEST)
  #define WLC_TARGET_HOST 1
  #define WLC_TARGET_S3 0
  #define WLC_TARGET_C5 0
  #ifndef WLC_PRODUCT_NAME
    #define WLC_PRODUCT_NAME "esp32-s3-console"
  #endif
  #ifndef WLC_MODEL_NAME
    #define WLC_MODEL_NAME "WLAN Commander ESP32-S3 Console (N16R8)"
  #endif
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
  #define WLC_TARGET_HOST 0
  #define WLC_TARGET_S3 1
  #define WLC_TARGET_C5 0
  #define WLC_PRODUCT_NAME "esp32-s3-console"
  #include "src/boards/wlc_board_pins.h"  // model name, pins and USB role of the board
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
  #define WLC_TARGET_HOST 0
  #define WLC_TARGET_S3 0
  #define WLC_TARGET_C5 1
  #define WLC_PRODUCT_NAME "esp32-c5-console"
  #define WLC_MODEL_NAME "WLAN Commander ESP32-C5 Console"
  #define WLC_BOOT_BTN_GPIO 28
  #define WLC_RGB_LED_GPIO 27
  #define WLC_UART1_DEFAULT_TX 5
  #define WLC_UART1_DEFAULT_RX 4
  #define WLC_UART1_DEFAULT_RTS -1
  #define WLC_UART1_DEFAULT_CTS -1
  #define WLC_UART2_DEFAULT_TX -1
  #define WLC_UART2_DEFAULT_RX -1
#else
  #error "Unsupported target: define WLC_HOST_TEST or build for ESP32-S3 / ESP32-C5"
#endif

// Factory-default USB role. Boards whose only USB-C port is the chip's own USB set a device role in
// their pins.h: as a USB host the port would show the computer nothing.
#ifndef WLC_DEFAULT_USB_ROLE
  #define WLC_DEFAULT_USB_ROLE "otg_host_vcp"
#endif

namespace wlc {

uint64_t monotonic_ms();
uint64_t monotonic_sec();
void random_bytes(uint8_t* out, size_t len);
std::string device_serial_hex();
std::string default_boot_id_hex();
void secure_zero(void* ptr, size_t len);
bool constant_time_eq(const void* a, const void* b, size_t len);
bool constant_time_eq_str(const std::string& a, const std::string& b);

std::string hex_encode(const uint8_t* data, size_t len);
bool hex_decode(const std::string& hex, std::vector<uint8_t>& out);

std::string base64_encode(const uint8_t* data, size_t len, bool pad = true);
bool base64_decode(const std::string& in, std::vector<uint8_t>& out);

}  // namespace wlc
