/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_web_api.h"

#include <algorithm>
#include <cctype>

namespace wlc {

namespace {

constexpr const char* kCookie = "wlc_sid=";

WebReply error(int status, const char* code) {
  WebReply r;
  r.status = status;
  r.body = std::string("{\"ok\":false,\"error\":\"") + code + "\"}";
  return r;
}

WebReply json(const JsonValue& j) {
  WebReply r;
  r.body = j.dump();
  return r;
}

WebReply ok() {
  WebReply r;
  r.body = "{\"ok\":true}";
  return r;
}

std::string cookie_sid(const std::string& cookies) {
  for (size_t pos = 0; pos < cookies.size();) {
    while (pos < cookies.size() && (cookies[pos] == ' ' || cookies[pos] == ';')) pos++;
    const size_t end = std::min(cookies.find(';', pos), cookies.size());
    if (cookies.compare(pos, 8, kCookie) == 0) return cookies.substr(pos + 8, end - pos - 8);
    pos = end;
  }
  return "";
}

std::string random_hex(size_t bytes) {
  std::vector<uint8_t> raw(bytes);
  random_bytes(raw.data(), raw.size());
  return hex_encode(raw.data(), raw.size());
}

void wipe(std::string& s) {
  if (!s.empty()) secure_zero(&s[0], s.size());
  s.clear();
}

std::string query_value(const std::string& query, const std::string& name) {
  const std::string start = name + "=";
  for (size_t pos = 0; pos < query.size();) {
    const size_t end = std::min(query.find('&', pos), query.size());
    if (query.compare(pos, start.size(), start) == 0) return query.substr(pos + start.size(), end - pos - start.size());
    pos = end + 1;
  }
  return "";
}

std::string port_label(const SerialPortInfo& p) {
  const std::string name = p.path.rfind("/dev/", 0) == 0 ? p.path.substr(5) : p.path;
  if (name.rfind("ttyS", 0) == 0) return "Port " + name.substr(4);
  if (name.rfind("ttyUSB", 0) == 0) {
    const std::string n = name.substr(6);
    const bool digits = !n.empty() && std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isdigit(c); });
    return digits && n.size() < 4 ? "USB " + std::to_string(std::stoi(n) + 1) : "USB";
  }
  return name;
}

}  // namespace

void WebApi::begin(WebApiDeps deps) { deps_ = std::move(deps); }

void WebApi::set_certificate(const std::string& sha256_hex) {
  std::lock_guard<std::mutex> lk(mu_);
  certificate_ = sha256_hex;
}

std::string WebApi::certificate() const {
  std::lock_guard<std::mutex> lk(mu_);
  return certificate_;
}

size_t WebApi::password_stamp(const std::string& role) const {
  const DeviceConfig c = deps_.cfg->active();
  return std::hash<std::string>{}(c.security_tier + (role == "admin" ? c.admin_pw_hash
                                                     : c.smarthands_enabled ? c.smarthands_pw_hash : std::string()));
}

bool WebApi::session_of(const std::string& cookie, uint64_t now_ms, Session& out) {
  const std::string sid = cookie_sid(cookie);
  if (sid.empty()) return false;
  const size_t admin = password_stamp("admin"), helper = password_stamp("smarthands");
  std::lock_guard<std::mutex> lk(mu_);
  sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(), [&](const Session& s) {
    return now_ms >= s.expires_ms || s.stamp != (s.role == "admin" ? admin : helper);
  }), sessions_.end());
  for (Session& s : sessions_) {
    if (!constant_time_eq_str(s.sid, sid)) continue;
    s.expires_ms = now_ms + kSessionMs;
    out = s;
    return true;
  }
  return false;
}

void WebApi::sign_everybody_out() {
  std::lock_guard<std::mutex> lk(mu_);
  sessions_.clear();
  links_.clear();
}

WebReply WebApi::login(const WebRequest& req, uint64_t now_ms) {
  JsonValue j;
  if (!JsonValue::parse(req.body, j, 1024)) return error(400, "invalid_json");
  const std::string who = "web:" + req.peer;
  if (deps_.rate_limiter && deps_.rate_limiter->is_locked_out(who, now_ms)) return error(429, "rate_limited");
  std::string password = j.get_string("password"), role;
  const bool right = deps_.cfg->verify_password_for_user(j.get_string("username"), password, role);
  wipe(password);
  if (!right) {
    if (deps_.rate_limiter) deps_.rate_limiter->record_failure(who, now_ms);
    return error(401, "invalid_credentials");
  }
  if (deps_.rate_limiter) deps_.rate_limiter->record_success(who);
  Session s;
  s.sid = random_hex(16);
  s.csrf = random_hex(16);
  s.role = role;
  s.stamp = password_stamp(role);
  s.expires_ms = now_ms + kSessionMs;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (sessions_.size() >= 8) sessions_.erase(sessions_.begin());
    sessions_.push_back(s);
  }
  JsonValue r = JsonValue::make_object();
  r.set("ok", JsonValue::make_bool(true));
  r.set("role", JsonValue::make_string(role));
  r.set("csrf", JsonValue::make_string(s.csrf));
  WebReply out = json(r);
  out.set_cookie = kCookie + s.sid + "; Secure; HttpOnly; SameSite=Strict; Path=/";
  return out;
}

uint8_t WebApi::port_number(const std::string& path) {  // mu_ is held
  for (size_t i = 0; i < port_numbers_.size(); i++) if (port_numbers_[i] == path) return static_cast<uint8_t>(i);
  if (port_numbers_.size() >= 255) return 255;
  port_numbers_.push_back(path);
  return static_cast<uint8_t>(port_numbers_.size() - 1);
}

WebReply WebApi::state(const Session& s) {
  const DeviceConfig c = deps_.cfg->active();
  JsonValue r = JsonValue::make_object();
  r.set("ok", JsonValue::make_bool(true));
  r.set("name", JsonValue::make_string(c.hostname));
  r.set("role", JsonValue::make_string(s.role));
  r.set("csrf", JsonValue::make_string(s.csrf));
  r.set("screen", JsonValue::make_bool(deps_.has_screen));
  JsonValue ports = JsonValue::make_array();
  std::vector<SerialPortInfo> list = deps_.mux->list_ports();
  for (const SerialPortInfo& p : list) {
    JsonValue o = JsonValue::make_object();
    {
      std::lock_guard<std::mutex> lk(mu_);
      o.set("id", JsonValue::make_int(port_number(p.path)));
    }
    o.set("path", JsonValue::make_string(p.path));
    o.set("label", JsonValue::make_string(port_label(p)));
    o.set("what", JsonValue::make_string(p.path.rfind("/dev/", 0) == 0 ? p.path.substr(5) : p.path));
    o.set("fixed", JsonValue::make_bool(p.kind == "uart"));
    o.set("online", JsonValue::make_bool(p.online));
    o.set("baud", JsonValue::make_int(p.baud));
    o.set("guess", JsonValue::make_int(p.suggested_baud));
    o.set("frame", JsonValue::make_string(std::to_string(p.data_bits) + p.parity + std::to_string(p.stop_bits)));
    const auto kept = c.ports.find(p.path);
    o.set("saved", JsonValue::make_int(kept == c.ports.end() ? p.baud : kept->second.baud));
    ports.push(std::move(o));
  }
  r.set("ports", std::move(ports));
  if (s.role == "admin") {
    JsonValue o = JsonValue::make_object();
    o.set("screen_lock", JsonValue::make_string(c.screen_lock.empty() ? "unset" : c.screen_lock));
    o.set("pin_set", JsonValue::make_bool(!c.screen_pin_hash.empty()));
    o.set("helper", JsonValue::make_bool(c.smarthands_enabled && !c.smarthands_pw_hash.empty()));
    o.set("firmware", JsonValue::make_string(WLC_FW_VERSION));
    o.set("serial", JsonValue::make_string(device_serial_hex()));
    o.set("certificate", JsonValue::make_string(certificate()));
    r.set("settings", std::move(o));
  }
  return json(r);
}

// Only settings that cannot cut this connection: they are kept at once. A change of the Wi-Fi or the
// USB mode needs the 90 seconds of the control interface, and is not offered here.
WebReply WebApi::settings(const JsonValue& req, Session& s) {
  if (s.role != "admin") return error(403, "admin_required");
  static const char* const kAllowed[] = {"hostname", "ports", "admin_password", "smarthands_enabled", "smarthands_password", "screen_lock", "screen_pin"};
  for (const auto& kv : req.obj_val) {
    if (std::none_of(std::begin(kAllowed), std::end(kAllowed), [&](const char* k) { return kv.first == k; })) return error(400, "setting_not_offered_here");
  }
  std::string err;
  if (!deps_.cfg->keep_at_once(req, err)) return error(400, err.c_str());
  if (req.get("admin_password")) {  // the one who changed it stays signed in, everybody else does not
    const size_t stamp = password_stamp("admin");
    std::lock_guard<std::mutex> lk(mu_);
    for (Session& other : sessions_) if (other.sid == s.sid) other.stamp = stamp;
  }
  if (req.get("hostname") && deps_.on_renamed) deps_.on_renamed();
  return ok();
}

WebReply WebApi::port_speed(const JsonValue& req, const Session& s, uint64_t now_ms) {
  const bool keep = req.get_bool("keep");
  if (keep && s.role != "admin") return error(403, "admin_required");
  const std::string port = req.get_string("port");
  const int64_t baud = req.get_int("baud");
  if (keep) {
    JsonValue speed = JsonValue::make_object(), ports = JsonValue::make_object(), patch = JsonValue::make_object();
    speed.set("baud", JsonValue::make_int(baud));
    ports.set(port, std::move(speed));
    patch.set("ports", std::move(ports));
    std::string err;
    if (!deps_.mux->has_port(port)) return error(400, "unknown_port");
    if (!deps_.cfg->keep_at_once(patch, err)) return error(400, err.c_str());
  }
  JsonValue cmd = JsonValue::make_object();
  cmd.set("cmd", JsonValue::make_string("port_set"));
  cmd.set("port", JsonValue::make_string(port));
  cmd.set("baud", JsonValue::make_int(baud));
  WebReply r;
  r.body = deps_.rpc->handle_json(cmd.dump(), RpcContext{RpcTransport::WebAuth, true, s.role, false, now_ms});
  return r;
}

WebReply WebApi::handle(const WebRequest& req, uint64_t now_ms) {
  const std::string& p = req.path;
  if (req.body.size() > kMaxBody) return error(413, "too_long");
  if (!req.post && p == "/api/hello") {
    JsonValue r = JsonValue::make_object();
    r.set("name", JsonValue::make_string(deps_.cfg->active().hostname));
    return json(r);
  }
  // A page of somebody else cannot act here, even in a browser that is signed in.
  if (!req.origin.empty() && req.origin != "https://" + req.host) return error(403, "foreign_page");
  if (req.post && p == "/api/login") return login(req, now_ms);

  Session s;
  if (!session_of(req.cookie, now_ms, s)) return error(401, "unauthorized");
  if (!req.post) {
    if (p == "/api/state") return state(s);
    if (p == "/api/rx") {
      const std::string key = query_value(req.query, "k");
      uint32_t id = 0;
      {
        std::lock_guard<std::mutex> lk(mu_);
        for (Link& l : links_) if (!l.pushed && l.sid == s.sid && constant_time_eq_str(l.key, key)) { l.last_ms = now_ms; id = l.id; }
      }
      if (!id) return error(404, "no_link");
      WebReply r;
      r.type = "application/octet-stream";
      r.body = link_output(id, 16384);
      return r;
    }
    return error(404, "not_found");
  }
  if (!constant_time_eq_str(s.csrf, req.csrf)) return error(401, "unauthorized");
  if (p == "/api/logout") {
    std::lock_guard<std::mutex> lk(mu_);
    sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(), [&](const Session& o) { return o.sid == s.sid; }), sessions_.end());
    links_.erase(std::remove_if(links_.begin(), links_.end(), [&](const Link& l) { return l.sid == s.sid; }), links_.end());
    WebReply r = ok();
    r.set_cookie = std::string(kCookie) + "; Max-Age=0; Secure; HttpOnly; SameSite=Strict; Path=/";
    return r;
  }
  if (p == "/api/tx") {  // binary, for a page whose browser refuses the WebSocket
    const std::string key = query_value(req.query, "k");
    uint32_t id = 0;
    {
      std::lock_guard<std::mutex> lk(mu_);
      for (const Link& l : links_) if (!l.pushed && l.sid == s.sid && constant_time_eq_str(l.key, key)) id = l.id;
    }
    if (!id) return error(404, "no_link");
    link_input(id, reinterpret_cast<const uint8_t*>(req.body.data()), req.body.size(), now_ms);
    return ok();
  }
  if (p == "/api/link") {
    Link l;
    l.sid = s.sid;
    l.key = random_hex(12);
    l.last_ms = now_ms;
    JsonValue r = JsonValue::make_object();
    r.set("ok", JsonValue::make_bool(true));
    r.set("k", JsonValue::make_string(l.key));
    std::lock_guard<std::mutex> lk(mu_);
    links_.erase(std::remove_if(links_.begin(), links_.end(), [&](const Link& o) {
      return !o.pushed && now_ms - o.last_ms > kSilentLinkMs;
    }), links_.end());
    if (links_.size() >= kMaxLinks) return error(503, "too_many_pages");
    l.id = next_link_++;
    links_.push_back(std::move(l));
    return json(r);
  }
  if (p == "/api/restart") {
    if (s.role != "admin") return error(403, "admin_required");
    if (deps_.restart) deps_.restart();
    return ok();
  }

  JsonValue j;
  if (!JsonValue::parse(req.body, j, kMaxBody) || !j.is_object()) return error(400, "invalid_json");
  if (p == "/api/settings") {
    WebReply r = settings(j, s);
    for (auto& kv : j.obj_val) wipe(kv.second.str_val);
    return r;
  }
  if (p == "/api/port") return port_speed(j, s, now_ms);
  if (p == "/api/ctl") {
    static const char* const kAllowed[] = {"info", "ports", "identify", "send_break", "flight_log", "flight_log_clear"};
    const std::string cmd = j.get_string("cmd");
    if (std::none_of(std::begin(kAllowed), std::end(kAllowed), [&](const char* k) { return cmd == k; })) return error(400, "unknown_cmd");
    WebReply r;
    r.body = deps_.rpc->handle_json(req.body, RpcContext{RpcTransport::WebAuth, true, s.role, false, now_ms});
    return r;
  }
  return error(404, "not_found");
}

uint32_t WebApi::attach_link(const std::string& key, uint64_t now_ms) {
  std::lock_guard<std::mutex> lk(mu_);
  for (Link& l : links_) {
    if (l.pushed || !constant_time_eq_str(l.key, key)) continue;
    l.pushed = true;
    l.last_ms = now_ms;
    return l.id;
  }
  return 0;
}

void WebApi::close_link(uint32_t link) {
  std::lock_guard<std::mutex> lk(mu_);
  links_.erase(std::remove_if(links_.begin(), links_.end(), [&](const Link& l) { return l.id == link; }), links_.end());
}

bool WebApi::link_alive(uint32_t link, uint64_t now_ms) {
  std::string sid;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const Link& l : links_) if (l.id == link) sid = l.sid;
  }
  Session s;
  return !sid.empty() && session_of(kCookie + sid, now_ms, s);  // an open page keeps its session
}

void WebApi::link_input(uint32_t link, const uint8_t* data, size_t len, uint64_t now_ms) {
  if (len < 2 || !link_alive(link, now_ms)) return;
  std::string path;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (data[0] < port_numbers_.size()) path = port_numbers_[data[0]];
  }
  if (!path.empty()) deps_.mux->write_to_port(path, data + 1, len - 1);
}

void WebApi::put_piece(std::string& out, uint8_t port, const char* data, size_t len) {
  while (len) {
    const size_t n = std::min<size_t>(len, 4096);
    out.push_back(static_cast<char>(port));
    out.push_back(static_cast<char>(n >> 8));
    out.push_back(static_cast<char>(n & 0xFF));
    out.append(data, n);
    data += n;
    len -= n;
  }
}

void WebApi::on_serial(const std::string& port, const uint8_t* data, size_t len) {
  std::lock_guard<std::mutex> lk(mu_);
  if (links_.empty() || !len) return;
  const uint8_t number = port_number(port);
  for (Link& l : links_) {
    if (l.out.size() + len + 16 > kMaxQueue) {
      l.lost = true;
      continue;
    }
    if (l.lost) {
      static const char kLost[] = "\r\n[Some text is missing here]\r\n";
      put_piece(l.out, number, kLost, sizeof(kLost) - 1);
      l.lost = false;
    }
    put_piece(l.out, number, reinterpret_cast<const char*>(data), len);
  }
}

std::string WebApi::link_output(uint32_t link, size_t max_bytes) {
  std::lock_guard<std::mutex> lk(mu_);
  for (Link& l : links_) {
    if (l.id != link) continue;
    size_t end = 0;
    while (end + 3 <= l.out.size()) {
      const size_t piece = 3 + (static_cast<uint8_t>(l.out[end + 1]) << 8 | static_cast<uint8_t>(l.out[end + 2]));
      if (end && end + piece > max_bytes) break;
      end += piece;
    }
    std::string out = l.out.substr(0, end);
    l.out.erase(0, end);
    return out;
  }
  return "";
}

bool WebApi::output_waiting() const {
  std::lock_guard<std::mutex> lk(mu_);
  return std::any_of(links_.begin(), links_.end(), [](const Link& l) { return l.pushed && !l.out.empty(); });
}

std::string https_location(const std::string& head, const std::string& own_ip) {
  std::string host = own_ip;
  std::string low = head;
  std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  size_t at = low.find("\nhost:");
  if (at != std::string::npos) {
    at += 6;
    while (at < head.size() && head[at] == ' ') at++;
    size_t end = at;
    while (end < head.size() && (std::isalnum(static_cast<unsigned char>(head[end])) || head[end] == '.' || head[end] == '-')) end++;
    const bool whole = end < head.size() && (head[end] == ':' || head[end] == '\r' || head[end] == '\n' || head[end] == ' ');
    if (whole && end > at && end - at <= 253) host = head.substr(at, end - at);
  }
  return "https://" + host + "/";
}

}  // namespace wlc
