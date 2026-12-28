/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_config.h"

#include <algorithm>
#include <cctype>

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
  out.apply_patch(j, dummy);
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
    j.set("ap_psk_set", JsonValue::make_bool(!ap_psk.empty()));
    j.set("sta_psk_set", JsonValue::make_bool(!sta_psk.empty()));
    j.set("mesh_key_set", JsonValue::make_bool(!mesh_key_hex.empty()));
  } else {
    j.set("admin_pw_hash", JsonValue::make_string(admin_pw_hash));
    j.set("smarthands_pw_hash", JsonValue::make_string(smarthands_pw_hash));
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

bool DeviceConfig::apply_patch(const JsonValue& patch, std::string& error_out) {
  if (!patch.is_object()) {
    error_out = "config_must_be_object";
    return false;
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
  Preferences p;
  if (!p.begin("wlc_cfg", false)) return false;
  size_t w = p.putString(key.c_str(), val.c_str());
  p.end();
  return w > 0 || val.empty();
}

bool NvsKvBackend::erase_all_secure() {
  Preferences p;
  if (p.begin("wlc_cfg", false)) {
    static const char* kKeys[] = {"cfg_good", "cfg_cand", "cand_pend", "cand_boot", "cand_tok", "host_pk", "host_sk"};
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
  kv_ = kv;
  flight_log_ = flight_log;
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

bool ConfigStore::ensure_host_keypair() {
  std::string pk_hex, sk_hex;
  if (kv_ && kv_->get_string("host_pk", pk_hex) && kv_->get_string("host_sk", sk_hex)) {
    std::vector<uint8_t> pk, sk;
    if (hex_decode(pk_hex, pk) && hex_decode(sk_hex, sk) && pk.size() == 32 && sk.size() == 64) {
      std::copy(pk.begin(), pk.end(), host_kp_.pk.begin());
      std::copy(sk.begin(), sk.end(), host_kp_.sk.begin());
      host_kp_.valid = true;
      secure_zero(sk.data(), sk.size());
      secure_zero(&sk_hex[0], sk_hex.size());
      return true;
    }
  }
  if (!generate_ed25519_keypair(host_kp_)) return false;
  if (kv_) {
    kv_->put_string("host_pk", hex_encode(host_kp_.pk.data(), 32));
    std::string sk_h = hex_encode(host_kp_.sk.data(), 64);
    kv_->put_string("host_sk", sk_h);
    secure_zero(&sk_h[0], sk_h.size());
  }
  return true;
}

void ConfigStore::refresh_parsed_keys() {
  parsed_keys_ = parse_authorized_keys(cfg_active_.authorized_keys_lines);
}

bool ConfigStore::load(uint64_t now_ms) {
  crypto_init();
  init_defaults(cfg_known_good_);
  cfg_candidate_ = cfg_known_good_;
  cfg_active_ = cfg_known_good_;
  pending_confirm_ = false;
  pending_token_.clear();
  pending_deadline_ms_ = 0;

  ensure_host_keypair();

  if (kv_) {
    std::string good_s;
    if (kv_->get_string("cfg_good", good_s)) {
      JsonValue j;
      if (JsonValue::parse(good_s, j, 32768)) {
        cfg_known_good_ = parse_config_json(j, cfg_known_good_);
      }
    }

    std::string pend_s, boot_s, cand_s, tok_s;
    kv_->get_string("cand_pend", pend_s);
    kv_->get_string("cand_boot", boot_s);
    if (pend_s == "1" && kv_->get_string("cfg_cand", cand_s) && kv_->get_string("cand_tok", tok_s)) {
      JsonValue jc;
      if (boot_s == "1" && JsonValue::parse(cand_s, jc, 32768)) {
        // Boot once into candidate and arm 90s timer; clear cand_boot so a second unconfirmed reboot rolls back!
        kv_->put_string("cand_boot", "0");
        cfg_candidate_ = parse_config_json(jc, cfg_known_good_);
        cfg_active_ = cfg_candidate_;
        pending_confirm_ = true;
        pending_token_ = tok_s;
        pending_deadline_ms_ = now_ms + kConfirmWindowMs;
      } else {
        // Unconfirmed across reboot -> automatic rollback to cfg_known_good!
        clear_candidate_nvs();
        cfg_active_ = cfg_known_good_;
      }
    } else {
      cfg_active_ = cfg_known_good_;
    }
  }

  refresh_parsed_keys();
  return true;
}

bool ConfigStore::save_known_good() {
  if (!kv_) return true;
  return kv_->put_string("cfg_good", cfg_known_good_.to_json(false).dump());
}

bool ConfigStore::save_candidate(bool boot_armed) {
  if (!kv_) return true;
  bool ok = kv_->put_string("cfg_cand", cfg_candidate_.to_json(false).dump());
  ok &= kv_->put_string("cand_tok", pending_token_);
  ok &= kv_->put_string("cand_pend", "1");
  ok &= kv_->put_string("cand_boot", boot_armed ? "1" : "0");
  return ok;
}

bool ConfigStore::clear_candidate_nvs() {
  pending_confirm_ = false;
  pending_token_.clear();
  pending_deadline_ms_ = 0;
  if (!kv_) return true;
  bool ok = kv_->put_string("cand_pend", "0");
  ok &= kv_->put_string("cand_boot", "0");
  ok &= kv_->put_string("cand_tok", "");
  ok &= kv_->put_string("cfg_cand", "");
  return ok;
}

uint32_t ConfigStore::pending_confirm_remaining_sec(uint64_t now_ms) const {
  if (!pending_confirm_ || now_ms >= pending_deadline_ms_) return 0;
  return static_cast<uint32_t>((pending_deadline_ms_ - now_ms + 999ULL) / 1000ULL);
}

bool ConfigStore::provision(const JsonValue& cfg_patch, std::string& error_out) {
  DeviceConfig next = cfg_known_good_;
  next.provisioned = true;
  if (!next.apply_patch(cfg_patch, error_out)) return false;
  if (!next.validate(error_out)) return false;

  bool usb_changed = (next.usb_role != cfg_active_.usb_role);
  cfg_known_good_ = next;
  cfg_active_ = next;
  clear_candidate_nvs();
  if (!save_known_good()) {
    error_out = "nvs_write_failed";
    return false;
  }
  if (usb_changed) reboot_required_ = true;
  refresh_parsed_keys();
  return true;
}

bool ConfigStore::stage_config(const JsonValue& patch, uint64_t now_ms,
                               std::string& out_token, bool& out_needs_reboot, std::string& error_out) {
  DeviceConfig cand = cfg_known_good_;
  if (!cand.apply_patch(patch, error_out)) return false;
  if (!cand.validate(error_out)) return false;

  uint8_t tok_raw[12]{};
  random_bytes(tok_raw, sizeof(tok_raw));
  out_token = hex_encode(tok_raw, sizeof(tok_raw));

  out_needs_reboot = (cand.usb_role != cfg_known_good_.usb_role);
  cfg_candidate_ = cand;
  cfg_active_ = cand;
  pending_confirm_ = true;
  pending_token_ = out_token;
  pending_deadline_ms_ = now_ms + kConfirmWindowMs;
  if (out_needs_reboot) reboot_required_ = true;

  if (!save_candidate(out_needs_reboot)) {
    cfg_active_ = cfg_known_good_;
    clear_candidate_nvs();
    error_out = "nvs_stage_failed";
    return false;
  }
  refresh_parsed_keys();
  return true;
}

bool ConfigStore::confirm_config(const std::string& token, std::string& error_out) {
  if (!pending_confirm_) {
    error_out = "no_pending_config";
    return false;
  }
  if (!constant_time_eq_str(token, pending_token_)) {
    error_out = "invalid_confirm_token";
    return false;
  }
  cfg_known_good_ = cfg_candidate_;
  cfg_active_ = cfg_known_good_;
  if (!save_known_good()) {
    error_out = "nvs_commit_failed";
    return false;
  }
  clear_candidate_nvs();
  refresh_parsed_keys();
  return true;
}

bool ConfigStore::rollback_config(bool& out_needs_reboot) {
  out_needs_reboot = (cfg_active_.usb_role != cfg_known_good_.usb_role);
  cfg_active_ = cfg_known_good_;
  cfg_candidate_ = cfg_known_good_;
  clear_candidate_nvs();
  if (out_needs_reboot) reboot_required_ = true;
  refresh_parsed_keys();
  return true;
}

bool ConfigStore::tick_confirm_timer(uint64_t now_ms, bool& out_rolled_back, bool& out_needs_reboot) {
  out_rolled_back = false;
  out_needs_reboot = false;
  if (!pending_confirm_) return false;
  if (now_ms >= pending_deadline_ms_) {
    rollback_config(out_needs_reboot);
    out_rolled_back = true;
    return true;
  }
  return false;
}

bool ConfigStore::factory_wipe_all(uint64_t now_ms) {
  (void)now_ms;
  if (flight_log_) {
    flight_log_->shred_and_clear();
  }
  host_kp_.clear();
  if (kv_) {
    kv_->erase_all_secure();
  }
  init_defaults(cfg_known_good_);
  cfg_candidate_ = cfg_known_good_;
  cfg_active_ = cfg_known_good_;
  pending_confirm_ = false;
  pending_token_.clear();
  pending_deadline_ms_ = 0;
  parsed_keys_.clear();
  ensure_host_keypair();
  return true;
}

bool ConfigStore::verify_password_for_user(const std::string& username, const std::string& password, std::string& resolved_role) const {
  if (cfg_active_.security_tier != "gobag_rescue") return false;
  if (username == "admin" || username == "root") {
    if (verify_password_pbkdf2(password, cfg_active_.admin_pw_hash)) {
      resolved_role = "admin";
      return true;
    }
    return false;
  }
  if (username == "smarthands") {
    if (cfg_active_.smarthands_enabled && !cfg_active_.smarthands_pw_hash.empty() &&
        verify_password_pbkdf2(password, cfg_active_.smarthands_pw_hash)) {
      resolved_role = "smarthands";
      return true;
    }
    return false;
  }
  // Port-targeted user (e.g. ttyS1, ttyUSB0) when Go-Bag admin or smarthands password matches
  if (username.rfind("tty", 0) == 0) {
    if (!cfg_active_.admin_pw_hash.empty() && verify_password_pbkdf2(password, cfg_active_.admin_pw_hash)) {
      resolved_role = "admin";
      return true;
    }
    if (cfg_active_.smarthands_enabled && !cfg_active_.smarthands_pw_hash.empty() &&
        verify_password_pbkdf2(password, cfg_active_.smarthands_pw_hash)) {
      resolved_role = "smarthands";
      return true;
    }
  }
  return false;
}

}  // namespace wlc
