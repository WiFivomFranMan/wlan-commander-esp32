/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// The board's web page without its network part: sign-in, sessions, every request, and the text on
// its way between the serial ports and open pages. wlc_web_server.cpp carries it over HTTPS. No
// Arduino code, so the host tests cover it.

#pragma once

#include "wlc_config.h"
#include "wlc_crypto_auth.h"
#include "wlc_ctl_rpc.h"
#include "wlc_serial_mux.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace wlc {

struct WebRequest {
  bool post = false;
  std::string path;    // without the query
  std::string query;
  std::string cookie;
  std::string csrf;    // header X-WLC-CSRF
  std::string origin;
  std::string host;
  std::string body;
  std::string peer;    // address of the browser
};

struct WebReply {
  int status = 200;
  std::string type = "application/json";
  std::string body;
  std::string set_cookie;
};

struct WebApiDeps {
  ConfigStore* cfg = nullptr;
  SerialMux* mux = nullptr;
  ControlRpc* rpc = nullptr;
  LoginRateLimiter* rate_limiter = nullptr;
  std::function<void()> on_renamed;  // the name reaches Bluetooth without setting up the Wi-Fi again
  std::function<void()> restart;
  bool has_screen = false;
};

class WebApi {
 public:
  static constexpr size_t kMaxBody = 4096;
  static constexpr size_t kMaxLinks = 3;
  static constexpr size_t kMaxQueue = 65536;       // text waiting for one page
  static constexpr uint64_t kSessionMs = 900000;   // ends 15 minutes after the last request
  static constexpr uint64_t kSilentLinkMs = 20000; // a page without a WebSocket asks far more often

  void begin(WebApiDeps deps);
  void set_certificate(const std::string& sha256_hex);
  std::string certificate() const;

  WebReply handle(const WebRequest& req, uint64_t now_ms);

  // One link per open page. A signed-in page asks for it (/api/link) and gets a key. A WebSocket names
  // that key first; without it, it gets nothing. 0: no such key, or it was used already.
  uint32_t attach_link(const std::string& key, uint64_t now_ms);
  void close_link(uint32_t link);
  bool link_alive(uint32_t link, uint64_t now_ms);  // false: signed out meanwhile, close it
  // To the ports: the number of the port, then the text.
  void link_input(uint32_t link, const uint8_t* data, size_t len, uint64_t now_ms);
  // To the page, any number of pieces: number of the port, length (2 bytes, high first), text.
  std::string link_output(uint32_t link, size_t max_bytes);
  bool output_waiting() const;

  void on_serial(const std::string& port, const uint8_t* data, size_t len);
  void sign_everybody_out();

 private:
  struct Session {
    std::string sid, csrf, role;
    size_t stamp = 0;  // of the password it was opened with: a new password ends it
    uint64_t expires_ms = 0;
  };
  struct Link {
    uint32_t id = 0;
    std::string sid, key;
    bool pushed = false;  // has a WebSocket; without one the page asks with /api/rx
    std::string out;
    bool lost = false;
    uint64_t last_ms = 0;
  };

  size_t password_stamp(const std::string& role) const;
  bool session_of(const std::string& cookie, uint64_t now_ms, Session& out);
  uint8_t port_number(const std::string& path);
  static void put_piece(std::string& out, uint8_t port, const char* data, size_t len);

  WebReply login(const WebRequest& req, uint64_t now_ms);
  WebReply state(const Session& s);
  WebReply settings(const JsonValue& req, Session& s);
  WebReply port_speed(const JsonValue& req, const Session& s, uint64_t now_ms);

  WebApiDeps deps_;
  mutable std::mutex mu_;  // guards everything below; nothing else is called while it is held
  std::vector<Session> sessions_;
  std::vector<Link> links_;
  std::vector<std::string> port_numbers_;  // a port keeps its number until the board restarts
  std::string certificate_;
  uint32_t next_link_ = 1;
};

// The address of the encrypted page for a request that came without encryption.
std::string https_location(const std::string& http_request_head, const std::string& own_ip);

}  // namespace wlc
