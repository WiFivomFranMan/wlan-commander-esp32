/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_ctl_rpc.h"
#include "wlc_platform.h"
#include "wlc_serial_mux.h"

#include <functional>
#include <string>

namespace wlc {

using UsbLineCallback = std::function<void(const std::string& line, std::function<void(const std::string&)> reply_fn)>;

class UsbSubsystemS3 {
 public:
  UsbSubsystemS3() = default;
  ~UsbSubsystemS3();

  bool begin(const std::string& usb_role, SerialMux* mux, ControlRpc* rpc, UsbLineCallback on_cdc_line);
  void poll();
  bool hid_type(const std::string& text, bool send_enter);

  std::string active_role() const { return active_role_; }
  bool ncm_link_up() const { return ncm_link_up_; }
  std::string ncm_ip() const { return ncm_ip_; }

 private:
  std::string active_role_;
  bool ncm_link_up_ = false;
  std::string ncm_ip_;
  UsbLineCallback on_cdc_line_;
};

// Writes a debug line to the USB CDC serial port when one is active
// (device_composite or device_hid_kvm). No-op otherwise.
void usb_cdc_log(const char* line);

}  // namespace wlc
