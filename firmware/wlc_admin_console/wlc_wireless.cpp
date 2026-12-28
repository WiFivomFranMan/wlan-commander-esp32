/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_wireless.h"
#include "wlc_ble_frag.h"
#include "wlc_usb_s3.h"

#if !WLC_TARGET_HOST

#include <Arduino.h>
#include <ESPmDNS.h>
#include <NimBLEDevice.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_eap_client.h>
#include <esp_mac.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <new>
#include <vector>

namespace wlc {

namespace {

// =========================================================================
// Offline Smart-Hands Web Rescue Terminal HTML (Zero Internet / Zero CDN)
// =========================================================================
const char kRescueHtml[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>WLAN Commander Go-Bag Rescue Terminal</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#0d1117;color:#e6edf3;font-family:ui-monospace,SFMono-Regular,Menlo,monospace}
header{display:flex;justify-content:space-between;align-items:center;padding:10px 14px;background:#161b22;border-bottom:1px solid #30363d}
.badge{background:#1f6feb;color:#fff;padding:2px 8px;border-radius:10px;font-size:12px}
main{max-width:1040px;margin:0 auto;padding:14px}
.card{background:#161b22;border:1px solid #30363d;border-radius:8px;padding:14px;margin-bottom:12px}
input,select,button{background:#0d1117;color:#e6edf3;border:1px solid #30363d;border-radius:6px;padding:8px 10px;font-family:inherit;font-size:13px}
button{background:#238636;border-color:#2ea043;cursor:pointer;font-weight:600}
button.warn{background:#9e6a03;border-color:#d29922}
button.danger{background:#da3633;border-color:#f85149}
#term{height:380px;overflow-y:auto;background:#010409;border:1px solid #30363d;border-radius:6px;padding:10px;white-space:pre-wrap;font-size:12px;line-height:1.4}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-top:8px}
.hidden{display:none}
</style>
</head>
<body>
<header>
  <div><strong>WLAN Commander</strong> &middot; Go-Bag Rescue Console</div>
  <div id="statusBadge" class="badge">Locked</div>
</header>
<main>
  <div id="loginCard" class="card">
    <h3>Smart-Hands / Admin Rescue Login</h3>
    <div class="row">
      <select id="userSel"><option value="admin">admin</option><option value="smarthands">smarthands</option></select>
      <input id="pwIn" type="password" placeholder="Password / PIN" autocomplete="current-password">
      <button onclick="doLogin()">Unlock Console</button>
    </div>
    <p id="loginErr" style="color:#f85149"></p>
  </div>
  <div id="appCard" class="hidden">
    <div class="card">
      <div class="row">
        <label>Port:</label><select id="portSel" onchange="switchPort()"></select>
        <label>Baud:</label>
        <select id="baudSel">
          <option>9600</option><option>19200</option><option>38400</option><option>57600</option>
          <option selected>115200</option><option>230400</option><option>460800</option><option>921600</option>
        </select>
        <button onclick="applyBaud()">Set Baud</button>
        <button class="warn" onclick="sendBreak()">Send 250ms BREAK</button>
        <button onclick="loadLog()">Flight Log</button>
        <button onclick="identifyLed()">Identify LED</button>
        <button class="danger" onclick="doLogout()">Logout</button>
      </div>
      <div id="statLine" style="font-size:11px;color:#8b949e;margin-top:8px"></div>
    </div>
    <div id="term"></div>
    <div class="row">
      <input id="txIn" style="flex:1" placeholder="Type serial command and press Enter..." onkeydown="if(event.key==='Enter')sendTx()">
      <button onclick="sendTx()">Send CR/LF</button>
      <button onclick="sendRaw('\x03')">Ctrl-C</button>
    </div>
  </div>
</main>
<script>
let csrf='', activePort='/dev/ttyS1', pollTimer=null;
async function api(path, method='GET', body=null){
  const opts={method, credentials:'same-origin', headers:{}};
  if(csrf) opts.headers['X-WLC-CSRF']=csrf;
  if(body!==null){ opts.headers['Content-Type']='application/json'; opts.body=JSON.stringify(body); }
  const r=await fetch(path, opts);
  return await r.json();
}
async function doLogin(){
  document.getElementById('loginErr').textContent='';
  const res=await api('/api/login','POST',{username:document.getElementById('userSel').value,password:document.getElementById('pwIn').value});
  if(!res.ok){ document.getElementById('loginErr').textContent=res.error||'Auth failed'; return; }
  csrf=res.csrf;
  document.getElementById('pwIn').value='';
  document.getElementById('loginCard').classList.add('hidden');
  document.getElementById('appCard').classList.remove('hidden');
  document.getElementById('statusBadge').textContent=res.role;
  pollLoop();
}
async function doLogout(){
  await api('/api/logout','POST',{});
  csrf=''; clearTimeout(pollTimer);
  document.getElementById('appCard').classList.add('hidden');
  document.getElementById('loginCard').classList.remove('hidden');
  document.getElementById('statusBadge').textContent='Locked';
}
function appendTerm(txt){
  if(!txt) return;
  const el=document.getElementById('term');
  el.textContent+=txt;
  if(el.textContent.length>32768) el.textContent=el.textContent.slice(-24576);
  el.scrollTop=el.scrollHeight;
}
async function pollLoop(){
  try{
    const d=await api('/api/poll?port='+encodeURIComponent(activePort));
    if(d.ok){
      document.getElementById('statLine').textContent=d.status_line||'';
      const sel=document.getElementById('portSel');
      if(d.ports && sel.options.length!==d.ports.length){
        sel.innerHTML='';
        d.ports.forEach(p=>{const o=document.createElement('option');o.value=p.path;o.textContent=p.path+' ('+p.baud+')';sel.appendChild(o);});
        if(d.active_port) activePort=d.active_port;
        sel.value=activePort;
      }
      if(d.rx) appendTerm(d.rx);
    }
  }catch(e){}
  pollTimer=setTimeout(pollLoop, 300);
}
function switchPort(){ activePort=document.getElementById('portSel').value; }
async function sendTx(){
  const inp=document.getElementById('txIn');
  const txt=inp.value+'\r\n'; inp.value='';
  await api('/api/tx','POST',{port:activePort,data:txt});
}
async function sendRaw(s){ await api('/api/tx','POST',{port:activePort,data:s}); }
async function applyBaud(){
  await api('/api/port','POST',{port:activePort,baud:parseInt(document.getElementById('baudSel').value,10)});
}
async function sendBreak(){
  await api('/api/break','POST',{port:activePort,duration_ms:250});
  appendTerm('\n[Sent 250ms BREAK]\n');
}
async function loadLog(){
  const r=await api('/api/ctl','POST',{cmd:'flight_log',max_bytes:4096});
  if(r.ok) appendTerm('\n--- Flight Log ---\n'+(r.log||'')+'\n------------------\n');
}
async function identifyLed(){ await api('/api/ctl','POST',{cmd:'identify',duration_ms:10000}); }
</script>
</body>
</html>
)HTML";

// =========================================================================
// Shared Wireless & BLE State
// =========================================================================

struct WirelessState {
  ConfigStore* cfg = nullptr;
  SerialMux* mux = nullptr;
  FlightRecorder* flight_log = nullptr;
  ControlRpc* rpc = nullptr;
  LoginRateLimiter* rate_limiter = nullptr;

  // BLE state
  NimBLEServer* ble_srv = nullptr;
  NimBLECharacteristic* ch_console = nullptr;
  NimBLECharacteristic* ch_status = nullptr;
  NimBLECharacteristic* ch_ctl = nullptr;
  uint16_t ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
  bool ble_connected = false;
  // Guards ble_auth: it is driven by the BLE worker task, reset from the NimBLE host
  // task on connect/disconnect, and encrypts console output from loop(). Recursive
  // because an RPC handled on the worker can reach code that encrypts again.
  std::recursive_mutex ble_auth_mu;
  BleAuthSession ble_auth;
  QueueHandle_t ble_work_q = nullptr;
  // Inbound WLC-BLE-FRAG-v1 reassembly, one per characteristic. Fed and reset only on the
  // NimBLE host task (onWrite, onConnect, onDisconnect), so they need no lock. The bounds
  // match the JSON parse limits in process_ble_ctl / process_ble_console.
  BleReassembler ble_ctl_rx{4096, 10000};
  BleReassembler ble_console_rx{2048, 10000};
  std::atomic<uint8_t> ble_tx_msg_id{0};
  std::string ble_active_port = "/dev/ttyS1";
  std::mutex ble_rx_mu;
  std::string ble_rx_buf;

  // Web Rescue state
  WebServer* web = nullptr;
  struct WebSession {
    std::string sid;
    std::string csrf;
    std::string role;
    uint64_t expires_ms = 0;
  };
  std::vector<WebSession> web_sessions;
  std::mutex web_rx_mu;
  std::map<std::string, std::string> web_rx_by_port;

  // ESP-NOW Encrypted Mesh state
  bool mesh_active = false;
  uint8_t mesh_key[32]{};
  uint32_t mesh_tx_seq = 1;
  struct MeshPeer;
  std::mutex mesh_mu;
  std::map<std::string, MeshPeer*> mesh_peers;  // key: node hex e.g. "a1b2c3d4e5f6"
};

WirelessState g_wl;

// =========================================================================
// ESP-NOW Encrypted Mesh Protocol
// =========================================================================
constexpr uint8_t MESH_MAGIC[2] = {'W', 'M'};
constexpr uint8_t MESH_TYPE_BEACON = 1;
constexpr uint8_t MESH_TYPE_DATA = 2;
constexpr uint8_t MESH_TYPE_BREAK = 3;

#pragma pack(push, 1)
struct MeshPacketHdr {
  uint8_t magic[2];
  uint8_t type;
  uint8_t src_mac[6];
  uint32_t seq;
  char port_short[16];  // e.g. "ttyS1"
  uint16_t payload_len;
};
#pragma pack(pop)

class MeshPortBackend : public WlcSerialPortBackend {
 public:
  MeshPortBackend(const uint8_t peer_mac[6], const std::string& remote_port_short)
      : remote_port_(remote_port_short) {
    std::memcpy(peer_mac_, peer_mac, 6);
  }
  bool set_params(uint32_t, uint8_t, char, uint8_t, bool) override { return true; }
  size_t write_bytes(const uint8_t* data, size_t len) override;
  bool send_break(uint32_t duration_ms) override;
  size_t poll_rx(uint8_t*, size_t, uint32_t* ferr) override {
    if (ferr) *ferr = 0;
    return 0;
  }
  bool is_online() const override { return true; }

 private:
  uint8_t peer_mac_[6];
  std::string remote_port_;
};

struct WirelessState::MeshPeer {
  uint8_t mac[6]{};
  std::string node_hex;
  uint64_t last_seen_ms = 0;
  uint32_t last_rx_seq = 0;
  bool seq_seen = false;
  std::map<std::string, MeshPortBackend*> ports;  // remote_port_short -> backend
};

bool mesh_send_encrypted(const uint8_t* dst_mac, uint8_t type, const std::string& port_short,
                         const uint8_t* payload, size_t len) {
  if (!g_wl.mesh_active || len > 180) return false;
  MeshPacketHdr hdr{};
  hdr.magic[0] = MESH_MAGIC[0];
  hdr.magic[1] = MESH_MAGIC[1];
  hdr.type = type;
  esp_read_mac(hdr.src_mac, ESP_MAC_WIFI_STA);
  hdr.seq = ++g_wl.mesh_tx_seq;
  std::strncpy(hdr.port_short, port_short.c_str(), sizeof(hdr.port_short) - 1);
  hdr.payload_len = static_cast<uint16_t>(len);

  uint8_t nonce[12]{};
  std::memcpy(nonce, hdr.src_mac, 6);
  nonce[6] = type;
  nonce[7] = 0x57;
  nonce[8] = static_cast<uint8_t>((hdr.seq >> 24) & 0xFF);
  nonce[9] = static_cast<uint8_t>((hdr.seq >> 16) & 0xFF);
  nonce[10] = static_cast<uint8_t>((hdr.seq >> 8) & 0xFF);
  nonce[11] = static_cast<uint8_t>(hdr.seq & 0xFF);

  std::vector<uint8_t> ct;
  if (!aead_chacha20poly1305_encrypt(g_wl.mesh_key, nonce,
                                    reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr),
                                    payload, len, ct)) {
    return false;
  }
  std::vector<uint8_t> frame(sizeof(hdr) + ct.size());
  std::memcpy(frame.data(), &hdr, sizeof(hdr));
  std::memcpy(frame.data() + sizeof(hdr), ct.data(), ct.size());
  if (frame.size() > 250) return false;
  return esp_now_send(dst_mac, frame.data(), frame.size()) == ESP_OK;
}

size_t MeshPortBackend::write_bytes(const uint8_t* data, size_t len) {
  size_t off = 0;
  while (off < len) {
    size_t chunk = std::min<size_t>(len - off, 160);
    if (!mesh_send_encrypted(peer_mac_, MESH_TYPE_DATA, remote_port_, data + off, chunk)) break;
    off += chunk;
  }
  return off;
}

bool MeshPortBackend::send_break(uint32_t duration_ms) {
  uint8_t b[4] = {
    static_cast<uint8_t>((duration_ms >> 24) & 0xFF),
    static_cast<uint8_t>((duration_ms >> 16) & 0xFF),
    static_cast<uint8_t>((duration_ms >> 8) & 0xFF),
    static_cast<uint8_t>(duration_ms & 0xFF),
  };
  return mesh_send_encrypted(peer_mac_, MESH_TYPE_BREAK, remote_port_, b, 4);
}

void on_esp_now_recv(const esp_now_recv_info_t* info, const uint8_t* data, int data_len) {
  if (!g_wl.mesh_active || !info || !data || data_len < static_cast<int>(sizeof(MeshPacketHdr) + 16)) {
    return;
  }
  MeshPacketHdr hdr{};
  std::memcpy(&hdr, data, sizeof(hdr));
  if (hdr.magic[0] != MESH_MAGIC[0] || hdr.magic[1] != MESH_MAGIC[1]) return;
  if (static_cast<size_t>(data_len) != sizeof(hdr) + hdr.payload_len + 16) return;

  uint8_t nonce[12]{};
  std::memcpy(nonce, hdr.src_mac, 6);
  nonce[6] = hdr.type;
  nonce[7] = 0x57;
  nonce[8] = static_cast<uint8_t>((hdr.seq >> 24) & 0xFF);
  nonce[9] = static_cast<uint8_t>((hdr.seq >> 16) & 0xFF);
  nonce[10] = static_cast<uint8_t>((hdr.seq >> 8) & 0xFF);
  nonce[11] = static_cast<uint8_t>(hdr.seq & 0xFF);

  std::vector<uint8_t> pt;
  if (!aead_chacha20poly1305_decrypt(g_wl.mesh_key, nonce,
                                    reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr),
                                    data + sizeof(hdr), data_len - sizeof(hdr), pt)) {
    return;  // Forged or wrong mesh_key!
  }

  std::string node_hex = hex_encode(hdr.src_mac, 6);
  uint64_t now_ms = monotonic_ms();

  if (hdr.type == MESH_TYPE_BEACON) {
    if (!esp_now_is_peer_exist(hdr.src_mac)) {
      esp_now_peer_info_t pi{};
      std::memcpy(pi.peer_addr, hdr.src_mac, 6);
      pi.channel = g_wl.cfg ? g_wl.cfg->active().mesh_channel : 6;
      pi.encrypt = false;  // Frame authenticated & encrypted with ChaCha20-Poly1305
      esp_now_add_peer(&pi);
    }

    std::string csv(reinterpret_cast<const char*>(pt.data()), pt.size());
    std::lock_guard<std::mutex> lk(g_wl.mesh_mu);
    auto*& peer = g_wl.mesh_peers[node_hex];
    if (!peer) {
      peer = new WirelessState::MeshPeer();
      std::memcpy(peer->mac, hdr.src_mac, 6);
      peer->node_hex = node_hex;
    }
    peer->last_seen_ms = now_ms;

    // Parse comma-separated local port names (e.g. "ttyS1,ttyUSB0")
    size_t pos = 0;
    while (pos < csv.size()) {
      size_t comma = csv.find(',', pos);
      std::string short_name = (comma == std::string::npos) ? csv.substr(pos) : csv.substr(pos, comma - pos);
      if (!short_name.empty() && short_name.size() <= 15 && peer->ports.find(short_name) == peer->ports.end()) {
        auto* be = new MeshPortBackend(hdr.src_mac, short_name);
        peer->ports[short_name] = be;
        if (g_wl.mux) {
          SerialPortInfo spi;
          spi.path = "/dev/mesh/" + node_hex + "/" + short_name;
          spi.kind = "mesh";
          spi.description = "ESP-NOW Mesh " + node_hex;
          spi.online = true;
          g_wl.mux->register_port(spi, be);
        }
      }
      if (comma == std::string::npos) break;
      pos = comma + 1;
    }
    return;
  }

  std::string port_short(hdr.port_short, strnlen(hdr.port_short, sizeof(hdr.port_short)));
  {
    std::lock_guard<std::mutex> lk(g_wl.mesh_mu);
    auto it = g_wl.mesh_peers.find(node_hex);
    if (it != g_wl.mesh_peers.end()) {
      if (it->second->seq_seen && hdr.seq <= it->second->last_rx_seq) return;
      it->second->last_rx_seq = hdr.seq;
      it->second->seq_seen = true;
      it->second->last_seen_ms = now_ms;
    }
  }

  if (hdr.type == MESH_TYPE_DATA && g_wl.mux) {
    // Route either to remote /dev/mesh/... (if gateway receiving remote RX) or local port (if node receiving TX!)
    std::string mesh_path = "/dev/mesh/" + node_hex + "/" + port_short;
    if (g_wl.mux->has_port(mesh_path)) {
      g_wl.mux->ingest_rx(mesh_path, pt.data(), pt.size());
    } else {
      std::string local_path = "/dev/" + port_short;
      if (g_wl.mux->has_port(local_path)) {
        g_wl.mux->write_to_port(local_path, pt.data(), pt.size());
      }
    }
  } else if (hdr.type == MESH_TYPE_BREAK && g_wl.mux && pt.size() == 4) {
    uint32_t ms = (static_cast<uint32_t>(pt[0]) << 24) |
                  (static_cast<uint32_t>(pt[1]) << 16) |
                  (static_cast<uint32_t>(pt[2]) << 8) |
                  static_cast<uint32_t>(pt[3]);
    std::string local_path = "/dev/" + port_short;
    if (g_wl.mux->has_port(local_path)) {
      g_wl.mux->send_break(local_path, ms);
    }
  }
}

// =========================================================================
// BLE 5.0 NimBLE Server Callbacks
// =========================================================================

// Largest message the board sends on one characteristic. `info` is about 2 KB of JSON,
// which an encrypted envelope grows by a third.
constexpr size_t kBleMaxTxMessageBytes = 16384;
// A notification that finds NimBLE out of buffers is retried; fragments of a long reply
// go out faster than the link drains them. 10 ms x 100 bounds one PDU at a second.
constexpr int kBleNotifyRetries = 100;
constexpr uint32_t kBleNotifyRetryMs = 10;

bool ble_notify_pdu(NimBLECharacteristic* ch, const std::string& pdu) {
  for (int attempt = 0; attempt < kBleNotifyRetries; ++attempt) {
    const uint16_t handle = g_wl.ble_conn_handle;
    if (!g_wl.ble_connected || handle == BLE_HS_CONN_HANDLE_NONE) return false;
    if (ch->notify(reinterpret_cast<const uint8_t*>(pdu.data()), pdu.size(), handle)) return true;
    vTaskDelay(pdMS_TO_TICKS(kBleNotifyRetryMs));
  }
  return false;
}

// Sends one message as WLC-BLE-FRAG-v1 PDUs sized to the peer's ATT MTU. Blocks while
// NimBLE is out of buffers, so call it from the BLE worker or loop(), never the host task.
bool ble_send_message(NimBLECharacteristic* ch, const std::string& msg) {
  const uint16_t handle = g_wl.ble_conn_handle;
  if (!ch || !g_wl.ble_srv || !g_wl.ble_connected || handle == BLE_HS_CONN_HANDLE_NONE) return false;
  const uint16_t mtu = g_wl.ble_srv->getPeerMTU(handle);
  const std::vector<std::string> pdus =
      ble_fragment(msg, mtu, g_wl.ble_tx_msg_id.fetch_add(1), kBleMaxTxMessageBytes);
  if (pdus.empty()) return false;
  for (const std::string& pdu : pdus) {
    if (!ble_notify_pdu(ch, pdu)) return false;
  }
  return true;
}

void ble_notify_ctl_json(const JsonValue& j) {
  if (!g_wl.ch_ctl || !g_wl.ble_connected) return;
  ble_send_message(g_wl.ch_ctl, j.dump());
}

class WlcBleServerCbs : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
    {
      char msg[128];
      snprintf(msg, sizeof(msg), "ble: connect from %s, free heap internal %u largest %u\n",
               connInfo.getAddress().toString().c_str(),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      Serial.print(msg);
      usb_cdc_log(msg);
    }
    g_wl.ble_conn_handle = connInfo.getConnHandle();
    g_wl.ble_connected = true;
    g_wl.ble_ctl_rx.reset();
    g_wl.ble_console_rx.reset();
    {
      std::lock_guard<std::recursive_mutex> lk(g_wl.ble_auth_mu);
      g_wl.ble_auth.reset();
    }
    if (g_wl.cfg && g_wl.cfg->active().ble_long_range) {
      pServer->updatePhy(connInfo.getConnHandle(), BLE_GAP_LE_PHY_CODED_MASK, BLE_GAP_LE_PHY_CODED_MASK, 0);
    } else {
      pServer->updatePhy(connInfo.getConnHandle(), BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK, 0);
    }
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    {
      // reason is a NimBLE host code: 0x200 + HCI reason. 0x213 = the phone
      // closed it, 0x216 = this board closed it, 0x208 = link timeout,
      // 0x23E = connection failed to set up.
      char msg[128];
      snprintf(msg, sizeof(msg), "ble: disconnect reason 0x%03X, free heap internal %u\n", reason,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
      Serial.print(msg);
      usb_cdc_log(msg);
    }
    g_wl.ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    g_wl.ble_connected = false;
    g_wl.ble_ctl_rx.reset();
    g_wl.ble_console_rx.reset();
    {
      std::lock_guard<std::recursive_mutex> lk(g_wl.ble_auth_mu);
      g_wl.ble_auth.reset();
    }
    NimBLEDevice::startAdvertising();
  }
};

// Runs on the BLE worker task with ble_auth_mu held, never on the NimBLE host task.
void process_ble_ctl(const std::string& raw) {
    JsonValue req;
    if (!JsonValue::parse(raw, req, 4096) || !req.is_object()) {
      JsonValue err = JsonValue::make_object();
      err.set("ok", JsonValue::make_bool(false));
      err.set("error", JsonValue::make_string("invalid_json"));
      ble_notify_ctl_json(err);
      return;
    }

    // Encrypted session envelope once authenticated: {"seq":N,"ct":"<b64>"}
    if (req.get("ct") && !req.get("cmd")) {
      if (!g_wl.ble_auth.is_authenticated()) {
        JsonValue err = JsonValue::make_object();
        err.set("ok", JsonValue::make_bool(false));
        err.set("error", JsonValue::make_string("ble_not_authenticated"));
        ble_notify_ctl_json(err);
        return;
      }
      uint64_t seq = static_cast<uint64_t>(req.get_int("seq", 0));
      std::vector<uint8_t> ct;
      if (!base64_decode(req.get_string("ct"), ct)) return;
      std::string inner_json;
      if (!g_wl.ble_auth.decrypt_c2s(seq, ct, inner_json)) {
        JsonValue err = JsonValue::make_object();
        err.set("ok", JsonValue::make_bool(false));
        err.set("error", JsonValue::make_string("ble_decrypt_or_replay_failed"));
        ble_notify_ctl_json(err);
        return;
      }
      RpcContext rctx{RpcTransport::BleAuth, true, g_wl.ble_auth.role(), false, monotonic_ms()};
      std::string resp_pt = g_wl.rpc ? g_wl.rpc->handle_json(inner_json, rctx) : "{\"ok\":false}";
      uint64_t out_seq = 0;
      std::vector<uint8_t> out_ct;
      if (g_wl.ble_auth.encrypt_s2c(resp_pt, out_seq, out_ct)) {
        JsonValue env = JsonValue::make_object();
        env.set("seq", JsonValue::make_int(static_cast<int64_t>(out_seq)));
        env.set("ct", JsonValue::make_string(base64_encode(out_ct.data(), out_ct.size())));
        ble_notify_ctl_json(env);
      }
      return;
    }

    std::string cmd = req.get_string("cmd");
    if (cmd == "ble_auth_init") {
      std::vector<uint8_t> cli_pk, cli_nonce, srv_pk, srv_nonce, host_sig;
      if (!base64_decode(req.get_string("pk"), cli_pk) ||
          !base64_decode(req.get_string("nonce"), cli_nonce) ||
          !g_wl.cfg ||
          !g_wl.ble_auth.begin_handshake(cli_pk, cli_nonce, g_wl.cfg->host_keypair(),
                                         device_serial_hex(), srv_pk, srv_nonce, host_sig)) {
        JsonValue err = JsonValue::make_object();
        err.set("ok", JsonValue::make_bool(false));
        err.set("error", JsonValue::make_string("ble_auth_init_failed"));
        ble_notify_ctl_json(err);
        return;
      }
      JsonValue resp = JsonValue::make_object();
      resp.set("ok", JsonValue::make_bool(true));
      resp.set("cmd", JsonValue::make_string("ble_auth_challenge"));
      resp.set("srv_pk", JsonValue::make_string(base64_encode(srv_pk.data(), srv_pk.size())));
      resp.set("srv_nonce", JsonValue::make_string(base64_encode(srv_nonce.data(), srv_nonce.size())));
      resp.set("host_pk", JsonValue::make_string(base64_encode(g_wl.cfg->host_keypair().pk.data(), 32)));
      resp.set("host_sig", JsonValue::make_string(base64_encode(host_sig.data(), host_sig.size())));
      ble_notify_ctl_json(resp);
      return;
    }

    if (cmd == "ble_auth_verify") {
      uint64_t now_ms = monotonic_ms();
      if (g_wl.rate_limiter && g_wl.rate_limiter->is_locked_out("ble", now_ms)) {
        JsonValue err = JsonValue::make_object();
        err.set("ok", JsonValue::make_bool(false));
        err.set("error", JsonValue::make_string("rate_limited"));
        ble_notify_ctl_json(err);
        return;
      }
      std::string atype = req.get_string("auth_type");
      if (atype == "ed25519") {
        std::vector<uint8_t> cpk, csig;
        bool ok = base64_decode(req.get_string("pk"), cpk) &&
                  base64_decode(req.get_string("sig"), csig) &&
                  g_wl.cfg &&
                  g_wl.ble_auth.verify_client_ed25519(g_wl.cfg->parsed_authorized_keys(), cpk, csig);
        if (!ok) {
          if (g_wl.rate_limiter) g_wl.rate_limiter->record_failure("ble", now_ms);
          JsonValue err = JsonValue::make_object();
          err.set("ok", JsonValue::make_bool(false));
          err.set("error", JsonValue::make_string("ble_ed25519_auth_failed"));
          ble_notify_ctl_json(err);
          return;
        }
        if (g_wl.rate_limiter) g_wl.rate_limiter->record_success("ble");
        JsonValue resp = JsonValue::make_object();
        resp.set("ok", JsonValue::make_bool(true));
        resp.set("authenticated", JsonValue::make_bool(true));
        resp.set("role", JsonValue::make_string("admin"));
        ble_notify_ctl_json(resp);
        return;
      }
      if (atype == "password") {
        std::vector<uint8_t> ct;
        std::string pt;
        JsonValue creds;
        std::string resolved_role;
        bool ok = base64_decode(req.get_string("ct"), ct) &&
                  g_wl.ble_auth.decrypt_handshake_envelope(static_cast<uint64_t>(req.get_int("seq", 0)), ct, pt) &&
                  JsonValue::parse(pt, creds, 512) &&
                  g_wl.cfg &&
                  g_wl.cfg->verify_password_for_user(creds.get_string("username"), creds.get_string("password"), resolved_role);
        secure_zero(&pt[0], pt.size());
        if (!ok) {
          if (g_wl.rate_limiter) g_wl.rate_limiter->record_failure("ble", now_ms);
          JsonValue err = JsonValue::make_object();
          err.set("ok", JsonValue::make_bool(false));
          err.set("error", JsonValue::make_string("ble_password_auth_failed"));
          ble_notify_ctl_json(err);
          return;
        }
        if (g_wl.rate_limiter) g_wl.rate_limiter->record_success("ble");
        g_wl.ble_auth.mark_authenticated(resolved_role);
        JsonValue resp = JsonValue::make_object();
        resp.set("ok", JsonValue::make_bool(true));
        resp.set("authenticated", JsonValue::make_bool(true));
        resp.set("role", JsonValue::make_string(resolved_role));
        ble_notify_ctl_json(resp);
        return;
      }
    }

    JsonValue err = JsonValue::make_object();
    err.set("ok", JsonValue::make_bool(false));
    err.set("error", JsonValue::make_string("auth_required"));
    ble_notify_ctl_json(err);
}

// Runs on the BLE worker task with ble_auth_mu held, never on the NimBLE host task.
void process_ble_console(const std::string& raw) {
    if (!g_wl.ble_auth.is_authenticated() || !g_wl.mux) return;
    JsonValue env;
    if (!JsonValue::parse(raw, env, 2048)) return;
    std::vector<uint8_t> ct;
    if (!base64_decode(env.get_string("ct"), ct)) return;
    std::string pt;
    if (!g_wl.ble_auth.decrypt_c2s(static_cast<uint64_t>(env.get_int("seq", 0)), ct, pt)) return;
    std::string port = env.get_string("port", g_wl.ble_active_port);
    if (!port.empty()) g_wl.ble_active_port = port;
    g_wl.mux->write_to_port(g_wl.ble_active_port, reinterpret_cast<const uint8_t*>(pt.data()), pt.size());
}

// BLE writes are handled on a worker task, not in NimBLE's write callback. The callback
// runs on the NimBLE host task, whose stack is fixed at 5120 bytes by the precompiled
// Arduino-ESP32 libraries (CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE). libsodium's Ed25519
// verify needs more than that: a ble_auth_verify carrying any well-formed signature
// overflowed it and rebooted the board, which let an unauthenticated client in BLE range
// reset the device at will (found on hardware 2026-12-18). Console writes share the queue
// so every use of ble_auth stays ordered on one task.
enum class BleWorkKind : uint8_t { Ctl, Console, CtlFragmentError };
struct BleWorkItem {
  BleWorkKind kind;
  std::string raw;
};
constexpr uint32_t kBleWorkerStackBytes = 16384;
constexpr UBaseType_t kBleWorkQueueDepth = 8;

void ble_worker_task(void*) {
  for (;;) {
    BleWorkItem* item = nullptr;
    if (xQueueReceive(g_wl.ble_work_q, &item, portMAX_DELAY) != pdTRUE || !item) continue;
    {
      std::lock_guard<std::recursive_mutex> lk(g_wl.ble_auth_mu);
      if (item->kind == BleWorkKind::Ctl) {
        process_ble_ctl(item->raw);
      } else if (item->kind == BleWorkKind::Console) {
        process_ble_console(item->raw);
      } else {
        JsonValue err = JsonValue::make_object();
        err.set("ok", JsonValue::make_bool(false));
        err.set("error", JsonValue::make_string("ble_fragment_invalid"));
        ble_notify_ctl_json(err);
      }
    }
    delete item;
  }
}

void ble_enqueue_item(BleWorkKind kind, std::string raw) {
  auto* item = new (std::nothrow) BleWorkItem{kind, std::move(raw)};
  if (!item) return;
  // A full queue drops the write; the client sees no reply and times out, as it would
  // for a lost packet. Never block the host task here.
  if (xQueueSend(g_wl.ble_work_q, &item, 0) != pdTRUE) delete item;
}

// Runs on the NimBLE host task. Reassembles WLC-BLE-FRAG-v1 writes (cheap byte copies)
// and queues each complete message for the worker. A short write is a whole message.
void ble_enqueue_write(BleWorkKind kind, NimBLECharacteristic* pChar) {
  if (!g_wl.ble_work_q) return;
  NimBLEAttValue val = pChar->getValue();
  BleReassembler& rx = (kind == BleWorkKind::Ctl) ? g_wl.ble_ctl_rx : g_wl.ble_console_rx;
  std::string msg;
  switch (rx.feed(val.data(), val.length(), monotonic_ms(), msg)) {
    case BleReassembler::Result::Incomplete:
      return;
    case BleReassembler::Result::Complete:
      ble_enqueue_item(kind, std::move(msg));
      return;
    case BleReassembler::Result::Error:
      // Console input has no reply channel to report on; a control client is told.
      if (kind == BleWorkKind::Ctl) ble_enqueue_item(BleWorkKind::CtlFragmentError, std::string());
      return;
  }
}

class WlcBleCtlCbs : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo&) override { ble_enqueue_write(BleWorkKind::Ctl, pChar); }
};

class WlcBleConsoleCbs : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo&) override { ble_enqueue_write(BleWorkKind::Console, pChar); }
};

// =========================================================================
// Offline Smart-Hands Web Rescue Handlers
// =========================================================================

std::string extract_cookie_sid(const std::string& cookie_hdr) {
  size_t pos = cookie_hdr.find("wlc_sid=");
  if (pos == std::string::npos) return "";
  pos += 8;
  size_t end = cookie_hdr.find(';', pos);
  return (end == std::string::npos) ? cookie_hdr.substr(pos) : cookie_hdr.substr(pos, end - pos);
}

const WirelessState::WebSession* authenticate_web_request(bool require_csrf) {
  if (!g_wl.web) return nullptr;
  std::string sid = extract_cookie_sid(std::string(g_wl.web->header("Cookie").c_str()));
  if (sid.empty()) return nullptr;
  uint64_t now_ms = monotonic_ms();
  for (auto it = g_wl.web_sessions.begin(); it != g_wl.web_sessions.end();) {
    if (now_ms >= it->expires_ms) {
      it = g_wl.web_sessions.erase(it);
    } else if (constant_time_eq_str(it->sid, sid)) {
      if (require_csrf) {
        std::string hdr_csrf = g_wl.web->header("X-WLC-CSRF").c_str();
        if (!constant_time_eq_str(it->csrf, hdr_csrf)) return nullptr;
      }
      it->expires_ms = now_ms + 900000ULL;  // 15-min sliding idle expiry
      return &(*it);
    } else {
      ++it;
    }
  }
  return nullptr;
}

void setup_web_routes(WebServer* srv) {
  const char* hdrs[] = {"Cookie", "X-WLC-CSRF"};
  srv->collectHeaders(hdrs, 2);

  srv->on("/", HTTP_GET, [srv]() {
    srv->sendHeader("Cache-Control", "no-store");
    srv->sendHeader("X-Frame-Options", "DENY");
    srv->send_P(200, "text/html", kRescueHtml);
  });

  srv->on("/api/login", HTTP_POST, [srv]() {
    JsonValue req;
    if (!JsonValue::parse(srv->arg("plain").c_str(), req, 1024)) {
      srv->send(400, "application/json", "{\"ok\":false,\"error\":\"invalid_json\"}");
      return;
    }
    uint64_t now_ms = monotonic_ms();
    std::string rl_key = "web:" + std::string(srv->client().remoteIP().toString().c_str());
    if (g_wl.rate_limiter && g_wl.rate_limiter->is_locked_out(rl_key, now_ms)) {
      srv->send(429, "application/json", "{\"ok\":false,\"error\":\"rate_limited\"}");
      return;
    }
    std::string user = req.get_string("username");
    std::string pw = req.get_string("password");
    std::string role;
    bool ok = g_wl.cfg && g_wl.cfg->verify_password_for_user(user, pw, role);
    secure_zero(&pw[0], pw.size());
    if (!ok) {
      if (g_wl.rate_limiter) g_wl.rate_limiter->record_failure(rl_key, now_ms);
      srv->send(401, "application/json", "{\"ok\":false,\"error\":\"invalid_credentials\"}");
      return;
    }
    if (g_wl.rate_limiter) g_wl.rate_limiter->record_success(rl_key);

    uint8_t sid_raw[16]{}, csrf_raw[16]{};
    random_bytes(sid_raw, sizeof(sid_raw));
    random_bytes(csrf_raw, sizeof(csrf_raw));
    WirelessState::WebSession ws{
      hex_encode(sid_raw, sizeof(sid_raw)),
      hex_encode(csrf_raw, sizeof(csrf_raw)),
      role,
      now_ms + 900000ULL
    };
    if (g_wl.web_sessions.size() >= 8) g_wl.web_sessions.erase(g_wl.web_sessions.begin());
    g_wl.web_sessions.push_back(ws);

    srv->sendHeader("Set-Cookie", ("wlc_sid=" + ws.sid + "; HttpOnly; SameSite=Strict; Path=/").c_str());
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("role", JsonValue::make_string(role));
    resp.set("csrf", JsonValue::make_string(ws.csrf));
    srv->send(200, "application/json", resp.dump().c_str());
  });

  srv->on("/api/logout", HTTP_POST, [srv]() {
    const auto* ws = authenticate_web_request(true);
    if (!ws) {
      srv->send(401, "application/json", "{\"ok\":false}");
      return;
    }
    std::string sid = ws->sid;
    g_wl.web_sessions.erase(
        std::remove_if(g_wl.web_sessions.begin(), g_wl.web_sessions.end(),
                       [&](const WirelessState::WebSession& s) { return s.sid == sid; }),
        g_wl.web_sessions.end());
    srv->sendHeader("Set-Cookie", "wlc_sid=; Max-Age=0; HttpOnly; SameSite=Strict; Path=/");
    srv->send(200, "application/json", "{\"ok\":true}");
  });

  srv->on("/api/poll", HTTP_GET, [srv]() {
    const auto* ws = authenticate_web_request(false);
    if (!ws) {
      srv->send(401, "application/json", "{\"ok\":false,\"error\":\"unauthorized\"}");
      return;
    }
    std::string def_port = g_wl.cfg ? g_wl.cfg->active().default_port : "/dev/ttyS1";
    std::string req_port = srv->hasArg("port") ? std::string(srv->arg("port").c_str()) : def_port;
    std::string rx_chunk;
    {
      std::lock_guard<std::mutex> lk(g_wl.web_rx_mu);
      auto it = g_wl.web_rx_by_port.find(req_port);
      if (it != g_wl.web_rx_by_port.end()) rx_chunk.swap(it->second);
    }
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("active_port", JsonValue::make_string(req_port));
    resp.set("rx", JsonValue::make_string(rx_chunk));
    if (g_wl.rpc) {
      resp.set("status_line", JsonValue::make_string(g_wl.rpc->format_status_line(monotonic_ms())));
    }
    JsonValue arr = JsonValue::make_array();
    if (g_wl.mux) {
      for (const auto& p : g_wl.mux->list_ports()) {
        JsonValue pj = JsonValue::make_object();
        pj.set("path", JsonValue::make_string(p.path));
        pj.set("baud", JsonValue::make_int(p.baud));
        arr.push(std::move(pj));
      }
    }
    resp.set("ports", std::move(arr));
    srv->send(200, "application/json", resp.dump().c_str());
  });

  srv->on("/api/tx", HTTP_POST, [srv]() {
    const auto* ws = authenticate_web_request(true);
    if (!ws) { srv->send(401, "application/json", "{\"ok\":false}"); return; }
    JsonValue req;
    if (!JsonValue::parse(srv->arg("plain").c_str(), req, 4096)) {
      srv->send(400, "application/json", "{\"ok\":false}");
      return;
    }
    std::string port = req.get_string("port", g_wl.cfg ? g_wl.cfg->active().default_port : "/dev/ttyS1");
    std::string data = req.get_string("data");
    size_t w = g_wl.mux ? g_wl.mux->write_to_port(port, reinterpret_cast<const uint8_t*>(data.data()), data.size()) : 0;
    JsonValue resp = JsonValue::make_object();
    resp.set("ok", JsonValue::make_bool(true));
    resp.set("written", JsonValue::make_int(static_cast<int64_t>(w)));
    srv->send(200, "application/json", resp.dump().c_str());
  });

  srv->on("/api/port", HTTP_POST, [srv]() {
    const auto* ws = authenticate_web_request(true);
    if (!ws) { srv->send(401, "application/json", "{\"ok\":false}"); return; }
    JsonValue req;
    if (!JsonValue::parse(srv->arg("plain").c_str(), req, 1024)) {
      srv->send(400, "application/json", "{\"ok\":false}");
      return;
    }
    req.set("cmd", JsonValue::make_string("port_set"));
    RpcContext rctx{RpcTransport::WebAuth, true, ws->role, false, monotonic_ms()};
    std::string resp = g_wl.rpc ? g_wl.rpc->handle_json(req.dump(), rctx) : "{\"ok\":false}";
    srv->send(200, "application/json", resp.c_str());
  });

  srv->on("/api/break", HTTP_POST, [srv]() {
    const auto* ws = authenticate_web_request(true);
    if (!ws) { srv->send(401, "application/json", "{\"ok\":false}"); return; }
    JsonValue req;
    if (!JsonValue::parse(srv->arg("plain").c_str(), req, 1024)) {
      srv->send(400, "application/json", "{\"ok\":false}");
      return;
    }
    req.set("cmd", JsonValue::make_string("send_break"));
    RpcContext rctx{RpcTransport::WebAuth, true, ws->role, false, monotonic_ms()};
    std::string resp = g_wl.rpc ? g_wl.rpc->handle_json(req.dump(), rctx) : "{\"ok\":false}";
    srv->send(200, "application/json", resp.c_str());
  });

  srv->on("/api/ctl", HTTP_POST, [srv]() {
    const auto* ws = authenticate_web_request(true);
    if (!ws) { srv->send(401, "application/json", "{\"ok\":false}"); return; }
    RpcContext rctx{RpcTransport::WebAuth, true, ws->role, false, monotonic_ms()};
    std::string resp = g_wl.rpc ? g_wl.rpc->handle_json(srv->arg("plain").c_str(), rctx) : "{\"ok\":false}";
    srv->send(200, "application/json", resp.c_str());
  });
}

}  // namespace

WirelessSubsystem::~WirelessSubsystem() = default;

void WirelessSubsystem::begin(ConfigStore* cfg, SerialMux* mux, FlightRecorder* flight_log,
                              ControlRpc* rpc, LoginRateLimiter* rate_limiter) {
  cfg_ = cfg;
  mux_ = mux;
  flight_log_ = flight_log;
  rpc_ = rpc;
  rate_limiter_ = rate_limiter;

  g_wl.cfg = cfg;
  g_wl.mux = mux;
  g_wl.flight_log = flight_log;
  g_wl.rpc = rpc;
  g_wl.rate_limiter = rate_limiter;

  if (mux_) {
    mux_->add_rx_listener([](const std::string& port, const uint8_t* data, size_t len) {
      if (len == 0) return;
      if (g_wl.web) {
        std::lock_guard<std::mutex> lk(g_wl.web_rx_mu);
        auto& buf = g_wl.web_rx_by_port[port];
        if (buf.size() < 8192) buf.append(reinterpret_cast<const char*>(data), len);
      }
      if (g_wl.ble_connected && g_wl.ble_auth.is_authenticated() && port == g_wl.ble_active_port) {
        std::lock_guard<std::mutex> lk(g_wl.ble_rx_mu);
        if (g_wl.ble_rx_buf.size() < 4096) g_wl.ble_rx_buf.append(reinterpret_cast<const char*>(data), len);
      }
      if (g_wl.mesh_active && port.rfind("/dev/mesh/", 0) != 0) {
        std::string pshort = (port.rfind("/dev/", 0) == 0) ? port.substr(5) : port;
        std::lock_guard<std::mutex> lk(g_wl.mesh_mu);
        for (const auto& kv : g_wl.mesh_peers) {
          size_t off = 0;
          while (off < len) {
            size_t chunk = std::min<size_t>(len - off, 160);
            mesh_send_encrypted(kv.second->mac, MESH_TYPE_DATA, pshort, data + off, chunk);
            off += chunk;
          }
        }
      }
    });
  }

  init_ble();
}

void WirelessSubsystem::init_ble() {
  if (ble_started_) return;
  const std::string name = cfg_ ? cfg_->active().hostname : "wlc-console";
  NimBLEDevice::init(name);
  NimBLEDevice::setMTU(512);

  // The worker must exist before any characteristic can accept a write.
  if (!g_wl.ble_work_q) {
    g_wl.ble_work_q = xQueueCreate(kBleWorkQueueDepth, sizeof(BleWorkItem*));
    if (g_wl.ble_work_q) {
      xTaskCreate(ble_worker_task, "wlc_ble_work", kBleWorkerStackBytes, nullptr, 5, nullptr);
    }
  }

  g_wl.ble_srv = NimBLEDevice::createServer();
  g_wl.ble_srv->setCallbacks(new WlcBleServerCbs());
  NimBLEService* svc = g_wl.ble_srv->createService(kWlcBleServiceUuid);

  g_wl.ch_console = svc->createCharacteristic(
      kWlcBleCharConsole, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  g_wl.ch_console->setCallbacks(new WlcBleConsoleCbs());

  g_wl.ch_status = svc->createCharacteristic(
      kWlcBleCharStatus, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);

  g_wl.ch_ctl = svc->createCharacteristic(
      kWlcBleCharCtl, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
  g_wl.ch_ctl->setCallbacks(new WlcBleCtlCbs());

  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(kWlcBleServiceUuid);
  // The 128-bit service UUID uses 18 of the 31 advertising bytes, so a hostname such as
  // "wlc-console-cc380c" does not fit beside it; set in the advertisement it was dropped
  // and every board scanned as nameless. Carry the name in the scan response instead.
  NimBLEAdvertisementData scan_rsp;
  scan_rsp.setName(name);
  adv->setScanResponseData(scan_rsp);
  adv->enableScanResponse(true);
  adv->start();
  ble_started_ = true;
}

void WirelessSubsystem::apply_config(bool usb_net_up, const std::string& usb_net_ip) {
  usb_net_up_ = usb_net_up;
  usb_net_ip_ = usb_net_ip;
  apply_wifi_and_mesh();
  update_web_server(usb_net_up, usb_net_ip);
}

void WirelessSubsystem::apply_wifi_and_mesh() {
  if (!cfg_) return;
  const DeviceConfig& c = cfg_->active();

  if (mdns_started_) {
    MDNS.end();
    mdns_started_ = false;
  }
  if (mesh_started_) {
    esp_now_deinit();
    mesh_started_ = false;
    g_wl.mesh_active = false;
  }

  // Unprovisioned or usb_ble (WIPS-safe): keep Wi-Fi completely OFF!
  if (!c.provisioned || c.deployment_mode == "usb_ble") {
    WiFi.disconnect(true, true);
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    return;
  }

  if (c.deployment_mode == "hotspot") {
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
    WiFi.softAP(c.ap_ssid.c_str(), c.ap_psk.c_str(), 6, 0, 4, false,
                c.ap_wpa3 ? WIFI_AUTH_WPA2_WPA3_PSK : WIFI_AUTH_WPA2_PSK);
    return;
  }

  if (c.deployment_mode == "lan_oob") {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(c.hostname.c_str());
    esp_wifi_sta_enterprise_disable();
    if (c.eap_method == "none") {
      WiFi.begin(c.sta_ssid.c_str(), c.sta_psk.c_str());
    } else {
      esp_eap_client_clear_identity();
      esp_eap_client_clear_username();
      esp_eap_client_clear_password();
      esp_eap_client_clear_ca_cert();
      esp_eap_client_clear_certificate_and_key();

      if (!c.eap_identity.empty()) {
        esp_eap_client_set_identity(reinterpret_cast<const unsigned char*>(c.eap_identity.data()),
                                    static_cast<int>(c.eap_identity.size()));
      }
      if (!c.eap_ca_cert_pem.empty()) {
        esp_eap_client_set_ca_cert(reinterpret_cast<const unsigned char*>(c.eap_ca_cert_pem.c_str()),
                                   static_cast<int>(c.eap_ca_cert_pem.size() + 1));
      }
      if (c.eap_method == "tls") {
        esp_eap_client_set_certificate_and_key(
            reinterpret_cast<const unsigned char*>(c.eap_client_cert_pem.c_str()),
            static_cast<int>(c.eap_client_cert_pem.size() + 1),
            reinterpret_cast<const unsigned char*>(c.eap_client_key_pem.c_str()),
            static_cast<int>(c.eap_client_key_pem.size() + 1),
            nullptr, 0);
      } else {
        esp_eap_client_set_username(reinterpret_cast<const unsigned char*>(c.eap_username.data()),
                                    static_cast<int>(c.eap_username.size()));
        esp_eap_client_set_password(reinterpret_cast<const unsigned char*>(c.eap_password.data()),
                                    static_cast<int>(c.eap_password.size()));
      }
      esp_wifi_sta_enterprise_enable();
      WiFi.begin(c.sta_ssid.c_str());
    }
    return;
  }

  if (c.deployment_mode == "mesh") {
    std::vector<uint8_t> kbytes;
    if (!hex_decode(c.mesh_key_hex, kbytes) || kbytes.size() != 32) return;
    std::memcpy(g_wl.mesh_key, kbytes.data(), 32);

    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_STA);
    esp_wifi_set_channel(c.mesh_channel, WIFI_SECOND_CHAN_NONE);
    if (esp_now_init() == ESP_OK) {
      esp_now_register_recv_cb(on_esp_now_recv);
      esp_now_peer_info_t bcast{};
      std::memset(bcast.peer_addr, 0xFF, 6);
      bcast.channel = c.mesh_channel;
      bcast.encrypt = false;
      esp_now_add_peer(&bcast);
      mesh_started_ = true;
      g_wl.mesh_active = true;
    }
  }
}

void WirelessSubsystem::update_web_server(bool usb_net_up, const std::string& usb_net_ip) {
  (void)usb_net_ip;
  if (!cfg_) return;
  const DeviceConfig& c = cfg_->active();
  bool should_run = c.provisioned &&
                    c.security_tier == "gobag_rescue" &&
                    c.web_console_enabled &&
                    (c.deployment_mode == "hotspot" || c.deployment_mode == "lan_oob" || usb_net_up);

  if (!should_run) {
    if (g_wl.web) {
      g_wl.web->stop();
      delete g_wl.web;
      g_wl.web = nullptr;
    }
    web_started_ = false;
    return;
  }
  if (!g_wl.web) {
    g_wl.web = new WebServer(c.web_port);
    setup_web_routes(g_wl.web);
    g_wl.web->begin();
    web_started_ = true;
  }
}

void WirelessSubsystem::trigger_identify(uint32_t duration_ms) {
  identify_until_ms_ = monotonic_ms() + duration_ms;
}

size_t WirelessSubsystem::mesh_peer_count() const {
  std::lock_guard<std::mutex> lk(g_wl.mesh_mu);
  return g_wl.mesh_peers.size();
}

bool WirelessSubsystem::has_ip_interface() const {
  if (usb_net_up_) return true;
  if (!cfg_ || !cfg_->is_provisioned()) return false;
  const auto& m = cfg_->active().deployment_mode;
  if (m == "hotspot") return true;
  if (m == "lan_oob" && WiFi.status() == WL_CONNECTED) return true;
  return false;
}

std::string WirelessSubsystem::active_ip() const {
  if (usb_net_up_ && !usb_net_ip_.empty()) return usb_net_ip_;
  if (!cfg_ || !cfg_->is_provisioned()) return "";
  const auto& m = cfg_->active().deployment_mode;
  if (m == "hotspot") return WiFi.softAPIP().toString().c_str();
  if (m == "lan_oob" && WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString().c_str();
  return "";
}

std::string WirelessSubsystem::network_summary() const {
  std::string ip = active_ip();
  if (ip.empty()) return cfg_ ? cfg_->active().deployment_mode : "offline";
  return cfg_->active().deployment_mode + "@" + ip;
}

void WirelessSubsystem::update_led(uint64_t now_ms) {
  if (now_ms - last_led_ms_ < 100) return;
  last_led_ms_ = now_ms;

  if (now_ms < identify_until_ms_) {
    bool on = ((now_ms / 150) % 2) == 0;
    neopixelWrite(WLC_RGB_LED_GPIO, on ? 96 : 0, 0, on ? 96 : 0);  // Bright magenta blink
    return;
  }
  if (cfg_ && cfg_->active().stealth_led) {
    neopixelWrite(WLC_RGB_LED_GPIO, 0, 0, 0);
    return;
  }
  if (cfg_ && cfg_->has_pending_confirm()) {
    bool on = ((now_ms / 400) % 2) == 0;
    neopixelWrite(WLC_RGB_LED_GPIO, on ? 40 : 4, on ? 32 : 4, 0);
    return;
  }
  if (!cfg_ || !cfg_->is_provisioned()) {
    bool on = ((now_ms / 700) % 2) == 0;
    neopixelWrite(WLC_RGB_LED_GPIO, on ? 24 : 4, on ? 12 : 2, 0);  // Amber unprovisioned
    return;
  }
  const std::string& mode = cfg_->active().deployment_mode;
  if (mode == "usb_ble") {
    neopixelWrite(WLC_RGB_LED_GPIO, 0, 20, 28);  // Cyan (WIPS-safe)
  } else if (mode == "mesh") {
    neopixelWrite(WLC_RGB_LED_GPIO, 0, 8, 36);   // Blue
  } else if (has_ip_interface()) {
    neopixelWrite(WLC_RGB_LED_GPIO, 0, 28, 8);   // Green connected
  } else {
    neopixelWrite(WLC_RGB_LED_GPIO, 20, 20, 0);  // Yellow connecting
  }
}

void WirelessSubsystem::poll(uint64_t now_ms) {
  if (g_wl.web) {
    g_wl.web->handleClient();
  }

  // Start mDNS once Wi-Fi STA connects in lan_oob mode
  if (cfg_ && cfg_->is_provisioned() && cfg_->active().deployment_mode == "lan_oob" &&
      WiFi.status() == WL_CONNECTED && !mdns_started_) {
    const auto& c = cfg_->active();
    if (MDNS.begin(c.hostname.c_str())) {
      MDNS.addService("wlc-console", "tcp", c.ssh_port);
      MDNS.addServiceTxt("wlc-console", "tcp", "product", WLC_PRODUCT_NAME);
      MDNS.addServiceTxt("wlc-console", "tcp", "version", WLC_FW_VERSION);
      MDNS.addServiceTxt("wlc-console", "tcp", "serial", device_serial_hex().c_str());
      MDNS.addServiceTxt("wlc-console", "tcp", "mode", c.deployment_mode.c_str());
      mdns_started_ = true;
    }
  }

  // Publish BLE status line periodically & flush encrypted console RX
  if (now_ms - last_status_notify_ms_ >= 2000) {
    last_status_notify_ms_ = now_ms;
    if (g_wl.ch_status && rpc_) {
      std::string st = rpc_->format_status_line(now_ms);
      g_wl.ch_status->setValue(reinterpret_cast<const uint8_t*>(st.data()), st.size());
      if (g_wl.ble_connected) {
        g_wl.ch_status->notify();
      }
    }
  }

  // try_lock: if the worker holds the session (an Ed25519 verify takes a while), skip
  // this pass rather than stall loop(); the buffered bytes go out on the next one.
  std::unique_lock<std::recursive_mutex> ble_auth_lk(g_wl.ble_auth_mu, std::try_to_lock);
  if (ble_auth_lk.owns_lock() && g_wl.ble_connected && g_wl.ble_auth.is_authenticated() && g_wl.ch_console) {
    std::string chunk;
    {
      std::lock_guard<std::mutex> lk(g_wl.ble_rx_mu);
      if (!g_wl.ble_rx_buf.empty()) {
        size_t take = std::min<size_t>(g_wl.ble_rx_buf.size(), 240);
        chunk = g_wl.ble_rx_buf.substr(0, take);
        g_wl.ble_rx_buf.erase(0, take);
      }
    }
    if (!chunk.empty()) {
      uint64_t seq = 0;
      std::vector<uint8_t> ct;
      if (g_wl.ble_auth.encrypt_s2c(chunk, seq, ct)) {
        JsonValue env = JsonValue::make_object();
        env.set("seq", JsonValue::make_int(static_cast<int64_t>(seq)));
        env.set("port", JsonValue::make_string(g_wl.ble_active_port));
        env.set("ct", JsonValue::make_string(base64_encode(ct.data(), ct.size())));
        ble_send_message(g_wl.ch_console, env.dump());
      }
    }
  }

  // Broadcast encrypted ESP-NOW mesh discovery beacons every 3s
  if (g_wl.mesh_active && mux_ && now_ms - last_mesh_beacon_ms_ >= 3000) {
    last_mesh_beacon_ms_ = now_ms;
    std::string ports_csv;
    for (const auto& p : mux_->list_ports()) {
      if (p.kind == "mesh" || !p.online) continue;
      std::string pshort = (p.path.rfind("/dev/", 0) == 0) ? p.path.substr(5) : p.path;
      if (!ports_csv.empty()) ports_csv.push_back(',');
      ports_csv += pshort;
    }
    uint8_t bcast[6]{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    mesh_send_encrypted(bcast, MESH_TYPE_BEACON, "beacon",
                        reinterpret_cast<const uint8_t*>(ports_csv.data()),
                        std::min<size_t>(ports_csv.size(), 160));
  }

  update_led(now_ms);
}

}  // namespace wlc

#else  // WLC_TARGET_HOST

namespace wlc {

WirelessSubsystem::~WirelessSubsystem() = default;
void WirelessSubsystem::begin(ConfigStore*, SerialMux*, FlightRecorder*, ControlRpc*, LoginRateLimiter*) {}
void WirelessSubsystem::apply_config(bool, const std::string&) {}
void WirelessSubsystem::poll(uint64_t) {}
void WirelessSubsystem::trigger_identify(uint32_t) {}
size_t WirelessSubsystem::mesh_peer_count() const { return 0; }
std::string WirelessSubsystem::network_summary() const { return "host"; }
bool WirelessSubsystem::has_ip_interface() const { return false; }
std::string WirelessSubsystem::active_ip() const { return ""; }

}  // namespace wlc

#endif
