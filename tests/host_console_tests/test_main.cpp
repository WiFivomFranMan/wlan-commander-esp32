/*
 * Host Unit & Integration Test Suite for wlc_admin_console Portable Core
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ble_frag.h"
#include "wlc_boot_button.h"
#include "wlc_config.h"
#include "wlc_crypto_auth.h"
#include "wlc_ctl_rpc.h"
#include "wlc_flight_recorder.h"
#include "wlc_json.h"
#include "wlc_platform.h"
#include "wlc_serial_mux.h"
#include "wlc_ssh_server.h"
#include "wlc_term.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace wlc;

namespace {

int g_pass = 0;
int g_fail = 0;

#define EXPECT_TRUE(cond)                                                     \
  do {                                                                        \
    if (!(cond)) {                                                            \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " (" #cond ")" \
                << std::endl;                                                 \
      ++g_fail;                                                               \
    } else {                                                                  \
      ++g_pass;                                                               \
    }                                                                         \
  } while (0)

#define EXPECT_EQ(a, b)                                                          \
  do {                                                                           \
    if ((a) != (b)) {                                                            \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " (" #a " == " #b \
                << "): got '" << (a) << "' vs '" << (b) << "'" << std::endl;     \
      ++g_fail;                                                                  \
    } else {                                                                     \
      ++g_pass;                                                                  \
    }                                                                            \
  } while (0)

class MockSerialPort : public WlcSerialPortBackend {
 public:
  bool set_params(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) override {
    std::lock_guard<std::mutex> lk(mu_);
    baud_ = baud;
    data_bits_ = data_bits;
    parity_ = parity;
    stop_bits_ = stop_bits;
    hw_flow_ = hw_flow;
    return true;
  }

  size_t write_bytes(const uint8_t* data, size_t len) override {
    std::lock_guard<std::mutex> lk(mu_);
    tx_captured_.append(reinterpret_cast<const char*>(data), len);
    if (echo_upper_) {
      for (size_t i = 0; i < len; ++i) {
        char c = static_cast<char>(data[i]);
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        rx_queued_.push_back(c);
      }
    }
    return len;
  }

  bool send_break(uint32_t duration_ms) override {
    std::lock_guard<std::mutex> lk(mu_);
    last_break_ms_ = duration_ms;
    ++break_calls_;
    return true;
  }

  size_t poll_rx(uint8_t* out, size_t max_len, uint32_t* framing_errors_out) override {
    if (framing_errors_out) *framing_errors_out = 0;
    std::lock_guard<std::mutex> lk(mu_);
    if (rx_queued_.empty()) return 0;
    size_t n = std::min(max_len, rx_queued_.size());
    std::memcpy(out, rx_queued_.data(), n);
    rx_queued_.erase(0, n);
    return n;
  }

  bool is_online() const override { return online_; }

  void push_rx(const std::string& s) {
    std::lock_guard<std::mutex> lk(mu_);
    rx_queued_ += s;
  }

  std::string tx_captured() const {
    std::lock_guard<std::mutex> lk(mu_);
    return tx_captured_;
  }

  uint32_t baud() const {
    std::lock_guard<std::mutex> lk(mu_);
    return baud_;
  }

  uint32_t break_calls() const {
    std::lock_guard<std::mutex> lk(mu_);
    return break_calls_;
  }

  uint32_t last_break_ms() const {
    std::lock_guard<std::mutex> lk(mu_);
    return last_break_ms_;
  }

  void set_echo_upper(bool v) {
    std::lock_guard<std::mutex> lk(mu_);
    echo_upper_ = v;
  }

 private:
  mutable std::mutex mu_;
  uint32_t baud_ = 115200;
  uint8_t data_bits_ = 8;
  char parity_ = 'N';
  uint8_t stop_bits_ = 1;
  bool hw_flow_ = false;
  bool online_ = true;
  bool echo_upper_ = false;
  std::string tx_captured_;
  std::string rx_queued_;
  uint32_t break_calls_ = 0;
  uint32_t last_break_ms_ = 0;
};

std::string run_shell_capture(const std::string& cmd, int& exit_code) {
  FILE* fp = popen(cmd.c_str(), "r");
  if (!fp) {
    exit_code = -1;
    return "";
  }
  std::string out;
  char buf[512];
  while (size_t n = fread(buf, 1, sizeof(buf), fp)) {
    out.append(buf, n);
  }
  int status = pclose(fp);
  exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return out;
}

std::string read_file_str(const std::string& path) {
  std::ifstream ifs(path);
  std::ostringstream ss;
  ss << ifs.rdbuf();
  return ss.str();
}

void test_crypto_and_ble_handshake() {
  std::cout << "[TEST] Crypto, Ed25519 fingerprint, PBKDF2, rate limit, BLE AEAD handshake..." << std::endl;
  EXPECT_TRUE(crypto_init());

  Ed25519Keypair kp;
  EXPECT_TRUE(generate_ed25519_keypair(kp));
  EXPECT_TRUE(kp.valid);

  std::string publine = format_openssh_ed25519_pubkey(kp.pk.data(), "test-host");
  EXPECT_TRUE(publine.rfind("ssh-ed25519 AAAA", 0) == 0);
  std::string fp = format_ssh_sha256_fingerprint(kp.pk.data());
  EXPECT_TRUE(fp.rfind("SHA256:", 0) == 0);
  EXPECT_TRUE(fp.find('=') == std::string::npos);

  AuthorizedKey ak;
  EXPECT_TRUE(parse_openssh_ed25519_line(publine, ak));
  EXPECT_TRUE(constant_time_eq(ak.pk.data(), kp.pk.data(), 32));
  EXPECT_TRUE(!parse_openssh_ed25519_line("ssh-rsa AAAAB3NzaC1yc2E=", ak));

  std::string h = hash_password_pbkdf2("GoBag#Secret99", 2000);
  EXPECT_TRUE(verify_password_pbkdf2("GoBag#Secret99", h));
  EXPECT_TRUE(!verify_password_pbkdf2("WrongPass", h));

  // Rate limiter exponential backoff
  LoginRateLimiter rl;
  EXPECT_TRUE(!rl.is_locked_out("1.2.3.4", 1000));
  rl.record_failure("1.2.3.4", 1000);
  rl.record_failure("1.2.3.4", 1010);
  rl.record_failure("1.2.3.4", 1020);
  uint64_t rem = 0;
  EXPECT_TRUE(rl.is_locked_out("1.2.3.4", 1500, &rem));
  EXPECT_TRUE(rem > 0);
  rl.record_success("1.2.3.4");
  EXPECT_TRUE(!rl.is_locked_out("1.2.3.4", 1500));

  // BLE X25519 + Ed25519 + ChaCha20-Poly1305 handshake
  uint8_t cli_x_pk[32], cli_x_sk[32];
  EXPECT_TRUE(x25519_keypair(cli_x_pk, cli_x_sk));
  std::vector<uint8_t> cli_nonce(16, 0x42);

  BleAuthSession ble;
  std::vector<uint8_t> srv_x_pk, srv_nonce, host_sig;
  EXPECT_TRUE(ble.begin_handshake(std::vector<uint8_t>(cli_x_pk, cli_x_pk + 32),
                                  cli_nonce, kp, "deadbeef0001",
                                  srv_x_pk, srv_nonce, host_sig));

  // Client verifies server Ed25519 signature over transcript
  const char* kTag = "WLC-BLE-AUTH-v1";
  std::vector<uint8_t> transcript;
  transcript.insert(transcript.end(), kTag, kTag + std::strlen(kTag));
  transcript.insert(transcript.end(), cli_x_pk, cli_x_pk + 32);
  transcript.insert(transcript.end(), cli_nonce.begin(), cli_nonce.end());
  transcript.insert(transcript.end(), srv_x_pk.begin(), srv_x_pk.end());
  transcript.insert(transcript.end(), srv_nonce.begin(), srv_nonce.end());
  const std::string serial = "deadbeef0001";
  transcript.insert(transcript.end(), serial.begin(), serial.end());
  EXPECT_TRUE(ed25519_verify(transcript.data(), transcript.size(), kp.pk.data(), host_sig.data()));

  // Client proves identity with its own Ed25519 keypair
  Ed25519Keypair cli_kp;
  EXPECT_TRUE(generate_ed25519_keypair(cli_kp));
  std::string cli_pub = format_openssh_ed25519_pubkey(cli_kp.pk.data(), "iphone");
  auto aks = parse_authorized_keys({cli_pub});
  std::vector<uint8_t> cli_msg = transcript;
  const char* suffix = "CLIENT";
  cli_msg.insert(cli_msg.end(), suffix, suffix + 6);
  uint8_t cli_sig[64];
  EXPECT_TRUE(ed25519_sign(cli_msg.data(), cli_msg.size(), cli_kp.sk.data(), cli_sig));
  EXPECT_TRUE(ble.verify_client_ed25519(aks,
                                        std::vector<uint8_t>(cli_kp.pk.begin(), cli_kp.pk.end()),
                                        std::vector<uint8_t>(cli_sig, cli_sig + 64)));
  EXPECT_TRUE(ble.is_authenticated());

  // AEAD session encrypt/decrypt + replay protection
  uint64_t seq_s2c = 0;
  std::vector<uint8_t> ct_s2c;
  EXPECT_TRUE(ble.encrypt_s2c("hello-console", seq_s2c, ct_s2c));
  EXPECT_EQ(seq_s2c, 1ULL);

  // Client derives same c2s_key and tests c2s + replay rejection
  uint8_t shared[32];
  EXPECT_TRUE(x25519_shared_secret(cli_x_sk, srv_x_pk.data(), shared));
  std::vector<uint8_t> kdf;
  kdf.insert(kdf.end(), shared, shared + 32);
  kdf.insert(kdf.end(), transcript.begin(), transcript.end());
  kdf.push_back('C'); kdf.push_back('2'); kdf.push_back('S');
  uint8_t c2s_key[32];
  sha256(kdf.data(), kdf.size(), c2s_key);

  uint8_t nonce1[12] = {'C', '2', 'S', 0x01, 0, 0, 0, 0, 0, 0, 0, 1};
  std::vector<uint8_t> ct_c2s;
  const std::string msg1 = "{\"cmd\":\"info\"}";
  EXPECT_TRUE(aead_chacha20poly1305_encrypt(c2s_key, nonce1, nullptr, 0,
                                            reinterpret_cast<const uint8_t*>(msg1.data()),
                                            msg1.size(), ct_c2s));
  std::string pt_out;
  EXPECT_TRUE(ble.decrypt_c2s(1, ct_c2s, pt_out));
  EXPECT_EQ(pt_out, msg1);
  EXPECT_TRUE(!ble.decrypt_c2s(1, ct_c2s, pt_out));  // Replay rejected!
}

void test_commit_confirm_and_wipe() {
  std::cout << "[TEST] Commit-Confirm 90s rollback, across-reboot rollback, and 10s factory wipe..." << std::endl;
  MemoryKvBackend kv;
  MemoryLogStorage log_store;
  FlightRecorder flight(&log_store, 4096, 8192);
  ConfigStore cfg(&kv, &flight);
  EXPECT_TRUE(cfg.load(1000));
  EXPECT_TRUE(!cfg.is_provisioned());

  // Provision device
  Ed25519Keypair admin_kp;
  EXPECT_TRUE(generate_ed25519_keypair(admin_kp));
  std::string admin_pub = format_openssh_ed25519_pubkey(admin_kp.pk.data(), "admin");

  JsonValue prov = JsonValue::make_object();
  prov.set("deployment_mode", JsonValue::make_string("usb_ble"));
  prov.set("security_tier", JsonValue::make_string("high_permanent"));
  JsonValue keys = JsonValue::make_array();
  keys.push(JsonValue::make_string(admin_pub));
  prov.set("authorized_keys", std::move(keys));
  std::string err;
  EXPECT_TRUE(cfg.provision(prov, err));
  EXPECT_TRUE(cfg.is_provisioned());

  // Stage config change to hotspot, fail to confirm before 90s -> rolls back!
  JsonValue patch = JsonValue::make_object();
  patch.set("deployment_mode", JsonValue::make_string("hotspot"));
  patch.set("ap_ssid", JsonValue::make_string("RescueAP"));
  patch.set("ap_psk", JsonValue::make_string("SuperSecretPass123"));
  std::string token;
  bool needs_reboot = false;
  EXPECT_TRUE(cfg.stage_config(patch, 10000, token, needs_reboot, err));
  EXPECT_TRUE(!needs_reboot);
  EXPECT_TRUE(cfg.has_pending_confirm());
  EXPECT_EQ(cfg.active().deployment_mode, std::string("hotspot"));

  // Wrong token fails
  EXPECT_TRUE(!cfg.confirm_config("bad-token", err));
  EXPECT_TRUE(cfg.has_pending_confirm());

  // Tick at 99999 (89.999s) -> still pending; at 100000 (90s) -> rolls back!
  bool rolled_back = false, rb_reboot = false;
  EXPECT_TRUE(!cfg.tick_confirm_timer(99999, rolled_back, rb_reboot));
  EXPECT_TRUE(cfg.tick_confirm_timer(100000, rolled_back, rb_reboot));
  EXPECT_TRUE(rolled_back);
  EXPECT_TRUE(!cfg.has_pending_confirm());
  EXPECT_EQ(cfg.active().deployment_mode, std::string("usb_ble"));

  // Stage again and simulate reboot before confirm -> automatic rollback on load()!
  EXPECT_TRUE(cfg.stage_config(patch, 200000, token, needs_reboot, err));
  ConfigStore cfg_reloaded(&kv, &flight);
  EXPECT_TRUE(cfg_reloaded.load(100));
  EXPECT_TRUE(!cfg_reloaded.has_pending_confirm());
  EXPECT_EQ(cfg_reloaded.active().deployment_mode, std::string("usb_ble"));

  // Stage usb_role change (requires 1 reboot) -> boots into candidate, then confirm_config succeeds
  JsonValue usb_patch = JsonValue::make_object();
  usb_patch.set("usb_role", JsonValue::make_string("device_composite"));
  EXPECT_TRUE(cfg_reloaded.stage_config(usb_patch, 5000, token, needs_reboot, err));
  EXPECT_TRUE(needs_reboot);
  ConfigStore cfg_after_usb_boot(&kv, &flight);
  EXPECT_TRUE(cfg_after_usb_boot.load(1000));
  EXPECT_TRUE(cfg_after_usb_boot.has_pending_confirm());
  EXPECT_EQ(cfg_after_usb_boot.active().usb_role, std::string("device_composite"));
  EXPECT_TRUE(cfg_after_usb_boot.confirm_config(token, err));
  EXPECT_TRUE(!cfg_after_usb_boot.has_pending_confirm());
  EXPECT_EQ(cfg_after_usb_boot.known_good().usb_role, std::string("device_composite"));

  // Record sensitive console line and test 10s factory wipe shreds BOTH NVS and Flight Recorder!
  flight.record_line("/dev/ttyS1", "router# enable secret SensitivePassword123", 1234);
  flight.flush();
  EXPECT_TRUE(flight.total_bytes() > 0);
  EXPECT_TRUE(log_store.has_slot("log_a"));

  EXPECT_TRUE(cfg_after_usb_boot.factory_wipe_all(999999));
  EXPECT_TRUE(!cfg_after_usb_boot.is_provisioned());
  EXPECT_EQ(flight.total_bytes(), static_cast<size_t>(0));
  EXPECT_TRUE(!log_store.has_slot("log_a"));
  EXPECT_TRUE(!log_store.has_slot("log_b"));
  EXPECT_TRUE(flight.read_tail(4096).empty());
}

void test_rpc_autobaud_and_permissions() {
  std::cout << "[TEST] ControlRpc permissions, status line, AutoBaudScorer, Paste-Guard..." << std::endl;
  MemoryKvBackend kv;
  MemoryLogStorage log_store;
  FlightRecorder flight(&log_store, 4096, 8192);
  ConfigStore cfg(&kv, &flight);
  cfg.load(0);

  SerialMux mux(&flight);
  MockSerialPort port_s1;
  mux.register_port({"/dev/ttyS1", "uart", "RS-232 UART1", 115200}, &port_s1);

  ControlRpc rpc(&cfg, &mux, &flight);
  bool led_identified = false;
  rpc.set_side_effects({
      [&](uint32_t) { led_identified = true; },
      nullptr,
      nullptr,
      []() -> size_t { return 2; },
      []() -> std::string { return "usb_ble"; },
  });

  Ed25519Keypair k1;
  generate_ed25519_keypair(k1);
  JsonValue prov = JsonValue::make_object();
  prov.set("cmd", JsonValue::make_string("provision"));
  JsonValue pcfg = JsonValue::make_object();
  pcfg.set("security_tier", JsonValue::make_string("gobag_rescue"));
  pcfg.set("admin_password", JsonValue::make_string("AdminGoBag#2026"));
  pcfg.set("smarthands_enabled", JsonValue::make_bool(true));
  pcfg.set("smarthands_password", JsonValue::make_string("Hands1234"));
  JsonValue keys = JsonValue::make_array();
  keys.push(JsonValue::make_string(format_openssh_ed25519_pubkey(k1.pk.data(), "k1")));
  pcfg.set("authorized_keys", std::move(keys));
  prov.set("config", std::move(pcfg));

  // prov=0 until provisioned: a flasher reads it before an erasing install.
  EXPECT_TRUE(rpc.format_status_line(1000).find(" prov=0 ") != std::string::npos);

  // Unauthenticated remote BLE cannot provision
  RpcContext ble_unauth{RpcTransport::BleAuth, false, "", false, 1000};
  JsonValue r1;
  EXPECT_TRUE(JsonValue::parse(rpc.handle_json(prov.dump(), ble_unauth), r1));
  EXPECT_TRUE(!r1.get_bool("ok"));

  // Unprovisioned physical USB CAN provision
  RpcContext usb_ctx{RpcTransport::PhysicalUsb, false, "", false, 1000};
  EXPECT_TRUE(JsonValue::parse(rpc.handle_json(prov.dump(), usb_ctx), r1));
  EXPECT_TRUE(r1.get_bool("ok"));
  // The web provisioner (wlc-s3-provision.mjs parseProvisionResponse) requires these
  // three to build the pairing QR; without them provisioning fails on real hardware.
  EXPECT_EQ(r1.get_string("serial"), std::string("deadbeef0001"));
  EXPECT_TRUE(r1.get_string("ssh_fingerprint").rfind("SHA256:", 0) == 0);
  EXPECT_EQ(r1.get_string("ssh_fingerprint"), r1.get_string("host_ssh_fingerprint"));
  EXPECT_TRUE(r1.get_string("ssh_host_key").rfind("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5", 0) == 0);

  // Once provisioned, physical USB WITHOUT boot window CANNOT re-provision!
  EXPECT_TRUE(JsonValue::parse(rpc.handle_json(prov.dump(), usb_ctx), r1));
  EXPECT_TRUE(!r1.get_bool("ok"));
  EXPECT_EQ(r1.get_string("error"), std::string("provision_denied_need_boot_or_admin"));

  // Physical USB WITH 60s boot window CAN re-provision!
  usb_ctx.boot_window_active = true;
  EXPECT_TRUE(JsonValue::parse(rpc.handle_json(prov.dump(), usb_ctx), r1));
  EXPECT_TRUE(r1.get_bool("ok"));

  // SmartHands can send_break and ports, but CANNOT stage_config or flight_log_clear!
  RpcContext sh_ctx{RpcTransport::SshExec, true, "smarthands", false, 2000};
  EXPECT_TRUE(JsonValue::parse(rpc.handle_json("{\"cmd\":\"send_break\",\"port\":\"/dev/ttyS1\",\"duration_ms\":300}", sh_ctx), r1));
  EXPECT_TRUE(r1.get_bool("ok"));
  EXPECT_EQ(port_s1.break_calls(), 1U);
  EXPECT_EQ(port_s1.last_break_ms(), 300U);

  EXPECT_TRUE(JsonValue::parse(rpc.handle_json("{\"cmd\":\"flight_log_clear\"}", sh_ctx), r1));
  EXPECT_TRUE(!r1.get_bool("ok"));
  EXPECT_EQ(r1.get_string("error"), std::string("admin_required"));

  // Canonical status line check
  std::string sl = rpc.format_status_line(2000);
  EXPECT_TRUE(sl.find("product=esp32-s3-console") != std::string::npos);
  EXPECT_TRUE(sl.find("version=" WLC_FW_VERSION_PREFIX "+") != std::string::npos);
  EXPECT_TRUE(sl.find("mode=usb_ble") != std::string::npos);
  EXPECT_TRUE(sl.find("sec=gobag_rescue") != std::string::npos);
  EXPECT_TRUE(sl.find(" prov=1 ") != std::string::npos);
  EXPECT_TRUE(sl.find("ports=1") != std::string::npos);
  EXPECT_TRUE(sl.find("mesh=2") != std::string::npos);

  // AutoBaudScorer scoring
  AutoBaudScorer scorer;
  const char* good_banner = "Cisco IOS Software\r\nSwitch> ";
  const uint8_t bad_bytes[] = {0xFF, 0xFE, 0x81, 0x99, 0xC3, 0xFA, 0x00, 0x88};
  scorer.observe(9600, reinterpret_cast<const uint8_t*>(good_banner), std::strlen(good_banner), 0);
  scorer.observe(115200, bad_bytes, sizeof(bad_bytes), 3);
  EXPECT_EQ(scorer.best_baud(115200), 9600U);
}

void test_real_openssh_integration() {
  std::cout << "[TEST] Real macOS /usr/bin/ssh integration against wlc::SshServer..." << std::endl;

  char tmp_dir[] = "/tmp/wlc_ssh_test_XXXXXX";
  char* dir = mkdtemp(tmp_dir);
  EXPECT_TRUE(dir != nullptr);
  if (!dir) return;

  std::string dir_s(dir);
  std::string key_path = dir_s + "/id_ed25519";
  std::string known_hosts = dir_s + "/known_hosts";

  int rc = 0;
  std::string kg_out = run_shell_capture("ssh-keygen -q -t ed25519 -N '' -f '" + key_path + "'", rc);
  EXPECT_EQ(rc, 0);
  std::string pubkey_line = read_file_str(key_path + ".pub");
  while (!pubkey_line.empty() && (pubkey_line.back() == '\n' || pubkey_line.back() == '\r')) {
    pubkey_line.pop_back();
  }
  EXPECT_TRUE(pubkey_line.rfind("ssh-ed25519 ", 0) == 0);

  MemoryKvBackend kv;
  MemoryLogStorage log_store;
  FlightRecorder flight(&log_store, 8192, 16384);
  ConfigStore cfg(&kv, &flight);
  cfg.load(0);

  JsonValue pcfg = JsonValue::make_object();
  pcfg.set("hostname", JsonValue::make_string("wlc-lab-s3"));
  pcfg.set("deployment_mode", JsonValue::make_string("lan_oob"));
  pcfg.set("sta_ssid", JsonValue::make_string("LabMgmtNet"));
  pcfg.set("security_tier", JsonValue::make_string("high_permanent"));
  JsonValue keys = JsonValue::make_array();
  keys.push(JsonValue::make_string(pubkey_line));
  pcfg.set("authorized_keys", std::move(keys));
  std::string err;
  EXPECT_TRUE(cfg.provision(pcfg, err));

  SerialMux mux(&flight);
  MockSerialPort tty_usb0;
  tty_usb0.set_echo_upper(true);
  mux.register_port({"/dev/ttyUSB0", "usb_vcp", "FTDI FT232R", 9600}, &tty_usb0);

  ControlRpc rpc(&cfg, &mux, &flight);
  LoginRateLimiter rl;
  SshServer ssh(SshServerDeps{&cfg, &mux, &flight, &rpc, &rl, nullptr});
  EXPECT_TRUE(ssh.start("127.0.0.1", 0));
  uint16_t port = ssh.bound_port();
  EXPECT_TRUE(port > 0);

  std::string ssh_base =
      "ssh -p " + std::to_string(port) +
      " -i '" + key_path + "'" +
      " -o IdentitiesOnly=yes" +
      " -o StrictHostKeyChecking=no" +
      " -o UserKnownHostsFile='" + known_hosts + "'" +
      " -o BatchMode=yes" +
      " admin@127.0.0.1 ";

  // 1. Identity probe (/proc/sys/kernel/hostname & wlc-identity-probe)
  std::string id_out = run_shell_capture(ssh_base + "\"cat /proc/sys/kernel/hostname\"", rc);
  EXPECT_EQ(rc, 0);
  EXPECT_TRUE(id_out.find("hostname:wlc-lab-s3\n") != std::string::npos);
  EXPECT_TRUE(id_out.find("model:WLAN Commander ESP32-S3 Console (N16R8)\n") != std::string::npos);
  EXPECT_TRUE(id_out.find("serial:deadbeef0001\n") != std::string::npos);
  EXPECT_TRUE(id_out.find("firmware:" WLC_FW_VERSION_PREFIX "+") != std::string::npos);

  // 2. Release file probe (/etc/wlan-commander-release)
  std::string rel_out = run_shell_capture(ssh_base + "\"cat /etc/wlan-commander-release\"", rc);
  EXPECT_EQ(rc, 0);
  EXPECT_TRUE(rel_out.find("WC_PRODUCT=\"esp32-s3-console\"\n") != std::string::npos);
  EXPECT_TRUE(rel_out.find("WC_VERSION=\"" WLC_FW_VERSION_PREFIX "+") != std::string::npos);

  // 3. wlc-console-ctl JSON-RPC over SSH exec
  std::string ctl_out = run_shell_capture(ssh_base + "\"wlc-console-ctl '{\\\"cmd\\\":\\\"info\\\"}'\"", rc);
  EXPECT_EQ(rc, 0);
  JsonValue ctl_json;
  EXPECT_TRUE(JsonValue::parse(ctl_out, ctl_json));
  EXPECT_TRUE(ctl_json.get_bool("ok"));
  EXPECT_EQ(ctl_json.get_string("product"), std::string("esp32-s3-console"));

  // 4. aes256-ctr + hmac-sha2-256 and aes128-ctr + hmac-sha2-256 fallback cipher checks
  std::string aes_ssh =
      "ssh -p " + std::to_string(port) +
      " -i '" + key_path + "'" +
      " -c aes256-ctr -m hmac-sha2-256" +
      " -o IdentitiesOnly=yes -o StrictHostKeyChecking=no" +
      " -o UserKnownHostsFile='" + known_hosts + "' -o BatchMode=yes" +
      " admin@127.0.0.1 \"wlc-identity-probe\"";
  std::string aes_out = run_shell_capture(aes_ssh, rc);
  EXPECT_EQ(rc, 0);
  EXPECT_TRUE(aes_out.find("hostname:wlc-lab-s3\n") != std::string::npos);

  std::string aes128_ssh =
      "ssh -p " + std::to_string(port) +
      " -i '" + key_path + "'" +
      " -c aes128-ctr -m hmac-sha2-256" +
      " -o IdentitiesOnly=yes -o StrictHostKeyChecking=no" +
      " -o UserKnownHostsFile='" + known_hosts + "' -o BatchMode=yes" +
      " admin@127.0.0.1 \"wlc-identity-probe\"";
  std::string aes128_out = run_shell_capture(aes128_ssh, rc);
  EXPECT_EQ(rc, 0);
  EXPECT_TRUE(aes128_out.find("hostname:wlc-lab-s3\n") != std::string::npos);

  // 5. picocom --baud 115200 -- '/dev/ttyUSB0' bidirectional serial data round-trip!
  std::string pico_out = run_shell_capture(
      "printf 'show version\\r\\n' | " + ssh_base +
          "\"exec picocom --baud 115200 -- '/dev/ttyUSB0'\"",
      rc);
  EXPECT_EQ(rc, 0);
  EXPECT_EQ(tty_usb0.baud(), 115200U);
  EXPECT_TRUE(tty_usb0.tx_captured().find("show version") != std::string::npos);
  EXPECT_TRUE(pico_out.find("SHOW VERSION") != std::string::npos);

  // The first SSH line and the welcome text are how other programs recognise a console.
  std::string first_line = run_shell_capture(ssh_base + "-v true 2>&1", rc);
  EXPECT_TRUE(first_line.find("software version WLANCommander_1.0") != std::string::npos);
  // The welcome text of an interactive session names the product: other programs recognise a
  // console by it. Ctrl-] and q end the session.
  std::string welcome = run_shell_capture("printf '\\035q' | " + ssh_base + "-tt", rc);
  EXPECT_TRUE(welcome.find("(esp32-s3-console)") != std::string::npos);

  // 6. Verify unauthorized key is rejected cleanly
  std::string bad_key = dir_s + "/bad_ed25519";
  run_shell_capture("ssh-keygen -q -t ed25519 -N '' -f '" + bad_key + "'", rc);
  std::string bad_ssh =
      "ssh -p " + std::to_string(port) +
      " -i '" + bad_key + "'" +
      " -o IdentitiesOnly=yes -o StrictHostKeyChecking=no" +
      " -o UserKnownHostsFile='" + known_hosts + "' -o BatchMode=yes" +
      " admin@127.0.0.1 \"wlc-identity-probe\" 2>/dev/null";
  run_shell_capture(bad_ssh, rc);
  EXPECT_TRUE(rc != 0);

  // 7. Verify password auth is REJECTED in high_permanent tier
  std::string askpass = dir_s + "/askpass.sh";
  {
    std::ofstream ofs(askpass);
    ofs << "#!/bin/sh\necho 'GoBagRescue#2026'\n";
  }
  chmod(askpass.c_str(), 0700);
  std::string pw_high =
      "SSH_ASKPASS='" + askpass + "' SSH_ASKPASS_REQUIRE=force DISPLAY=:0 " +
      "ssh -p " + std::to_string(port) +
      " -o PubkeyAuthentication=no -o PreferredAuthentications=password" +
      " -o StrictHostKeyChecking=no -o UserKnownHostsFile='" + known_hosts + "'" +
      " admin@127.0.0.1 \"wlc-identity-probe\" 2>/dev/null";
  run_shell_capture(pw_high, rc);
  EXPECT_TRUE(rc != 0);

  // 8. Switch to gobag_rescue tier and test real SSH password auth + interactive shell + ~B RFC 4335 break
  JsonValue gobag = JsonValue::make_object();
  gobag.set("security_tier", JsonValue::make_string("gobag_rescue"));
  gobag.set("admin_password", JsonValue::make_string("GoBagRescue#2026"));
  gobag.set("smarthands_enabled", JsonValue::make_bool(true));
  gobag.set("smarthands_password", JsonValue::make_string("HandsPin99"));
  gobag.set("default_port", JsonValue::make_string("/dev/ttyUSB0"));
  EXPECT_TRUE(cfg.provision(gobag, err));

  std::string pw_ok =
      "SSH_ASKPASS='" + askpass + "' SSH_ASKPASS_REQUIRE=force DISPLAY=:0 " +
      "ssh -p " + std::to_string(port) +
      " -o PubkeyAuthentication=no -o PreferredAuthentications=password" +
      " -o StrictHostKeyChecking=no -o UserKnownHostsFile='" + known_hosts + "'" +
      " ttyUSB0@127.0.0.1 \"wlc-console-ctl '{\\\"cmd\\\":\\\"info\\\"}'\"";
  std::string pw_out = run_shell_capture(pw_ok, rc);
  EXPECT_EQ(rc, 0);
  JsonValue pw_json;
  EXPECT_TRUE(JsonValue::parse(pw_out, pw_json));
  EXPECT_TRUE(pw_json.get_bool("ok"));
  EXPECT_EQ(pw_json.get_string("security_tier"), std::string("gobag_rescue"));

  // Test interactive shell (Ctrl-] b -> 250ms BREAK, Ctrl-] l -> Flight Log, Ctrl-] q -> Quit)
  // and OpenSSH escape ~B (RFC 4335 SSH_MSG_CHANNEL_REQUEST "break") via python3 PTY
  std::string py_script = dir_s + "/test_shell_pty.py";
  {
    std::ofstream ofs(py_script);
    ofs << "import os, pty, select, subprocess, sys, time\n"
        << "master, slave = pty.openpty()\n"
        << "cmd = ['ssh', '-tt', '-p', '" << port << "', '-i', '" << key_path << "', "
        << "'-o', 'IdentitiesOnly=yes', '-o', 'StrictHostKeyChecking=no', "
        << "'-o', 'UserKnownHostsFile=" << known_hosts << "', 'admin@127.0.0.1']\n"
        << "p = subprocess.Popen(cmd, stdin=slave, stdout=slave, stderr=slave, close_fds=True)\n"
        << "os.close(slave)\n"
        << "out = b''\n"
        << "t0 = time.time()\n"
        << "while time.time() - t0 < 5.0 and b'Ctrl-] menu' not in out:\n"
        << "  r, _, _ = select.select([master], [], [], 0.2)\n"
        << "  if r:\n"
        << "    try: out += os.read(master, 4096)\n"
        << "    except OSError: break\n"
        << "os.write(master, b'\\x1db')  # Ctrl-] b (local menu BREAK)\n"
        << "time.sleep(0.25)\n"
        << "os.write(master, b'\\r~B')   # OpenSSH RFC 4335 ~B break\n"
        << "time.sleep(0.25)\n"
        << "os.write(master, b'\\x1dq')  # Ctrl-] q (quit)\n"
        << "t1 = time.time()\n"
        << "while time.time() - t1 < 5.0:\n"
        << "  r, _, _ = select.select([master], [], [], 0.2)\n"
        << "  if r:\n"
        << "    try:\n"
        << "      chunk = os.read(master, 4096)\n"
        << "      if not chunk: break\n"
        << "      out += chunk\n"
        << "    except OSError: break\n"
        << "  elif p.poll() is not None: break\n"
        << "os.close(master)\n"
        << "rc = p.wait(timeout=5)\n"
        << "sys.stdout.buffer.write(out)\n"
        << "sys.exit(rc)\n";
  }
  uint32_t breaks_before = tty_usb0.break_calls();
  std::string shell_out = run_shell_capture("python3 '" + py_script + "'", rc);
  EXPECT_EQ(rc, 0);
  EXPECT_TRUE(shell_out.find("Sent 250ms BREAK") != std::string::npos);
  EXPECT_TRUE(tty_usb0.break_calls() >= breaks_before + 2);  // Both Ctrl-] b and OpenSSH ~B RFC 4335!

  ssh.stop();
  run_shell_capture("rm -rf '" + dir_s + "'", rc);
}


void test_ble_fragmentation() {
  std::cout << "[TEST] WLC-BLE-FRAG-v1 fragmentation & reassembly..." << std::endl;
  using R = BleReassembler::Result;
  auto feed_all = [](BleReassembler& rx, const std::vector<std::string>& pdus, uint64_t now, std::string& out) {
    R r = R::Error;
    for (const auto& p : pdus) r = rx.feed(reinterpret_cast<const uint8_t*>(p.data()), p.size(), now, out);
    return r;
  };

  // A short JSON message goes out unchanged, so small replies look exactly as before.
  const std::string small = "{\"ok\":true}";
  auto pdus = ble_fragment(small, 512, 7, 16384);
  EXPECT_EQ(pdus.size(), static_cast<size_t>(1));
  EXPECT_EQ(pdus[0], small);

  // The ~2 KB `info` reply that NimBLE dropped whole: every PDU fits, and it reassembles.
  std::string big = "{\"blob\":\"";
  for (int i = 0; i < 2700; ++i) big.push_back(static_cast<char>('a' + (i % 26)));
  big += "\"}";
  for (size_t mtu : {23, 185, 247, 512, 517}) {
    pdus = ble_fragment(big, mtu, 42, 16384);
    EXPECT_TRUE(pdus.size() > 1);
    bool all_fit = true;
    for (const auto& p : pdus) all_fit = all_fit && p.size() <= mtu - 3 && static_cast<uint8_t>(p[0]) == kBleFragMarker;
    EXPECT_TRUE(all_fit);
    BleReassembler rx(16384, 10000);
    std::string out;
    EXPECT_TRUE(feed_all(rx, pdus, 1000, out) == R::Complete);
    EXPECT_EQ(out, big);
    EXPECT_TRUE(!rx.in_progress());
  }
  // An MTU below the BLE minimum is treated as 23, never as zero room.
  EXPECT_EQ(ble_att_payload_limit(0), static_cast<size_t>(20));
  EXPECT_EQ(ble_att_payload_limit(9000), static_cast<size_t>(514));

  // A short message starting with the marker must still be framed, or it would be misread.
  const std::string marker_led = std::string(1, static_cast<char>(kBleFragMarker)) + "x";
  pdus = ble_fragment(marker_led, 512, 1, 16384);
  EXPECT_EQ(pdus.size(), static_cast<size_t>(1));
  EXPECT_TRUE(pdus[0].size() == kBleFragHeaderBytes + 2);
  {
    BleReassembler rx(16384, 10000);
    std::string out;
    EXPECT_TRUE(feed_all(rx, pdus, 0, out) == R::Complete);
    EXPECT_EQ(out, marker_led);
  }

  // Sender refuses empty and oversize messages rather than emitting something unreadable.
  EXPECT_TRUE(ble_fragment("", 512, 1, 16384).empty());
  EXPECT_TRUE(ble_fragment(big, 512, 1, 100).empty());

  pdus = ble_fragment(big, 185, 9, 16384);
  {
    // A gap drops the message.
    BleReassembler rx(16384, 10000);
    std::string out;
    std::vector<std::string> gap(pdus);
    gap.erase(gap.begin() + 1);
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(gap[0].data()), gap[0].size(), 0, out) == R::Incomplete);
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(gap[1].data()), gap[1].size(), 0, out) == R::Error);
    EXPECT_TRUE(!rx.in_progress());
  }
  {
    // A fragment from another message id mid-stream drops it.
    BleReassembler rx(16384, 10000);
    std::string out;
    auto other = ble_fragment(big, 185, 10, 16384);
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(pdus[0].data()), pdus[0].size(), 0, out) == R::Incomplete);
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(other[1].data()), other[1].size(), 0, out) == R::Error);
  }
  {
    // Index 0 restarts: an abandoned partial message does not poison the next one.
    BleReassembler rx(16384, 10000);
    std::string out;
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(pdus[0].data()), pdus[0].size(), 0, out) == R::Incomplete);
    EXPECT_TRUE(feed_all(rx, pdus, 0, out) == R::Complete);
    EXPECT_EQ(out, big);
  }
  {
    // A partial message older than the timeout is discarded.
    BleReassembler rx(16384, 10000);
    std::string out;
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(pdus[0].data()), pdus[0].size(), 0, out) == R::Incomplete);
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(pdus[1].data()), pdus[1].size(), 20000, out) == R::Error);
  }
  {
    // The reassembly bound holds even when the declared count would allow more.
    BleReassembler rx(1000, 10000);
    std::string out;
    EXPECT_TRUE(feed_all(rx, pdus, 0, out) == R::Error);
    EXPECT_TRUE(!rx.in_progress());
    std::string whole(1001, '{');
    EXPECT_TRUE(rx.feed(reinterpret_cast<const uint8_t*>(whole.data()), whole.size(), 0, out) == R::Error);
  }
  {
    // Malformed headers: count 0, header with no payload, empty PDU.
    BleReassembler rx(16384, 10000);
    std::string out;
    const uint8_t zero_count[] = {kBleFragMarker, 1, 0, 0, 0, 0, 'x'};
    EXPECT_TRUE(rx.feed(zero_count, sizeof(zero_count), 0, out) == R::Error);
    const uint8_t header_only[] = {kBleFragMarker, 1, 0, 0, 0, 2};
    EXPECT_TRUE(rx.feed(header_only, sizeof(header_only), 0, out) == R::Error);
    EXPECT_TRUE(rx.feed(nullptr, 0, 0, out) == R::Error);
    const uint8_t index_past_count[] = {kBleFragMarker, 1, 0, 0, 0, 1, 'a'};
    EXPECT_TRUE(rx.feed(index_past_count, sizeof(index_past_count), 0, out) == R::Complete);
    EXPECT_EQ(out, std::string("a"));
  }
}

}  // namespace

// BOOT button power-up guard (wlc_boot_button.h). On 2026-12-19 GPIO0 held low by the host's
// line state wiped all three boards, then wiped them again after every software restart,
// because the firmware came up with the pin already low and counted it as a fresh 10 s hold.
void test_boot_button_power_up_guard() {
  std::cout << "[TEST] BOOT button power-up guard (pin low at boot is never a press)..." << std::endl;
  using E = BootButton::Event;

  // Held from power-up for a minute: one notice, never a wipe, never a short press.
  {
    BootButton b;
    EXPECT_TRUE(b.update(true, 1000) == E::HeldAtPowerUp);
    int wipes = 0, shorts = 0, warnings = 0;
    for (uint64_t t = 1010; t <= 61000; t += 10) {
      E e = b.update(true, t);
      wipes += e == E::Wipe; shorts += e == E::ShortPress; warnings += e == E::WipeWarning;
    }
    EXPECT_EQ(wipes, 0);
    EXPECT_EQ(warnings, 0);
    // Released, then glitching low before it is armed: still nothing.
    EXPECT_TRUE(b.update(false, 61010) == E::None);
    EXPECT_TRUE(b.update(true, 61100) == E::None);
    EXPECT_TRUE(b.update(false, 61150) == E::None);
    EXPECT_EQ(shorts, 0);
    EXPECT_TRUE(!b.armed());
    // Released for the full arming time: armed, and announced once.
    EXPECT_TRUE(b.update(false, 61150 + BootButton::kArmReleasedMs) == E::Armed);
    EXPECT_TRUE(b.armed());
    EXPECT_TRUE(b.update(false, 61400) == E::None);
    // After arming a real 10 s hold still wipes, exactly once.
    EXPECT_TRUE(b.update(true, 70000) == E::None);
    EXPECT_TRUE(b.update(true, 73000) == E::WipeWarning);
    EXPECT_TRUE(b.update(true, 80000) == E::Wipe);
    EXPECT_TRUE(b.update(true, 80010) == E::None);
  }

  // Normal boot: released at power-up, arms silently, and both presses behave as before.
  {
    BootButton b;
    EXPECT_TRUE(b.update(false, 500) == E::None);
    EXPECT_TRUE(b.update(true, 600) == E::None);   // pressed before arming: ignored
    EXPECT_TRUE(b.update(false, 650) == E::None);
    EXPECT_TRUE(!b.armed());
    EXPECT_TRUE(b.update(false, 650 + BootButton::kArmReleasedMs) == E::None);  // silent arm
    EXPECT_TRUE(b.armed());
    EXPECT_TRUE(b.update(true, 2000) == E::None);
    EXPECT_TRUE(b.update(false, 2100) == E::ShortPress);
    EXPECT_TRUE(b.update(true, 3000) == E::None);
    EXPECT_TRUE(b.update(false, 3020) == E::None);  // 20 ms bounce is not a press
    EXPECT_TRUE(b.update(true, 4000) == E::None);
    EXPECT_TRUE(b.update(false, 7000) == E::None);  // 3 s: too long for a tap, too short to wipe
    EXPECT_TRUE(b.update(true, 9000) == E::None);
    EXPECT_TRUE(b.update(true, 19000) == E::Wipe);
  }
}

// The web wizard's provisioning payloads, generated from the real buildProvisionPayload by
// web-installer/tests/provision-contract.test.mjs. Every case must provision a fresh board and
// leave the config its `expect` describes. Before this, each side had its own tests and the
// wizard's field names (wifi_ssid, mesh_key, smarthands_pin, admin_password:"") went unread or
// rejected on hardware while both suites passed.
static bool json_subset(const JsonValue& want, const JsonValue& got, const std::string& path, std::string& why) {
  if (want.is_object()) {
    if (!got.is_object()) { why = path + " is not an object"; return false; }
    for (const auto& kv : want.obj_val) {
      const JsonValue* g = got.get(kv.first);
      if (!g) { why = path + "." + kv.first + " missing"; return false; }
      if (!json_subset(kv.second, *g, path + "." + kv.first, why)) return false;
    }
    return true;
  }
  if (want.dump() != got.dump()) {
    why = path + ": want " + want.dump() + ", got " + got.dump();
    return false;
  }
  return true;
}

void test_provision_contract() {
  std::cout << "[TEST] Web wizard provisioning contract (every mode provisions a fresh board)..." << std::endl;
  std::ifstream in(WLC_CONTRACT_PATH);
  EXPECT_TRUE(in.good());
  std::stringstream ss;
  ss << in.rdbuf();
  JsonValue doc;
  EXPECT_TRUE(JsonValue::parse(ss.str(), doc));
  const JsonValue* cases = doc.get("cases");
  EXPECT_TRUE(cases && cases->is_array() && cases->arr_val.size() >= 8);
  if (!cases) return;
  for (const auto& c : cases->arr_val) {
    const std::string name = c.get_string("name");
    const JsonValue* payload = c.get("payload");
    const JsonValue* expect = c.get("expect");
    EXPECT_TRUE(payload && expect);
    if (!payload || !expect) continue;
    MemoryKvBackend kv;
    MemoryLogStorage log_store;
    FlightRecorder flight(&log_store, 4096, 8192);
    ConfigStore cfg(&kv, &flight);
    EXPECT_TRUE(cfg.load(1000));
    std::string err;
    const bool ok = cfg.provision(*payload, err);
    if (!ok) std::cerr << "  contract case \"" << name << "\" rejected: " << err << std::endl;
    EXPECT_TRUE(ok);
    if (!ok) continue;
    EXPECT_TRUE(cfg.is_provisioned());
    JsonValue applied = cfg.active().to_json(true);
    std::string why;
    // Every payload field that to_json reports must have been applied as sent.
    for (const char* f : {"hostname", "deployment_mode", "usb_role", "security_tier", "authorized_keys"}) {
      if (const JsonValue* v = payload->get(f)) {
        JsonValue one = JsonValue::make_object();
        one.set(f, *v);
        const bool same = json_subset(one, applied, "config", why);
        if (!same) std::cerr << "  contract case \"" << name << "\": " << why << std::endl;
        EXPECT_TRUE(same);
      }
    }
    const bool matches = json_subset(*expect, applied, "config", why);
    if (!matches) std::cerr << "  contract case \"" << name << "\": " << why << std::endl;
    EXPECT_TRUE(matches);
  }
}

std::string term_row(const Terminal& t, int row, int back = 0) {
  const TermCell* c = t.row(row, back);
  std::string s;
  for (int i = 0; i < t.cols(); i++) s += c[i].ch;
  s.erase(s.find_last_not_of(' ') + 1);
  return s;
}

void test_live_view_terminal() {
  auto feed = [](Terminal& t, const std::string& s) { t.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size()); };
  {
    Terminal t(80, 24, 100);
    feed(t, "switch>enable\r\nPassword: \r\nswitch#");
    EXPECT_EQ(term_row(t, 0), std::string("switch>enable"));
    EXPECT_EQ(term_row(t, 2), std::string("switch#"));
    EXPECT_EQ(t.cursor_row(), 2);
    EXPECT_EQ(t.cursor_col(), 7);
    // The "--More--" of a pager is wiped with backspaces.
    feed(t, "\r\n --More-- \b\b\b\b\b\b\b\b\b\b          \b\b\b\b\b\b\b\b\b\bVlan10");
    EXPECT_EQ(term_row(t, 3), std::string("Vlan10"));
  }
  {  // exactly 80 characters fit; the 81st wraps, and CR LF after the 80th leaves no empty row
    Terminal t(80, 24, 100);
    feed(t, std::string(80, 'a') + "\r\nb");
    EXPECT_EQ(term_row(t, 0).size(), static_cast<size_t>(80));
    EXPECT_EQ(term_row(t, 1), std::string("b"));
    feed(t, "\r\n" + std::string(81, 'c'));
    EXPECT_EQ(term_row(t, 3), std::string("c"));
  }
  {  // history, and staying on the same text
    Terminal t(20, 4, 10);
    for (int i = 0; i < 30; i++) feed(t, "line " + std::to_string(i) + "\r\n");
    EXPECT_EQ(term_row(t, 0), std::string("line 27"));
    EXPECT_EQ(t.history_size(), 10);
    EXPECT_EQ(term_row(t, 0, 3), std::string("line 24"));
    EXPECT_EQ(term_row(t, 0, 999), std::string("line 17"));
    EXPECT_EQ(t.scrolled_rows(), static_cast<uint64_t>(27));
  }
  {  // cursor moves, erase, insert, delete, scroll region
    Terminal t(20, 5, 10);
    feed(t, "\x1b[2J\x1b[3;5Hmid\x1b[1;1Htop\x1b[5;1Hend");
    EXPECT_EQ(term_row(t, 2), std::string("    mid"));
    EXPECT_EQ(term_row(t, 0), std::string("top"));
    feed(t, "\x1b[3;5H\x1b[2@xy\x1b[1;2H\x1b[K");
    EXPECT_EQ(term_row(t, 2), std::string("    xymid"));
    EXPECT_EQ(term_row(t, 0), std::string("t"));
    feed(t, "\x1b[3;5H\x1b[2P");
    EXPECT_EQ(term_row(t, 2), std::string("    mid"));
    feed(t, "\x1b[2;4r\x1b[4;1Hlast\r\nnew");
    EXPECT_EQ(term_row(t, 0), std::string("t"));
    EXPECT_EQ(term_row(t, 1), std::string("    mid"));
    EXPECT_EQ(term_row(t, 2), std::string("last"));
    EXPECT_EQ(term_row(t, 3), std::string("new"));
    EXPECT_EQ(term_row(t, 4), std::string("end"));
    EXPECT_EQ(t.history_size(), 0);
  }
  {  // colours, titles, frames and other alphabets
    Terminal t(20, 5, 10);
    feed(t, "\x1b[1;31mFAIL\x1b[0m ok \x1b[7mrev\x1b[m");
    EXPECT_EQ(static_cast<int>(t.row(0)[0].attr), 9);
    EXPECT_EQ(static_cast<int>(t.row(0)[5].attr), 7);
    EXPECT_EQ(static_cast<int>(t.row(0)[8].attr), 0x87);
    feed(t, "\r\n\x1b]0;a title\x07x\xE2\x94\x80\xE2\x94\x82\xC3\xA9\x1b(0qx\x1b(Bq");
    EXPECT_EQ(term_row(t, 1), std::string("x-|?-|q"));
  }
  {  // a sequence cut in two pieces, and noise from a wrong speed: no crash, always inside
    Terminal t(20, 5, 10);
    feed(t, "\x1b[3");
    feed(t, "1mA");
    EXPECT_EQ(static_cast<int>(t.row(0)[0].attr), 1);
    uint32_t seed = 12345;
    std::string noise;
    for (int i = 0; i < 200000; i++) {
      seed = seed * 1664525u + 1013904223u;
      noise += static_cast<char>(i % 7 == 0 ? 0x1B : i % 7 == 1 ? '[' : (seed >> 24));
    }
    feed(t, noise);
    EXPECT_TRUE(t.cursor_row() >= 0 && t.cursor_row() < 5 && t.cursor_col() >= 0 && t.cursor_col() < 20);
    EXPECT_TRUE(t.history_size() <= 10);
  }
}

void test_full_log_starts_over_without_overwriting() {
  struct CountingStorage : MemoryLogStorage {
    int shredded = 0, removed = 0;
    bool shred_file(const std::string& slot) override { shredded++; return MemoryLogStorage::shred_file(slot); }
    bool remove_file(const std::string& slot) override { removed++; return MemoryLogStorage::shred_file(slot); }
  } storage;
  FlightRecorder rec(&storage, 2048, 8192);
  const std::string row = std::string(78, 'x') + "\r\n";
  for (int i = 0; i < 400; i++) rec.record("/dev/ttyS1", reinterpret_cast<const uint8_t*>(row.data()), row.size(), i);
  rec.record("/dev/ttyS1", reinterpret_cast<const uint8_t*>("the end\r\n"), 9, 401);
  rec.flush();
  EXPECT_TRUE(storage.removed > 0);
  EXPECT_EQ(storage.shredded, 0);
  EXPECT_TRUE(rec.read_tail(512).find("the end") != std::string::npos);
  EXPECT_TRUE(rec.shred_and_clear());  // a wipe still overwrites both halves
  EXPECT_EQ(storage.shredded, 2);
}

int main() {
  test_crypto_and_ble_handshake();
  test_ble_fragmentation();
  test_commit_confirm_and_wipe();
  test_rpc_autobaud_and_permissions();
  test_provision_contract();
  test_boot_button_power_up_guard();
  test_live_view_terminal();
  test_full_log_starts_over_without_overwriting();
  test_real_openssh_integration();

  std::cout << "\nSummary: " << g_pass << " assertions passed, " << g_fail << " failed." << std::endl;
  return g_fail == 0 ? 0 : 1;
}
