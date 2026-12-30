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
#include <mutex>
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

  // Lock of the touch screen: "pin" or "none". Empty: never chosen, and then a board that is set up
  // stays locked until its owner chooses. Before the setup nobody owns the board: no lock.
  std::string screen_lock;
  std::string screen_pin_hash;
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
  bool apply_patch(const JsonValue& patch, std::string& error_out, bool allow_internal = false);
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
  // ESP-IDF single-page NVS_TYPE_STR limit (Page::CHUNK_MAX_SIZE = 4000 minus NUL).
  // Checked before any NVS write so oversized configs fail cleanly without touching
  // the 20 KiB NVS partition or risking an unprovisioned state on write failure.
  static constexpr size_t kMaxNvsConfigBytes = 3999;

  // Stack-only POD snapshot for high-frequency `loop()`, LED, status-line, BLE connect,
  // and ESP-NOW callbacks so periodic paths never heap-copy certificates or SSH keys.
  struct LoopState {
    bool provisioned = false;
    bool stealth_led = false;
    bool ble_long_range = false;
    bool pending_confirm = false;
    uint8_t mesh_channel = 6;
    char deployment_mode[16]{};
    char security_tier[20]{};
  };

  ConfigStore(WlcKvBackend* kv = nullptr, FlightRecorder* flight_log = nullptr);
  void set_backends(WlcKvBackend* kv, FlightRecorder* flight_log);

  bool load(uint64_t now_ms);
  LoopState loop_state() const;
  DeviceConfig active() const;
  DeviceConfig known_good() const;
  Ed25519Keypair host_keypair() const;
  std::vector<AuthorizedKey> parsed_authorized_keys() const;

  bool is_provisioned() const;
  bool verify_screen_pin(const std::string& pin) const;
  // Keeps a change at once, without the 90 seconds: only for settings that cannot cut a connection.
  // Nothing is applied beyond the settings themselves: the Wi-Fi and the speeds in use stay as they are.
  bool keep_at_once(const JsonValue& patch, std::string& error_out);
  // The lock of the screen, kept at once. `pin` is used for "pin".
  bool load_tls_identity(std::string& certificate, std::string& key) const;
  void save_tls_identity(const std::string& certificate, const std::string& key);
  bool set_screen_lock(const std::string& mode, const std::string& pin, std::string& error_out);
  bool has_pending_confirm() const;
  uint32_t pending_confirm_remaining_sec(uint64_t now_ms) const;
  std::string pending_token() const;
  bool reboot_required_pending() const;
  void clear_reboot_required();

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
  bool save_known_good_kv(WlcKvBackend* kv, const DeviceConfig& cfg);
  bool save_candidate_kv(WlcKvBackend* kv, const DeviceConfig& cand, const std::string& token, bool boot_armed);
  bool clear_candidate_kv(WlcKvBackend* kv);
  bool ensure_host_keypair_kv(WlcKvBackend* kv, Ed25519Keypair& kp_out);
  bool rollback_with_write_lock(bool& out_needs_reboot);

  // Lock hierarchy: `write_mu_` -> (`FlightRecorder::io_mu_` or `mu_`).
  // `mu_` is a pure RAM leaf lock guarding active snapshots and is NEVER held across
  // NVS (`kv_->*`), LittleFS (`flight_log_->*`), PBKDF2, BLE, radio or network calls.
  mutable std::mutex write_mu_;
  mutable std::mutex mu_;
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

// Shared BLE verify step (`cmd == "ble_auth_verify"`): enforces `"ble"` rate-limit lockout,
// verifies `ed25519` or `password`, and resets `session` + records a failure on any failed
// or unsupported attempt so a single `ble_auth_init` challenge is strictly single-try.
JsonValue evaluate_ble_auth_verify(const JsonValue& req,
                                   BleAuthSession& session,
                                   const ConfigStore* cfg,
                                   LoginRateLimiter* rate_limiter,
                                   uint64_t now_ms);

}  // namespace wlc
