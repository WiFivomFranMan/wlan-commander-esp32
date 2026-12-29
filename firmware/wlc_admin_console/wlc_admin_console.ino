/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include <Arduino.h>
#include <nvs_flash.h>
#include <esp_system.h>
#include <esp_heap_caps.h>

#include "wlc_boot_button.h"
#include "wlc_config.h"
#include "wlc_crypto_auth.h"
#include "wlc_ctl_rpc.h"
#include "wlc_flight_recorder.h"
#include "wlc_platform.h"
#include "wlc_serial_mux.h"
#include "wlc_ssh_server.h"
#include "wlc_ui.h"
#if WLC_HAS_UI
#include <Preferences.h>
#endif
#include "wlc_usb_s3.h"
#include "wlc_wireless.h"

using namespace wlc;

namespace {

NvsKvBackend g_kv;
LittleFSLogStorage g_log_store("/wlc_logs");
FlightRecorder g_flight_log(&g_log_store, 16384, WLC_TARGET_S3 ? 262144 : 49152);
ConfigStore g_cfg(&g_kv, &g_flight_log);
SerialMux g_mux(&g_flight_log);
ControlRpc g_rpc(&g_cfg, &g_mux, &g_flight_log);
LoginRateLimiter g_rate_limiter;
SshServer g_ssh;
UsbSubsystemS3 g_usb_s3;
WirelessSubsystem g_wireless;

EspUartBackend* g_uart1 = nullptr;
EspUartBackend* g_uart2 = nullptr;

// Physical BOOT button (power-up guarded; see wlc_boot_button.h)
BootButton g_boot_btn;
uint64_t g_boot_window_until_ms = 0;
uint64_t g_pending_reboot_at_ms = 0;
uint64_t g_last_usb_status_ms = 0;
uint64_t g_last_flight_flush_ms = 0;
uint64_t g_last_ui_update_ms = 0;
std::string g_serial_line_buf;

#if WLC_HAS_UI
// Confirm token of the last change made on the touchscreen. Kept in NVS so a
// USB mode change that reboots the board can still be kept from the screen.
std::string g_ui_token;

void ui_token_save(const std::string& tok) {
  g_ui_token = tok;
  Preferences p;
  if (p.begin("wlc_ui", false)) {
    p.putString("tok", tok.c_str());
    p.end();
  }
}

void ui_token_load() {
  Preferences p;
  if (p.begin("wlc_ui", true)) {
    g_ui_token = p.getString("tok", "").c_str();
    p.end();
  }
}

bool ui_change_is_mine() {
  return g_cfg.has_pending_confirm() && !g_ui_token.empty() && g_cfg.pending_token() == g_ui_token;
}
#endif

// Memory diagnostics: startup checkpoints are kept and repeated every 10 s,
// because the USB serial port only appears after startup.
std::string g_heap_boot_log;

void heap_log(const char* where, bool keep) {
  char buf[160];
  snprintf(buf, sizeof(buf), "heap: %-10s internal free %u min %u largest %u | psram free %u\n", where,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  Serial.print(buf);
  usb_cdc_log(buf);
  if (keep) g_heap_boot_log += buf;
}

// Hands the touchscreen a read-only copy of state. No-op on boards without a screen.
void update_ui(uint64_t now_ms) {
#if WLC_HAS_UI
  ui::Snapshot snap;
  const auto& c = g_cfg.active();
  snap.hostname = c.hostname;
  snap.serial = device_serial_hex();
  snap.security_tier = c.security_tier;
  snap.provisioned = c.provisioned;
  snap.pending_confirm = g_cfg.has_pending_confirm();
  snap.confirm_remaining_sec = g_cfg.pending_confirm_remaining_sec(now_ms);
  snap.deployment_mode = c.deployment_mode;
  snap.usb_role = c.usb_role;
  if (c.usb_role == "device_composite") snap.usb_ip = "198.18.42.1";
  snap.network = g_wireless.network_summary();
  snap.ssh_fingerprint = format_ssh_sha256_fingerprint(g_cfg.host_keypair().pk.data());
  snap.pending_mine = ui_change_is_mine();
  snap.stealth_led = c.stealth_led;
  snap.ble_long_range = c.ble_long_range;
  snap.hotspot_ready = !c.ap_ssid.empty() && c.ap_psk.size() >= 12;
  snap.wifi_ready = !c.sta_ssid.empty();
  snap.ap_ssid = c.ap_ssid;
  snap.sta_ssid = c.sta_ssid;
  if (c.deployment_mode == "hotspot" || c.deployment_mode == "lan_oob") snap.active_ip = g_wireless.active_ip();
  snap.web_console_enabled = c.web_console_enabled;
  snap.web_port = c.web_port;
  snap.ssh_port = c.ssh_port;
  snap.usb_connected = g_usb_s3.ncm_link_up();
  snap.fw_version = WLC_FW_VERSION;
  for (const auto& p : g_mux.list_ports()) {
    ui::PortRow row;
    row.path = p.path;
    row.baud = p.baud;
    row.data_bits = p.data_bits;
    row.parity = p.parity;
    row.stop_bits = p.stop_bits;
    row.suggested_baud = p.suggested_baud;
    row.online = p.online;
    row.rx_bytes = p.rx_bytes;
    row.tx_bytes = p.tx_bytes;
    snap.ports.push_back(row);
  }
  ui::update(snap);
#else
  (void)now_ms;
#endif
}

// Identify / find-me: blink the LED and, on boards with a speaker, beep.
// Used by the app (BLE), SSH, USB control and the touchscreen.
void find_me(uint32_t ms) {
  g_wireless.trigger_identify(ms);
  ui::find_tone();
}

bool boot_window_active(uint64_t now_ms) {
  return now_ms < g_boot_window_until_ms;
}

void sync_ssh_and_wireless() {
  const auto& c = g_cfg.active();
  bool usb_net_up = (c.usb_role == "device_composite");
  std::string usb_net_ip = usb_net_up ? "198.18.42.1" : "";

  g_wireless.apply_config(usb_net_up, usb_net_ip);

  bool should_listen_ssh = c.provisioned &&
                           (c.deployment_mode == "hotspot" ||
                            c.deployment_mode == "lan_oob" ||
                            usb_net_up);

  if (should_listen_ssh && !g_ssh.is_running()) {
    g_ssh.start("0.0.0.0", c.ssh_port);
  } else if (!should_listen_ssh && g_ssh.is_running()) {
    g_ssh.stop();
  }
}

void handle_usb_ctl_line(const std::string& raw_line, std::function<void(const std::string&)> reply_fn) {
  std::string line = raw_line;
  while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
    line.pop_back();
  }
  while (!line.empty() && line.front() == ' ') {
    line.erase(line.begin());
  }
  if (line.empty()) return;

  uint64_t now_ms = monotonic_ms();
  if (line == "WLCINFO?") {
    reply_fn(g_rpc.format_status_line(now_ms));
    return;
  }

  if (line.rfind("WLC_CTL ", 0) == 0) {
    std::string payload = line.substr(8);
    RpcContext ctx;
    ctx.transport = RpcTransport::PhysicalUsb;
    ctx.authenticated = false;
    ctx.boot_window_active = boot_window_active(now_ms);
    ctx.now_ms = now_ms;
    std::string resp = g_rpc.handle_json(payload, ctx);
    reply_fn("WLC_CTL_RESP " + resp);
    if (g_cfg.reboot_required_pending() && g_pending_reboot_at_ms == 0) {
      g_pending_reboot_at_ms = now_ms + 500;
    }
    return;
  }
}

#if WLC_HAS_UI
void apply_config_effects() {
  g_mux.apply_config_defaults(g_cfg.active());
  sync_ssh_and_wireless();
}

// Touchscreen setting changes go through the same staged commit-confirm path
// as the app and SSH (ConfigStore::stage_config).
bool ui_stage(const std::string& patch_s, bool auto_confirm, std::string& err) {
  JsonValue patch;
  if (!JsonValue::parse(patch_s, patch, 4096) || !patch.is_object()) {
    err = "bad_patch";
    return false;
  }
  std::string tok;
  bool needs_reboot = false;
  if (!g_cfg.stage_config(patch, monotonic_ms(), tok, needs_reboot, err)) return false;
  if (auto_confirm && !needs_reboot) {
    if (!g_cfg.confirm_config(tok, err)) return false;
  } else {
    ui_token_save(tok);
  }
  if (needs_reboot) {
    g_pending_reboot_at_ms = monotonic_ms() + 1500;
  } else {
    apply_config_effects();
  }
  return true;
}

bool ui_confirm() {
  if (!ui_change_is_mine()) return false;
  std::string err;
  if (!g_cfg.confirm_config(g_ui_token, err)) return false;
  ui_token_save("");
  return true;
}

bool ui_rollback() {
  if (!g_cfg.has_pending_confirm()) return false;
  bool needs_reboot = false;
  g_cfg.rollback_config(needs_reboot);
  ui_token_save("");
  if (needs_reboot) {
    g_pending_reboot_at_ms = monotonic_ms() + 1500;
  } else {
    apply_config_effects();
  }
  return true;
}

bool ui_port_live(const std::string& path, uint32_t baud, uint8_t bits, char parity, uint8_t stop) {
  SerialPortInfo info;
  if (!g_mux.get_port_info(path, info)) return false;
  return g_mux.set_port_params(path, baud, bits, parity, stop, info.hw_flow, false, info.paste_guard_ms);
}
#endif

void init_hardware_uarts() {
  const auto& c = g_cfg.active();
  g_uart1 = new EspUartBackend(
      1, WLC_UART1_DEFAULT_TX, WLC_UART1_DEFAULT_RX,
      c.uart1_hw_flow ? WLC_UART1_DEFAULT_RTS : -1,
      c.uart1_hw_flow ? WLC_UART1_DEFAULT_CTS : -1);
  if (g_uart1->begin(115200, 8, 'N', 1, c.uart1_hw_flow)) {
    SerialPortInfo pi;
    pi.path = "/dev/ttyS1";
    pi.kind = "uart";
    pi.description = "MAX3232 RS-232 UART1";
    pi.hw_flow = c.uart1_hw_flow;
    pi.online = true;
    g_mux.register_port(pi, g_uart1);
  }

#if WLC_TARGET_S3
  if (!c.uart1_hw_flow && WLC_UART2_DEFAULT_TX >= 0) {
    g_uart2 = new EspUartBackend(2, WLC_UART2_DEFAULT_TX, WLC_UART2_DEFAULT_RX, -1, -1);
    if (g_uart2->begin(115200, 8, 'N', 1, false)) {
      SerialPortInfo pi2;
      pi2.path = "/dev/ttyS2";
      pi2.kind = "uart";
      pi2.description = "MAX3232 RS-232 UART2";
      pi2.online = true;
      g_mux.register_port(pi2, g_uart2);
    }
  }
#endif

  g_mux.apply_config_defaults(c);
}

void poll_boot_button(uint64_t now_ms) {
  const bool pressed = (digitalRead(WLC_BOOT_BTN_GPIO) == LOW);
  switch (g_boot_btn.update(pressed, now_ms)) {
    case BootButton::Event::HeldAtPowerUp:
      // Not a press: the pin was already low when the firmware started (see wlc_boot_button.h).
      Serial.println("WLC_BOOT_HELD_AT_POWERUP button disarmed until released");
      break;
    case BootButton::Event::Armed:
      Serial.println("WLC_BOOT_ARMED");
      break;
    case BootButton::Event::Wipe:
      // Anti-Theft 10s BOOT physical factory wipe: shred NVS keys/secrets AND LittleFS flight log!
      neopixelWrite(WLC_RGB_LED_GPIO, 120, 0, 0);
      g_ssh.stop();
      g_cfg.factory_wipe_all(now_ms);
      Serial.println("WLC_WIPE_COMPLETE");
      delay(400);
      ESP.restart();
      break;
    case BootButton::Event::WipeWarning: {
      // Visual warning feedback as wipe countdown approaches 10s
      bool pulse = ((now_ms / 150) % 2) == 0;
      neopixelWrite(WLC_RGB_LED_GPIO, pulse ? 90 : 10, 0, 0);
      break;
    }
    case BootButton::Event::ShortPress:
      // A touchscreen setting waiting for BOOT takes the press.
      if (ui::consume_boot_press()) break;
      // Short press opens 60s physical USB provisioning window
      g_boot_window_until_ms = now_ms + 60000ULL;
      g_wireless.trigger_identify(1500);
      break;
    case BootButton::Event::None:
      break;
  }
}

}  // namespace

void setup() {
#if WLC_HAS_UI
  // Screen builds: ordinary allocations over 256 bytes go to PSRAM first, so
  // internal RAM stays free for Bluetooth, USB and display DMA.
  heap_caps_malloc_extmem_enable(256);
#endif
  Serial.begin(115200);
  heap_log("start", true);
  pinMode(WLC_BOOT_BTN_GPIO, INPUT_PULLUP);

  esp_err_t nvs_err = nvs_flash_init();
  if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }

  g_log_store.init();
  g_cfg.load(monotonic_ms());
  heap_log("config", true);

  init_hardware_uarts();
  heap_log("uarts", true);

  g_rpc.set_side_effects({
      [](uint32_t ms) { find_me(ms); },
#if WLC_TARGET_S3
      [](const std::string& text, bool enter) { return g_usb_s3.hid_type(text, enter); },
#else
      nullptr,
#endif
      []() {
        g_mux.apply_config_defaults(g_cfg.active());
        sync_ssh_and_wireless();
        if (g_cfg.reboot_required_pending() && g_pending_reboot_at_ms == 0) {
          g_pending_reboot_at_ms = monotonic_ms() + 500;
        }
      },
      []() { return g_wireless.mesh_peer_count(); },
      []() { return g_wireless.network_summary(); },
  });

  g_ssh.set_deps({
      &g_cfg,
      &g_mux,
      &g_flight_log,
      &g_rpc,
      &g_rate_limiter,
      [](uint32_t ms) { find_me(ms); },
  });

#if WLC_TARGET_S3
  g_usb_s3.begin(g_cfg.active().usb_role, &g_mux, &g_rpc, handle_usb_ctl_line);
#endif
  heap_log("usb", true);

  g_wireless.begin(&g_cfg, &g_mux, &g_flight_log, &g_rpc, &g_rate_limiter);
  heap_log("bluetooth", true);
  sync_ssh_and_wireless();
  heap_log("network", true);

#if WLC_HAS_UI
  ui_token_load();
#endif
  ui::begin({
      [](uint32_t ms) { find_me(ms); },
      []() {
        g_wireless.trigger_identify(0);  // ends the blink now
        ui::find_tone_stop();
      },
#if WLC_HAS_UI
      ui_stage,
      ui_confirm,
      ui_rollback,
      ui_port_live,
      []() { g_pending_reboot_at_ms = monotonic_ms() + 800; },
#endif
  });
  heap_log("screen", true);

  Serial.println(g_rpc.format_status_line(monotonic_ms()).c_str());
}

void loop() {
  uint64_t now_ms = monotonic_ms();

  static uint64_t last_heap_ms = 0;
  if (now_ms - last_heap_ms >= 10000) {
    last_heap_ms = now_ms;
    usb_cdc_log("heap: --- startup ---\n");
    usb_cdc_log(g_heap_boot_log.c_str());
    heap_log("now", false);
  }

  poll_boot_button(now_ms);
  g_mux.poll_all();

#if WLC_TARGET_S3
  g_usb_s3.poll();
#endif

  g_wireless.poll(now_ms);

  ui::poll();
  if (now_ms - g_last_ui_update_ms >= 1000) {
    g_last_ui_update_ms = now_ms;
    update_ui(now_ms);
  }

  // Commit-Confirm 90-second anti-lockout rollback timer
  bool rolled_back = false;
  bool rb_reboot = false;
  if (g_cfg.tick_confirm_timer(now_ms, rolled_back, rb_reboot)) {
    if (rb_reboot) {
      delay(200);
      ESP.restart();
    } else {
      g_mux.apply_config_defaults(g_cfg.active());
      sync_ssh_and_wireless();
    }
  }

  if (g_pending_reboot_at_ms != 0 && now_ms >= g_pending_reboot_at_ms) {
    delay(100);
    ESP.restart();
  }

  // Physical Serial (UART0 on S3 / USB-Serial-JTAG on C5) control plane
  while (Serial.available() > 0) {
    int ch = Serial.read();
    if (ch < 0) break;
    if (ch == '\r') continue;
    if (ch == '\n') {
      if (!g_serial_line_buf.empty()) {
        std::string line = std::move(g_serial_line_buf);
        g_serial_line_buf.clear();
        handle_usb_ctl_line(line, [](const std::string& resp) {
          Serial.println(resp.c_str());
        });
      }
    } else if (g_serial_line_buf.size() < 8192) {
      g_serial_line_buf.push_back(static_cast<char>(ch));
    }
  }

  if (now_ms - g_last_flight_flush_ms >= 5000) {
    g_last_flight_flush_ms = now_ms;
    g_flight_log.flush();
  }

  if (now_ms - g_last_usb_status_ms >= 2000) {
    g_last_usb_status_ms = now_ms;
    Serial.println(g_rpc.format_status_line(now_ms).c_str());
  }

  delay(5);
}
