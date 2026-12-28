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
  #define WLC_MODEL_NAME "WLAN Commander ESP32-S3 Console (N16R8)"
  #define WLC_BOOT_BTN_GPIO 0
  #if defined(WLC_BOARD_ES3C35P)
    // LCDWiki ES3C35P 3.5" touch board. See docs/es3c35p-hardware.md.
    // Only GPIO 45/46 are free. One serial port: RX on 46 and TX on 45, so
    // the MAX3232 output never drives strapping pin 45 at power-up.
    #define WLC_RGB_LED_GPIO 40
    #define WLC_UART1_DEFAULT_TX 45
    #define WLC_UART1_DEFAULT_RX 46
    #define WLC_UART1_DEFAULT_RTS -1
    #define WLC_UART1_DEFAULT_CTS -1
    #define WLC_UART2_DEFAULT_TX -1
    #define WLC_UART2_DEFAULT_RX -1
  #elif defined(WLC_BOARD_ES3C28P)
    // Hosyond/LCDWiki ES3C28P 2.8" touch board. See docs/es3c28p-hardware.md.
    // GPIO 15-18 are touch I2C/INT/RST and GPIO 48 is SD data, so the
    // DevKitC pin map cannot be used. Serial ports use the expansion header.
    #define WLC_RGB_LED_GPIO 42
    #define WLC_UART1_DEFAULT_TX 14
    #define WLC_UART1_DEFAULT_RX 21
    #define WLC_UART1_DEFAULT_RTS -1
    #define WLC_UART1_DEFAULT_CTS -1
    #define WLC_UART2_DEFAULT_TX 2
    #define WLC_UART2_DEFAULT_RX 3
  #else
    #define WLC_RGB_LED_GPIO 48
    #define WLC_UART1_DEFAULT_TX 17
    #define WLC_UART1_DEFAULT_RX 18
    #define WLC_UART1_DEFAULT_RTS 15
    #define WLC_UART1_DEFAULT_CTS 16
    #define WLC_UART2_DEFAULT_TX 15
    #define WLC_UART2_DEFAULT_RX 16
  #endif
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

// Factory-default USB role. Boards whose only USB-C port is the chip's native
// USB must default to a device role, or the port turns into a USB host at
// boot and the computer sees no serial port or network adapter.
#ifndef WLC_DEFAULT_USB_ROLE
  #if defined(WLC_BOARD_ES3C28P) || defined(WLC_BOARD_ES3C35P)
    #define WLC_DEFAULT_USB_ROLE "device_composite"
  #else
    #define WLC_DEFAULT_USB_ROLE "otg_host_vcp"
  #endif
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
