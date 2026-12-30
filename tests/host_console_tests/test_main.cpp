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
#include "wlc_screen_lock.h"
#include "wlc_web_api.h"
#include "wlc_ssh_server.h"
#include "wlc_term.h"

#include <arpa/inet.h>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <mutex>
#include <netinet/in.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace wlc;

namespace {

std::atomic<int> g_pass{0};
std::atomic<int> g_fail{0};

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

namespace ssh_test_wire {

void put_u32(std::vector<uint8_t>& b, uint32_t v) {
  b.push_back((v >> 24) & 0xff);
  b.push_back((v >> 16) & 0xff);
  b.push_back((v >> 8) & 0xff);
  b.push_back(v & 0xff);
}
void put_str(std::vector<uint8_t>& b, const std::string& s) {
  put_u32(b, static_cast<uint32_t>(s.size()));
  b.insert(b.end(), s.begin(), s.end());
}
void put_bytes_str(std::vector<uint8_t>& b, const uint8_t* d, size_t n) {
  put_u32(b, static_cast<uint32_t>(n));
  b.insert(b.end(), d, d + n);
}
void put_mpint(std::vector<uint8_t>& b, const uint8_t* d, size_t n) {
  size_t i = 0;
  while (i < n && d[i] == 0) ++i;
  if (i == n) {
    put_u32(b, 0);
    return;
  }
  bool pad = (d[i] & 0x80) != 0;
  put_u32(b, static_cast<uint32_t>((n - i) + (pad ? 1 : 0)));
  if (pad) b.push_back(0);
  b.insert(b.end(), d + i, d + n);
}
uint32_t rd_u32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
bool read_exact(int fd, uint8_t* out, size_t n) {
  size_t got = 0;
  while (got < n) {
    ssize_t r = ::recv(fd, out + got, n - got, 0);
    if (r <= 0) return false;
    got += static_cast<size_t>(r);
  }
  return true;
}
bool write_all(int fd, const uint8_t* d, size_t n) {
  size_t sent = 0;
  while (sent < n) {
    ssize_t w = ::send(fd, d + sent, n - sent, 0);
    if (w <= 0) return false;
    sent += static_cast<size_t>(w);
  }
  return true;
}
bool send_plain_pkt(int fd, const std::vector<uint8_t>& payload) {
  size_t pad = 8 - ((5 + payload.size()) % 8);
  if (pad < 4) pad += 8;
  uint32_t pkt_len = static_cast<uint32_t>(1 + payload.size() + pad);
  std::vector<uint8_t> wire;
  put_u32(wire, pkt_len);
  wire.push_back(static_cast<uint8_t>(pad));
  wire.insert(wire.end(), payload.begin(), payload.end());
  wire.insert(wire.end(), pad, 0);
  return write_all(fd, wire.data(), wire.size());
}
bool recv_plain_pkt(int fd, std::vector<uint8_t>& payload) {
  uint8_t hdr[5];
  if (!read_exact(fd, hdr, 5)) return false;
  uint32_t pkt_len = rd_u32(hdr);
  uint8_t pad = hdr[4];
  if (pkt_len <= static_cast<uint32_t>(1 + pad)) return false;
  std::vector<uint8_t> rest(pkt_len - 1);
  if (!read_exact(fd, rest.data(), rest.size())) return false;
  payload.assign(rest.begin(), rest.end() - pad);
  return true;
}
bool send_enc_pkt(int fd, const uint8_t key[64], uint64_t& seq, const std::vector<uint8_t>& payload) {
  size_t pad = 8 - ((1 + payload.size()) % 8);
  if (pad < 4) pad += 8;
  uint32_t pkt_len = static_cast<uint32_t>(1 + payload.size() + pad);
  uint8_t len_be[4] = {uint8_t(pkt_len >> 24), uint8_t(pkt_len >> 16), uint8_t(pkt_len >> 8), uint8_t(pkt_len)};
  std::vector<uint8_t> plain;
  plain.push_back(static_cast<uint8_t>(pad));
  plain.insert(plain.end(), payload.begin(), payload.end());
  plain.insert(plain.end(), pad, 0);
  std::vector<uint8_t> sealed;
  if (!openssh_chachapoly_seal(key, seq++, len_be, plain.data(), plain.size(), sealed)) return false;
  return write_all(fd, sealed.data(), sealed.size());
}
bool recv_enc_pkt(int fd, const uint8_t key[64], uint64_t& seq, std::vector<uint8_t>& payload) {
  uint8_t enc_len[4], dec_len[4];
  if (!read_exact(fd, enc_len, 4)) return false;
  if (!openssh_chachapoly_decrypt_len(key, seq, enc_len, dec_len)) return false;
  uint32_t pkt_len = rd_u32(dec_len);
  std::vector<uint8_t> ct_and_tag(pkt_len + 16);
  if (!read_exact(fd, ct_and_tag.data(), ct_and_tag.size())) return false;
  std::vector<uint8_t> plain;
  if (!openssh_chachapoly_open(key, seq++, enc_len, ct_and_tag.data(), pkt_len, ct_and_tag.data() + pkt_len, plain)) return false;
  uint8_t pad = plain[0];
  if (plain.size() < static_cast<size_t>(1 + pad)) return false;
  payload.assign(plain.begin() + 1, plain.end() - pad);
  return true;
}
void derive_key64(const std::vector<uint8_t>& K_mpint, const uint8_t H[32], char letter, const uint8_t sid[32], uint8_t out64[64]) {
  std::vector<uint8_t> in;
  in.insert(in.end(), K_mpint.begin(), K_mpint.end());
  in.insert(in.end(), H, H + 32);
  in.push_back(static_cast<uint8_t>(letter));
  in.insert(in.end(), sid, sid + 32);
  sha256(in.data(), in.size(), out64);
  std::vector<uint8_t> in2;
  in2.insert(in2.end(), K_mpint.begin(), K_mpint.end());
  in2.insert(in2.end(), H, H + 32);
  in2.insert(in2.end(), out64, out64 + 32);
  sha256(in2.data(), in2.size(), out64 + 32);
}

struct Session {
  int fd = -1;
  uint8_t c2s_key[64]{};
  uint8_t s2c_key[64]{};
  uint8_t session_id[32]{};
  uint64_t c_seq = 0;
  uint64_t s_seq = 0;

  ~Session() { close_fd(); }
  void close_fd() {
    if (fd >= 0) {
      ::close(fd);
      fd = -1;
    }
  }

  bool connect_and_kex(uint16_t port) {
    fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) return false;

    const std::string c_banner = "SSH-2.0-WlcHostTest";
    std::string wire_b = c_banner + "\r\n";
    if (!write_all(fd, reinterpret_cast<const uint8_t*>(wire_b.data()), wire_b.size())) return false;
    std::string s_banner;
    char ch = 0;
    while (read_exact(fd, reinterpret_cast<uint8_t*>(&ch), 1)) {
      if (ch == '\n') break;
      if (ch != '\r') s_banner.push_back(ch);
    }

    std::vector<uint8_t> c_kexinit = {20};
    c_kexinit.insert(c_kexinit.end(), 16, 0x22);
    put_str(c_kexinit, "curve25519-sha256");
    put_str(c_kexinit, "ssh-ed25519");
    put_str(c_kexinit, "chacha20-poly1305@openssh.com");
    put_str(c_kexinit, "chacha20-poly1305@openssh.com");
    put_str(c_kexinit, "hmac-sha2-256");
    put_str(c_kexinit, "hmac-sha2-256");
    put_str(c_kexinit, "none");
    put_str(c_kexinit, "none");
    put_str(c_kexinit, "");
    put_str(c_kexinit, "");
    c_kexinit.push_back(0);
    put_u32(c_kexinit, 0);
    if (!send_plain_pkt(fd, c_kexinit)) return false;

    std::vector<uint8_t> s_kexinit;
    if (!recv_plain_pkt(fd, s_kexinit)) return false;

    uint8_t c_pk[32], c_sk[32];
    x25519_keypair(c_pk, c_sk);
    std::vector<uint8_t> ecdh_init = {30};
    put_bytes_str(ecdh_init, c_pk, 32);
    if (!send_plain_pkt(fd, ecdh_init)) return false;

    std::vector<uint8_t> ecdh_reply;
    if (!recv_plain_pkt(fd, ecdh_reply) || ecdh_reply.size() < 9) return false;
    size_t off = 1;
    uint32_t ks_len = rd_u32(ecdh_reply.data() + off);
    off += 4;
    std::vector<uint8_t> ks(ecdh_reply.begin() + off, ecdh_reply.begin() + off + ks_len);
    off += ks_len;
    uint32_t spk_len = rd_u32(ecdh_reply.data() + off);
    off += 4;
    const uint8_t* s_pk = ecdh_reply.data() + off;
    (void)spk_len;

    uint8_t shared[32];
    x25519_shared_secret(c_sk, s_pk, shared);
    std::vector<uint8_t> k_mp;
    put_mpint(k_mp, shared, 32);

    std::vector<uint8_t> h_in;
    put_str(h_in, c_banner);
    put_str(h_in, s_banner);
    put_bytes_str(h_in, c_kexinit.data(), c_kexinit.size());
    put_bytes_str(h_in, s_kexinit.data(), s_kexinit.size());
    put_bytes_str(h_in, ks.data(), ks.size());
    put_bytes_str(h_in, c_pk, 32);
    put_bytes_str(h_in, s_pk, 32);
    h_in.insert(h_in.end(), k_mp.begin(), k_mp.end());
    sha256(h_in.data(), h_in.size(), session_id);

    std::vector<uint8_t> newkeys_s;
    if (!recv_plain_pkt(fd, newkeys_s)) return false;
    if (!send_plain_pkt(fd, {21})) return false;

    derive_key64(k_mp, session_id, 'C', session_id, c2s_key);
    derive_key64(k_mp, session_id, 'D', session_id, s2c_key);
    c_seq = 3;
    s_seq = 3;
    return true;
  }

  bool start_userauth() {
    std::vector<uint8_t> svc_req = {5};
    put_str(svc_req, "ssh-userauth");
    if (!send_enc_pkt(fd, c2s_key, c_seq, svc_req)) return false;
    std::vector<uint8_t> pkt;
    return recv_enc_pkt(fd, s2c_key, s_seq, pkt) && !pkt.empty() && pkt[0] == 6;
  }

  bool auth_password(const std::string& user, const std::string& pw) {
    if (!start_userauth()) return false;
    std::vector<uint8_t> auth_req = {50};
    put_str(auth_req, user);
    put_str(auth_req, "ssh-connection");
    put_str(auth_req, "password");
    auth_req.push_back(0);
    put_str(auth_req, pw);
    if (!send_enc_pkt(fd, c2s_key, c_seq, auth_req)) return false;
    std::vector<uint8_t> pkt;
    return recv_enc_pkt(fd, s2c_key, s_seq, pkt) && !pkt.empty() && pkt[0] == 52;
  }
};

}  // namespace ssh_test_wire

void test_serial_rx_backpressure_and_drop_counters() {
  std::cout << "[TEST] Serial RX retention across SSH window=0 / BLE backpressure & drop counters..." << std::endl;
  crypto_init();

  // 1. BLE console RX backpressure: plaintext is drained from rx_buf when encrypted,
  // no tx_seq_ rollback ever occurs, and a failed notify retries the EXACT same encrypted
  // wire bytes (same seq and ciphertext) even if new output or a port switch arrives meanwhile.
  {
    Ed25519Keypair host_kp;
    EXPECT_TRUE(generate_ed25519_keypair(host_kp));

    BleAuthSession sess;
    uint8_t c_xpk[32], c_xsk[32];
    x25519_keypair(c_xpk, c_xsk);
    std::vector<uint8_t> c_pk_v(c_xpk, c_xpk + 32);
    std::vector<uint8_t> c_nonce(16, 0x33);
    std::vector<uint8_t> s_pk, s_nonce, h_sig;
    EXPECT_TRUE(sess.begin_handshake(c_pk_v, c_nonce, host_kp, "deadbeef", s_pk, s_nonce, h_sig));
    sess.mark_authenticated("admin");

    SerialMux mux(nullptr);
    MockSerialPort p1_hw, p2_hw;
    SerialPortInfo p1_info{"/dev/ttyS1", "uart", "port1", 115200, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0};
    SerialPortInfo p2_info{"/dev/ttyS2", "uart", "port2", 115200, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0};
    EXPECT_TRUE(mux.register_port(p1_info, &p1_hw));
    EXPECT_TRUE(mux.register_port(p2_info, &p2_hw));

    std::mutex rx_mu;
    std::string active_port = "/dev/ttyS1";
    std::string rx_buf = "Switch01# show running-config\r\n";
    std::string pending_wire;
    std::string failed_wire, delivered_wire1, delivered_wire2;
    int attempts = 0;

    bool ok1 = flush_ble_console_rx_once(sess, rx_mu, rx_buf, active_port, pending_wire, [&](const std::string& env) {
      ++attempts;
      failed_wire = env;
      return false;
    });
    EXPECT_TRUE(!ok1);
    EXPECT_TRUE(rx_buf.empty());  // Taken out of rx_buf when encrypted!
    EXPECT_TRUE(!pending_wire.empty());

    // More output arrives on ttyS1 AND the user switches BLE port to ttyS2 while pending_wire waits:
    rx_buf.append("TRAILING_OLD_PORT_BYTES_BEFORE_SWITCH");
    std::string switched = switch_ble_console_port(rx_mu, active_port, rx_buf, "/dev/ttyS2", &mux);
    EXPECT_EQ(switched, std::string("/dev/ttyS2"));
    EXPECT_TRUE(rx_buf.empty());  // Cleared on port switch so ttyS1 text never goes out as ttyS2!
    SerialPortInfo p1_after;
    EXPECT_TRUE(mux.get_port_info("/dev/ttyS1", p1_after));
    EXPECT_EQ(p1_after.rx_dropped_bytes, std::string("TRAILING_OLD_PORT_BYTES_BEFORE_SWITCH").size());

    // New output arrives on ttyS2:
    rx_buf.append("Switch02# show version\r\n");

    // Retry sends the EXACT same encrypted envelope (seq=1, port=/dev/ttyS1, identical ct):
    bool ok2 = flush_ble_console_rx_once(sess, rx_mu, rx_buf, active_port, pending_wire, [&](const std::string& env) {
      ++attempts;
      delivered_wire1 = env;
      return true;
    });
    EXPECT_TRUE(ok2);
    EXPECT_EQ(attempts, 2);
    EXPECT_TRUE(pending_wire.empty());
    EXPECT_EQ(delivered_wire1, failed_wire);  // Byte-for-byte identical ciphertext & nonce!

    JsonValue env_j1;
    EXPECT_TRUE(JsonValue::parse(delivered_wire1, env_j1));
    EXPECT_EQ(env_j1.get_int("seq", -1), 1);
    EXPECT_EQ(env_j1.get_string("port"), std::string("/dev/ttyS1"));

    // Next pass sends ttyS2's bytes under seq=2 and port=/dev/ttyS2:
    bool ok3 = flush_ble_console_rx_once(sess, rx_mu, rx_buf, active_port, pending_wire, [&](const std::string& env) {
      ++attempts;
      delivered_wire2 = env;
      return true;
    });
    EXPECT_TRUE(ok3);
    EXPECT_TRUE(rx_buf.empty());
    JsonValue env_j2;
    EXPECT_TRUE(JsonValue::parse(delivered_wire2, env_j2));
    EXPECT_EQ(env_j2.get_int("seq", -1), 2);
    EXPECT_EQ(env_j2.get_string("port"), std::string("/dev/ttyS2"));

    // A new `ble_auth_init` on the same connection starts with empty buffers.
    rx_buf = "FIRST_SESSION_WAITING_MSG";
    bool stalled = flush_ble_console_rx_once(sess, rx_mu, rx_buf, active_port, pending_wire,
                                             [](const std::string&) { return false; });
    EXPECT_TRUE(!stalled);
    EXPECT_TRUE(!pending_wire.empty());
    rx_buf = "FIRST_SESSION_UNBUFFERED_TAIL";

    uint8_t c2_xpk[32], c2_xsk[32];
    x25519_keypair(c2_xpk, c2_xsk);
    std::vector<uint8_t> c2_pk_v(c2_xpk, c2_xpk + 32);
    std::vector<uint8_t> c2_nonce(16, 0x77);
    std::vector<uint8_t> s2_pk, s2_nonce, h2_sig;
    EXPECT_TRUE(begin_ble_console_handshake(sess, pending_wire, rx_mu, rx_buf,
                                            c2_pk_v, c2_nonce, host_kp, "deadbeef",
                                            s2_pk, s2_nonce, h2_sig));
    EXPECT_TRUE(pending_wire.empty());
    EXPECT_TRUE(rx_buf.empty());

    sess.mark_authenticated("admin");
    int post_reauth_sends = 0;
    EXPECT_TRUE(!flush_ble_console_rx_once(sess, rx_mu, rx_buf, active_port, pending_wire,
                                           [&](const std::string&) {
                                             ++post_reauth_sends;
                                             return true;
                                           }));
    EXPECT_EQ(post_reauth_sends, 0);

    // New output in the second session starts cleanly at seq=1 under the second session's key.
    rx_buf = "SECOND_SESSION_FRESH_OUTPUT";
    std::string delivered_session2;
    EXPECT_TRUE(flush_ble_console_rx_once(sess, rx_mu, rx_buf, active_port, pending_wire,
                                          [&](const std::string& env) {
                                            delivered_session2 = env;
                                            return true;
                                          }));
    JsonValue env_s2;
    EXPECT_TRUE(JsonValue::parse(delivered_session2, env_s2));
    EXPECT_EQ(env_s2.get_int("seq", -1), 1);
  }

  // 2. SSH remote window == 0 and partial window: serial output is retained and delivered
  // intact once SSH_MSG_CHANNEL_WINDOW_ADJUST reopens the window; excess >16 KiB is counted.
  {
    MemoryKvBackend kv;
    ConfigStore cfg(&kv, nullptr);
    EXPECT_TRUE(cfg.load(100));
    JsonValue p = JsonValue::make_object();
    p.set("security_tier", JsonValue::make_string("gobag_rescue"));
    p.set("admin_password", JsonValue::make_string("AdminPass123!"));
    p.set("smarthands_enabled", JsonValue::make_bool(true));
    p.set("smarthands_password", JsonValue::make_string("HandsPin99"));
    p.set("default_port", JsonValue::make_string("/dev/ttyS1"));
    std::string err;
    EXPECT_TRUE(cfg.provision(p, err));

    SerialMux mux(nullptr);
    MockSerialPort mock_uart;
    SerialPortInfo pi;
    pi.path = "/dev/ttyS1";
    pi.kind = "uart";
    pi.online = true;
    EXPECT_TRUE(mux.register_port(pi, &mock_uart));
    ControlRpc rpc(&cfg, &mux, nullptr);
    LoginRateLimiter rl;
    SshServer ssh({&cfg, &mux, nullptr, &rpc, &rl, nullptr});
    EXPECT_TRUE(ssh.start("127.0.0.1", 0));

    ssh_test_wire::Session cli;
    EXPECT_TRUE(cli.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(cli.auth_password("smarthands", "HandsPin99"));

    std::vector<uint8_t> ch_open = {90};
    ssh_test_wire::put_str(ch_open, "session");
    ssh_test_wire::put_u32(ch_open, 7);
    ssh_test_wire::put_u32(ch_open, 32);
    ssh_test_wire::put_u32(ch_open, 4096);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, ch_open));
    std::vector<uint8_t> pkt;
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt) && pkt[0] == 91);

    std::vector<uint8_t> sh_req = {98};
    ssh_test_wire::put_u32(sh_req, 0);
    ssh_test_wire::put_str(sh_req, "shell");
    sh_req.push_back(1);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, sh_req));
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt));
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt));

    const std::string line_a = "CRITICAL_SWITCH_CONSOLE_LINE_A\r\n";
    const std::string line_b = "CRITICAL_SWITCH_CONSOLE_LINE_B\r\n";
    mux.ingest_rx("/dev/ttyS1", reinterpret_cast<const uint8_t*>(line_a.data()), line_a.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(60));

    std::vector<uint8_t> win_partial = {93};
    ssh_test_wire::put_u32(win_partial, 0);
    ssh_test_wire::put_u32(win_partial, 12);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, win_partial));
    std::this_thread::sleep_for(std::chrono::milliseconds(60));

    mux.ingest_rx("/dev/ttyS1", reinterpret_cast<const uint8_t*>(line_b.data()), line_b.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    std::vector<uint8_t> win_full = {93};
    ssh_test_wire::put_u32(win_full, 0);
    ssh_test_wire::put_u32(win_full, 4096);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, win_full));
    std::this_thread::sleep_for(std::chrono::milliseconds(60));

    std::string burst(5000, 'X');
    mux.ingest_rx("/dev/ttyS1", reinterpret_cast<const uint8_t*>(burst.data()), burst.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    std::string overflow_burst(16000, 'Y');
    mux.ingest_rx("/dev/ttyS1", reinterpret_cast<const uint8_t*>(overflow_burst.data()), overflow_burst.size());

    SerialPortInfo after_info;
    EXPECT_TRUE(mux.get_port_info("/dev/ttyS1", after_info));
    EXPECT_TRUE(after_info.rx_dropped_bytes > 0);

    RpcContext uctx{RpcTransport::PhysicalUsb, true, "admin", false, 200};
    JsonValue ports_resp;
    EXPECT_TRUE(JsonValue::parse(rpc.handle_json("{\"cmd\":\"ports\"}", uctx), ports_resp));
    const JsonValue* parr = ports_resp.get("ports");
    EXPECT_TRUE(parr && parr->is_array() && !parr->arr_val.empty());
    if (parr && parr->is_array() && !parr->arr_val.empty()) {
      EXPECT_EQ(static_cast<uint64_t>(parr->arr_val[0].get_int("rx_dropped_bytes", 0)), after_info.rx_dropped_bytes);
    }

    std::vector<uint8_t> win_drain = {93};
    ssh_test_wire::put_u32(win_drain, 0);
    ssh_test_wire::put_u32(win_drain, 32768);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, win_drain));

    std::vector<uint8_t> quit_in = {94};
    ssh_test_wire::put_u32(quit_in, 0);
    ssh_test_wire::put_str(quit_in, "\x1dq");
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, quit_in));

    std::string all_rx;
    while (ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt)) {
      if (pkt[0] == 94 && pkt.size() >= 9) {
        uint32_t dlen = ssh_test_wire::rd_u32(pkt.data() + 5);
        all_rx.append(reinterpret_cast<const char*>(pkt.data() + 9), dlen);
      }
      if (pkt[0] == 97) break;
    }
    cli.close_fd();
    ssh.stop();

    size_t pos_a = all_rx.find(line_a);
    size_t pos_b = all_rx.find(line_b);
    EXPECT_TRUE(pos_a != std::string::npos);
    EXPECT_TRUE(pos_b != std::string::npos);
    if (pos_a != std::string::npos && pos_b != std::string::npos) {
      EXPECT_TRUE(pos_a < pos_b);
    }
  }

  // 3. SSH port switch (`Ctrl-] 2`): buffered unsent RX from /dev/ttyS1 is cleared and counted
  // as dropped on /dev/ttyS1 instead of emerging after switching to /dev/ttyS2.
  {
    MemoryKvBackend kv;
    ConfigStore cfg(&kv, nullptr);
    EXPECT_TRUE(cfg.load(100));
    JsonValue p = JsonValue::make_object();
    p.set("security_tier", JsonValue::make_string("gobag_rescue"));
    p.set("admin_password", JsonValue::make_string("AdminPass123!"));
    p.set("smarthands_enabled", JsonValue::make_bool(true));
    p.set("smarthands_password", JsonValue::make_string("HandsPin99"));
    p.set("default_port", JsonValue::make_string("/dev/ttyS1"));
    std::string err;
    EXPECT_TRUE(cfg.provision(p, err));

    SerialMux mux(nullptr);
    MockSerialPort u1, u2;
    SerialPortInfo pi1{"/dev/ttyS1", "uart", "port1", 115200, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0};
    SerialPortInfo pi2{"/dev/ttyS2", "uart", "port2", 115200, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0};
    EXPECT_TRUE(mux.register_port(pi1, &u1));
    EXPECT_TRUE(mux.register_port(pi2, &u2));
    ControlRpc rpc(&cfg, &mux, nullptr);
    LoginRateLimiter rl;
    SshServer ssh({&cfg, &mux, nullptr, &rpc, &rl, nullptr});
    EXPECT_TRUE(ssh.start("127.0.0.1", 0));

    ssh_test_wire::Session cli;
    EXPECT_TRUE(cli.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(cli.auth_password("smarthands", "HandsPin99"));

    // Open channel with initial window = 0 so shell banner doesn't drain, or small window = 180 for banner only
    std::vector<uint8_t> ch_open = {90};
    ssh_test_wire::put_str(ch_open, "session");
    ssh_test_wire::put_u32(ch_open, 9);
    ssh_test_wire::put_u32(ch_open, 0);
    ssh_test_wire::put_u32(ch_open, 4096);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, ch_open));
    std::vector<uint8_t> pkt;
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt) && pkt[0] == 91);

    std::vector<uint8_t> sh_req = {98};
    ssh_test_wire::put_u32(sh_req, 0);
    ssh_test_wire::put_str(sh_req, "shell");
    sh_req.push_back(1);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, sh_req));
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt));

    const std::string stale_s1 = "STALE_SWITCH_ONE_SECRET_BANNER\r\n";
    mux.ingest_rx("/dev/ttyS1", reinterpret_cast<const uint8_t*>(stale_s1.data()), stale_s1.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Switch port to #2 (/dev/ttyS2) while remote window is still 0:
    std::vector<uint8_t> sw_in = {94};
    ssh_test_wire::put_u32(sw_in, 0);
    ssh_test_wire::put_str(sw_in, "\x1d" "2");
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, sw_in));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    const std::string fresh_s2 = "FRESH_SWITCH_TWO_PROMPT#\r\n";
    mux.ingest_rx("/dev/ttyS2", reinterpret_cast<const uint8_t*>(fresh_s2.data()), fresh_s2.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    SerialPortInfo s1_after;
    EXPECT_TRUE(mux.get_port_info("/dev/ttyS1", s1_after));
    EXPECT_EQ(s1_after.rx_dropped_bytes, stale_s1.size());

    std::vector<uint8_t> win_open = {93};
    ssh_test_wire::put_u32(win_open, 0);
    ssh_test_wire::put_u32(win_open, 8192);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, win_open));

    std::vector<uint8_t> quit_in = {94};
    ssh_test_wire::put_u32(quit_in, 0);
    ssh_test_wire::put_str(quit_in, "\x1dq");
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, quit_in));

    std::string rx_after_switch;
    while (ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt)) {
      if (pkt[0] == 94 && pkt.size() >= 9) {
        uint32_t dlen = ssh_test_wire::rd_u32(pkt.data() + 5);
        rx_after_switch.append(reinterpret_cast<const char*>(pkt.data() + 9), dlen);
      }
      if (pkt[0] == 97) break;
    }
    cli.close_fd();
    ssh.stop();

    EXPECT_TRUE(rx_after_switch.find(stale_s1) == std::string::npos);
    EXPECT_TRUE(rx_after_switch.find(fresh_s2) != std::string::npos);
  }
}

void test_ssh_keepalive_userauth_bounds_and_framing() {
  std::cout << "[TEST] SSH keepalive, userauth deadline / PK_OK probe cap, banner & window bounds..." << std::endl;
  crypto_init();

  // Default SSH pre-auth window is 60 seconds (allows typing a password twice without timing out).
  EXPECT_EQ(SshServerDeps{}.userauth_timeout_ms, 60000u);

  // 1. TCP keepalive option applies cleanly to a stream socket.
  {
    int sfd = ::socket(AF_INET, SOCK_STREAM, 0);
    EXPECT_TRUE(sfd >= 0);
    if (sfd >= 0) {
      EXPECT_TRUE(enable_ssh_socket_keepalive(sfd));
      int ka = 0;
      socklen_t kalen = sizeof(ka);
      EXPECT_EQ(::getsockopt(sfd, SOL_SOCKET, SO_KEEPALIVE, &ka, &kalen), 0);
      EXPECT_TRUE(ka != 0);
      ::close(sfd);
    }
  }

  Ed25519Keypair admin_kp;
  EXPECT_TRUE(generate_ed25519_keypair(admin_kp));
  MemoryKvBackend kv;
  ConfigStore cfg(&kv, nullptr);
  EXPECT_TRUE(cfg.load(100));
  JsonValue p = JsonValue::make_object();
  p.set("security_tier", JsonValue::make_string("gobag_rescue"));
  p.set("admin_password", JsonValue::make_string("AdminPass123!"));
  p.set("smarthands_enabled", JsonValue::make_bool(true));
  p.set("smarthands_password", JsonValue::make_string("HandsPin99"));
  JsonValue keys = JsonValue::make_array();
  keys.push(JsonValue::make_string(format_openssh_ed25519_pubkey(admin_kp.pk.data(), "k1")));
  p.set("authorized_keys", std::move(keys));
  std::string err;
  EXPECT_TRUE(cfg.provision(p, err));

  SerialMux mux(nullptr);
  MockSerialPort mock_uart;
  SerialPortInfo pi;
  pi.path = "/dev/ttyS1";
  pi.kind = "uart";
  pi.online = true;
  EXPECT_TRUE(mux.register_port(pi, &mock_uart));
  ControlRpc rpc(&cfg, &mux, nullptr);
  LoginRateLimiter rl;
  SshServerDeps deps{&cfg, &mux, nullptr, &rpc, &rl, nullptr, /*userauth_timeout_ms=*/250};
  SshServer ssh(deps);
  EXPECT_TRUE(ssh.start("127.0.0.1", 0));

  // 2. A first line longer than 255 bytes is refused.
  {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(ssh.bound_port());
    inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
    EXPECT_EQ(::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)), 0);
    char ch = 0;
    while (ssh_test_wire::read_exact(fd, reinterpret_cast<uint8_t*>(&ch), 1)) {
      if (ch == '\n') break;
    }
    std::string overlong = "SSH-2.0-" + std::string(300, 'A') + "\r\n";
    (void)ssh_test_wire::write_all(fd, reinterpret_cast<const uint8_t*>(overlong.data()), overlong.size());
    std::vector<uint8_t> s_kex;
    EXPECT_TRUE(!ssh_test_wire::recv_plain_pkt(fd, s_kex));
    ::close(fd);
  }

  // 3. At most 16 key questions (has_sig == false) in one session.
  {
    ssh_test_wire::Session cli;
    EXPECT_TRUE(cli.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(cli.start_userauth());
    std::vector<uint8_t> blob = openssh_ed25519_wire_blob(admin_kp.pk.data());
    int ok_count = 0;
    for (int i = 0; i < 24; ++i) {
      std::vector<uint8_t> probe = {50};
      ssh_test_wire::put_str(probe, "admin");
      ssh_test_wire::put_str(probe, "ssh-connection");
      ssh_test_wire::put_str(probe, "publickey");
      probe.push_back(0);  // has_sig = false
      ssh_test_wire::put_str(probe, "ssh-ed25519");
      ssh_test_wire::put_bytes_str(probe, blob.data(), blob.size());
      if (!ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, probe)) break;
      std::vector<uint8_t> pkt;
      if (!ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt)) break;
      if (!pkt.empty() && pkt[0] == 60) ++ok_count;
    }
    EXPECT_EQ(ok_count, 16);
    cli.close_fd();
  }

  // 4. A sign-in ends after userauth_timeout_ms, and the next client can connect.
  {
    ssh_test_wire::Session s1, s2, s3;
    EXPECT_TRUE(s1.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(s2.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(s3.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(s1.start_userauth());
    EXPECT_TRUE(s2.start_userauth());
    EXPECT_TRUE(s3.start_userauth());

    for (int tick = 0; tick < 7; ++tick) {
      std::vector<uint8_t> ign = {2};
      ssh_test_wire::put_str(ign, "keep");
      (void)ssh_test_wire::send_enc_pkt(s1.fd, s1.c2s_key, s1.c_seq, ign);
      (void)ssh_test_wire::send_enc_pkt(s2.fd, s2.c2s_key, s2.c_seq, ign);
      (void)ssh_test_wire::send_enc_pkt(s3.fd, s3.c2s_key, s3.c_seq, ign);
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    s1.close_fd();
    s2.close_fd();
    s3.close_fd();

    for (int wait_i = 0; wait_i < 20 && ssh.active_session_count() > 0; ++wait_i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_EQ(ssh.active_session_count(), 0);

    ssh_test_wire::Session s4;
    EXPECT_TRUE(s4.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(s4.auth_password("smarthands", "HandsPin99"));

    // 5. A window larger than 32 bits ends the session.
    std::vector<uint8_t> ch_open = {90};
    ssh_test_wire::put_str(ch_open, "session");
    ssh_test_wire::put_u32(ch_open, 1);
    ssh_test_wire::put_u32(ch_open, 4096);
    ssh_test_wire::put_u32(ch_open, 4096);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(s4.fd, s4.c2s_key, s4.c_seq, ch_open));
    std::vector<uint8_t> pkt;
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(s4.fd, s4.s2c_key, s4.s_seq, pkt) && pkt[0] == 91);

    std::vector<uint8_t> bad_adj = {93};
    ssh_test_wire::put_u32(bad_adj, 0);
    ssh_test_wire::put_u32(bad_adj, 0xFFFFFFFFu);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(s4.fd, s4.c2s_key, s4.c_seq, bad_adj));
    EXPECT_TRUE(!ssh_test_wire::recv_enc_pkt(s4.fd, s4.s2c_key, s4.s_seq, pkt));
    s4.close_fd();
  }

  ssh.stop();
}

void test_internal_config_fields_patch_boundary() {
  std::cout << "[TEST] DeviceConfig internal storage fields rejected in external patches..." << std::endl;
  crypto_init();

  MemoryKvBackend kv;
  ConfigStore cfg(&kv, nullptr);
  EXPECT_TRUE(cfg.load(100));

  JsonValue prov = JsonValue::make_object();
  prov.set("security_tier", JsonValue::make_string("gobag_rescue"));
  prov.set("admin_password", JsonValue::make_string("AdminPass123!"));
  std::string err;
  EXPECT_TRUE(cfg.provision(prov, err));
  EXPECT_TRUE(cfg.is_provisioned());

  // External stage_config / provision / apply_patch reject internal NVS fields.
  for (const char* field : {"provisioned", "admin_pw_hash", "smarthands_pw_hash"}) {
    JsonValue bad = JsonValue::make_object();
    if (std::strcmp(field, "provisioned") == 0) {
      bad.set(field, JsonValue::make_bool(false));
    } else {
      bad.set(field, JsonValue::make_string("raw_stored_value"));
    }
    std::string tok;
    bool reb = false;
    EXPECT_TRUE(!cfg.stage_config(bad, 200, tok, reb, err));
    EXPECT_EQ(err, std::string("internal_field_not_patchable"));
    EXPECT_TRUE(!cfg.provision(bad, err));
    EXPECT_EQ(err, std::string("internal_field_not_patchable"));
  }
  EXPECT_TRUE(cfg.is_provisioned());
  std::string role;
  EXPECT_TRUE(cfg.verify_password_for_user("admin", "AdminPass123!", role));
  EXPECT_EQ(role, std::string("admin"));

  // Reloading persisted NVS JSON (internal path) still restores all three fields cleanly.
  ConfigStore reloaded(&kv, nullptr);
  EXPECT_TRUE(reloaded.load(300));
  EXPECT_TRUE(reloaded.is_provisioned());
  EXPECT_TRUE(reloaded.verify_password_for_user("admin", "AdminPass123!", role));
}

void test_rx_listener_is_finished_when_removed() {
  std::cout << "[TEST] SerialMux: a removed RX listener is finished and gets nothing more..." << std::endl;
  SerialMux mux(nullptr);
  std::atomic<bool> inside{false}, go_on{false}, finished{false};
  std::atomic<int> calls{0};
  const uint8_t text[] = {'a', 'b', 'c'};
  int id = mux.add_rx_listener([&](const std::string&, const uint8_t*, size_t) {
    calls++;
    inside = true;
    while (!go_on) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    finished = true;
  });
  std::thread text_arrives([&]() { mux.ingest_rx("/dev/ttyS1", text, sizeof(text)); });
  while (!inside) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  std::thread release([&]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    go_on = true;
  });
  mux.remove_rx_listener(id);
  EXPECT_TRUE(finished.load());
  release.join();
  text_arrives.join();
  mux.ingest_rx("/dev/ttyS1", text, sizeof(text));
  EXPECT_EQ(calls.load(), 1);
  mux.remove_rx_listener(id);  // a second time does nothing

  // Listeners come and go while text arrives; each one keeps its text in memory of its own.
  std::atomic<bool> stop{false};
  std::thread feeder([&]() { while (!stop) mux.ingest_rx("/dev/ttyS1", text, sizeof(text)); });
  size_t heard = 0;
  for (int i = 0; i < 300; ++i) {
    auto own = std::make_unique<std::string>();
    int one = mux.add_rx_listener([p = own.get()](const std::string&, const uint8_t* d, size_t n) {
      p->append(reinterpret_cast<const char*>(d), n);
    });
    std::this_thread::sleep_for(std::chrono::microseconds(50));
    mux.remove_rx_listener(one);
    heard += own->size();
  }
  stop = true;
  feeder.join();
  EXPECT_TRUE(heard > 0);
}

void test_ssh_menu_ports_and_screen_lock() {
  std::cout << "[TEST] SSH welcome lines, port switch and the screen lock in the Ctrl-] menu..." << std::endl;
  MemoryKvBackend kv;
  ConfigStore cfg(&kv, nullptr);
  EXPECT_TRUE(cfg.load(100));
  std::string err;
  EXPECT_TRUE(!cfg.set_screen_lock("none", "", err));  // not set up yet: nobody owns the board
  EXPECT_EQ(err, std::string("not_set_up"));
  JsonValue p = JsonValue::make_object();
  p.set("security_tier", JsonValue::make_string("gobag_rescue"));
  p.set("admin_password", JsonValue::make_string("AdminPass123!"));
  p.set("smarthands_enabled", JsonValue::make_bool(true));
  p.set("smarthands_password", JsonValue::make_string("HandsPin99"));
  p.set("default_port", JsonValue::make_string("/dev/ttyS1"));
  EXPECT_TRUE(cfg.provision(p, err));

  SerialMux mux(nullptr);
  MockSerialPort u1, u2;
  SerialPortInfo pi1{"/dev/ttyS1", "uart", "port1", 9600, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0};
  SerialPortInfo pi2{"/dev/ttyS2", "uart", "port2", 115200, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0};
  EXPECT_TRUE(mux.register_port(pi1, &u1));
  EXPECT_TRUE(mux.register_port(pi2, &u2));
  ControlRpc rpc(&cfg, &mux, nullptr);
  LoginRateLimiter rl;

  // One whole session: signs in, types `keys`, quits, and returns all the text it got.
  auto session = [&](const std::string& user, const std::string& pw, const std::string& keys, bool has_screen) {
    SshServerDeps deps{&cfg, &mux, nullptr, &rpc, &rl, nullptr};
    deps.has_screen = has_screen;
    SshServer ssh(deps);
    EXPECT_TRUE(ssh.start("127.0.0.1", 0));
    ssh_test_wire::Session cli;
    EXPECT_TRUE(cli.connect_and_kex(ssh.bound_port()));
    EXPECT_TRUE(cli.auth_password(user, pw));
    std::vector<uint8_t> pkt, open = {90}, shell = {98}, in = {94};
    ssh_test_wire::put_str(open, "session");
    for (uint32_t v : {9u, 65536u, 4096u}) ssh_test_wire::put_u32(open, v);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, open));
    EXPECT_TRUE(ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt) && pkt[0] == 91);
    ssh_test_wire::put_u32(shell, 0);
    ssh_test_wire::put_str(shell, "shell");
    shell.push_back(1);
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, shell));
    ssh_test_wire::put_u32(in, 0);
    ssh_test_wire::put_str(in, keys + "\x1dq");
    EXPECT_TRUE(ssh_test_wire::send_enc_pkt(cli.fd, cli.c2s_key, cli.c_seq, in));
    std::string text;
    while (ssh_test_wire::recv_enc_pkt(cli.fd, cli.s2c_key, cli.s_seq, pkt) && pkt[0] != 97) {
      if (pkt[0] == 94 && pkt.size() >= 9) text.append(reinterpret_cast<const char*>(pkt.data() + 9), ssh_test_wire::rd_u32(pkt.data() + 5));
    }
    cli.close_fd();
    ssh.stop();
    return text;
  };
  auto has = [](const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; };
  auto owner = [&](const std::string& keys, bool has_screen = true) { return session("admin", "AdminPass123!", keys, has_screen); };

  // The welcome lines name the ports and the keys. The first two lines stay as other programs know them.
  std::string t = owner("");
  EXPECT_TRUE(has(t, "=== WLAN Commander Console (") && has(t, "Attached: /dev/ttyS1 | Role: admin | Ctrl-] menu ("));
  EXPECT_TRUE(has(t, "[1] /dev/ttyS1 9600 (this one)  [2] /dev/ttyS2 115200\r\n"));
  EXPECT_TRUE(has(t, "To switch the port, press Ctrl-] and then its number."));
  EXPECT_TRUE(has(owner("\x1d" "2"), "[Switched to /dev/ttyS2]"));
  EXPECT_TRUE(has(owner("\x1d" "7"), "[There is no port 7]"));

  // Only the owner, and only on a board with a screen.
  EXPECT_TRUE(!has(owner("\x1d" "v", false), "Screen lock"));
  t = session("smarthands", "HandsPin99", "\x1d" "v" "2", true);
  EXPECT_TRUE(!has(t, "Screen lock"));
  EXPECT_EQ(cfg.active().screen_lock, std::string(""));

  EXPECT_TRUE(mux.set_port_params("/dev/ttyS1", 19200));
  const std::string typed_before = u1.tx_captured();
  t = owner("\x1d" "v" "2");
  EXPECT_TRUE(has(t, "[v] Screen lock: no PIN set yet") && has(t, "[Screen lock: none]"));
  EXPECT_EQ(cfg.active().screen_lock, std::string("none"));
  EXPECT_TRUE(!cfg.has_pending_confirm());
  SerialPortInfo info;
  EXPECT_TRUE(mux.get_port_info("/dev/ttyS1", info) && info.baud == 19200);  // a speed set for now stays

  // The PIN: not shown, asked twice, 4 to 8 digits. Everything else leaves the setting as it is.
  t = owner("\x1d" "v" "1" "2580\r" "2580\r");
  EXPECT_TRUE(has(t, "[Screen lock: with PIN]") && has(t, "****") && !has(t, "2580"));
  EXPECT_TRUE(cfg.verify_screen_pin("2580"));
  EXPECT_TRUE(has(owner("\x1d" "v" "1" "1111\r" "1112\r"), "the two PINs are not the same"));
  EXPECT_TRUE(has(owner("\x1d" "v" "1" "123\r"), "a PIN has 4 to 8 digits"));
  EXPECT_TRUE(has(owner("\x1d" "v" "1" "12\x1b"), "[Not changed]"));
  EXPECT_TRUE(has(owner("\x1d" "v" "x"), "[Not changed]"));
  EXPECT_TRUE(cfg.verify_screen_pin("2580") && cfg.active().screen_lock == "pin");
  t = owner("\x1d" "v" "1" "99\x7f" "876\r" "9876\r");  // a digit taken back
  EXPECT_TRUE(cfg.verify_screen_pin("9876"));
  EXPECT_EQ(u1.tx_captured(), typed_before);  // none of it went to the equipment

  // A change on trial is not overwritten.
  std::string tok;
  bool reboot = false;
  JsonValue change = JsonValue::make_object();
  change.set("hostname", JsonValue::make_string("rack-7"));
  EXPECT_TRUE(cfg.stage_config(change, monotonic_ms(), tok, reboot, err));
  EXPECT_TRUE(has(owner("\x1d" "v" "2"), "another change is waiting to be kept"));
  EXPECT_TRUE(cfg.confirm_config(tok, err));
  EXPECT_TRUE(has(owner("\x1d" "v" "2"), "[Screen lock: none]"));

  ConfigStore again(&kv, nullptr);  // kept over a restart, together with the other change
  EXPECT_TRUE(again.load(30));
  EXPECT_EQ(again.active().screen_lock, std::string("none"));
  EXPECT_EQ(again.active().hostname, std::string("rack-7"));
}

void test_port_leaves_while_in_use() {
  std::cout << "[TEST] A serial cable is pulled while somebody writes, sets the speed or sends a break..." << std::endl;
  // As a USB cable: a write waits for the cable, and pulling it ends the wait.
  struct Cable : WlcSerialPortBackend {
    std::atomic<bool> pulled{false}, *alive;
    std::atomic<int>* inside;
    SerialMux* mux = nullptr;
    Cable(std::atomic<bool>* a, std::atomic<int>* i) : alive(a), inside(i) { *alive = true; }
    ~Cable() override { EXPECT_EQ(inside->load(), 0); *alive = false; }
    bool work(int ms) {
      EXPECT_TRUE(alive->load());
      ++*inside;
      for (int i = 0; i < ms && !pulled; i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      const bool ok = !pulled;
      --*inside;
      return ok;
    }
    bool set_params(uint32_t, uint8_t, char, uint8_t, bool) override {
      if (mux) { const uint8_t c = 'x'; mux->ingest_rx("/dev/ttyUSB0", &c, 1); }  // text arrives while the cable is being set
      return work(3);
    }
    size_t write_bytes(const uint8_t*, size_t n) override { return work(500) ? n : 0; }
    bool send_break(uint32_t) override { return work(4); }
    size_t poll_rx(uint8_t* out, size_t, uint32_t*) override { work(1); out[0] = 'y'; return 1; }
    bool is_online() const override { return !pulled; }
  };
  SerialMux mux(nullptr);
  for (int round = 0; round < 20; round++) {
    std::atomic<bool> alive{false}, stop{false};
    std::atomic<int> inside{0};
    auto* cable = new Cable(&alive, &inside);
    cable->mux = &mux;
    EXPECT_TRUE(mux.register_port({"/dev/ttyUSB0", "usb_vcp", "cable", 9600, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0}, cable));
    if (round == 0) {
      EXPECT_TRUE(mux.set_port_params("/dev/ttyUSB0", 19200));  // would hang if a lock were held
      SerialPortInfo info;
      EXPECT_TRUE(mux.get_port_info("/dev/ttyUSB0", info) && info.baud == 19200 && info.rx_bytes == 1);
    }
    std::vector<std::thread> users;
    users.emplace_back([&]() { while (!stop) mux.write_to_port("/dev/ttyUSB0", reinterpret_cast<const uint8_t*>("ab"), 2); });
    users.emplace_back([&]() { while (!stop) mux.set_port_params("/dev/ttyUSB0", 9600); });
    users.emplace_back([&]() { while (!stop) mux.send_break("/dev/ttyUSB0", 50); });
    users.emplace_back([&]() { while (!stop) mux.poll_all(); });
    users.emplace_back([&]() { while (!stop) mux.list_ports(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(2 + round));
    cable->pulled = true;
    mux.unregister_port("/dev/ttyUSB0");
    EXPECT_TRUE(!mux.has_port("/dev/ttyUSB0"));
    delete cable;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    stop = true;
    for (auto& u : users) u.join();
  }
}

void test_ssh_waits_for_a_free_place() {
  std::cout << "[TEST] A fourth SSH visitor waits for a session that is just ending..." << std::endl;
  MemoryKvBackend kv;
  ConfigStore cfg(&kv, nullptr);
  EXPECT_TRUE(cfg.load(100));
  SerialMux mux(nullptr);
  ControlRpc rpc(&cfg, &mux, nullptr);
  LoginRateLimiter rl;
  SshServer ssh(SshServerDeps{&cfg, &mux, nullptr, &rpc, &rl, nullptr});
  EXPECT_TRUE(ssh.start("127.0.0.1", 0));
  auto visit = [&]() {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(ssh.bound_port());
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    EXPECT_EQ(::connect(fd, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)), 0);
    struct timeval tv{6, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return fd;
  };
  auto greeted = [](int fd) { char b[8] = ""; return ::recv(fd, b, sizeof(b), 0) == 8 && std::string(b, 8) == "SSH-2.0-"; };
  int first[3];
  for (int& fd : first) {
    fd = visit();
    EXPECT_TRUE(greeted(fd));
  }
  const int fourth = visit();
  std::thread leaves([&]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    ::close(first[0]);
  });
  EXPECT_TRUE(greeted(fourth));
  leaves.join();
  const int fifth = visit();  // nobody leaves: turned away after three seconds, not kept forever
  const uint64_t t0 = monotonic_ms();
  EXPECT_TRUE(!greeted(fifth));
  EXPECT_TRUE(monotonic_ms() - t0 < 5000);
  for (int fd : {first[1], first[2], fourth, fifth}) ::close(fd);
  ssh.stop();
}

void test_web_page() {
  std::cout << "[TEST] Web page: sign-in, sessions, rights, settings, and text between ports and pages..." << std::endl;
  MemoryKvBackend kv;
  ConfigStore cfg(&kv, nullptr);
  EXPECT_TRUE(cfg.load(100));
  std::string err;
  JsonValue p = JsonValue::make_object();
  p.set("security_tier", JsonValue::make_string("gobag_rescue"));
  p.set("admin_password", JsonValue::make_string("AdminPass123!"));
  p.set("smarthands_enabled", JsonValue::make_bool(true));
  p.set("smarthands_password", JsonValue::make_string("HandsPin99"));
  EXPECT_TRUE(cfg.provision(p, err));
  SerialMux mux(nullptr);
  MockSerialPort u1, u2;
  EXPECT_TRUE(mux.register_port({"/dev/ttyS1", "uart", "port1", 9600, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0}, &u1));
  EXPECT_TRUE(mux.register_port({"/dev/ttyUSB0", "usb_vcp", "cable", 115200, 8, 'N', 1, false, false, 0, true, 0, 0, 0, 0}, &u2));
  FlightRecorder log(nullptr);
  ControlRpc rpc(&cfg, &mux, &log);
  LoginRateLimiter rl;
  int renamed = 0, restarted = 0;
  WebApi web;
  WebApiDeps d;
  d.cfg = &cfg; d.mux = &mux; d.rpc = &rpc; d.rate_limiter = &rl; d.has_screen = true;
  d.on_renamed = [&]() { renamed++; };
  d.restart = [&]() { restarted++; };
  web.begin(std::move(d));
  web.set_certificate("ab12");
  mux.add_rx_listener([&](const std::string& port, const uint8_t* data, size_t len) { web.on_serial(port, data, len); });

  uint64_t now = 1000;
  struct Browser { std::string cookie, csrf, peer = "192.0.2.1", origin = "https://192.0.2.9"; };
  auto call = [&](Browser& b, bool post, const std::string& path, const std::string& body = "") {
    WebRequest q;
    q.post = post; q.cookie = "theme=dark; " + b.cookie; q.csrf = b.csrf; q.origin = b.origin; q.host = "192.0.2.9"; q.body = body; q.peer = b.peer;
    const size_t mark = path.find('?');
    q.path = path.substr(0, mark);
    if (mark != std::string::npos) q.query = path.substr(mark + 1);
    return web.handle(q, now);
  };
  auto sign_in = [&](const std::string& user, const std::string& pw) {
    Browser b;
    WebReply r = call(b, true, "/api/login", "{\"username\":\"" + user + "\",\"password\":\"" + pw + "\"}");
    EXPECT_EQ(r.status, 200);
    EXPECT_TRUE(r.set_cookie.find("; Secure; HttpOnly; SameSite=Strict") != std::string::npos);
    b.cookie = r.set_cookie.substr(0, r.set_cookie.find(';'));
    JsonValue j;
    EXPECT_TRUE(JsonValue::parse(r.body, j));
    b.csrf = j.get_string("csrf");
    return b;
  };
  auto field = [](const WebReply& r, const std::string& name) { JsonValue j; EXPECT_TRUE(JsonValue::parse(r.body, j)); return j.get_string(name); };

  // Without a sign-in only the name is told.
  Browser stranger;
  EXPECT_EQ(call(stranger, false, "/api/hello").status, 200);
  for (const char* path : {"/api/state", "/api/rx", "/api/anything"}) EXPECT_EQ(call(stranger, false, path).status, 401);
  for (const char* path : {"/api/ctl", "/api/port", "/api/settings", "/api/restart", "/api/link", "/api/tx", "/api/logout"}) {
    EXPECT_EQ(call(stranger, true, path, "{\"cmd\":\"info\"}").status, 401);
  }
  EXPECT_EQ(call(stranger, true, "/api/login", "{\"username\":\"admin\",\"password\":\"wrong\"}").status, 401);
  EXPECT_EQ(call(stranger, true, "/api/login", "nonsense").status, 400);
  EXPECT_EQ(call(stranger, true, "/api/login", std::string(5000, 'x')).status, 413);

  Browser owner = sign_in("admin", "AdminPass123!"), helper = sign_in("smarthands", "HandsPin99");
  JsonValue state;
  EXPECT_TRUE(JsonValue::parse(call(owner, false, "/api/state").body, state));
  EXPECT_EQ(state.get("ports")->arr_val.size(), static_cast<size_t>(2));
  const JsonValue one = state.get("ports")->arr_val[0], two = state.get("ports")->arr_val[1];
  EXPECT_EQ(one.get_string("label"), std::string("Port 1"));
  EXPECT_EQ(two.get_string("label"), std::string("USB 1"));
  EXPECT_TRUE(one.get_int("baud") == 9600 && two.get_int("baud") == 115200);  // the real speed of each port
  EXPECT_EQ(state.get("settings")->get_string("screen_lock"), std::string("unset"));
  EXPECT_EQ(state.get("settings")->get_string("certificate"), std::string("ab12"));
  EXPECT_TRUE(state.get("settings")->get_bool("helper"));
  EXPECT_TRUE(call(helper, false, "/api/state").body.find("settings") == std::string::npos);

  // A foreign page, or one without the page's own key, gets nothing done.
  Browser foreign = owner;
  foreign.origin = "https://example.org";
  EXPECT_EQ(call(foreign, true, "/api/restart", "{}").status, 403);
  EXPECT_EQ(call(foreign, false, "/api/state").status, 403);
  foreign.origin = "http://192.0.2.9";
  EXPECT_EQ(call(foreign, true, "/api/login", "{\"username\":\"admin\",\"password\":\"AdminPass123!\"}").status, 403);
  Browser no_key = owner;
  no_key.csrf = "";
  EXPECT_EQ(call(no_key, true, "/api/restart", "{}").status, 401);
  no_key.csrf = helper.csrf;
  EXPECT_EQ(call(no_key, true, "/api/restart", "{}").status, 401);

  // A helper uses the ports and nothing else.
  EXPECT_EQ(field(call(helper, true, "/api/port", "{\"port\":\"/dev/ttyS1\",\"baud\":19200}"), "port"), std::string("/dev/ttyS1"));
  EXPECT_EQ(call(helper, true, "/api/port", "{\"port\":\"/dev/ttyS1\",\"baud\":38400,\"keep\":true}").status, 403);
  EXPECT_EQ(call(helper, true, "/api/settings", "{\"screen_lock\":\"none\"}").status, 403);
  EXPECT_EQ(call(helper, true, "/api/restart", "{}").status, 403);
  EXPECT_EQ(field(call(helper, true, "/api/ctl", "{\"cmd\":\"flight_log\"}"), "error"), std::string("admin_required"));
  EXPECT_EQ(call(owner, true, "/api/ctl", "{\"cmd\":\"stage_config\",\"config\":{}}").status, 400);  // not over this way
  EXPECT_TRUE(call(owner, true, "/api/ctl", "{\"cmd\":\"flight_log\"}").body.find("\"ok\":true") != std::string::npos);

  // Settings are kept at once and leave the speeds in use alone.
  EXPECT_EQ(call(owner, true, "/api/settings", "{\"screen_lock\":\"pin\",\"screen_pin\":\"2580\"}").status, 200);
  EXPECT_TRUE(cfg.verify_screen_pin("2580") && !cfg.has_pending_confirm());
  EXPECT_EQ(call(owner, true, "/api/settings", "{\"hostname\":\"rack-7\"}").status, 200);
  EXPECT_TRUE(renamed == 1 && cfg.active().hostname == "rack-7");
  EXPECT_EQ(field(call(owner, true, "/api/settings", "{\"deployment_mode\":\"lan_oob\"}"), "error"), std::string("setting_not_offered_here"));
  EXPECT_EQ(field(call(owner, true, "/api/settings", "{\"admin_pw_hash\":\"x\"}"), "error"), std::string("setting_not_offered_here"));
  SerialPortInfo info;
  EXPECT_TRUE(mux.get_port_info("/dev/ttyS1", info) && info.baud == 19200);
  EXPECT_EQ(call(owner, true, "/api/port", "{\"port\":\"/dev/ttyS1\",\"baud\":57600,\"keep\":true}").status, 200);
  EXPECT_TRUE(mux.get_port_info("/dev/ttyS1", info) && info.baud == 57600 && cfg.active().ports.at("/dev/ttyS1").baud == 57600);
  EXPECT_EQ(field(call(owner, true, "/api/port", "{\"port\":\"/dev/ttyS9\",\"baud\":9600,\"keep\":true}"), "error"), std::string("unknown_port"));
  EXPECT_EQ(call(owner, true, "/api/restart", "{}").status, 200);
  EXPECT_EQ(restarted, 1);

  // Text. A page gets pieces: number, length, text.
  auto pieces = [](const std::string& s) {
    std::map<int, std::string> out;
    for (size_t i = 0; i + 3 <= s.size();) {
      const size_t n = static_cast<uint8_t>(s[i + 1]) << 8 | static_cast<uint8_t>(s[i + 2]);
      out[static_cast<uint8_t>(s[i])] += s.substr(i + 3, n);
      i += 3 + n;
    }
    return out;
  };
  auto page = [&](Browser& b) { return web.attach_link(field(call(b, true, "/api/link", "{}"), "k"), now); };
  EXPECT_TRUE(web.attach_link("", now) == 0 && web.attach_link("123456789012345678901234", now) == 0);
  const uint32_t link = page(owner), link2 = page(helper);
  EXPECT_TRUE(link && link2 && link != link2);
  {  // a key is good for one connection
    const std::string key = field(call(owner, true, "/api/link", "{}"), "k");
    const uint32_t third = web.attach_link(key, now);
    EXPECT_TRUE(third && !web.attach_link(key, now));
    EXPECT_EQ(call(owner, false, "/api/rx?k=" + key).status, 404);
    web.close_link(third);
  }
  const uint8_t n1 = static_cast<uint8_t>(one.get_int("id")), n2 = static_cast<uint8_t>(two.get_int("id"));
  auto rx = [&](const char* port, const std::string& t) { mux.ingest_rx(port, reinterpret_cast<const uint8_t*>(t.data()), t.size()); };
  rx("/dev/ttyS1", "hello ");
  rx("/dev/ttyUSB0", "other");
  rx("/dev/ttyS1", std::string("w\0rld", 5));
  EXPECT_TRUE(web.output_waiting());
  std::map<int, std::string> got = pieces(web.link_output(link, 8192));
  EXPECT_TRUE(got[n1] == std::string("hello w\0rld", 11) && got[n2] == "other");
  EXPECT_TRUE(web.link_output(link, 8192).empty());
  got = pieces(web.link_output(link2, 8192));
  EXPECT_EQ(got[n1].size(), static_cast<size_t>(11));  // each page gets everything
  const std::string typed = std::string(1, static_cast<char>(n2)) + "show\r";
  web.link_input(link, reinterpret_cast<const uint8_t*>(typed.data()), typed.size(), now);
  EXPECT_TRUE(u2.tx_captured() == "show\r" && u1.tx_captured().empty());
  const std::string nowhere = std::string(1, '\x40') + "x";
  web.link_input(link, reinterpret_cast<const uint8_t*>(nowhere.data()), nowhere.size(), now);
  web.link_input(999, reinterpret_cast<const uint8_t*>(typed.data()), typed.size(), now);
  EXPECT_EQ(u2.tx_captured(), std::string("show\r"));

  // A page that is slow loses text, is told so, and gets whole pieces.
  std::string sent;
  for (int i = 0; i < 100; i++) { const std::string part(1000, static_cast<char>('a' + i % 26)); rx("/dev/ttyS1", part); sent += part; }
  std::string all, part;
  while (!(part = web.link_output(link, 8192)).empty()) { EXPECT_TRUE(part.size() <= 8192); all += pieces(part)[n1]; }
  EXPECT_TRUE(all.size() >= 60000 && sent.compare(0, all.size(), all) == 0);
  rx("/dev/ttyS1", "again");
  EXPECT_EQ(pieces(web.link_output(link, 8192))[n1], std::string("\r\n[Some text is missing here]\r\nagain"));

  // The way without a WebSocket.
  const std::string k = field(call(owner, true, "/api/link", "{}"), "k");
  EXPECT_EQ(k.size(), static_cast<size_t>(24));
  EXPECT_EQ(call(owner, true, "/api/link", "{}").status, 503);  // three pages are open
  rx("/dev/ttyS1", "poll");
  EXPECT_EQ(pieces(call(owner, false, "/api/rx?k=" + k).body)[n1], std::string("poll"));
  EXPECT_EQ(call(helper, false, "/api/rx?k=" + k).status, 404);  // the page of somebody else
  EXPECT_EQ(call(owner, false, "/api/rx?k=").status, 404);
  EXPECT_EQ(call(owner, true, "/api/tx?k=" + k, std::string(1, static_cast<char>(n1)) + "yes").status, 200);
  EXPECT_EQ(u1.tx_captured(), std::string("yes"));
  now += WebApi::kSilentLinkMs + 1;
  EXPECT_TRUE(web.link_alive(link, now));
  EXPECT_EQ(call(owner, true, "/api/link", "{}").status, 200);  // the silent one gave way

  // A new password ends everybody else's session, also an open page.
  Browser owner2 = sign_in("admin", "AdminPass123!");
  EXPECT_EQ(call(owner2, true, "/api/settings", "{\"admin_password\":\"NewPass456!\"}").status, 200);
  EXPECT_EQ(call(owner2, false, "/api/state").status, 200);
  EXPECT_EQ(call(owner, false, "/api/state").status, 401);
  EXPECT_TRUE(!web.link_alive(link, now) && web.link_alive(link2, now));
  web.link_input(link, reinterpret_cast<const uint8_t*>(typed.data()), typed.size(), now);
  EXPECT_EQ(u2.tx_captured(), std::string("show\r"));
  EXPECT_EQ(call(helper, false, "/api/state").status, 200);
  EXPECT_EQ(call(helper, true, "/api/logout", "{}").status, 200);
  EXPECT_TRUE(call(helper, false, "/api/state").status == 401 && !web.link_alive(link2, now));
  now += WebApi::kSessionMs;
  EXPECT_EQ(call(owner2, false, "/api/state").status, 401);  // 15 minutes without a request

  // Guessing is slowed down, per address.
  for (int i = 0; i < 20; i++) call(stranger, true, "/api/login", "{\"username\":\"admin\",\"password\":\"guess\"}");
  EXPECT_EQ(call(stranger, true, "/api/login", "{\"username\":\"admin\",\"password\":\"NewPass456!\"}").status, 429);
  Browser elsewhere;
  elsewhere.peer = "192.0.2.77";
  EXPECT_EQ(call(elsewhere, true, "/api/login", "{\"username\":\"admin\",\"password\":\"NewPass456!\"}").status, 200);

  // From http to https, to the same name, and never to a place somebody wrote into the request.
  EXPECT_EQ(https_location("GET / HTTP/1.1\r\nHost: rack-7.local\r\n\r\n", "192.0.2.9"), std::string("https://rack-7.local/"));
  EXPECT_EQ(https_location("GET / HTTP/1.1\r\nhost: 192.0.2.9:80\r\n\r\n", "192.0.2.9"), std::string("https://192.0.2.9/"));
  for (const char* host : {"evil.org/x", "a@b", "[::1]", "", "x\"y"}) {
    EXPECT_EQ(https_location(std::string("GET / HTTP/1.1\r\nHost: ") + host + "\r\n\r\n", "192.0.2.9"), std::string("https://192.0.2.9/"));
  }
  EXPECT_EQ(https_location("GET / HTTP/1.0\r\n\r\n", "192.0.2.9"), std::string("https://192.0.2.9/"));

  // The certificate survives a restart and not a wipe.
  cfg.save_tls_identity("CERT", "KEY");
  std::string a, b;
  ConfigStore again(&kv, nullptr);
  EXPECT_TRUE(again.load(5) && again.load_tls_identity(a, b) && a == "CERT" && b == "KEY");
  kv.erase_all_secure();
  EXPECT_TRUE(!again.load_tls_identity(a, b));
}

void test_multitask_lock_hierarchy_and_concurrency() {
  std::cout << "[TEST] Multi-task FlightRecorder / LoginRateLimiter / ConfigStore synchronization & lock hierarchy..." << std::endl;
  crypto_init();

  // 1. FlightRecorder: prove `mu_` is NOT held during `storage_->append_chunk` (flash I/O):
  // re-entering `rec.record(...)` synchronously FROM INSIDE `append_chunk` succeeds without deadlock!
  class ReentrantFlashCheckStorage : public WlcLogStorage {
   public:
    FlightRecorder* rec = nullptr;
    MemoryLogStorage inner;
    std::atomic<int> flash_calls{0};
    bool append_chunk(const std::string& slot_name, const uint8_t* data, size_t len, size_t max_slot_bytes) override {
      if (flash_calls.fetch_add(1) == 0 && rec) {
        const char* concurrent_rx = "uart_rx_during_flash_write\n";
        rec->record("/dev/ttyS2", reinterpret_cast<const uint8_t*>(concurrent_rx), std::strlen(concurrent_rx), 9999);
      }
      return inner.append_chunk(slot_name, data, len, max_slot_bytes);
    }
    bool read_file(const std::string& slot_name, std::vector<uint8_t>& out) override {
      return inner.read_file(slot_name, out);
    }
    bool file_size(const std::string& slot_name, size_t& size_out) override {
      return inner.file_size(slot_name, size_out);
    }
    bool shred_file(const std::string& slot_name) override {
      return inner.shred_file(slot_name);
    }
  };

  {
    ReentrantFlashCheckStorage flash_store;
    FlightRecorder rec(&flash_store, 1024, 16384);
    flash_store.rec = &rec;

    std::thread writer([&]() {
      const char* msg = "Switch01# show interface status\r\n";
      for (int i = 0; i < 200; ++i) {
        rec.record("/dev/ttyS1", reinterpret_cast<const uint8_t*>(msg), std::strlen(msg), 1000 + i);
        if (i % 15 == 0) rec.flush();
      }
    });
    std::thread reader([&]() {
      for (int i = 0; i < 200; ++i) {
        std::string tail = rec.read_tail(256);
        size_t tot = rec.total_bytes();
        (void)tail;
        (void)tot;
      }
    });
    writer.join();
    reader.join();
    rec.flush();
    EXPECT_TRUE(flash_store.flash_calls.load() > 0);
    EXPECT_TRUE(rec.read_tail(4096, "/dev/ttyS2").find("uart_rx_during_flash_write") != std::string::npos);
  }

  // 2. LoginRateLimiter: concurrent record_failure / is_locked_out / record_success
  {
    LoginRateLimiter rl;
    std::thread t1([&]() {
      for (int i = 0; i < 400; ++i) {
        rl.record_failure("peer_" + std::to_string(i % 24), 2000 + i);
      }
    });
    std::thread t2([&]() {
      for (int i = 0; i < 400; ++i) {
        uint64_t rem = 0;
        (void)rl.is_locked_out("peer_" + std::to_string(i % 24), 2000 + i, &rem);
        if (i % 37 == 0) rl.record_success("peer_0");
      }
    });
    t1.join();
    t2.join();
    EXPECT_TRUE(true);
  }

  // 3. ConfigStore: prove `mu_` is NOT held during `kv_->put_string` (NVS flash I/O) and
  // concurrent readers/verifiers see consistent snapshots with zero TSan races.
  class ReentrantNvsCheckKv : public WlcKvBackend {
   public:
    ConfigStore* cfg = nullptr;
    MemoryKvBackend inner;
    std::mutex kv_mu;
    std::atomic<int> nvs_writes{0};
    bool get_string(const std::string& key, std::string& out) override {
      std::lock_guard<std::mutex> lk(kv_mu);
      return inner.get_string(key, out);
    }
    bool put_string(const std::string& key, const std::string& val) override {
      if (nvs_writes.fetch_add(1) < 8 && cfg) {
        // Concurrent reader call from inside NVS write must never deadlock on `ConfigStore::mu_`!
        DeviceConfig snap = cfg->active();
        (void)snap.hostname;
      }
      std::lock_guard<std::mutex> lk(kv_mu);
      return inner.put_string(key, val);
    }
    bool erase_all_secure() override {
      std::lock_guard<std::mutex> lk(kv_mu);
      return inner.erase_all_secure();
    }
  };

  {
    ReentrantNvsCheckKv kv;
    ConfigStore cfg(&kv, nullptr);
    kv.cfg = &cfg;
    EXPECT_TRUE(cfg.load(100));

    Ed25519Keypair kp;
    EXPECT_TRUE(generate_ed25519_keypair(kp));
    JsonValue init = JsonValue::make_object();
    init.set("security_tier", JsonValue::make_string("gobag_rescue"));
    init.set("admin_password", JsonValue::make_string("AdminPass123!"));
    JsonValue keys = JsonValue::make_array();
    keys.push(JsonValue::make_string(format_openssh_ed25519_pubkey(kp.pk.data(), "k1")));
    init.set("authorized_keys", std::move(keys));
    std::string err;
    EXPECT_TRUE(cfg.provision(init, err));
    {
      ConfigStore::LoopState ls0 = cfg.loop_state();
      EXPECT_TRUE(ls0.provisioned);
      EXPECT_TRUE(!ls0.stealth_led);
      EXPECT_TRUE(!ls0.pending_confirm);
      EXPECT_EQ(std::string(ls0.deployment_mode), std::string("usb_ble"));
      EXPECT_EQ(std::string(ls0.security_tier), std::string("gobag_rescue"));
    }

    std::thread mutator([&]() {
      for (int i = 0; i < 60; ++i) {
        JsonValue p = JsonValue::make_object();
        p.set("hostname", JsonValue::make_string("wlc-node-" + std::to_string(i)));
        p.set("stealth_led", JsonValue::make_bool((i % 2) == 1));
        std::string tok, e;
        bool reb = false;
        if (cfg.stage_config(p, 1000 + i, tok, reb, e)) {
          (void)cfg.confirm_config(tok, e);
        }
      }
    });
    std::thread reader([&]() {
      for (int i = 0; i < 120; ++i) {
        ConfigStore::LoopState ls = cfg.loop_state();
        EXPECT_TRUE(ls.provisioned);
        EXPECT_EQ(std::string(ls.deployment_mode), std::string("usb_ble"));
        EXPECT_EQ(std::string(ls.security_tier), std::string("gobag_rescue"));
        DeviceConfig snap = cfg.active();
        auto pkeys = cfg.parsed_authorized_keys();
        Ed25519Keypair hk = cfg.host_keypair();
        EXPECT_TRUE(!snap.hostname.empty());
        EXPECT_EQ(pkeys.size(), static_cast<size_t>(1));
        EXPECT_TRUE(hk.valid);
        hk.clear();
        if (i % 40 == 0) {
          std::string role;
          EXPECT_TRUE(cfg.verify_password_for_user("admin", "AdminPass123!", role));
        }
      }
    });
    mutator.join();
    reader.join();
    EXPECT_TRUE(kv.nvs_writes.load() > 10);
  }
}

void test_rate_limiter_eviction_and_ble_verify_reset() {
  std::cout << "[TEST] LoginRateLimiter order & BLE challenge..." << std::endl;
  crypto_init();

  // 1. A running wait is kept when many other entries arrive.
  {
    LoginRateLimiter rl;
    for (int i = 0; i < 5; ++i) rl.record_failure("ble", 5000);
    EXPECT_TRUE(rl.is_locked_out("ble", 5000));
    for (int i = 0; i < 65; ++i) {
      char k[32];
      std::snprintf(k, sizeof(k), "ssh:198.51.100.%d", i + 1);
      rl.record_failure(k, 1000 + i);
    }
    EXPECT_TRUE(rl.is_locked_out("ble", 5001));
  }

  // 2. A failed ble_auth_verify counts and ends its challenge; the next try starts with ble_auth_init.
  {
    Ed25519Keypair cli_kp;
    EXPECT_TRUE(generate_ed25519_keypair(cli_kp));
    MemoryKvBackend kv;
    ConfigStore cfg(&kv, nullptr);
    EXPECT_TRUE(cfg.load(100));
    JsonValue prov = JsonValue::make_object();
    prov.set("security_tier", JsonValue::make_string("gobag_rescue"));
    prov.set("admin_password", JsonValue::make_string("AdminPass123!"));
    JsonValue keys = JsonValue::make_array();
    keys.push(JsonValue::make_string(format_openssh_ed25519_pubkey(cli_kp.pk.data(), "k1")));
    prov.set("authorized_keys", std::move(keys));
    std::string err;
    EXPECT_TRUE(cfg.provision(prov, err));

    Ed25519Keypair host_kp = cfg.host_keypair();
    LoginRateLimiter rl;

    auto start_hs = [&](BleAuthSession& s, std::vector<uint8_t>& out_transcript) {
      uint8_t c_pk[32], c_sk[32];
      x25519_keypair(c_pk, c_sk);
      std::vector<uint8_t> c_pk_v(c_pk, c_pk + 32);
      std::vector<uint8_t> c_nonce(16, 0x51);
      std::vector<uint8_t> s_pk, s_nonce, h_sig;
      std::string ser = device_serial_hex();
      EXPECT_TRUE(s.begin_handshake(c_pk_v, c_nonce, host_kp, ser, s_pk, s_nonce, h_sig));
      const char* tag = "WLC-BLE-AUTH-v1";
      out_transcript.assign(tag, tag + std::strlen(tag));
      out_transcript.insert(out_transcript.end(), c_pk_v.begin(), c_pk_v.end());
      out_transcript.insert(out_transcript.end(), c_nonce.begin(), c_nonce.end());
      out_transcript.insert(out_transcript.end(), s_pk.begin(), s_pk.end());
      out_transcript.insert(out_transcript.end(), s_nonce.begin(), s_nonce.end());
      out_transcript.insert(out_transcript.end(), ser.begin(), ser.end());
    };

    // (a) Unsupported auth_type resets challenge AND counts toward "ble" lockout
    BleAuthSession s;
    std::vector<uint8_t> tr;
    start_hs(s, tr);
    EXPECT_TRUE(s.handshake_started());

    JsonValue bad_type = JsonValue::make_object();
    bad_type.set("cmd", JsonValue::make_string("ble_auth_verify"));
    bad_type.set("auth_type", JsonValue::make_string("unsupported"));
    JsonValue r1 = evaluate_ble_auth_verify(bad_type, s, &cfg, &rl, 2000);
    EXPECT_TRUE(!r1.get_bool("ok"));
    EXPECT_TRUE(!s.handshake_started());

    // After a failed try a valid signature needs a new handshake, too.
    std::vector<uint8_t> cli_msg = tr;
    cli_msg.insert(cli_msg.end(), {'C', 'L', 'I', 'E', 'N', 'T'});
    uint8_t valid_sig[64];
    EXPECT_TRUE(ed25519_sign(cli_msg.data(), cli_msg.size(), cli_kp.sk.data(), valid_sig));
    JsonValue good_ed = JsonValue::make_object();
    good_ed.set("cmd", JsonValue::make_string("ble_auth_verify"));
    good_ed.set("auth_type", JsonValue::make_string("ed25519"));
    good_ed.set("pk", JsonValue::make_string(base64_encode(cli_kp.pk.data(), 32)));
    good_ed.set("sig", JsonValue::make_string(base64_encode(valid_sig, 64)));
    JsonValue r2 = evaluate_ble_auth_verify(good_ed, s, &cfg, &rl, 2010);
    EXPECT_TRUE(!r2.get_bool("ok"));
    EXPECT_TRUE(!s.is_authenticated());

    // Third bad attempt triggers rate-limit lockout (proving unsupported auth_type counted as #1)
    JsonValue r3 = evaluate_ble_auth_verify(bad_type, s, &cfg, &rl, 2020);
    EXPECT_TRUE(!r3.get_bool("ok"));
    EXPECT_TRUE(rl.is_locked_out("ble", 2021));

    // After clearing rate limit and starting a fresh handshake, valid ed25519 succeeds
    rl.clear_all();
    start_hs(s, tr);
    cli_msg = tr;
    cli_msg.insert(cli_msg.end(), {'C', 'L', 'I', 'E', 'N', 'T'});
    EXPECT_TRUE(ed25519_sign(cli_msg.data(), cli_msg.size(), cli_kp.sk.data(), valid_sig));
    good_ed.set("sig", JsonValue::make_string(base64_encode(valid_sig, 64)));
    JsonValue r4 = evaluate_ble_auth_verify(good_ed, s, &cfg, &rl, 3000);
    EXPECT_TRUE(r4.get_bool("ok"));
    EXPECT_TRUE(s.is_authenticated());
    host_kp.clear();
  }
}

void test_nvs_size_guard_preserves_existing_settings() {
  std::cout << "[TEST] NVS 3,999-byte size guard refuses oversized configs before touching NVS..." << std::endl;
  crypto_init();

  // Simulates single-page ESP-IDF NVS_TYPE_STR (`Preferences::putString`, <= 3,999 bytes)
  // and counts every write attempt so we prove oversized configs touch 0 NVS keys.
  class GuardedStrNvsBackend final : public WlcKvBackend {
   public:
    std::map<std::string, std::string> items;
    size_t put_attempts = 0;

    bool get_string(const std::string& key, std::string& out) override {
      auto it = items.find(key);
      if (it == items.end()) return false;
      out = it->second;
      return true;
    }
    bool put_string(const std::string& key, const std::string& val) override {
      ++put_attempts;
      if (val.size() > ConfigStore::kMaxNvsConfigBytes) return false;
      items[key] = val;
      return true;
    }
    bool erase_all_secure() override {
      items.clear();
      return true;
    }
  };

  auto make_fake_pem = [](const char* label, size_t body_chars) {
    std::string pem = std::string("-----BEGIN ") + label + "-----\n";
    for (size_t i = 0; i < body_chars; ++i) {
      pem.push_back(static_cast<char>('A' + (i % 26)));
      if ((i + 1) % 64 == 0) pem.push_back('\n');
    }
    if (pem.back() != '\n') pem.push_back('\n');
    pem += std::string("-----END ") + label + "-----\n";
    return pem;
  };

  Ed25519Keypair admin_kp;
  EXPECT_TRUE(generate_ed25519_keypair(admin_kp));
  const std::string admin_pub = format_openssh_ed25519_pubkey(admin_kp.pk.data(), "ops@example");

  GuardedStrNvsBackend nvs;
  ConfigStore cfg(&nvs, nullptr);
  EXPECT_TRUE(cfg.load(100));
  Ed25519Keypair hk0 = cfg.host_keypair();
  const std::string expected_fp = format_ssh_sha256_fingerprint(hk0.pk.data());
  hk0.clear();

  JsonValue small_patch = JsonValue::make_object();
  small_patch.set("hostname", JsonValue::make_string("wlc-closet-01"));
  small_patch.set("deployment_mode", JsonValue::make_string("hotspot"));
  small_patch.set("ap_ssid", JsonValue::make_string("WLC-Closet-01"));
  small_patch.set("ap_psk", JsonValue::make_string("ClosetRescuePass99!"));
  {
    JsonValue keys = JsonValue::make_array();
    keys.push(JsonValue::make_string(admin_pub));
    small_patch.set("authorized_keys", std::move(keys));
  }
  std::string err;
  EXPECT_TRUE(cfg.provision(small_patch, err));
  const std::string saved_good_before = nvs.items["cfg_good"];
  EXPECT_TRUE(!saved_good_before.empty() && saved_good_before.size() <= ConfigStore::kMaxNvsConfigBytes);

  // Oversized (~6 KiB) 3-PEM EAP-TLS config: refused BEFORE any NVS write (`put_attempts == 0`),
  // with a clear `config_*` message so both apps ("The board did not accept these settings.
  // Nothing was changed.") and USB/CLI callers report that existing settings are untouched.
  JsonValue large_patch = JsonValue::make_object();
  large_patch.set("hostname", JsonValue::make_string("wlc-corp-eaptls"));
  large_patch.set("deployment_mode", JsonValue::make_string("lan_oob"));
  large_patch.set("sta_ssid", JsonValue::make_string("Corp-OOB-8021X"));
  large_patch.set("eap_method", JsonValue::make_string("tls"));
  large_patch.set("eap_identity", JsonValue::make_string("console-01@corp.example"));
  large_patch.set("eap_ca_cert_pem", JsonValue::make_string(make_fake_pem("CERTIFICATE", 1800)));
  large_patch.set("eap_client_cert_pem", JsonValue::make_string(make_fake_pem("CERTIFICATE", 1800)));
  large_patch.set("eap_client_key_pem", JsonValue::make_string(make_fake_pem("PRIVATE KEY", 1800)));

  nvs.put_attempts = 0;
  std::string tok;
  bool reb = false;
  EXPECT_TRUE(!cfg.stage_config(large_patch, 200, tok, reb, err));
  EXPECT_EQ(nvs.put_attempts, static_cast<size_t>(0));
  EXPECT_TRUE(err.rfind("config_too_large:", 0) == 0);
  EXPECT_EQ(nvs.items["cfg_good"], saved_good_before);
  EXPECT_EQ(cfg.active().hostname, std::string("wlc-closet-01"));

  EXPECT_TRUE(!cfg.provision(large_patch, err));
  EXPECT_EQ(nvs.put_attempts, static_cast<size_t>(0));
  EXPECT_TRUE(err.rfind("config_too_large:", 0) == 0);
  EXPECT_EQ(nvs.items["cfg_good"], saved_good_before);

  // ControlRpc surfaces the exact refusal cleanly over JSON RPC:
  ControlRpc rpc(&cfg, nullptr, nullptr);
  JsonValue req = JsonValue::make_object();
  req.set("cmd", JsonValue::make_string("stage_config"));
  req.set("config", large_patch);
  RpcContext actx{RpcTransport::SshExec, true, "admin", false, 210};
  JsonValue rpc_resp;
  EXPECT_TRUE(JsonValue::parse(rpc.handle_json(req.dump(), actx), rpc_resp));
  EXPECT_TRUE(!rpc_resp.get_bool("ok"));
  EXPECT_TRUE(rpc_resp.get_string("error").rfind("config_too_large:", 0) == 0);

  // Simulated power cut / reboot still loads the original provisioned config and host keypair:
  ConfigStore reloaded(&nvs, nullptr);
  EXPECT_TRUE(reloaded.load(300));
  EXPECT_TRUE(reloaded.is_provisioned());
  EXPECT_EQ(reloaded.active().hostname, std::string("wlc-closet-01"));
  Ed25519Keypair hk1 = reloaded.host_keypair();
  EXPECT_EQ(format_ssh_sha256_fingerprint(hk1.pk.data()), expected_fp);
  hk1.clear();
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

void test_screen_is_locked_by_default() {
  MemoryKvBackend kv;
  ConfigStore cfg(&kv, nullptr);
  EXPECT_TRUE(cfg.load(0));

  JsonValue setup = JsonValue::make_object();
  setup.set("admin_password", JsonValue::make_string("example-password"));
  setup.set("security_tier", JsonValue::make_string("gobag_rescue"));
  std::string err, tok;
  bool reboot = false;
  EXPECT_TRUE(cfg.provision(setup, err));
  EXPECT_EQ(cfg.active().screen_lock, std::string(""));  // never chosen: the screen stays locked

  auto send = [&](const std::string& cmd, const std::string& config, bool signed_in, uint64_t now) {
    ControlRpc rpc(&cfg, nullptr, nullptr);
    RpcContext ctx;
    ctx.transport = signed_in ? RpcTransport::SshExec : RpcTransport::PhysicalUsb;
    ctx.authenticated = signed_in;
    ctx.role = signed_in ? "admin" : "";
    ctx.boot_window_active = !signed_in;
    ctx.now_ms = now;
    JsonValue resp;
    EXPECT_TRUE(JsonValue::parse(rpc.handle_json("{\"cmd\":\"" + cmd + "\",\"config\":" + config + "}", ctx), resp));
    return resp;
  };
  auto lock_now = [&]() {
    JsonValue r = send("info", "{}", true, 5);
    return r.get("config")->get_string("screen_lock") + (r.get("config")->get_bool("screen_pin_set") ? "+pin" : "");
  };
  EXPECT_EQ(lock_now(), std::string("unset"));
  // Changing it needs a sign-in, also with BOOT and a cable, also under its old names.
  for (const char* patch : {"{\"screen_lock\":\"none\"}", "{\"screen_pin\":\"2580\"}", "{\"live_view\":\"open\"}", "{\"live_view_pin\":\"2580\"}"}) {
    for (const char* cmd : {"stage_config", "provision"}) {
      EXPECT_EQ(send(cmd, patch, false, 10).get_string("error"), std::string("screen_lock_needs_sign_in"));
    }
  }
  EXPECT_EQ(send("stage_config", "{\"screen_lock\":\"pin\"}", true, 10).get_string("error"), std::string("screen_pin_missing"));
  EXPECT_EQ(send("stage_config", "{\"screen_lock\":\"unset\"}", true, 10).get_string("error"), std::string("invalid_screen_lock"));
  EXPECT_EQ(send("stage_config", "{\"screen_lock\":\"\"}", true, 10).get_string("error"), std::string("invalid_screen_lock"));
  for (const char* pin : {"\"\"", "\"123\"", "\"123456789\"", "\"12a4\"", "\" 2580\"", "2580", "null"}) {
    EXPECT_EQ(send("stage_config", std::string("{\"screen_lock\":\"pin\",\"screen_pin\":") + pin + "}", true, 10).get_string("error"),
              std::string("screen_pin_4_to_8_digits"));
  }
  for (const char* hash : {"screen_pin_hash", "live_view_pin_hash"}) {
    EXPECT_EQ(send("stage_config", std::string("{\"") + hash + "\":\"x\"}", true, 10).get_string("error"), std::string("internal_field_not_patchable"));
  }
  EXPECT_EQ(lock_now(), std::string("unset"));

  auto change = [&](const std::string& patch) {
    JsonValue ok = send("stage_config", patch, true, 20);
    EXPECT_TRUE(ok.get_bool("ok"));
    EXPECT_TRUE(cfg.confirm_config(ok.get_string("confirm_token"), err));
  };
  change("{\"live_view\":\"open\"}");  // an app from before the lock: accepted, opens nothing
  EXPECT_EQ(lock_now(), std::string("unset"));
  change("{\"screen_pin\":\"2580\"}");  // a PIN alone switches the lock on
  EXPECT_EQ(lock_now(), std::string("pin+pin"));
  EXPECT_TRUE(cfg.verify_screen_pin("2580") && !cfg.verify_screen_pin("2581") && !cfg.verify_screen_pin(""));
  change("{\"live_view\":\"open\"}");
  EXPECT_EQ(lock_now(), std::string("pin+pin"));

  ConfigStore again(&kv, nullptr);  // kept over a restart; neither PIN nor hash is ever sent out
  EXPECT_TRUE(again.load(30));
  EXPECT_TRUE(again.active().screen_lock == "pin" && again.verify_screen_pin("2580"));
  const std::string info = send("info", "{}", true, 40).dump();
  EXPECT_TRUE(info.find("\"live_view\":\"pin\"") != std::string::npos && info.find("\"live_view_pin_set\":true") != std::string::npos);
  EXPECT_TRUE(info.find("pin_hash") == std::string::npos && info.find("2580") == std::string::npos);

  // Settings of the first firmware with a PIN: that PIN becomes the PIN of the screen, whatever "live_view" was.
  const std::string now_kept = again.active().to_json(false).dump();
  for (const char* mode : {"pin", "off", "open"}) {
    JsonValue old;
    EXPECT_TRUE(JsonValue::parse(now_kept, old));
    JsonValue was = JsonValue::make_object();
    for (const auto& kv_pair : old.obj_val) {
      if (kv_pair.first == "screen_pin_hash") was.set("live_view_pin_hash", kv_pair.second);
      else if (kv_pair.first == "screen_lock") was.set("live_view", JsonValue::make_string(mode));
      else was.set(kv_pair.first, kv_pair.second);
    }
    DeviceConfig c;
    EXPECT_TRUE(c.apply_patch(was, err, true) && c.validate(err));
    EXPECT_TRUE(c.screen_lock == "pin" && verify_password_pbkdf2("2580", c.screen_pin_hash));
    was.set("live_view_pin_hash", JsonValue::make_string(""));  // and without a PIN: nothing was chosen
    DeviceConfig none;
    EXPECT_TRUE(none.apply_patch(was, err, true) && none.validate(err));
    EXPECT_TRUE(none.screen_lock.empty() && none.provisioned);
  }

  change("{\"screen_lock\":\"none\"}");  // no lock is chosen on purpose, and the PIN is forgotten
  EXPECT_EQ(lock_now(), std::string("none"));
  EXPECT_TRUE(!cfg.verify_screen_pin("2580"));
  EXPECT_EQ(send("stage_config", "{\"screen_lock\":\"pin\"}", true, 50).get_string("error"), std::string("screen_pin_missing"));

  MemoryKvBackend fresh_kv;  // chosen during the setup
  ConfigStore fresh(&fresh_kv, nullptr);
  EXPECT_TRUE(fresh.load(0));
  setup.set("screen_lock", JsonValue::make_string("pin"));
  setup.set("screen_pin", JsonValue::make_string("13579"));
  EXPECT_TRUE(fresh.provision(setup, err));
  EXPECT_TRUE(fresh.active().screen_lock == "pin" && fresh.verify_screen_pin("13579"));
  (void)tok;
  (void)reboot;
}

void test_screen_pin_waits() {
  uint32_t kept = 0;
  auto load = [&]() { return kept; };
  auto save = [&](uint32_t n) { kept = n; };
  ScreenLock lock;
  lock.begin(load, save, 0);
  for (int i = 0; i < 4; i++) {
    EXPECT_TRUE(lock.start_try(1000));
    lock.finish_try(false, 1000);
  }
  EXPECT_EQ(lock.wait_seconds(1000), 0U);
  EXPECT_TRUE(lock.start_try(1000));
  lock.finish_try(false, 1000);  // the fifth
  EXPECT_EQ(lock.wait_seconds(1000), 30U);
  EXPECT_TRUE(!lock.start_try(30999));
  EXPECT_TRUE(lock.start_try(31000));
  lock.finish_try(false, 31000);
  EXPECT_EQ(lock.wait_seconds(31000), 60U);

  ScreenLock restarted;  // the wait starts again, it does not vanish
  restarted.begin(load, save, 0);
  EXPECT_EQ(restarted.wait_seconds(0), 60U);
  EXPECT_TRUE(restarted.start_try(60000));
  ScreenLock pulled;  // plug pulled while a try was being checked: it counted
  pulled.begin(load, save, 0);
  EXPECT_EQ(pulled.wait_seconds(0), 120U);

  restarted.finish_try(true, 60000);
  EXPECT_TRUE(restarted.unlocked());
  EXPECT_EQ(kept, 0U);
  restarted.lock();
  EXPECT_TRUE(!restarted.unlocked());

  kept = 4000000000U;  // never longer than an hour
  ScreenLock many;
  many.begin(load, save, 0);
  EXPECT_EQ(many.wait_seconds(0), 3600U);
}

int main() {
  test_crypto_and_ble_handshake();
  test_ble_fragmentation();
  test_commit_confirm_and_wipe();
  test_rpc_autobaud_and_permissions();
  test_provision_contract();
  test_boot_button_power_up_guard();
  test_live_view_terminal();
  test_screen_is_locked_by_default();
  test_screen_pin_waits();
  test_full_log_starts_over_without_overwriting();
  test_serial_rx_backpressure_and_drop_counters();
  test_ssh_keepalive_userauth_bounds_and_framing();
  test_internal_config_fields_patch_boundary();
  test_rx_listener_is_finished_when_removed();
  test_ssh_menu_ports_and_screen_lock();
  test_web_page();
  test_ssh_waits_for_a_free_place();
  test_port_leaves_while_in_use();
  test_multitask_lock_hierarchy_and_concurrency();
  test_rate_limiter_eviction_and_ble_verify_reset();
  test_nvs_size_guard_preserves_existing_settings();
  test_real_openssh_integration();

  std::cout << "\nSummary: " << g_pass << " assertions passed, " << g_fail << " failed." << std::endl;
  return g_fail == 0 ? 0 : 1;
}
