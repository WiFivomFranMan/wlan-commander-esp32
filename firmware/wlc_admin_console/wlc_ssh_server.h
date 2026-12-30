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

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace wlc {

struct SshServerDeps {
  ConfigStore* cfg = nullptr;
  SerialMux* mux = nullptr;
  FlightRecorder* flight_log = nullptr;
  ControlRpc* rpc = nullptr;
  LoginRateLimiter* rate_limiter = nullptr;
  std::function<void(uint32_t)> on_identify;
  uint32_t userauth_timeout_ms = 60000;
  bool has_screen = false;  // the menu then has an item for the live view
};

class SshServer {
 public:
  static constexpr int kMaxConcurrentSessions = 3;

  explicit SshServer(SshServerDeps deps = {});
  ~SshServer();

  SshServer(const SshServer&) = delete;
  SshServer& operator=(const SshServer&) = delete;

  void set_deps(SshServerDeps deps) { deps_ = std::move(deps); }
  bool start(const std::string& bind_ip, uint16_t port);
  void stop();

  bool is_running() const { return running_.load(); }
  uint16_t bound_port() const { return bound_port_.load(); }
  int active_session_count() const { return active_sessions_.load(); }

 private:
  void accept_loop();
  void handle_client_socket(int client_fd, std::string peer_ip);

  SshServerDeps deps_;
  std::atomic<bool> running_{false};
  std::atomic<bool> accept_active_{false};
  std::atomic<uint16_t> bound_port_{0};
  std::atomic<int> active_sessions_{0};
  std::atomic<int> listen_fd_{-1};

#if WLC_TARGET_HOST
  std::thread accept_thread_;
  std::mutex threads_mu_;
  std::vector<std::thread> client_threads_;
#else
  void* accept_task_handle_ = nullptr;
#endif
};

// Exposed helper for unit testing picocom command parsing
bool parse_picocom_exec_command(const std::string& cmd, uint32_t& out_baud, std::string& out_port);
bool enable_ssh_socket_keepalive(int fd);

}  // namespace wlc
