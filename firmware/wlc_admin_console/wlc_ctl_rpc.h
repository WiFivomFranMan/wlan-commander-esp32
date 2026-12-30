/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_config.h"
#include "wlc_flight_recorder.h"
#include "wlc_json.h"
#include "wlc_serial_mux.h"

#include <cstdint>
#include <functional>
#include <string>

namespace wlc {

enum class RpcTransport {
  PhysicalUsb,
  SshExec,
  BleAuth,
  WebAuth,
};

struct RpcContext {
  RpcTransport transport = RpcTransport::PhysicalUsb;
  bool authenticated = false;
  std::string role;  // "admin" | "smarthands" | ""
  bool boot_window_active = false;
  uint64_t now_ms = 0;
};

struct RpcSideEffects {
  std::function<void(uint32_t duration_ms)> on_identify;
  std::function<bool(const std::string& text, bool send_enter)> on_hid_type;
  std::function<void()> on_config_applied;
  std::function<size_t()> get_mesh_peer_count;
  std::function<std::string()> get_network_summary;
  bool has_screen = false;  // info says so, and the setup page asks for the screen's PIN
  std::function<std::string()> get_web_certificate = nullptr;
};

class ControlRpc {
 public:
  ControlRpc(ConfigStore* cfg, SerialMux* mux, FlightRecorder* flight_log);

  void set_side_effects(RpcSideEffects effects) { effects_ = std::move(effects); }
  void set_usb_pipe_limit_reached(bool reached) { usb_pipe_limit_reached_ = reached; }
  bool usb_pipe_limit_reached() const { return usb_pipe_limit_reached_; }

  std::string handle_json(const std::string& json_payload, const RpcContext& ctx);
  std::string format_status_line(uint64_t now_ms) const;
  std::string format_identity_probe() const;
  std::string format_release_info() const;

 private:
  static JsonValue error_resp(const std::string& err, const std::string& detail = "");
  static bool can_admin(const RpcContext& ctx, bool unprovisioned, bool allow_boot_window);
  static bool can_operator(const RpcContext& ctx);

  ConfigStore* cfg_;
  SerialMux* mux_;
  FlightRecorder* flight_log_;
  RpcSideEffects effects_;
  bool usb_pipe_limit_reached_ = false;
};

}  // namespace wlc
