/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_crypto_auth.h"
#include "wlc_flight_recorder.h"
#include "wlc_json.h"
#include "wlc_platform.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace wlc {

struct PortDefaults {
  uint32_t baud = 115200;
  uint8_t data_bits = 8;
  char parity = 'N';  // 'N', 'E', 'O'
  uint8_t stop_bits = 1;
  bool hw_flow = false;
  bool autobaud = false;
  uint16_t paste_guard_ms = 0;
};

struct DeviceConfig {
  bool provisioned = false;
  std::string hostname;
  std::string deployment_mode = "usb_ble";       // usb_ble | hotspot | lan_oob | mesh
  std::string usb_role = "otg_host_vcp";         // otg_host_vcp | device_composite | device_hid_kvm
  std::string security_tier = "high_permanent";  // high_permanent | gobag_rescue
  bool stealth_led = false;
  bool ble_long_range = false;
  bool uart1_hw_flow = false;
  std::string default_port = "/dev/ttyS1";

  // Auth credentials
  std::vector<std::string> authorized_keys_lines;
  std::string admin_pw_hash;
  bool smarthands_enabled = false;
  std::string smarthands_pw_hash;
  bool web_console_enabled = false;
  uint16_t web_port = 80;
  uint16_t ssh_port = 22;

  // Hotspot settings
  std::string ap_ssid;
  std::string ap_psk;
  bool ap_wpa3 = false;

  // LAN OOB settings
  std::string sta_ssid;
  std::string sta_psk;
  std::string eap_method = "none";  // none | tls | peap | ttls
  std::string eap_identity;
  std::string eap_username;
  std::string eap_password;
  std::string eap_ca_cert_pem;
  std::string eap_client_cert_pem;
  std::string eap_client_key_pem;

  // Mesh settings
  std::string mesh_role = "gateway";  // gateway | node
  uint8_t mesh_channel = 6;
  std::string mesh_key_hex;  // 32-byte (64 hex chars) shared secret

  // Per-port defaults
  std::map<std::string, PortDefaults> ports;

  JsonValue to_json(bool redact_secrets = false) const;
  bool apply_patch(const JsonValue& patch, std::string& error_out);
  bool validate(std::string& error_out) const;
};

class WlcKvBackend {
 public:
  virtual ~WlcKvBackend() = default;
  virtual bool get_string(const std::string& key, std::string& out) = 0;
  virtual bool put_string(const std::string& key, const std::string& val) = 0;
  virtual bool erase_all_secure() = 0;
};

class MemoryKvBackend : public WlcKvBackend {
 public:
  bool get_string(const std::string& key, std::string& out) override;
  bool put_string(const std::string& key, const std::string& val) override;
  bool erase_all_secure() override;
  size_t key_count() const { return kv_.size(); }

 private:
  std::map<std::string, std::string> kv_;
};

#if !WLC_TARGET_HOST
class NvsKvBackend : public WlcKvBackend {
 public:
  bool get_string(const std::string& key, std::string& out) override;
  bool put_string(const std::string& key, const std::string& val) override;
  bool erase_all_secure() override;
};
#endif

class ConfigStore {
 public:
  static constexpr uint64_t kConfirmWindowMs = 90000ULL;

  ConfigStore(WlcKvBackend* kv = nullptr, FlightRecorder* flight_log = nullptr);
  void set_backends(WlcKvBackend* kv, FlightRecorder* flight_log);

  bool load(uint64_t now_ms);
  const DeviceConfig& active() const { return cfg_active_; }
  const DeviceConfig& known_good() const { return cfg_known_good_; }
  const Ed25519Keypair& host_keypair() const { return host_kp_; }
  const std::vector<AuthorizedKey>& parsed_authorized_keys() const { return parsed_keys_; }

  bool is_provisioned() const { return cfg_active_.provisioned; }
  bool has_pending_confirm() const { return pending_confirm_; }
  uint32_t pending_confirm_remaining_sec(uint64_t now_ms) const;
  const std::string& pending_token() const { return pending_token_; }
  bool reboot_required_pending() const { return reboot_required_; }
  void clear_reboot_required() { reboot_required_ = false; }

  // Direct provision (used only on physical USB unprovisioned/boot-window or admin auth)
  bool provision(const JsonValue& cfg_patch, std::string& error_out);

  // Transactional 90s Commit-Confirm
  bool stage_config(const JsonValue& patch, uint64_t now_ms, std::string& out_token, bool& out_needs_reboot, std::string& error_out);
  bool confirm_config(const std::string& token, std::string& error_out);
  bool rollback_config(bool& out_needs_reboot);
  bool tick_confirm_timer(uint64_t now_ms, bool& out_rolled_back, bool& out_needs_reboot);

  // Anti-theft 10s BOOT physical wipe (erases NVS secrets/keys AND shreds Flight Recorder)
  bool factory_wipe_all(uint64_t now_ms);

  // Auth verification helpers
  bool verify_password_for_user(const std::string& username, const std::string& password, std::string& resolved_role) const;

 private:
  void init_defaults(DeviceConfig& cfg) const;
  void refresh_parsed_keys();
  bool save_known_good();
  bool save_candidate(bool boot_armed);
  bool clear_candidate_nvs();
  bool ensure_host_keypair();

  WlcKvBackend* kv_ = nullptr;
  FlightRecorder* flight_log_ = nullptr;
  DeviceConfig cfg_known_good_;
  DeviceConfig cfg_candidate_;
  DeviceConfig cfg_active_;
  Ed25519Keypair host_kp_;
  std::vector<AuthorizedKey> parsed_keys_;
  bool pending_confirm_ = false;
  std::string pending_token_;
  uint64_t pending_deadline_ms_ = 0;
  bool reboot_required_ = false;
};

}  // namespace wlc
