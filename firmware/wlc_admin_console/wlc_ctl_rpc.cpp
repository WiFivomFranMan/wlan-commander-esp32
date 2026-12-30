/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ctl_rpc.h"

#include <algorithm>
#include <cstdio>

namespace wlc {

namespace {
// The lock of the screen is only changed after a sign-in. It is no protection against somebody with
// BOOT and a cable: that way can set a new admin password.
bool changes_screen_lock(const JsonValue& patch) {
  return patch.get("screen_lock") || patch.get("screen_pin") || patch.get("live_view") || patch.get("live_view_pin");
}
}  // namespace

ControlRpc::ControlRpc(ConfigStore* cfg, SerialMux* mux, FlightRecorder* flight_log)
    : cfg_(cfg), mux_(mux), flight_log_(flight_log) {}

JsonValue ControlRpc::error_resp(const std::string& err, const std::string& detail) {
  JsonValue j = JsonValue::make_object();
  j.set("ok", JsonValue::make_bool(false));
  j.set("error", JsonValue::make_string(err));
  if (!detail.empty()) j.set("detail", JsonValue::make_string(detail));
  return j;
}

bool ControlRpc::can_admin(const RpcContext& ctx, bool unprovisioned, bool allow_boot_window) {
  if (ctx.authenticated && ctx.role == "admin") return true;
  if (ctx.transport == RpcTransport::PhysicalUsb) {
    if (unprovisioned) return true;
    if (allow_boot_window && ctx.boot_window_active) return true;
  }
  return false;
}

bool ControlRpc::can_operator(const RpcContext& ctx) {
  if (ctx.authenticated && (ctx.role == "admin" || ctx.role == "smarthands")) return true;
  if (ctx.transport == RpcTransport::PhysicalUsb && ctx.boot_window_active) return true;
  return false;
}

std::string ControlRpc::format_status_line(uint64_t now_ms) const {
  const ConfigStore::LoopState ls = cfg_->loop_state();
  size_t ports = mux_ ? mux_->online_port_count() : 0;
  size_t mesh_peers = effects_.get_mesh_peer_count ? effects_.get_mesh_peer_count() : 0;
  uint32_t pending_sec = cfg_->pending_confirm_remaining_sec(now_ms);
  size_t log_bytes = flight_log_ ? flight_log_->total_bytes() : 0;

  char buf[384];
  std::snprintf(buf, sizeof(buf),
                "fw=%s product=%s version=%s serial=%s mode=%s sec=%s prov=%d ports=%zu mesh=%zu pending_confirm=%u log_bytes=%zu",
                WLC_FW_GIT,
                WLC_PRODUCT_NAME,
                WLC_FW_VERSION,
                device_serial_hex().c_str(),
                ls.deployment_mode,
                ls.security_tier,
                // prov=1: provisioned. A flasher reads it before a full install, which erases
                // NVS and with it the board's keys, host key and settings.
                ls.provisioned ? 1 : 0,
                ports,
                mesh_peers,
                static_cast<unsigned int>(pending_sec),
                log_bytes);
  return std::string(buf);
}

std::string ControlRpc::format_identity_probe() const {
  const auto& c = cfg_->active();
  std::string out;
  out += "hostname:" + c.hostname + "\n";
  out += "boot-id:" + default_boot_id_hex() + "\n";
  out += "model:" + std::string(WLC_MODEL_NAME) + "\n";
  out += "serial:" + device_serial_hex() + "\n";
  out += "firmware:" + std::string(WLC_FW_VERSION) + "\n";
  return out;
}

std::string ControlRpc::format_release_info() const {
  std::string out;
  out += "WC_PRODUCT=\"" + std::string(WLC_PRODUCT_NAME) + "\"\n";
  out += "WC_VERSION=\"" + std::string(WLC_FW_VERSION) + "\"\n";
  out += "WC_COMMIT=\"" + std::string(WLC_FW_GIT) + "\"\n";
  return out;
}

std::string ControlRpc::handle_json(const std::string& json_payload, const RpcContext& ctx) {
  JsonValue req;
  if (!JsonValue::parse(json_payload, req, 32768) || !req.is_object()) {
    return error_resp("invalid_json").dump();
  }
  std::string cmd = req.get_string("cmd");
  if (cmd.empty()) {
    return error_resp("missing_cmd").dump();
  }

  const auto& c = cfg_->active();
  bool unprovisioned = !cfg_->is_provisioned();

  if (cmd == "info") {
    // Unauthenticated remote callers may only query info if provisioned? Wait:
    // On physical USB, info is always allowed (WLCINFO? / WLC_CTL info); on SSH/BLE/Web, caller is already authenticated.
    if (ctx.transport != RpcTransport::PhysicalUsb && !ctx.authenticated) {
      return error_resp("unauthorized").dump();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("product", JsonValue::make_string(WLC_PRODUCT_NAME));
    resp.set("model", JsonValue::make_string(WLC_MODEL_NAME));
    resp.set("version", JsonValue::make_string(WLC_FW_VERSION));
    resp.set("fw", JsonValue::make_string(WLC_FW_GIT));
    resp.set("serial", JsonValue::make_string(device_serial_hex()));
    resp.set("provisioned", JsonValue::make_bool(c.provisioned));
    resp.set("hostname", JsonValue::make_string(c.hostname));
    resp.set("deployment_mode", JsonValue::make_string(c.deployment_mode));
    resp.set("usb_role", JsonValue::make_string(c.usb_role));
    resp.set("security_tier", JsonValue::make_string(c.security_tier));
    resp.set("default_port", JsonValue::make_string(c.default_port));
    resp.set("pending_confirm_sec", JsonValue::make_int(cfg_->pending_confirm_remaining_sec(ctx.now_ms)));
    resp.set("reboot_required", JsonValue::make_bool(cfg_->reboot_required_pending()));
    resp.set("usb_pipe_limit_reached", JsonValue::make_bool(usb_pipe_limit_reached_));
    resp.set("log_bytes", JsonValue::make_int(flight_log_ ? static_cast<int64_t>(flight_log_->total_bytes()) : 0));
    resp.set("ports_online", JsonValue::make_int(mux_ ? static_cast<int64_t>(mux_->online_port_count()) : 0));
    resp.set("mesh_peers", JsonValue::make_int(effects_.get_mesh_peer_count ? static_cast<int64_t>(effects_.get_mesh_peer_count()) : 0));
    resp.set("status_line", JsonValue::make_string(format_status_line(ctx.now_ms)));
    resp.set("screen", JsonValue::make_bool(effects_.has_screen));
    {
      Ed25519Keypair hk = cfg_->host_keypair();
      if (hk.valid) {
        resp.set("host_ssh_pubkey", JsonValue::make_string(format_openssh_ed25519_pubkey(hk.pk.data(), c.hostname)));
        resp.set("host_ssh_fingerprint", JsonValue::make_string(format_ssh_sha256_fingerprint(hk.pk.data())));
      }
      hk.clear();
    }
    if (effects_.get_network_summary) {
      resp.set("network", JsonValue::make_string(effects_.get_network_summary()));
    }
    if (effects_.get_web_certificate) {  // to compare with the browser's warning
      const std::string sha = effects_.get_web_certificate();
      if (!sha.empty()) resp.set("web_certificate_sha256", JsonValue::make_string(sha));
    }
    resp.set("config", c.to_json(true));
    return resp.dump();
  }

  if (cmd == "provision") {
    // STRICT RULE: ONLY allowed on physical USB when unprovisioned OR within 60s of physical BOOT button press,
    // OR over an already-authenticated admin session!
    if (!can_admin(ctx, unprovisioned, true)) {
      return error_resp("provision_denied_need_boot_or_admin").dump();
    }
    const JsonValue* cfg_obj = req.get("config");
    if (!cfg_obj) cfg_obj = &req;  // allow flat or nested {"cmd":"provision","config":{...}}
    if (!unprovisioned && !ctx.authenticated && changes_screen_lock(*cfg_obj)) {
      return error_resp("screen_lock_needs_sign_in").dump();
    }
    std::string err;
    if (!cfg_->provision(*cfg_obj, err)) {
      return error_resp(err).dump();
    }
    if (effects_.on_config_applied) effects_.on_config_applied();

    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("provisioned", JsonValue::make_bool(true));
    resp.set("reboot_required", JsonValue::make_bool(cfg_->reboot_required_pending()));
    // The provisioner pins these three in the pairing QR and .wlc-console.json bundle
    // (zero-TOFU), so `serial`, `ssh_fingerprint` and `ssh_host_key` are required by
    // web-installer/scripts/wlc-s3-provision.mjs. `host_ssh_fingerprint` is kept for
    // existing readers.
    Ed25519Keypair hk = cfg_->host_keypair();
    const std::string fp = format_ssh_sha256_fingerprint(hk.pk.data());
    resp.set("serial", JsonValue::make_string(device_serial_hex()));
    resp.set("ssh_fingerprint", JsonValue::make_string(fp));
    resp.set("ssh_host_key", JsonValue::make_string(format_openssh_ed25519_pubkey(hk.pk.data())));
    resp.set("host_ssh_fingerprint", JsonValue::make_string(fp));
    hk.clear();
    return resp.dump();
  }

  if (cmd == "stage_config") {
    if (!can_admin(ctx, false, true)) {
      return error_resp("admin_required").dump();
    }
    const JsonValue* cfg_obj = req.get("config");
    if (!cfg_obj || !cfg_obj->is_object()) {
      return error_resp("missing_config_object").dump();
    }
    if (!unprovisioned && !ctx.authenticated && changes_screen_lock(*cfg_obj)) {
      return error_resp("screen_lock_needs_sign_in").dump();
    }
    std::string token, err;
    bool needs_reboot = false;
    if (!cfg_->stage_config(*cfg_obj, ctx.now_ms, token, needs_reboot, err)) {
      return error_resp(err).dump();
    }
    if (!needs_reboot && effects_.on_config_applied) {
      effects_.on_config_applied();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("confirm_token", JsonValue::make_string(token));
    resp.set("confirm_timeout_sec", JsonValue::make_int(ConfigStore::kConfirmWindowMs / 1000ULL));
    resp.set("reboot_required", JsonValue::make_bool(needs_reboot));
    return resp.dump();
  }

  if (cmd == "confirm_config") {
    if (!can_admin(ctx, false, true)) {
      return error_resp("admin_required").dump();
    }
    std::string token = req.get_string("token");
    if (token.empty()) token = req.get_string("confirm_token");
    std::string err;
    if (!cfg_->confirm_config(token, err)) {
      return error_resp(err).dump();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("committed", JsonValue::make_bool(true));
    return resp.dump();
  }

  if (cmd == "rollback_config") {
    if (!can_admin(ctx, false, true)) {
      return error_resp("admin_required").dump();
    }
    bool needs_reboot = false;
    cfg_->rollback_config(needs_reboot);
    if (!needs_reboot && effects_.on_config_applied) {
      effects_.on_config_applied();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("rolled_back", JsonValue::make_bool(true));
    resp.set("reboot_required", JsonValue::make_bool(needs_reboot));
    return resp.dump();
  }

  if (cmd == "ports") {
    if (!can_operator(ctx) && ctx.transport != RpcTransport::PhysicalUsb) {
      return error_resp("unauthorized").dump();
    }
    JsonValue arr = JsonValue::make_array();
    if (mux_) {
      for (const auto& p : mux_->list_ports()) {
        JsonValue pj = JsonValue::make_object();
        pj.set("path", JsonValue::make_string(p.path));
        pj.set("kind", JsonValue::make_string(p.kind));
        pj.set("description", JsonValue::make_string(p.description));
        pj.set("baud", JsonValue::make_int(p.baud));
        pj.set("data_bits", JsonValue::make_int(p.data_bits));
        pj.set("parity", JsonValue::make_string(std::string(1, p.parity)));
        pj.set("stop_bits", JsonValue::make_int(p.stop_bits));
        pj.set("hw_flow", JsonValue::make_bool(p.hw_flow));
        pj.set("autobaud", JsonValue::make_bool(p.autobaud));
        pj.set("paste_guard_ms", JsonValue::make_int(p.paste_guard_ms));
        pj.set("online", JsonValue::make_bool(p.online));
        pj.set("suggested_baud", JsonValue::make_int(p.suggested_baud));
        pj.set("rx_bytes", JsonValue::make_int(static_cast<int64_t>(p.rx_bytes)));
        pj.set("tx_bytes", JsonValue::make_int(static_cast<int64_t>(p.tx_bytes)));
        pj.set("rx_dropped_bytes", JsonValue::make_int(static_cast<int64_t>(p.rx_dropped_bytes)));
        pj.set("break_count", JsonValue::make_int(p.break_count));
        arr.push(std::move(pj));
      }
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("ports", std::move(arr));
    return resp.dump();
  }

  if (cmd == "port_set") {
    if (!can_operator(ctx)) {
      return error_resp("unauthorized").dump();
    }
    std::string path = req.get_string("port", c.default_port);
    SerialPortInfo cur;
    if (!mux_ || !mux_->get_port_info(path, cur)) {
      return error_resp("unknown_port").dump();
    }
    uint32_t baud = static_cast<uint32_t>(req.get_int("baud", cur.baud));
    uint8_t db = static_cast<uint8_t>(req.get_int("data_bits", cur.data_bits));
    std::string par_s = req.get_string("parity", std::string(1, cur.parity));
    char par = par_s.empty() ? cur.parity : par_s[0];
    uint8_t sb = static_cast<uint8_t>(req.get_int("stop_bits", cur.stop_bits));
    bool hf = req.get_bool("hw_flow", cur.hw_flow);
    bool ab = req.get_bool("autobaud", cur.autobaud);
    uint16_t pg = static_cast<uint16_t>(std::max<int64_t>(0, std::min<int64_t>(500, req.get_int("paste_guard_ms", cur.paste_guard_ms))));

    if (!mux_->set_port_params(path, baud, db, par, sb, hf, ab, pg)) {
      return error_resp("port_set_failed").dump();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("port", JsonValue::make_string(path));
    resp.set("baud", JsonValue::make_int(baud));
    return resp.dump();
  }

  if (cmd == "send_break") {
    if (!can_operator(ctx)) {
      return error_resp("unauthorized").dump();
    }
    std::string path = req.get_string("port", c.default_port);
    int64_t ms = req.get_int("duration_ms", 250);
    if (ms < 50) ms = 50;
    if (ms > 3000) ms = 3000;
    if (!mux_ || !mux_->send_break(path, static_cast<uint32_t>(ms))) {
      return error_resp("send_break_failed").dump();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("port", JsonValue::make_string(path));
    resp.set("duration_ms", JsonValue::make_int(ms));
    return resp.dump();
  }

  if (cmd == "flight_log") {
    // BOOT and a cable still read it, as documented; a helper does not.
    const bool at_the_board = ctx.transport == RpcTransport::PhysicalUsb && ctx.boot_window_active;
    if (!at_the_board && !can_admin(ctx, false, false)) {
      return error_resp("admin_required").dump();
    }
    size_t max_bytes = static_cast<size_t>(std::max<int64_t>(128, std::min<int64_t>(16384, req.get_int("max_bytes", 4096))));
    std::string port_filter = req.get_string("port");
    if (flight_log_) flight_log_->flush();
    std::string tail = flight_log_ ? flight_log_->read_tail(max_bytes, port_filter) : "";
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("total_bytes", JsonValue::make_int(flight_log_ ? static_cast<int64_t>(flight_log_->total_bytes()) : 0));
    resp.set("log", JsonValue::make_string(tail));
    return resp.dump();
  }

  if (cmd == "flight_log_clear") {
    if (!can_admin(ctx, false, true)) {
      return error_resp("admin_required").dump();
    }
    bool ok = flight_log_ ? flight_log_->shred_and_clear() : true;
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(ok));
    resp.set("shredded", JsonValue::make_bool(ok));
    return resp.dump();
  }

  if (cmd == "identify") {
    if (!can_operator(ctx) && ctx.transport != RpcTransport::PhysicalUsb) {
      return error_resp("unauthorized").dump();
    }
    int64_t dur = req.get_int("duration_ms", 10000);
    if (dur < 500) dur = 500;
    if (dur > 60000) dur = 60000;
    if (effects_.on_identify) effects_.on_identify(static_cast<uint32_t>(dur));
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("duration_ms", JsonValue::make_int(dur));
    return resp.dump();
  }

  if (cmd == "hid_type") {
    if (!can_admin(ctx, false, false)) {
      return error_resp("admin_required").dump();
    }
    std::string text = req.get_string("text");
    if (text.empty() || text.size() > 1024) {
      return error_resp("invalid_hid_text").dump();
    }
    bool enter = req.get_bool("enter", false);
    if (!effects_.on_hid_type) {
      return error_resp("hid_not_available_in_current_usb_role").dump();
    }
    if (!effects_.on_hid_type(text, enter)) {
      return error_resp("hid_type_failed").dump();
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("typed_bytes", JsonValue::make_int(static_cast<int64_t>(text.size())));
    return resp.dump();
  }

  return error_resp("unknown_cmd", cmd).dump();
}

}  // namespace wlc
