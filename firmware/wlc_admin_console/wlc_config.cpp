/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_config.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#if !WLC_TARGET_HOST
  #include <Preferences.h>
  #include <nvs_flash.h>
#endif

namespace wlc {

namespace {

bool is_valid_mode(const std::string& m) {
  return m == "usb_ble" || m == "hotspot" || m == "lan_oob" || m == "mesh";
}

bool is_valid_usb_role(const std::string& r) {
  return r == "otg_host_vcp" || r == "device_composite" || r == "device_hid_kvm";
}

bool is_valid_security_tier(const std::string& s) {
  return s == "high_permanent" || s == "gobag_rescue";
}

bool is_valid_eap(const std::string& e) {
  return e == "none" || e == "tls" || e == "peap" || e == "ttls";
}

bool is_valid_baud(uint32_t b) {
  switch (b) {
    case 1200:
    case 2400:
    case 4800:
    case 9600:
    case 19200:
    case 38400:
    case 57600:
    case 115200:
    case 230400:
    case 460800:
    case 921600:
      return true;
    default:
      return false;
  }
}

bool is_valid_port_name(const std::string& p) {
  return p.rfind("/dev/", 0) == 0 && p.size() > 5 && p.size() <= 48 &&
         p.find("..") == std::string::npos;
}

bool is_hex_64(const std::string& s) {
  if (s.size() != 64) return false;
  for (char c : s) {
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

DeviceConfig parse_config_json(const JsonValue& j, const DeviceConfig& base) {
  DeviceConfig out = base;
  std::string dummy;
  out.apply_patch(j, dummy, /*allow_internal=*/true);
  return out;
}

}  // namespace

JsonValue DeviceConfig::to_json(bool redact_secrets) const {
  JsonValue j = JsonValue::make_object();
  j.set("provisioned", JsonValue::make_bool(provisioned));
  j.set("hostname", JsonValue::make_string(hostname));
  j.set("deployment_mode", JsonValue::make_string(deployment_mode));
  j.set("usb_role", JsonValue::make_string(usb_role));
  j.set("security_tier", JsonValue::make_string(security_tier));
  j.set("stealth_led", JsonValue::make_bool(stealth_led));
  j.set("ble_long_range", JsonValue::make_bool(ble_long_range));
  j.set("uart1_hw_flow", JsonValue::make_bool(uart1_hw_flow));
  j.set("screen_lock", JsonValue::make_string(redact_secrets && screen_lock.empty() ? "unset" : screen_lock));
  j.set("default_port", JsonValue::make_string(default_port));

  JsonValue keys_arr = JsonValue::make_array();
  for (const auto& k : authorized_keys_lines) {
    keys_arr.push(JsonValue::make_string(k));
  }
  j.set("authorized_keys", std::move(keys_arr));

  j.set("smarthands_enabled", JsonValue::make_bool(smarthands_enabled));
  j.set("web_console_enabled", JsonValue::make_bool(web_console_enabled));
  j.set("web_port", JsonValue::make_int(web_port));
  j.set("ssh_port", JsonValue::make_int(ssh_port));

  j.set("ap_ssid", JsonValue::make_string(ap_ssid));
  j.set("ap_wpa3", JsonValue::make_bool(ap_wpa3));
  j.set("sta_ssid", JsonValue::make_string(sta_ssid));
  j.set("eap_method", JsonValue::make_string(eap_method));
  j.set("eap_identity", JsonValue::make_string(eap_identity));
  j.set("eap_username", JsonValue::make_string(eap_username));
  j.set("mesh_role", JsonValue::make_string(mesh_role));
  j.set("mesh_channel", JsonValue::make_int(mesh_channel));

  if (redact_secrets) {
    j.set("admin_password_set", JsonValue::make_bool(!admin_pw_hash.empty()));
    j.set("smarthands_password_set", JsonValue::make_bool(!smarthands_pw_hash.empty()));
    j.set("screen_pin_set", JsonValue::make_bool(!screen_pin_hash.empty()));
    // Only read by apps from before the screen lock, which had a setting for the live view alone.
    j.set("live_view", JsonValue::make_string(!provisioned || screen_lock == "none" ? "open" : screen_lock == "pin" ? "pin" : "off"));
    j.set("live_view_pin_set", JsonValue::make_bool(!screen_pin_hash.empty()));
    j.set("ap_psk_set", JsonValue::make_bool(!ap_psk.empty()));
    j.set("sta_psk_set", JsonValue::make_bool(!sta_psk.empty()));
    j.set("mesh_key_set", JsonValue::make_bool(!mesh_key_hex.empty()));
  } else {
    j.set("admin_pw_hash", JsonValue::make_string(admin_pw_hash));
    j.set("smarthands_pw_hash", JsonValue::make_string(smarthands_pw_hash));
    j.set("screen_pin_hash", JsonValue::make_string(screen_pin_hash));
    j.set("ap_psk", JsonValue::make_string(ap_psk));
    j.set("sta_psk", JsonValue::make_string(sta_psk));
    j.set("eap_password", JsonValue::make_string(eap_password));
    j.set("eap_ca_cert_pem", JsonValue::make_string(eap_ca_cert_pem));
    j.set("eap_client_cert_pem", JsonValue::make_string(eap_client_cert_pem));
    j.set("eap_client_key_pem", JsonValue::make_string(eap_client_key_pem));
    j.set("mesh_key_hex", JsonValue::make_string(mesh_key_hex));
  }

  JsonValue pmap = JsonValue::make_object();
  for (const auto& kv : ports) {
    JsonValue pj = JsonValue::make_object();
    pj.set("baud", JsonValue::make_int(kv.second.baud));
    pj.set("data_bits", JsonValue::make_int(kv.second.data_bits));
    pj.set("parity", JsonValue::make_string(std::string(1, kv.second.parity)));
    pj.set("stop_bits", JsonValue::make_int(kv.second.stop_bits));
    pj.set("hw_flow", JsonValue::make_bool(kv.second.hw_flow));
    pj.set("autobaud", JsonValue::make_bool(kv.second.autobaud));
    pj.set("paste_guard_ms", JsonValue::make_int(kv.second.paste_guard_ms));
    pmap.set(kv.first, std::move(pj));
  }
  j.set("ports", std::move(pmap));
  return j;
}

bool DeviceConfig::apply_patch(const JsonValue& patch, std::string& error_out, bool allow_internal) {
  if (!patch.is_object()) {
    error_out = "config_must_be_object";
    return false;
  }

  if (!allow_internal) {
    if (patch.get("provisioned") || patch.get("admin_pw_hash") || patch.get("smarthands_pw_hash") ||
        patch.get("screen_pin_hash") || patch.get("live_view_pin_hash")) {
      error_out = "internal_field_not_patchable";
      return false;
    }
  }

  if (const auto* v = patch.get("provisioned")) {
    if (v->is_bool()) provisioned = v->bool_val;
  }
  if (const auto* v = patch.get("hostname")) {
    if (!v->is_string() || v->str_val.empty() || v->str_val.size() > 32) {
      error_out = "invalid_hostname";
      return false;
    }
    hostname = v->str_val;
  }
  if (const auto* v = patch.get("deployment_mode")) {
    if (!v->is_string() || !is_valid_mode(v->str_val)) {
      error_out = "invalid_deployment_mode";
      return false;
    }
    deployment_mode = v->str_val;
  }
  if (const auto* v = patch.get("usb_role")) {
    if (!v->is_string() || !is_valid_usb_role(v->str_val)) {
      error_out = "invalid_usb_role";
      return false;
    }
    usb_role = v->str_val;
  }
  if (const auto* v = patch.get("security_tier")) {
    if (!v->is_string() || !is_valid_security_tier(v->str_val)) {
      error_out = "invalid_security_tier";
      return false;
    }
    security_tier = v->str_val;
  }
  if (const auto* v = patch.get("stealth_led")) {
    if (v->is_bool()) stealth_led = v->bool_val;
  }
  if (const auto* v = patch.get("ble_long_range")) {
    if (v->is_bool()) ble_long_range = v->bool_val;
  }
  if (const auto* v = patch.get("uart1_hw_flow")) {
    if (v->is_bool()) uart1_hw_flow = v->bool_val;
  }
  if (const auto* v = patch.get("default_port")) {
    if (!v->is_string() || !is_valid_port_name(v->str_val)) {
      error_out = "invalid_default_port";
      return false;
    }
    default_port = v->str_val;
  }
  if (const auto* v = patch.get("authorized_keys")) {
    if (!v->is_array()) {
      error_out = "invalid_authorized_keys";
      return false;
    }
    std::vector<std::string> next_keys;
    for (const auto& item : v->arr_val) {
      if (!item.is_string()) {
        error_out = "invalid_authorized_key_entry";
        return false;
      }
      AuthorizedKey ak;
      if (!parse_openssh_ed25519_line(item.str_val, ak)) {
        error_out = "invalid_ssh_ed25519_key";
        return false;
      }
      next_keys.push_back(item.str_val);
    }
    authorized_keys_lines = std::move(next_keys);
  }
  if (const auto* v = patch.get("admin_pw_hash")) {
    if (v->is_string()) admin_pw_hash = v->str_val;
  }
  if (const auto* v = patch.get("admin_password")) {
    if (!v->is_string() || v->str_val.size() < 8 || v->str_val.size() > 128) {
      error_out = "admin_password_min_8_chars";
      return false;
    }
    admin_pw_hash = hash_password_pbkdf2(v->str_val);
    if (admin_pw_hash.empty()) {
      error_out = "pbkdf2_hash_failed";
      return false;
    }
  }
  if (const auto* v = patch.get("smarthands_enabled")) {
    if (v->is_bool()) smarthands_enabled = v->bool_val;
  }
  if (const auto* v = patch.get("smarthands_pw_hash")) {
    if (v->is_string()) smarthands_pw_hash = v->str_val;
  }
  // The first firmware with a PIN had it for the live view alone. That PIN now locks the screen; the
  // old setting "live_view" (off, pin, open) is accepted and changes nothing.
  for (const char* name : {"live_view_pin_hash", "screen_pin_hash"}) {
    const auto* v = patch.get(name);
    if (!v || !v->is_string() || v->str_val.empty()) continue;
    screen_pin_hash = v->str_val;
    if (screen_lock.empty()) screen_lock = "pin";
  }
  for (const char* name : {"live_view_pin", "screen_pin"}) {
    const auto* v = patch.get(name);
    if (!v) continue;
    const std::string pin = v->is_string() ? v->str_val : "";
    if (pin.size() < 4 || pin.size() > 8 ||
        !std::all_of(pin.begin(), pin.end(), [](unsigned char d) { return d >= '0' && d <= '9'; })) {
      error_out = "screen_pin_4_to_8_digits";
      return false;
    }
    screen_pin_hash = hash_password_pbkdf2(pin);
    if (screen_pin_hash.empty()) {
      error_out = "pbkdf2_hash_failed";
      return false;
    }
    screen_lock = "pin";
  }
  if (const auto* v = patch.get("screen_lock")) {
    const std::string mode = v->is_string() ? v->str_val : "?";
    if (mode == "pin" || mode == "none") {
      screen_lock = mode;
    } else if (!(allow_internal && mode.empty())) {
      error_out = "invalid_screen_lock";
      return false;
    }
    if (mode == "none") screen_pin_hash.clear();
  }
  if (const auto* v = patch.get("smarthands_password")) {
    if (!v->is_string()) {
      error_out = "invalid_smarthands_password";
      return false;
    }
    if (v->str_val.empty()) {
      smarthands_pw_hash.clear();
      smarthands_enabled = false;
    } else {
      if (v->str_val.size() < 6 || v->str_val.size() > 64) {
        error_out = "smarthands_pin_min_6_chars";
        return false;
      }
      smarthands_pw_hash = hash_password_pbkdf2(v->str_val);
      if (smarthands_pw_hash.empty()) {
        error_out = "pbkdf2_hash_failed";
        return false;
      }
    }
  }
  if (const auto* v = patch.get("web_console_enabled")) {
    if (v->is_bool()) web_console_enabled = v->bool_val;
  }
  if (const auto* v = patch.get("web_port")) {
    if (v->is_int() && v->int_val >= 1 && v->int_val <= 65535) {
      web_port = static_cast<uint16_t>(v->int_val);
    }
  }
  if (const auto* v = patch.get("ssh_port")) {
    if (v->is_int() && v->int_val >= 1 && v->int_val <= 65535) {
      ssh_port = static_cast<uint16_t>(v->int_val);
    }
  }
  if (const auto* v = patch.get("ap_ssid")) {
    if (v->is_string() && v->str_val.size() <= 32) ap_ssid = v->str_val;
  }
  if (const auto* v = patch.get("ap_psk")) {
    if (v->is_string()) ap_psk = v->str_val;
  }
  if (const auto* v = patch.get("ap_wpa3")) {
    if (v->is_bool()) ap_wpa3 = v->bool_val;
  }
  if (const auto* v = patch.get("sta_ssid")) {
    if (v->is_string() && v->str_val.size() <= 32) sta_ssid = v->str_val;
  }
  if (const auto* v = patch.get("sta_psk")) {
    if (v->is_string()) sta_psk = v->str_val;
  }
  if (const auto* v = patch.get("eap_method")) {
    if (!v->is_string() || !is_valid_eap(v->str_val)) {
      error_out = "invalid_eap_method";
      return false;
    }
    eap_method = v->str_val;
  }
  if (const auto* v = patch.get("eap_identity")) {
    if (v->is_string()) eap_identity = v->str_val;
  }
  if (const auto* v = patch.get("eap_username")) {
    if (v->is_string()) eap_username = v->str_val;
  }
  if (const auto* v = patch.get("eap_password")) {
    if (v->is_string()) eap_password = v->str_val;
  }
  if (const auto* v = patch.get("eap_ca_cert_pem")) {
    if (v->is_string()) eap_ca_cert_pem = v->str_val;
  }
  if (const auto* v = patch.get("eap_client_cert_pem")) {
    if (v->is_string()) eap_client_cert_pem = v->str_val;
  }
  if (const auto* v = patch.get("eap_client_key_pem")) {
    if (v->is_string()) eap_client_key_pem = v->str_val;
  }
  if (const auto* v = patch.get("mesh_role")) {
    if (!v->is_string() || (v->str_val != "gateway" && v->str_val != "node")) {
      error_out = "invalid_mesh_role";
      return false;
    }
    mesh_role = v->str_val;
  }
  if (const auto* v = patch.get("mesh_channel")) {
    if (!v->is_int() || v->int_val < 1 || v->int_val > 13) {
      error_out = "invalid_mesh_channel";
      return false;
    }
    mesh_channel = static_cast<uint8_t>(v->int_val);
  }
  if (const auto* v = patch.get("mesh_key_hex")) {
    if (!v->is_string() || (!v->str_val.empty() && !is_hex_64(v->str_val))) {
      error_out = "invalid_mesh_key_hex";
      return false;
    }
    mesh_key_hex = v->str_val;
  }
  if (const auto* v = patch.get("ports")) {
    if (!v->is_object()) {
      error_out = "invalid_ports_map";
      return false;
    }
    for (const auto& kv : v->obj_val) {
      if (!is_valid_port_name(kv.first) || !kv.second.is_object()) {
        error_out = "invalid_port_config";
        return false;
      }
      PortDefaults pd = ports[kv.first];
      if (const auto* b = kv.second.get("baud")) {
        if (!b->is_int() || !is_valid_baud(static_cast<uint32_t>(b->int_val))) {
          error_out = "invalid_baud";
          return false;
        }
        pd.baud = static_cast<uint32_t>(b->int_val);
      }
      if (const auto* db = kv.second.get("data_bits")) {
        if (!db->is_int() || db->int_val < 5 || db->int_val > 8) {
          error_out = "invalid_data_bits";
          return false;
        }
        pd.data_bits = static_cast<uint8_t>(db->int_val);
      }
      if (const auto* pr = kv.second.get("parity")) {
        if (!pr->is_string() || pr->str_val.size() != 1 ||
            (pr->str_val[0] != 'N' && pr->str_val[0] != 'E' && pr->str_val[0] != 'O')) {
          error_out = "invalid_parity";
          return false;
        }
        pd.parity = pr->str_val[0];
      }
      if (const auto* sb = kv.second.get("stop_bits")) {
        if (!sb->is_int() || (sb->int_val != 1 && sb->int_val != 2)) {
          error_out = "invalid_stop_bits";
          return false;
        }
        pd.stop_bits = static_cast<uint8_t>(sb->int_val);
      }
      if (const auto* hf = kv.second.get("hw_flow")) {
        if (hf->is_bool()) pd.hw_flow = hf->bool_val;
      }
      if (const auto* ab = kv.second.get("autobaud")) {
        if (ab->is_bool()) pd.autobaud = ab->bool_val;
      }
      if (const auto* pg = kv.second.get("paste_guard_ms")) {
        if (!pg->is_int() || pg->int_val < 0 || pg->int_val > 500) {
          error_out = "invalid_paste_guard_ms";
          return false;
        }
        pd.paste_guard_ms = static_cast<uint16_t>(pg->int_val);
      }
      ports[kv.first] = pd;
    }
  }
  return true;
}

bool DeviceConfig::validate(std::string& error_out) const {
  if (screen_lock == "pin" && screen_pin_hash.empty()) {
    error_out = "screen_pin_missing";
    return false;
  }
  if (!is_valid_mode(deployment_mode)) {
    error_out = "invalid_deployment_mode";
    return false;
  }
  if (!is_valid_usb_role(usb_role)) {
    error_out = "invalid_usb_role";
    return false;
  }
  if (!is_valid_security_tier(security_tier)) {
    error_out = "invalid_security_tier";
    return false;
  }
  if (provisioned) {
    if (security_tier == "high_permanent") {
      if (authorized_keys_lines.empty()) {
        error_out = "high_permanent_requires_authorized_key";
        return false;
      }
    } else if (security_tier == "gobag_rescue") {
      if (authorized_keys_lines.empty() && admin_pw_hash.empty()) {
        error_out = "gobag_requires_key_or_admin_password";
        return false;
      }
    }
    if (deployment_mode == "hotspot") {
      if (ap_ssid.empty() || ap_psk.size() < 12) {
        error_out = "hotspot_requires_ssid_and_12char_psk";
        return false;
      }
    }
    if (deployment_mode == "lan_oob") {
      if (sta_ssid.empty()) {
        error_out = "lan_oob_requires_sta_ssid";
        return false;
      }
      if (eap_method == "tls" && (eap_client_cert_pem.empty() || eap_client_key_pem.empty())) {
        error_out = "eap_tls_requires_client_cert_and_key";
        return false;
      }
      if ((eap_method == "peap" || eap_method == "ttls") &&
          (eap_username.empty() || eap_password.empty())) {
        error_out = "eap_peap_ttls_requires_credentials";
        return false;
      }
    }
    if (deployment_mode == "mesh") {
      if (!is_hex_64(mesh_key_hex)) {
        error_out = "mesh_requires_64hex_key";
        return false;
      }
    }
  }
  return true;
}

bool MemoryKvBackend::get_string(const std::string& key, std::string& out) {
  auto it = kv_.find(key);
  if (it == kv_.end()) return false;
  out = it->second;
  return true;
}

bool MemoryKvBackend::put_string(const std::string& key, const std::string& val) {
  kv_[key] = val;
  return true;
}

bool MemoryKvBackend::erase_all_secure() {
  for (auto& kv : kv_) {
    if (!kv.second.empty()) {
      random_bytes(reinterpret_cast<uint8_t*>(&kv.second[0]), kv.second.size());
      secure_zero(&kv.second[0], kv.second.size());
    }
  }
  kv_.clear();
  return true;
}

#if !WLC_TARGET_HOST
bool NvsKvBackend::get_string(const std::string& key, std::string& out) {
  Preferences p;
  if (!p.begin("wlc_cfg", true)) return false;
  if (!p.isKey(key.c_str())) {
    p.end();
    return false;
  }
  String v = p.getString(key.c_str(), "");
  p.end();
  out.assign(v.c_str(), v.length());
  return true;
}

bool NvsKvBackend::put_string(const std::string& key, const std::string& val) {
  if (val.size() > ConfigStore::kMaxNvsConfigBytes) return false;
  Preferences p;
  if (!p.begin("wlc_cfg", false)) return false;
  size_t w = p.putString(key.c_str(), val.c_str());
  p.end();
  return w > 0 || val.empty();
}

bool NvsKvBackend::erase_all_secure() {
  Preferences p;
  if (p.begin("wlc_cfg", false)) {
    static const char* kKeys[] = {"cfg_good", "cfg_cand", "cand_pend", "cand_boot", "cand_tok", "host_pk", "host_sk", "tls_crt", "tls_key"};
    for (const char* k : kKeys) {
      if (p.isKey(k)) {
        p.putString(k, "00000000000000000000000000000000");
        p.remove(k);
      }
    }
    p.clear();
    p.end();
  }
  return true;
}
#endif

ConfigStore::ConfigStore(WlcKvBackend* kv, FlightRecorder* flight_log)
    : kv_(kv), flight_log_(flight_log) {
  init_defaults(cfg_known_good_);
  cfg_active_ = cfg_known_good_;
}

void ConfigStore::set_backends(WlcKvBackend* kv, FlightRecorder* flight_log) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  std::lock_guard<std::mutex> lk(mu_);
  kv_ = kv;
  flight_log_ = flight_log;
}

ConfigStore::LoopState ConfigStore::loop_state() const {
  std::lock_guard<std::mutex> lk(mu_);
  LoopState ls;
  ls.provisioned = cfg_active_.provisioned;
  ls.stealth_led = cfg_active_.stealth_led;
  ls.ble_long_range = cfg_active_.ble_long_range;
  ls.pending_confirm = pending_confirm_;
  ls.mesh_channel = cfg_active_.mesh_channel;
  std::snprintf(ls.deployment_mode, sizeof(ls.deployment_mode), "%s", cfg_active_.deployment_mode.c_str());
  std::snprintf(ls.security_tier, sizeof(ls.security_tier), "%s", cfg_active_.security_tier.c_str());
  return ls;
}

DeviceConfig ConfigStore::active() const {
  std::lock_guard<std::mutex> lk(mu_);
  return cfg_active_;
}

DeviceConfig ConfigStore::known_good() const {
  std::lock_guard<std::mutex> lk(mu_);
  return cfg_known_good_;
}

Ed25519Keypair ConfigStore::host_keypair() const {
  std::lock_guard<std::mutex> lk(mu_);
  return host_kp_;
}

std::vector<AuthorizedKey> ConfigStore::parsed_authorized_keys() const {
  std::lock_guard<std::mutex> lk(mu_);
  return parsed_keys_;
}

bool ConfigStore::is_provisioned() const {
  std::lock_guard<std::mutex> lk(mu_);
  return cfg_active_.provisioned;
}

bool ConfigStore::has_pending_confirm() const {
  std::lock_guard<std::mutex> lk(mu_);
  return pending_confirm_;
}

std::string ConfigStore::pending_token() const {
  std::lock_guard<std::mutex> lk(mu_);
  return pending_token_;
}

bool ConfigStore::reboot_required_pending() const {
  std::lock_guard<std::mutex> lk(mu_);
  return reboot_required_;
}

void ConfigStore::clear_reboot_required() {
  std::lock_guard<std::mutex> lk(mu_);
  reboot_required_ = false;
}

void ConfigStore::init_defaults(DeviceConfig& cfg) const {
  cfg = DeviceConfig{};
  std::string serial = device_serial_hex();
  std::string suffix = serial.size() >= 6 ? serial.substr(serial.size() - 6) : serial;
  cfg.hostname = "wlc-console-" + suffix;
  cfg.ap_ssid = "WLC-Console-" + suffix;
  cfg.deployment_mode = "usb_ble";
  cfg.usb_role = WLC_DEFAULT_USB_ROLE;
  cfg.security_tier = "high_permanent";
  cfg.default_port = "/dev/ttyS1";
  cfg.ports["/dev/ttyS1"] = PortDefaults{};
#if WLC_TARGET_S3 || WLC_TARGET_HOST
  cfg.ports["/dev/ttyS2"] = PortDefaults{};
#endif
}

bool ConfigStore::ensure_host_keypair_kv(WlcKvBackend* kv, Ed25519Keypair& kp_out) {
  std::string pk_hex, sk_hex;
  if (kv && kv->get_string("host_pk", pk_hex) && kv->get_string("host_sk", sk_hex)) {
    std::vector<uint8_t> pk, sk;
    if (hex_decode(pk_hex, pk) && hex_decode(sk_hex, sk) && pk.size() == 32 && sk.size() == 64) {
      std::copy(pk.begin(), pk.end(), kp_out.pk.begin());
      std::copy(sk.begin(), sk.end(), kp_out.sk.begin());
      kp_out.valid = true;
      secure_zero(sk.data(), sk.size());
      secure_zero(&sk_hex[0], sk_hex.size());
      return true;
    }
  }
  if (!generate_ed25519_keypair(kp_out)) return false;
  if (kv) {
    kv->put_string("host_pk", hex_encode(kp_out.pk.data(), 32));
    std::string sk_h = hex_encode(kp_out.sk.data(), 64);
    kv->put_string("host_sk", sk_h);
    secure_zero(&sk_h[0], sk_h.size());
  }
  return true;
}

bool ConfigStore::load(uint64_t now_ms) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  crypto_init();

  WlcKvBackend* kv = nullptr;
  {
    std::lock_guard<std::mutex> lk(mu_);
    kv = kv_;
  }

  DeviceConfig known_good, candidate, active_cfg;
  init_defaults(known_good);
  candidate = known_good;
  active_cfg = known_good;
  bool pend = false;
  std::string tok;
  uint64_t deadline = 0;

  Ed25519Keypair kp;
  ensure_host_keypair_kv(kv, kp);

  if (kv) {
    std::string good_s;
    if (kv->get_string("cfg_good", good_s)) {
      JsonValue j;
      if (JsonValue::parse(good_s, j, 32768)) {
        known_good = parse_config_json(j, known_good);
      }
    }

    std::string pend_s, boot_s, cand_s, tok_s;
    kv->get_string("cand_pend", pend_s);
    kv->get_string("cand_boot", boot_s);
    if (pend_s == "1" && kv->get_string("cfg_cand", cand_s) && kv->get_string("cand_tok", tok_s)) {
      JsonValue jc;
      if (boot_s == "1" && JsonValue::parse(cand_s, jc, 32768)) {
        // Boot once into candidate and arm 90s timer; clear cand_boot so a second unconfirmed reboot rolls back!
        kv->put_string("cand_boot", "0");
        candidate = parse_config_json(jc, known_good);
        active_cfg = candidate;
        pend = true;
        tok = tok_s;
        deadline = now_ms + kConfirmWindowMs;
      } else {
        // Unconfirmed across reboot -> automatic rollback to cfg_known_good!
        clear_candidate_kv(kv);
        active_cfg = known_good;
      }
    } else {
      active_cfg = known_good;
    }
  }

  std::vector<AuthorizedKey> keys = parse_authorized_keys(active_cfg.authorized_keys_lines);
  {
    std::lock_guard<std::mutex> lk(mu_);
    cfg_known_good_ = std::move(known_good);
    cfg_candidate_ = std::move(candidate);
    cfg_active_ = std::move(active_cfg);
    host_kp_.clear();
    host_kp_ = kp;
    parsed_keys_ = std::move(keys);
    pending_confirm_ = pend;
    pending_token_ = std::move(tok);
    pending_deadline_ms_ = deadline;
  }
  kp.clear();
  return true;
}

bool ConfigStore::save_known_good_kv(WlcKvBackend* kv, const DeviceConfig& cfg) {
  if (!kv) return true;
  return kv->put_string("cfg_good", cfg.to_json(false).dump());
}

bool ConfigStore::save_candidate_kv(WlcKvBackend* kv, const DeviceConfig& cand, const std::string& token, bool boot_armed) {
  if (!kv) return true;
  bool ok = kv->put_string("cfg_cand", cand.to_json(false).dump());
  ok &= kv->put_string("cand_tok", token);
  ok &= kv->put_string("cand_pend", "1");
  ok &= kv->put_string("cand_boot", boot_armed ? "1" : "0");
  return ok;
}

bool ConfigStore::clear_candidate_kv(WlcKvBackend* kv) {
  if (!kv) return true;
  bool ok = kv->put_string("cand_pend", "0");
  ok &= kv->put_string("cand_boot", "0");
  ok &= kv->put_string("cand_tok", "");
  ok &= kv->put_string("cfg_cand", "");
  return ok;
}

uint32_t ConfigStore::pending_confirm_remaining_sec(uint64_t now_ms) const {
  std::lock_guard<std::mutex> lk(mu_);
  if (!pending_confirm_ || now_ms >= pending_deadline_ms_) return 0;
  return static_cast<uint32_t>((pending_deadline_ms_ - now_ms + 999ULL) / 1000ULL);
}

bool ConfigStore::provision(const JsonValue& cfg_patch, std::string& error_out) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  WlcKvBackend* kv = nullptr;
  DeviceConfig next;
  std::string prev_usb_role;
  {
    std::lock_guard<std::mutex> lk(mu_);
    kv = kv_;
    next = cfg_known_good_;
    prev_usb_role = cfg_active_.usb_role;
  }

  next.provisioned = true;
  if (!next.apply_patch(cfg_patch, error_out)) return false;
  if (!next.validate(error_out)) return false;
  if (next.to_json(false).dump().size() > kMaxNvsConfigBytes) {
    error_out = "config_too_large: settings exceed the 3,999-byte storage limit; nothing was changed";
    return false;
  }

  // NVS flash writes run outside `mu_` so readers never block on flash.
  if (!save_known_good_kv(kv, next)) {
    error_out = "nvs_write_failed";
    return false;
  }
  clear_candidate_kv(kv);

  bool usb_changed = (next.usb_role != prev_usb_role);
  std::vector<AuthorizedKey> keys = parse_authorized_keys(next.authorized_keys_lines);
  {
    std::lock_guard<std::mutex> lk(mu_);
    cfg_known_good_ = next;
    cfg_candidate_ = next;
    cfg_active_ = std::move(next);
    parsed_keys_ = std::move(keys);
    pending_confirm_ = false;
    pending_token_.clear();
    pending_deadline_ms_ = 0;
    if (usb_changed) reboot_required_ = true;
  }
  return true;
}

bool ConfigStore::stage_config(const JsonValue& patch, uint64_t now_ms,
                               std::string& out_token, bool& out_needs_reboot, std::string& error_out) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  WlcKvBackend* kv = nullptr;
  DeviceConfig base;
  {
    std::lock_guard<std::mutex> lk(mu_);
    kv = kv_;
    base = cfg_known_good_;
  }

  DeviceConfig cand = base;
  if (!cand.apply_patch(patch, error_out)) return false;
  if (!cand.validate(error_out)) return false;
  if (cand.to_json(false).dump().size() > kMaxNvsConfigBytes) {
    error_out = "config_too_large: settings exceed the 3,999-byte storage limit; nothing was changed";
    return false;
  }

  uint8_t tok_raw[12]{};
  random_bytes(tok_raw, sizeof(tok_raw));
  out_token = hex_encode(tok_raw, sizeof(tok_raw));
  out_needs_reboot = (cand.usb_role != base.usb_role);

  if (!save_candidate_kv(kv, cand, out_token, out_needs_reboot)) {
    clear_candidate_kv(kv);
    error_out = "nvs_stage_failed";
    return false;
  }

  std::vector<AuthorizedKey> keys = parse_authorized_keys(cand.authorized_keys_lines);
  {
    std::lock_guard<std::mutex> lk(mu_);
    cfg_candidate_ = cand;
    cfg_active_ = std::move(cand);
    parsed_keys_ = std::move(keys);
    pending_confirm_ = true;
    pending_token_ = out_token;
    pending_deadline_ms_ = now_ms + kConfirmWindowMs;
    if (out_needs_reboot) reboot_required_ = true;
  }
  return true;
}

bool ConfigStore::confirm_config(const std::string& token, std::string& error_out) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  WlcKvBackend* kv = nullptr;
  DeviceConfig cand;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!pending_confirm_) {
      error_out = "no_pending_config";
      return false;
    }
    if (!constant_time_eq_str(token, pending_token_)) {
      error_out = "invalid_confirm_token";
      return false;
    }
    kv = kv_;
    cand = cfg_candidate_;
  }

  if (!save_known_good_kv(kv, cand)) {
    error_out = "nvs_commit_failed";
    return false;
  }
  clear_candidate_kv(kv);

  std::vector<AuthorizedKey> keys = parse_authorized_keys(cand.authorized_keys_lines);
  {
    std::lock_guard<std::mutex> lk(mu_);
    cfg_known_good_ = cand;
    cfg_active_ = std::move(cand);
    parsed_keys_ = std::move(keys);
    pending_confirm_ = false;
    pending_token_.clear();
    pending_deadline_ms_ = 0;
  }
  return true;
}

bool ConfigStore::rollback_with_write_lock(bool& out_needs_reboot) {
  WlcKvBackend* kv = nullptr;
  DeviceConfig good;
  {
    std::lock_guard<std::mutex> lk(mu_);
    kv = kv_;
    good = cfg_known_good_;
    out_needs_reboot = (cfg_active_.usb_role != cfg_known_good_.usb_role);
  }
  clear_candidate_kv(kv);
  std::vector<AuthorizedKey> keys = parse_authorized_keys(good.authorized_keys_lines);
  {
    std::lock_guard<std::mutex> lk(mu_);
    cfg_active_ = good;
    cfg_candidate_ = std::move(good);
    parsed_keys_ = std::move(keys);
    pending_confirm_ = false;
    pending_token_.clear();
    pending_deadline_ms_ = 0;
    if (out_needs_reboot) reboot_required_ = true;
  }
  return true;
}

bool ConfigStore::rollback_config(bool& out_needs_reboot) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  return rollback_with_write_lock(out_needs_reboot);
}

bool ConfigStore::tick_confirm_timer(uint64_t now_ms, bool& out_rolled_back, bool& out_needs_reboot) {
  out_rolled_back = false;
  out_needs_reboot = false;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!pending_confirm_ || now_ms < pending_deadline_ms_) return false;
  }
  std::lock_guard<std::mutex> wlk(write_mu_);
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!pending_confirm_ || now_ms < pending_deadline_ms_) return false;
  }
  rollback_with_write_lock(out_needs_reboot);
  out_rolled_back = true;
  return true;
}

bool ConfigStore::factory_wipe_all(uint64_t now_ms) {
  (void)now_ms;
  std::lock_guard<std::mutex> wlk(write_mu_);
  WlcKvBackend* kv = nullptr;
  FlightRecorder* flog = nullptr;
  {
    std::lock_guard<std::mutex> lk(mu_);
    kv = kv_;
    flog = flight_log_;
  }
  if (flog) {
    flog->shred_and_clear();
  }
  if (kv) {
    kv->erase_all_secure();
  }
  DeviceConfig def;
  init_defaults(def);
  Ed25519Keypair kp;
  ensure_host_keypair_kv(kv, kp);
  {
    std::lock_guard<std::mutex> lk(mu_);
    host_kp_.clear();
    host_kp_ = kp;
    cfg_known_good_ = def;
    cfg_candidate_ = def;
    cfg_active_ = std::move(def);
    pending_confirm_ = false;
    pending_token_.clear();
    pending_deadline_ms_ = 0;
    parsed_keys_.clear();
  }
  kp.clear();
  return true;
}

bool ConfigStore::set_screen_lock(const std::string& mode, const std::string& pin, std::string& error_out) {
  JsonValue patch = JsonValue::make_object();
  patch.set("screen_lock", JsonValue::make_string(mode));
  if (mode == "pin") patch.set("screen_pin", JsonValue::make_string(pin));
  return keep_at_once(patch, error_out);
}

bool ConfigStore::keep_at_once(const JsonValue& patch, std::string& error_out) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  WlcKvBackend* kv = nullptr;
  DeviceConfig next;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!cfg_active_.provisioned) {
      error_out = "not_set_up";
      return false;
    }
    if (pending_confirm_) {
      error_out = "change_waits_for_keep";
      return false;
    }
    kv = kv_;
    next = cfg_known_good_;
  }
  if (!next.apply_patch(patch, error_out) || !next.validate(error_out)) return false;
  if (next.to_json(false).dump().size() > kMaxNvsConfigBytes) {
    error_out = "config_too_large";
    return false;
  }
  if (!save_known_good_kv(kv, next)) {
    error_out = "nvs_write_failed";
    return false;
  }
  std::lock_guard<std::mutex> lk(mu_);
  cfg_known_good_ = next;
  cfg_candidate_ = next;
  cfg_active_ = std::move(next);
  return true;
}

bool ConfigStore::load_tls_identity(std::string& certificate, std::string& key) const {
  std::lock_guard<std::mutex> lk(mu_);
  return kv_ && kv_->get_string("tls_crt", certificate) && kv_->get_string("tls_key", key) && !certificate.empty() && !key.empty();
}

void ConfigStore::save_tls_identity(const std::string& certificate, const std::string& key) {
  std::lock_guard<std::mutex> wlk(write_mu_);
  if (!kv_) return;
  kv_->put_string("tls_crt", certificate);
  kv_->put_string("tls_key", key);
}

bool ConfigStore::verify_screen_pin(const std::string& pin) const {
  std::string hash;
  {
    std::lock_guard<std::mutex> lk(mu_);
    hash = cfg_active_.screen_pin_hash;
  }
  return !hash.empty() && verify_password_pbkdf2(pin, hash);
}

bool ConfigStore::verify_password_for_user(const std::string& username, const std::string& password, std::string& resolved_role) const {
  std::string tier, admin_hash, sh_hash;
  bool sh_enabled = false;
  {
    std::lock_guard<std::mutex> lk(mu_);
    tier = cfg_active_.security_tier;
    admin_hash = cfg_active_.admin_pw_hash;
    sh_enabled = cfg_active_.smarthands_enabled;
    sh_hash = cfg_active_.smarthands_pw_hash;
  }
  // PBKDF2 runs outside `mu_` so SSH/BLE/status readers never wait on password hashing.
  if (tier != "gobag_rescue") return false;
  if (username == "admin" || username == "root") {
    if (verify_password_pbkdf2(password, admin_hash)) {
      resolved_role = "admin";
      return true;
    }
    return false;
  }
  if (username == "smarthands") {
    if (sh_enabled && !sh_hash.empty() && verify_password_pbkdf2(password, sh_hash)) {
      resolved_role = "smarthands";
      return true;
    }
    return false;
  }
  // Port-targeted user (e.g. ttyS1, ttyUSB0) when Go-Bag admin or smarthands password matches
  if (username.rfind("tty", 0) == 0) {
    if (!admin_hash.empty() && verify_password_pbkdf2(password, admin_hash)) {
      resolved_role = "admin";
      return true;
    }
    if (sh_enabled && !sh_hash.empty() && verify_password_pbkdf2(password, sh_hash)) {
      resolved_role = "smarthands";
      return true;
    }
  }
  return false;
}

JsonValue evaluate_ble_auth_verify(const JsonValue& req,
                                   BleAuthSession& session,
                                   const ConfigStore* cfg,
                                   LoginRateLimiter* rate_limiter,
                                   uint64_t now_ms) {
  auto make_err = [](const char* code) {
    JsonValue err = JsonValue::make_object();
    err.set("ok", JsonValue::make_bool(false));
    err.set("error", JsonValue::make_string(code));
    return err;
  };

  if (rate_limiter && rate_limiter->is_locked_out("ble", now_ms)) {
    session.reset();
    return make_err("rate_limited");
  }

  const std::string atype = req.get_string("auth_type");
  if (atype == "ed25519") {
    std::vector<uint8_t> cpk, csig;
    bool ok = session.handshake_started() &&
              base64_decode(req.get_string("pk"), cpk) &&
              base64_decode(req.get_string("sig"), csig) &&
              cfg &&
              session.verify_client_ed25519(cfg->parsed_authorized_keys(), cpk, csig);
    if (!ok) {
      session.reset();
      if (rate_limiter) rate_limiter->record_failure("ble", now_ms);
      return make_err("ble_ed25519_auth_failed");
    }
    if (rate_limiter) rate_limiter->record_success("ble");
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("authenticated", JsonValue::make_bool(true));
    resp.set("role", JsonValue::make_string("admin"));
    return resp;
  }

  if (atype == "password") {
    std::vector<uint8_t> ct;
    std::string pt;
    JsonValue creds;
    std::string resolved_role;
    bool ok = session.handshake_started() &&
              base64_decode(req.get_string("ct"), ct) &&
              session.decrypt_handshake_envelope(static_cast<uint64_t>(req.get_int("seq", 0)), ct, pt) &&
              JsonValue::parse(pt, creds, 512) &&
              cfg &&
              cfg->verify_password_for_user(creds.get_string("username"), creds.get_string("password"), resolved_role);
    if (!pt.empty()) secure_zero(&pt[0], pt.size());
    if (!ok) {
      session.reset();
      if (rate_limiter) rate_limiter->record_failure("ble", now_ms);
      return make_err("ble_password_auth_failed");
    }
    if (rate_limiter) rate_limiter->record_success("ble");
    session.mark_authenticated(resolved_role);
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("authenticated", JsonValue::make_bool(true));
    resp.set("role", JsonValue::make_string(resolved_role));
    return resp;
  }

  session.reset();
  if (rate_limiter) rate_limiter->record_failure("ble", now_ms);
  return make_err("auth_required");
}

}  // namespace wlc
