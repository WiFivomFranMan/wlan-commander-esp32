/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_config.h"
#include "wlc_crypto_auth.h"
#include "wlc_ctl_rpc.h"
#include "wlc_platform.h"
#include "wlc_serial_mux.h"

#include <cstdint>
#include <string>

namespace wlc {

constexpr const char* kWlcBleServiceUuid = "57574c43-0001-4a50-8000-000053000001";
constexpr const char* kWlcBleCharConsole = "57574c43-0002-4a50-8000-000053000001";
constexpr const char* kWlcBleCharStatus  = "57574c43-0003-4a50-8000-000053000001";
constexpr const char* kWlcBleCharCtl     = "57574c43-0004-4a50-8000-000053000001";

class WirelessSubsystem {
 public:
  WirelessSubsystem() = default;
  ~WirelessSubsystem();

  void begin(ConfigStore* cfg, SerialMux* mux, FlightRecorder* flight_log,
             ControlRpc* rpc, LoginRateLimiter* rate_limiter);
  void apply_config(bool usb_net_up, const std::string& usb_net_ip);
  void poll(uint64_t now_ms);

  void trigger_identify(uint32_t duration_ms);
  size_t mesh_peer_count() const;
  std::string network_summary() const;
  bool has_ip_interface() const;
  std::string active_ip() const;

 private:
  void init_ble();
  void update_ble_name();
  void apply_wifi_and_mesh();
  void update_web_server(bool usb_net_up, const std::string& usb_net_ip);
  void update_led(uint64_t now_ms);

  ConfigStore* cfg_ = nullptr;
  SerialMux* mux_ = nullptr;
  FlightRecorder* flight_log_ = nullptr;
  ControlRpc* rpc_ = nullptr;
  LoginRateLimiter* rate_limiter_ = nullptr;

  bool ble_started_ = false;
  std::string ble_name_;
  bool mdns_started_ = false;
  bool web_started_ = false;
  bool mesh_started_ = false;
  bool usb_net_up_ = false;
  std::string usb_net_ip_;
  uint64_t identify_until_ms_ = 0;
  uint64_t last_status_notify_ms_ = 0;
  uint64_t last_mesh_beacon_ms_ = 0;
  uint64_t last_led_ms_ = 0;
};

}  // namespace wlc
