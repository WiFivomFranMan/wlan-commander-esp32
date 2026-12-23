// WLAN Commander — ESP32-C5 management/control-frame sniffer + ANQP, proof of concept.
//
// Promiscuous mode on 2.4 + 5 GHz, each frame wrapped in a synthesized radiotap header and
// streamed out as a single BLE GATT notification. The frame filter defaults to mgmt+ctrl — a 1x1
// low-power C5 is a mgmt sensor, not a full-capture rig — and 0x05 can widen it. 20/40 MHz is the
// chip's ceiling; there is no 80 or 160 to select here, at any opcode.
//
// **The board boots idle and stays idle until told otherwise.** No promiscuous, no hopping, no
// transmission — BLE advertising only. `0x04 SET_RUN 1` starts it and `0` stops it; subscribing to
// the frame characteristic starts nothing and never did anything but gate forwarding. This makes
// the C5 behave like every other capture device in the project, and replaces a v1 that swept and
// transmitted GAS from the instant it had power, unattended.
//
// ANQP: while running, the board auto-discovers HS2.0 APs (Interworking-only is opt-in) and
// sends GAS/ANQP requests to them (a benign, standard pre-association client query — NOT an
// attack; no deauth, no injection of forged data frames). The response is captured by this same
// board and streamed like any other mgmt frame; the phone parses the ANQP. Poking is off by
// default and additionally requires `run=1`: `run=0` means no transmission, under any setting.
//
// **One board is enough.** This said the opposite until 2026-08-27, and the correction is worth
// keeping. Requests used to go out through `esp_wifi_80211_tx` — raw injection, straight past the
// MAC — and a board that did that never heard the reply, which was measured carefully and then
// generalised into "the C5's single radio is deaf to its own transmission" and a design that
// paired two boards co-channel. The radio was never the problem. `esp_wifi_action_tx_req` hands
// the frame to the MAC, which sends it from the real interface address, ACKs the reply, holds the
// channel for `wait_time_ms`, and lets the response reach the promiscuous callback like anything
// else. Measured: 58 responses from 4 APs on one board, every one addressed to it, zero
// listeners. `firmware/wlc_anqp_solo/` is the experiment and carries its numbers.
//
// Proven C5 recipe borrowed from CodeHedge/ESP32DualBandWardriver (MIT).

#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include "esp_event.h"
#include "wlc_rx_contract.h"
#include <NimBLEDevice.h>

// The IEEE 802.15.4 (Zigbee, Thread) listener. Present only when its header sits beside this
// sketch and the SDK has the radio driver. An image that generates its source from this file
// without copying the header has no such mode and sends the status line it always sent.
#if __has_include("wlc_ieee802154.h") && __has_include(<esp_ieee802154.h>)
#define WLC_HAS_154 1
#include "wlc_ieee802154.h"
#include <esp_ieee802154.h>
#include <esp_timer.h>
#include <hal/ieee802154_ll.h>
#else
#define WLC_HAS_154 0
#endif

// Firmware identity. Until now the image carried none at all, so "which build is
// on this board" could only be inferred from which status fields happened to
// exist — and that only works while the field set keeps changing. Two images
// have been in the field before with no way to tell them apart in the hand.
//
// Injected at build time:
//   --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"$(git rev-parse --short=7 HEAD)\""
//
// The fallback is deliberately not a plausible-looking version: a hand build
// reads `nogit` rather than quietly claiming a commit it was not built from.
#ifndef WLC_FW_GIT
#define WLC_FW_GIT "nogit"
#endif
#ifdef WLC_FW_VERSION
#ifndef WLC_FW_PRODUCT
#define WLC_FW_PRODUCT "WLAN_Commander_C5_Sensor"
#endif
#ifndef WLC_FW_BUILD_DATE
#define WLC_FW_BUILD_DATE "unknown"
#endif
#endif

// Uncomment to lock to one channel (bench test of poke + co-channel capture):
// #define LOCK_CH 11

static const char* WLC_SVC  = "57574c43-0001-4a50-8000-0000c5000001";
static const char* WLC_FRAME= "57574c43-0002-4a50-8000-0000c5000001"; // notify: radiotap+802.11
static const char* WLC_STAT = "57574c43-0003-4a50-8000-0000c5000001"; // notify: text stats
static const char* WLC_CMD  = "57574c43-0004-4a50-8000-0000c5000001"; // write: cmds
static const char* WLC_FTM  = "57574c43-0005-4a50-8000-0000c5000001"; // notify: FTM results

static const uint8_t DEFAULT_CH[] = {1,6,11,36,40,44,48,149,153,157,161,165};
static uint8_t activeCh[40];
static volatile int activeN = 0;
static uint8_t pendCh[40];
static volatile int pendN = -1;
static const uint32_t HOP_MS = 300;

// ---- commanded run / filter / width (0x04 / 0x05 / 0x06) ----
//
// `want*` is written only by the BLE callback, `isRun`/`applied*` only by `loop()`, which
// reconciles the two. Aligned word stores do not tear on this part, so the split needs no lock —
// and it keeps every wifi driver call on one task, in one place, in a fixed order.
static const uint32_t FILT_DEFAULT = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_CTRL;

// How long the link may stay down before the board stops itself. See `discAt` below.
//
// This bounds "has the link really gone", not how long anything may take to start — the
// distinction the app side has paid for three times. It only ever *stops* a capture, and only
// after the phone has been gone for the whole window, so a reading arriving late can never turn
// a working board off.
//
// 15 s rides out a reconnect: a supervision timeout is 4 s at these connection parameters and a
// re-advertise plus reconnect is well inside the rest. Shorter risks killing a capture over a
// walk behind a wall; longer leaves a board sniffing for no one, which is the whole bug.
static const uint32_t LINK_LOSS_GRACE_MS = 15000;

static volatile bool     wantRun   = false;                   // 0x04 — idle at boot, deliberately
static volatile uint32_t wantFilt  = FILT_DEFAULT;            // 0x05
static volatile uint8_t  wantWidth = WIFI_SECOND_CHAN_NONE;   // 0x06 — 0 HT20, 1 HT40+, 2 HT40-
static bool     isRun        = false;
static uint32_t appliedFilt  = FILT_DEFAULT;
static uint8_t  appliedWidth = WIFI_SECOND_CHAN_NONE;
// esp_wifi_set_channel refused — an HT40 pairing the channel cannot form is the way to get here.
// The hop then leaves `cur_ch` where it was, so without this the board would appear to ignore
// half its channel list for no stated reason. Loop-owned; the IRAM callback never touches it.
static uint32_t chfail = 0;

// ---- ANQP poke state ----
// Default **off**, which is also what a board with no phone attached now does. v1 defaulted this
// on and gated the poke loop on nothing but a timer, so eight boards transmitted GAS unattended
// from power-on. Requires `isRun` as well — see the poke block in `loop()`.
static volatile bool pokeEnable = false;          // phone toggles with CMD 0x03
// Re-poke each AP at most this often — and, with nothing here marking a target as answered,
// **forever**. `ppap[]` records when an AP was last asked and never that it replied, so a target
// loaded once is re-asked for the life of the power cycle. That is a policy, not a cadence: the
// interval itself is fine (a GAS answer arrives in tens of milliseconds; asking faster buys
// nothing), but an AP that has given a complete answer should stop being asked at all.
//
// The board cannot decide that — only whoever assembles the ANQP elements knows an answer is
// complete — and `0x02` appends with no opcode to remove an entry, so the app retires a target by
// taking its **channel** out of the `0x01` list once nothing on that channel is outstanding: a
// channel the board never visits is a target it cannot re-ask. See
// `DeviceManager::plan_c5_passpoint_start`. An answered AP co-channel with an unanswered one is
// still re-asked; closing that residual is the one thing that would need a change here.
static const uint32_t POKE_EACH_MS = 4000;
#define PP_MAX 24
// `tok` varies per poke because core keys a GAS transaction on (bssid, peer, dialog_token) and
// silently drops a fragment id it already holds. With the old constant 0x01 the second poll of
// an AP reused a live key, and its fragment 0 was discarded on arrival.
// `qset` alternates the two query sets — see build_gas.
// `lastTok`/`lastFrag` are the dedup key for *foreign* responses — see promisc_cb.
struct PPAp { uint8_t bssid[6]; uint8_t ch; uint8_t tok; uint8_t qset;
              uint8_t lastTok; uint8_t lastFrag;
              uint32_t lastPoke; uint32_t lastRespFwd; };
static PPAp ppap[PP_MAX];
static volatile int ppN = 0;
static volatile bool pokeInterworking = false;
static volatile uint32_t poked = 0, gasResp = 0;  // pokes sent; GAS responses captured (any DA)

// Dialog tokens must vary: core keys a transaction on (bssid, peer, dialog_token) and drops a
// fragment id it already holds, so a constant token made every AP's second poll a no-op.
static uint8_t nextTok = 1;
static inline uint8_t alloc_tok(){ uint8_t t = nextTok++; if (nextTok == 0) nextTok = 1; return t; }

// Kept independent of the radio so the exact advertisement predicate is host-testable.
static bool passpoint_candidate_ie(uint8_t eid, const uint8_t* val, uint8_t len, bool includeInterworking) {
  if (eid == 107) return includeInterworking && len >= 1;
  return eid == 221 && len >= 4 && val[0] == 0x50 && val[1] == 0x6f && val[2] == 0x9a && val[3] == 0x10;
}
static bool pp_seen(const uint8_t* b){ for(int i=0;i<ppN;i++) if(!memcmp(ppap[i].bssid,b,6)) return true; return false; }
static void pp_add(const uint8_t* b, uint8_t ch, uint32_t now){
  if (ppN >= PP_MAX) return;
  memcpy(ppap[ppN].bssid,b,6); ppap[ppN].ch=ch; ppap[ppN].tok=0; ppap[ppN].qset=0;
  ppap[ppN].lastTok=0; ppap[ppN].lastFrag=0;
  // Seeded to `now - interval`, not 0. Unsigned wrap makes the *difference* right from the
  // first millisecond; with 0 the board dropped every GAS response for the first 3 s of uptime
  // as a duplicate, and left a freshly-discovered AP un-poked for up to 4 s.
  ppap[ppN].lastPoke    = now - POKE_EACH_MS;   // due immediately, as was always intended
  ppap[ppN].lastRespFwd = now - 3000u;          // nothing suppressed on arrival
  ppN++;
}

// A hostapd GAS Initial Response runs to `gas_frag_limit` (1400 B by default) and each
// GAS Comeback fragment is separately that size. The old 96 x 600 ring refused anything over
// 568 B, so a full-size ANQP answer could not enter the buffer at all — it was counted in
// `dropped` alongside genuine ring-full, which is why it never looked like a ceiling.
// 36 x 1602 = 57,672 B against the old 96 x 602 = 57,792 B: RAM is flat, depth is the cost.
// A **byte-oriented** ring, not an array of fixed slots. A 1400-byte GAS fragment and a
// 60-byte ACK each cost what they are, so the same ~56 KB holds roughly 190 average frames *and*
// a full-size ANQP answer. The 36 x 1600 slot array this replaced was measured losing 29% of
// captured frames on a busy channel — `rdrop=2488` against `fwd=1000`, depth pegged at 34 of 36 —
// because a fixed 1600-byte slot spends all of it on a 300-byte beacon.
//
// Records are `[u16 LE len][radiotap + 802.11]` and **never straddle the end of the pool**: one
// that will not fit contiguously leaves a zero-length wrap marker and restarts at 0. That keeps
// every payload a single contiguous span, so the BLE stage can hand a pointer straight to
// `emit_fragments` with no gather step.
//
// Single producer (`promisc_cb`, IRAM) writes `rhead` and nothing else; single consumer (`loop`)
// writes `rtail` and nothing else. On this unicore part that needs no lock, provided each index
// is published *after* the bytes it describes.
#define POOL_BYTES 57344
#define MAX_FRAME  1568                // above hostapd's 1400 B gas_frag_limit
static uint8_t pool[POOL_BYTES];
static volatile uint32_t rhead = 0, rtail = 0;

// Free bytes for a new record. One byte is always left unused so `rhead == rtail` can only ever
// mean empty, never full.
static inline uint32_t pool_free(uint32_t h, uint32_t t) {
  return (t + POOL_BYTES - h - 1) % POOL_BYTES;
}

static bool IRAM_ATTR pool_push(const uint8_t* rt, int rtlen, const uint8_t* f, int flen) {
  const uint32_t n = (uint32_t)(rtlen + flen);
  const uint32_t need = 2 + n;
  uint32_t h = rhead;
  const uint32_t t = rtail;
  if (need > pool_free(h, t)) return false;

  if (h + need > POOL_BYTES) {
    // No contiguous room before the end. Restart at 0 — but only if the consumer has moved past
    // 0, or we would overwrite the very record it is about to read. `pool_free` cannot express
    // that case: with `t == 0` the space before the tail is empty, not the whole pool.
    if (t == 0 || need > t - 1) return false;
    if (POOL_BYTES - h >= 2) { pool[h] = 0; pool[h + 1] = 0; }   // wrap marker
    h = 0;
  }
  pool[h] = n & 0xff; pool[h + 1] = (n >> 8) & 0xff;
  memcpy(pool + h + 2, rt, rtlen);
  memcpy(pool + h + 2 + rtlen, f, flen);
  const uint32_t nh = h + need;
  rhead = (nh >= POOL_BYTES) ? 0 : nh;          // published last
  return true;
}

// The record at the tail, or 0 when empty. `*out` is a contiguous payload of the returned length.
// Consumer-local cursor: no ring byte becomes reusable before notify accepts its copy.
static inline uint16_t pool_peek_cursor(uint32_t* cursor, const uint8_t** out) {
  uint32_t t = *cursor;
  const uint32_t h = rhead;
  if (t == h) return 0;
  if (t + 2 > POOL_BYTES) { t = 0; if (t == h) return 0; }
  uint16_t n = (uint16_t)(pool[t] | (pool[t + 1] << 8));
  if (n == 0) { t = 0; if (t == h) return 0; n = (uint16_t)(pool[0] | (pool[1] << 8)); }
  *cursor = t;
  if (n == 0) return 0;
  *out = pool + t + 2;
  return n;
}
static inline uint32_t pool_after(uint32_t cursor, uint16_t n) {
  const uint32_t next = cursor + 2 + n;
  return next >= POOL_BYTES ? 0 : next;
}

static inline uint32_t pool_used(void) {
  return (rhead + POOL_BYTES - rtail) % POOL_BYTES;
}
static volatile uint32_t dropped = 0, captured = 0, cap24 = 0, cap5 = 0;
static volatile uint32_t fwd = 0, ddrop = 0, events = 0;
// Each of these was an unnamed discard that incremented `fwd` on its way out. A drop with no
// counter reads as a working sensor, which is exactly how the ANQP loss stayed invisible.
static volatile uint32_t rxlastpair=0, rxobserved=0;
static volatile uint32_t rxerr = 0, rxlen = 0; // SDK receive errors/incomplete dump spans; separate from buffer loss
static volatile uint32_t odrop = 0;    // refused at capture: frame larger than MAX_FRAME
static volatile uint32_t bdrop = 0;    // refused at the BLE stage
static volatile uint32_t nfail = 0;    // notify() returned false — link full, frame kept
static volatile uint32_t fragged = 0;  // frames sent as a run of fragments
static volatile uint32_t poolmax = 0;  // ring high-water in BYTES, out of POOL_BYTES

#define DEDUP_SLOTS 512
#define DEDUP_BEACON_MS 5000u
struct BeaconSeen { uint8_t mac[6]; uint32_t last; bool used; };
static BeaconSeen seen[DEDUP_SLOTS];
static inline bool beacon_due(const uint8_t* bssid, uint32_t now) {
  uint16_t h = ((bssid[4] << 8) | bssid[5]) & (DEDUP_SLOTS - 1);
  BeaconSeen& e = seen[h];
  if (e.used && memcmp(e.mac, bssid, 6) == 0) {
    if (now - e.last < DEDUP_BEACON_MS) return false;
    e.last = now; return true;
  }
  memcpy(e.mac, bssid, 6); e.last = now; e.used = true; return true;
}

#if WLC_HAS_154
// ---- IEEE 802.15.4 listener (0x0A / 0x0B) ----
//
// **It replaces Wi-Fi capture while it runs.** There is one 2.4 GHz front end, and ESP-IDF 5.5.5
// lists a Wi-Fi sniffer beside a continuously listening 802.15.4 radio as not supported
// (docs/en/api-guides/coexist.rst: Sniffer RX x Router = X). Bluetooth connected beside it is
// supported, which is how the results get out. The last start command wins, so an app that has
// never heard of this mode still gets Wi-Fi when it sends 0x04.
//
// **Receive only.** Nothing here can build or send a frame, and the driver's own transmitter is
// switched off: `esp_ieee802154_enable()` leaves automatic acknowledgement ON, and the
// `set_promiscuous(true)` that follows is what turns it off. The registers are read back before
// any frame is accepted and again for every status line; a radio that still acknowledges is shut
// down. scripts/check-c5-ieee802154.py fails if a transmit call ever appears in these sources.
static portMUX_TYPE mux154 = portMUX_INITIALIZER_UNLOCKED;   // guards the staged plan only
static Wlc154Plan pend154 = {};
static bool pend154Ready = false;
static Wlc154Plan plan154 = wlc_154_default_plan();
static volatile bool want154 = false;       // 0x0B; written by the BLE callback
static bool     is154        = false;       // loop-owned
static uint8_t  idx154       = 0;
static uint32_t hop154       = 0;
static uint32_t err154       = 0;           // Err154 below; the phone shows it as a failed start
static uint32_t started154   = 0;
static volatile uint32_t gen154 = 0;        // start commands received since power-on
static uint32_t opened154    = 0;           // the gen154 the radio was opened for
// When the asking phone's link dropped, 0 = it has not. Unlike `discAt`, a reconnect does not clear
// it: records go only to a connection that asked, so a phone that comes back must ask again.
static volatile uint32_t lost154 = 0;
static volatile uint32_t rx154 = 0, drop154 = 0;
static uint32_t linkBytes154 = 0, linkSends154 = 0;
// The connection that asked for this mode. Records go to that connection and no other: another
// phone connecting inside the link-loss grace may be running an app that would read them as Wi-Fi.
static volatile uint16_t owner154 = 0xFFFF;
static volatile uint16_t linkInterval = 0;  // 1.25 ms units
enum Err154 : uint32_t { E154_NONE = 0, E154_CALLBACK = 1, E154_ENABLE = 2, E154_ACK_ON = 3,
                         E154_RECEIVE = 4, E154_WIFI_BACK = 5 };
#endif

static NimBLECharacteristic* frameChar = nullptr;
static NimBLECharacteristic* statChar  = nullptr;
static NimBLECharacteristic* ftmChar   = nullptr;
static volatile bool subscribed = false;

// One radio: a ranging session is admitted only while the sniffer is stopped. BLE callbacks
// stage requests; the Arduino loop alone calls the Wi-Fi driver. The event callback only copies
// its report and the loop sends the notification. Both callbacks can preempt loop(), so protect
// the small mailbox. The host waits for one result before requesting the next measurement.
static portMUX_TYPE ftmMux = portMUX_INITIALIZER_UNLOCKED;
struct FtmRequest { uint16_t id; uint8_t mac[6]; uint8_t channel; };
static FtmRequest ftmQueued = {};
static bool ftmHasQueued = false;
static bool ftmCancelQueued = false;
static uint16_t ftmCancelId = 0;
static volatile bool ftmActive = false;
static uint32_t ftmStarted = 0;
static uint16_t ftmActiveId = 0;
static uint8_t ftmActiveMac[6] = {};
static uint8_t ftmActiveChannel = 0;
static uint8_t ftmResults[4][24] = {};
static uint8_t ftmResultHead = 0;
static volatile uint8_t ftmResultCount = 0;

// Version 1, fixed 24-byte record: version, status, request-id LE, peer MAC, channel,
// measurement count, raw RTT ns LE, estimated RTT ns LE, estimated distance cm LE.
// Status 0 is success, 1..127 are driver status, 128 busy, 129 invalid, 130 timeout,
// 131 cancelled, 132 start error. No zero-distance result is treated as success by the host.
static void ftm_u32(uint8_t* p, uint32_t value) {
  for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8 * i));
}
static void ftm_make_result(uint16_t id, const uint8_t* mac, uint8_t channel,
                            uint8_t status, uint8_t count, uint32_t raw, uint32_t est,
                            uint32_t distance) {
  portENTER_CRITICAL(&ftmMux);
  if (ftmResultCount < 4) {
    uint8_t* result = ftmResults[(ftmResultHead + ftmResultCount) % 4];
    result[0] = 1; result[1] = status;
    result[2] = id & 0xff; result[3] = id >> 8;
    memcpy(result + 4, mac, 6);
    result[10] = channel; result[11] = count;
    ftm_u32(result + 12, raw); ftm_u32(result + 16, est);
    ftm_u32(result + 20, distance);
    ++ftmResultCount;
  }
  portEXIT_CRITICAL(&ftmMux);
}
static void ftm_event(void*, esp_event_base_t, int32_t, void* data) {
  const auto* report = static_cast<const wifi_event_ftm_report_t*>(data);
  portENTER_CRITICAL(&ftmMux);
  bool matches = ftmActive && memcmp(report->peer_mac, ftmActiveMac, 6) == 0;
  uint16_t id = ftmActiveId;
  uint8_t channel = ftmActiveChannel;
  if (matches) ftmActive = false;
  portEXIT_CRITICAL(&ftmMux);
  if (!matches) return;
  uint8_t status = (uint8_t)report->status;
  if (status > 127) status = 127;
  ftm_make_result(id, report->peer_mac, channel, status,
                  report->ftm_report_num_entries, report->rtt_raw, report->rtt_est,
                  report->dist_est);
  if (report->ftm_report_num_entries) esp_wifi_ftm_get_report(nullptr, 0);
}

class SubCB : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo&, uint16_t val) override { subscribed = (val != 0); }
};
static volatile uint16_t connH = 0xFFFF;   // live connection handle, for the MTU lookup

// millis() at which the link went away, or 0 while connected. `loop()` turns a long enough gap
// into `wantRun = false`; nothing here touches the wifi driver, per the rule above.
//
// **This is the backstop that makes stopping reliable, and it belongs here rather than in the
// app.** The app's own stop — `0x04 SET_RUN 0` before it drops the link — is still the clean
// path and still runs first. But it can only work when the app gets to run: it cannot cover a
// crash, a phone that runs out of battery, an iOS app killed while already suspended (which
// never receives willTerminate), or the phone simply walking out of range. Every one of those
// left a board sniffing indefinitely, which is what was observed on three boards on 2026-09-03.
//
// Stopping costs nothing real, because a board with no central **captures and discards** — the
// ring is drained to `rtail = rhead` while unsubscribed. An unconnected board burns power, heat
// and airtime to produce frames that reach no one.
static volatile uint32_t discAt = 0;
static uint32_t linkStops = 0;             // times the grace expired and stopped a live capture

class SrvCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    connH = info.getConnHandle();
    discAt = 0;                            // reconnected inside the grace: the capture survives
#if WLC_HAS_154
    owner154 = 0xFFFF;                     // until this phone asks for the mode itself
    linkInterval = info.getConnInterval();
#endif
    s->updateConnParams(info.getConnHandle(), 12, 24, 0, 400);
  }
#if WLC_HAS_154
  void onConnParamsUpdate(NimBLEConnInfo& info) override { linkInterval = info.getConnInterval(); }
#endif
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
    connH = 0xFFFF;
    // 0 means "connected", so a disconnect landing exactly on millis() == 0 must not read as
    // one. Nudging to 1 costs a millisecond of grace and removes the case entirely.
    uint32_t t = millis();
    discAt = t ? t : 1;
#if WLC_HAS_154
    lost154 = discAt;
#endif
    NimBLEDevice::startAdvertising();
  }
};
// Phone -> board: 0x01=SET_CHANNELS(+chan bytes); 0x02=ADD_POKE(+ [6 bssid,1 ch] records);
// 0x03=SET_POKE_ENABLE(+1 byte 0/1); 0x04=SET_RUN(+1 byte 0/1); 0x05=SET_FILTER(+u32 LE mask);
// 0x06=SET_WIDTH(+1 byte 0/1/2); 0x09=SET_POKE_SCOPE(+1 byte 0 HS2.0 only / 1 include 11u);
// 0x0A=802.15.4 channels and dwell; 0x0B=802.15.4 run 0/1 (see wlc_ieee802154.h).
//
// Nothing here calls the wifi driver. 0x01 has always staged into `pendCh` for `loop()` to adopt,
// and the three new opcodes follow it rather than acting: they set a `want*` and `loop()`
// reconciles. That is what keeps the start ordering — filter, then channel+width, then
// promiscuous — in one place, and off the NimBLE host task.
class CmdCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override {
    NimBLEAttValue v = c->getValue();
    const uint8_t* d = v.data(); size_t n = v.length();
    if (n >= 2 && d[0] == 0x01) {
      int k = 0;
      for (size_t i = 1; i < n && k < 40; i++) {
        uint8_t ch = d[i];
        if ((ch >= 1 && ch <= 14) || (ch >= 36 && ch <= 177)) pendCh[k++] = ch;
      }
      if (k > 0) pendN = k;
    } else if (n >= 8 && d[0] == 0x02) {          // ADD_POKE targets
      size_t i = 1;
      while (i + 7 <= n) {
        if (!pp_seen(d + i)) pp_add(d + i, d[i + 6], (uint32_t)millis());
        i += 7;
      }
    } else if (n >= 2 && d[0] == 0x03) {          // SET_POKE_ENABLE
      pokeEnable = (d[1] != 0);
    } else if (n >= 2 && d[0] == 0x04) {          // SET_RUN
#if WLC_HAS_154
      // One radio, last start wins. Run=0 is "stop receiving", whatever is being received: every
      // app's stop and teardown path already sends it.
      want154 = false;
#endif
      wantRun = (d[1] != 0);
    } else if (n >= 5 && d[0] == 0x05) {          // SET_FILTER, u32 little-endian
      wantFilt = (uint32_t)d[1] | ((uint32_t)d[2] << 8)
               | ((uint32_t)d[3] << 16) | ((uint32_t)d[4] << 24);
    } else if (n >= 2 && d[0] == 0x06 && d[1] <= 2) {   // SET_WIDTH; out of range is a no-op,
      wantWidth = d[1];                                 // same as 0x01's invalid-channel rule
    } else if (n == 10 && d[0] == 0x07) {               // FTM_START
      FtmRequest request = {};
      request.id = (uint16_t)d[1] | ((uint16_t)d[2] << 8);
      memcpy(request.mac, d + 3, 6);
      request.channel = d[9];
      portENTER_CRITICAL(&ftmMux);
      bool busy = ftmHasQueued;
      if (!busy) { ftmQueued = request; ftmHasQueued = true; }
      portEXIT_CRITICAL(&ftmMux);
      if (busy) ftm_make_result(request.id, request.mac, request.channel, 128, 0, 0, 0, 0);
#if WLC_HAS_154
    } else if (n >= 1 && d[0] == WLC_CMD_154_SETUP) {
      Wlc154Plan p;
      if (wlc_154_parse_setup(d, n, &p)) {
        portENTER_CRITICAL(&mux154);
        pend154 = p; pend154Ready = true;
        portEXIT_CRITICAL(&mux154);
      }
    } else if (n == 2 && d[0] == WLC_CMD_154_RUN && d[1] <= 1) {
      if (d[1]) {
        owner154 = info.getConnHandle();
        lost154 = 0;
        gen154 = gen154 + 1;
        wantRun = false; want154 = true;
      }
      else      { want154 = false; }
#endif
    } else if (n == 2 && d[0] == 0x09 && d[1] <= 1) { // SET_POKE_SCOPE
      if (pokeInterworking != (d[1] != 0)) {
        pokeInterworking = (d[1] != 0);
        ppN = 0; // discard targets collected under the previous scope
      }
    } else if (n == 3 && d[0] == 0x08) {               // FTM_CANCEL
      portENTER_CRITICAL(&ftmMux);
      ftmCancelId = (uint16_t)d[1] | ((uint16_t)d[2] << 8);
      ftmCancelQueued = true;
      portEXIT_CRITICAL(&ftmMux);
    }
  }
};

static int build_radiotap(uint8_t* out, int8_t rssi, uint8_t ch) {
  return wlc_build_rx_radiotap(out, rssi, ch);
}
// GAS Initial Request for ANQP — the action **body** only, category onwards.
//
// The driver writes the 802.11 header now, which is the whole point: the source address is the
// real interface MAC, so the reply is a directed, ACKed frame instead of something to be fished
// out of the air.
//
// **Two query sets, alternating per AP, which is what the WLANPi does.** wpa_supplicant's
// FETCH_ANQP builds a fixed list carrying no location element, so core asks for those
// separately per BSSID (`ANQP_LOCATION_QUERY_IDS`, core/src/device/manager.rs). Sending all
// fourteen at once was the wrong shape and the dangerous one: it is the request most likely to
// exceed hostapd's ANQP response buffer, whose overflow is a wpabuf abort that kills the
// daemon — an unauthenticated pre-association crash, and we re-poke every 4 s.
static const uint16_t QIDS_PASSPOINT[] = {257,258,260,261,262,263,264,268,277};
static const uint16_t QIDS_LOCATION[]  = {259,265,266,267,269,271};
// Only what core decodes. `parse_hs20_vendor` handles 3 (Operator Friendly Name), 4 (WAN
// Metrics) and 5 (Connection Capability); anything else would be answered and thrown away.
static const uint8_t HS20_SUBTYPES[] = {3,4,5};

static int build_gas(uint8_t* b, uint8_t tok, bool location_set) {
  const uint16_t* ids = location_set ? QIDS_LOCATION : QIDS_PASSPOINT;
  int k = location_set ? (int)(sizeof(QIDS_LOCATION)/2) : (int)(sizeof(QIDS_PASSPOINT)/2);

  int n=0;
  b[n++]=0x04; b[n++]=0x0a; b[n++]=tok;               // Public, GAS Initial Request, dialog token
  // Query Response Length Limit is **0 in a request**. 0x7f is the responder's value — hostapd's
  // gas.c says so outright ("0 for request and 1-0x7f for response") and this firmware sent the
  // responder's value in every request it ever made.
  b[n++]=108; b[n++]=2; b[n++]=0x00; b[n++]=0x00;     // limit 0 / PAME-BI 0; Adv Proto 0 = ANQP

  int qlen_at = n; n += 2;                             // Query Request Length, back-filled
  int q0 = n;
  b[n++]=0x00; b[n++]=0x01;                            // ANQP Query List, Info ID 256
  uint16_t ib=(uint16_t)(k*2); b[n++]=ib&0xff; b[n++]=ib>>8;
  for (int i=0;i<k;i++){ b[n++]=ids[i]&0xff; b[n++]=ids[i]>>8; }

  if (!location_set) {                                 // Vendor Specific 56797 -> HS2.0 query list
    b[n++]=0xdd; b[n++]=0xdd;
    int vlen_at = n; n += 2;
    int v0 = n;
    b[n++]=0x50; b[n++]=0x6f; b[n++]=0x9a;             // WFA OUI
    b[n++]=0x11;                                        // HS2.0 ANQP element type
    b[n++]=0x01;                                        // subtype 1 = Query List
    b[n++]=0x00;                                        // reserved
    for (unsigned i=0;i<sizeof(HS20_SUBTYPES);i++) b[n++]=HS20_SUBTYPES[i];
    uint16_t vl=(uint16_t)(n-v0); b[vlen_at]=vl&0xff; b[vlen_at+1]=vl>>8;
  }

  uint16_t ql=(uint16_t)(n-q0); b[qlen_at]=ql&0xff; b[qlen_at+1]=ql>>8;
  return n;
}

static uint8_t cur_ch = 1;
static uint8_t myMac[6];

// True while the 802.15.4 listener has the radio. Constant false in an image without it.
static inline bool listening_154() {
#if WLC_HAS_154
  return is154;
#else
  return false;
#endif
}

#if WLC_HAS_154
static bool can_ack_154() {
  return ieee802154_ll_get_tx_auto_ack() || ieee802154_ll_get_tx_enhance_ack();
}

// Runs in the radio's interrupt, or in loop() when a channel change finds a finished frame.
static void IRAM_ATTR rx_done_154(uint8_t* frame, esp_ieee802154_frame_info_t* info) {
  const int len = wlc_154_mac_length(frame[0]);
  const uint8_t channel = wlc_154_channel_from_register(ieee802154_ll_get_freq());
  if (len > 0 && channel) {
    const uint32_t seq = rx154;
    rx154 = seq + 1;
    uint8_t head[WLC_SIG_HEADER_BYTES];
    const int h = wlc_154_pack_header(head, channel, wlc_154_rssi(frame), wlc_154_lqi(frame),
                                      (uint8_t)len, seq, info->timestamp, (uint8_t)gen154);
    if (!pool_push(head, h, frame + 1, len)) drop154 = drop154 + 1;
    const uint32_t u = pool_used();
    if (u > poolmax) poolmax = u;
  }
  esp_ieee802154_receive_handle_done(frame);   // the driver has 20 buffers; never keep one
}

static void close_154() {
  esp_ieee802154_sleep();
  esp_ieee802154_disable();
  esp_ieee802154_event_callback_list_unregister();
  rtail = rhead;                               // no producer is running here
  is154 = false;
}

// Wi-Fi is stopped, not merely quiet, while the mode runs. This puts it back exactly as setup()
// left it; a failure is reported because a board that lost Wi-Fi looks like one that hears nothing.
static bool wifi_back_154() {
  if (esp_wifi_start() != ESP_OK) return false;
  esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO); // must precede set_channel on this part
  esp_wifi_set_promiscuous(false);
  return esp_wifi_set_channel(cur_ch, WIFI_SECOND_CHAN_NONE) == ESP_OK;
}

static uint32_t open_154(uint32_t now) {
  opened154 = gen154;                          // first, so a start that lands during this reopens
  rx154 = 0; drop154 = 0; linkBytes154 = 0; linkSends154 = 0;
  idx154 = 0; hop154 = now; started154 = now;
  rtail = rhead;
  esp_wifi_stop();
  esp_ieee802154_event_cb_list_t cb = {};
  cb.rx_done_cb = rx_done_154;
  if (esp_ieee802154_event_callback_list_register(cb) != ESP_OK) return E154_CALLBACK;
  if (esp_ieee802154_enable() != ESP_OK) {
    esp_ieee802154_event_callback_list_unregister();
    return E154_ENABLE;
  }
  is154 = true;
  esp_ieee802154_set_promiscuous(true);        // and with it every automatic acknowledgement off
  esp_ieee802154_set_coordinator(false);
  esp_ieee802154_set_rx_when_idle(true);       // listen again after each frame
  esp_ieee802154_set_channel(plan154.channels[0]);
  const bool receiving = esp_ieee802154_receive() == ESP_OK;  // applies the settings above
  if (can_ack_154()) { close_154(); return E154_ACK_ON; }
  if (!receiving)    { close_154(); return E154_RECEIVE; }
  return E154_NONE;
}

// Lands on plan154.channels[idx154]. The new channel takes effect on receive.
static void tune_154(uint32_t now) {
  hop154 = now;
  esp_ieee802154_set_channel(plan154.channels[idx154]);
  esp_ieee802154_receive();
}
#endif

// GAS responses addressed to **this board**, as opposed to every GAS response on the channel.
//
// `gasResp` counts what the radio captured, which on a busy channel is mostly other people's
// traffic — these APs answer real clients constantly. Only a reply whose destination is our own
// address answers a question *we* asked, so this is the number that says the board pokes and
// hears by itself. Without it, a board that had stopped asking entirely would still show a
// healthy `gasResp` and nobody would notice.
static volatile uint32_t gasMine = 0;

static void IRAM_ATTR promisc_cb(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT && type != WIFI_PKT_CTRL) return;
  const wifi_promiscuous_pkt_t* p = (const wifi_promiscuous_pkt_t*)buf;
  // Actual SDK length contract is qualified in wlc_rx_contract.h. Preserve
  // coherent raw metadata diagnostics before any refusal, including errors.
  rxlastpair = (uint32_t(p->rx_ctrl.sig_len) << 16) | p->rx_ctrl.dump_len;
  if (p->rx_ctrl.dump_len == p->rx_ctrl.sig_len + 4) rxobserved++;
  const WlcRxDecision received = wlc_rx_decision(p->rx_ctrl.sig_len,
      p->rx_ctrl.dump_len, p->rx_ctrl.rx_state);
  if (received.refusal == WlcRxRefusal::ReceiveError) { rxerr++; return; }
  if (received.refusal != WlcRxRefusal::None) { rxlen++; return; }
  int flen = received.payload_length;
  if (flen < 24) { dropped++; return; }   // `flen` is signed, so this covers <= 0 too
  if (flen > MAX_FRAME)       { odrop++;   return; }   // oversize is its own fact, not ring-full
  const uint8_t* f = p->payload;
  uint8_t ftype = (f[0] >> 2) & 0x3;
  uint8_t fsub  = (f[0] >> 4) & 0xf;
  captured++;
  if (cur_ch <= 14) cap24++; else cap5++;

  bool is_beacon = (ftype == 0 && fsub == 8);
  bool is_proberesp = (ftype == 0 && fsub == 5);
  // Note GAS responses for stats (they carry ANQP). f[0]==0xD0 action, cat public, action 0b/0d.
  if (ftype == 0 && fsub == 13 && flen >= 27 && f[24] == 0x04 && (f[25] == 0x0b || f[25] == 0x0d)) {
    gasResp++;
    bool mine = !memcmp(f + 4, myMac, 6);         // addr1 == us: an answer to our own request
    if (mine) gasMine++;
    // **A response addressed to this board is never deduped.** It answers a request this board
    // sent, so there is no such thing as a redundant one — and a GAS Comeback Response carries
    // a *fragment* the phone cannot reassemble without. The old rule dropped any response from
    // a BSSID within 3 s regardless of who it was addressed to, which cost two distinct things:
    // on an AP serving real clients our own answer was routinely suppressed by somebody else's,
    // and every comeback fragment after the first was discarded as a "duplicate retransmit"
    // because fragments of one transaction arrive milliseconds apart.
    if (!mine) {
      uint8_t rtok = f[26];
      uint8_t rfrg = (f[25] == 0x0d && flen >= 30) ? (f[29] & 0x7f) : 0;
      uint32_t nowm = (uint32_t)millis();
      for (int i = 0; i < ppN; i++) {
        if (memcmp(ppap[i].bssid, f + 16, 6) == 0) {
          // Keyed on (dialog token, fragment) as well as time, and only one deep — so two
          // interleaved foreign transactions with one AP defeat it and both are forwarded.
          // That is the right direction to fail: forward too much, never drop a distinct
          // fragment.
          if (rtok == ppap[i].lastTok && rfrg == ppap[i].lastFrag &&
              nowm - ppap[i].lastRespFwd < 3000u) { ddrop++; return; }
          ppap[i].lastTok = rtok; ppap[i].lastFrag = rfrg; ppap[i].lastRespFwd = nowm;
          break;
        }
      }
    }
  }

  if (is_beacon) {
    const uint8_t* bssid = f + 16;
    if (!beacon_due(bssid, (uint32_t)millis())) { ddrop++; return; }
    // beacon passed dedup (<=1 per AP per window): cheap to scan its IEs for Passpoint markers
    if (ppN < PP_MAX && !pp_seen(bssid)) {
      bool pp = false;
      uint8_t dsch = 0;
      int i = 36;
      while (i + 2 <= flen) {
        uint8_t eid = f[i], ln = f[i+1];
        if (i + 2 + ln > flen) break;
        const uint8_t* val = f + i + 2;
        if (passpoint_candidate_ie(eid, val, ln, pokeInterworking)) pp = true;
        if (eid == 3  && ln >= 1) dsch = val[0];                      // DS Parameter Set
        if (eid == 61 && ln >= 1 && dsch == 0) dsch = val[0];         // HT Operation primary ch
        i += 2 + ln;
      }
      // The beacon names its own channel; `cur_ch` only names where we were standing. Adjacent
      // channel leakage means those differ — a 5 GHz AP logged on 149 while actually on 100 is
      // the case that put an AP in the list under a channel it would never be poked on again.
      if (pp) pp_add(bssid, dsch ? dsch : cur_ch, (uint32_t)millis());
    }
  } else {
    events++;
  }

  uint8_t rtbuf[16];
  const int rt = build_radiotap(rtbuf, p->rx_ctrl.rssi, p->rx_ctrl.channel);
  if (!pool_push(rtbuf, rt, f, flen)) { dropped++; return; }
  fwd++;
  { const uint32_t u = pool_used(); if (u > poolmax) poolmax = u; }
  (void)is_proberesp;
}

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
  Serial.setTxTimeoutMs(0); // Diagnostics may drop; control loop must not wait on USB host.
#endif

  delay(200);

  NimBLEDevice::init("WLC-C5-Sniffer");
  NimBLEDevice::setMTU(517);
  NimBLEServer* srv = NimBLEDevice::createServer();
  static SrvCB srvcb; srv->setCallbacks(&srvcb);
  NimBLEService* svc = srv->createService(WLC_SVC);
  frameChar = svc->createCharacteristic(WLC_FRAME, NIMBLE_PROPERTY::NOTIFY);
  statChar  = svc->createCharacteristic(WLC_STAT,  NIMBLE_PROPERTY::NOTIFY);
  ftmChar   = svc->createCharacteristic(WLC_FTM,   NIMBLE_PROPERTY::NOTIFY);
  NimBLECharacteristic* cmdChar = svc->createCharacteristic(WLC_CMD, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  static CmdCB cmdcb; cmdChar->setCallbacks(&cmdcb);
  static SubCB subcb; frameChar->setCallbacks(&subcb);
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(WLC_SVC);
  adv->setName("WLC-C5-Sniffer");
  NimBLEDevice::startAdvertising();

  WiFi.mode(WIFI_MODE_STA);
  WiFi.setBandMode(WIFI_BAND_MODE_AUTO);
  WiFi.disconnect();
  esp_event_handler_instance_t ftmHandler;
  esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_FTM_REPORT,
                                      ftm_event, nullptr, &ftmHandler);
  // The callback is registered now; promiscuous stays **off** until 0x04 SET_RUN 1. The filter is
  // applied from `wantFilt` at every start, so there is nothing to set here either.
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(&promisc_cb);
#ifdef LOCK_CH
  activeCh[0] = LOCK_CH; activeN = 1;
#else
  memcpy(activeCh, DEFAULT_CH, sizeof(DEFAULT_CH));
  activeN = sizeof(DEFAULT_CH);
#endif
  cur_ch = activeCh[0];
  esp_wifi_set_channel(cur_ch, WIFI_SECOND_CHAN_NONE);
  esp_wifi_get_mac(WIFI_IF_STA, myMac);

  Serial.println("WLC-C5-Sniffer up: idle. BLE advertising; awaiting 0x04 SET_RUN 1.");
#ifdef RGB_BUILTIN
  rgbLedWrite(RGB_BUILTIN, 0, 0, 40);          // blue = idle, matching the heartbeat below
#endif
}

static uint32_t lastHop = 0, lastStat = 0, lastPokeChk = 0;
static int chIdx = 0;

// The onboard LED as a liveness signal, and as a way to find one board among several.
//
// A board pulses dim once a second — green while capturing, blue while idle — and flashes brighter
// for a moment whenever an ANQP answer addressed to *this* board arrives. Three things are readable
// from across a bench without a serial cable: which boards are alive, which have been started, and
// which are actually getting replies.
//
// The two colours arrived with 0x04. Under v1 every powered board captured, so green meant
// "working"; boards now boot idle, and one colour would have made an untasked fleet look busy.
//
// It earns its place from a specific failure. A board whose flash is half-written is silent on
// serial, silent on BLE, and identical from the outside to one that is simply not plugged in —
// and the port it appears on is not a reliable way to tell boards apart (see the README). Making
// every working board announce itself turns "which one is broken?" into "which one is dark?",
// which is answerable by looking. Guarded on `RGB_BUILTIN`, so a board without an addressable LED
// simply skips it.
static void led_tick(uint32_t now) {
#ifdef RGB_BUILTIN
  static uint32_t lastBeat = 0, litUntil = 0, seenMine = 0;
  static bool lit = false;

  // A fresh answer to our own request: brighter, briefly. Read in `loop` rather than the
  // promiscuous callback, which runs in IRAM and must not touch the LED driver.
  if (gasMine != seenMine) {
    seenMine = gasMine;
    rgbLedWrite(RGB_BUILTIN, 0, 90, 30);
    litUntil = now + 120;
    lit = true;
    return;
  }
  if (lit && now >= litUntil) { rgbLedWrite(RGB_BUILTIN, 0, 0, 0); lit = false; }

  if (now - lastBeat >= 1000) {
    lastBeat = now;
#if WLC_HAS_154
    if (is154) rgbLedWrite(RGB_BUILTIN, 12, 0, 12);  // dim purple: listening to 802.15.4
    else
#endif
    if (isRun) rgbLedWrite(RGB_BUILTIN, 0, 12, 0);   // dim green: capturing
    else       rgbLedWrite(RGB_BUILTIN, 0, 0, 14);   // dim blue: alive, idle. Dark still = broken
    litUntil = now + 60;
    lit = true;
  }
#else
  (void)now;
#endif
}

// The largest notification payload this link carries: the negotiated ATT MTU less its 3-byte
// header. Read fresh every pass, because the MTU exchange can complete after subscribe.
#define BLE_BUF 544
static uint16_t notify_cap() {
  uint16_t mtu = 23;                                   // the floor every LE link must support
  NimBLEServer* srv = NimBLEDevice::getServer();
  if (srv && connH != 0xFFFF) { uint16_t m = srv->getPeerMTU(connH); if (m > mtu) mtu = m; }
  // `mtu - 3` is the ATT arithmetic (opcode + handle + value) and it is **four bytes too
  // optimistic in practice**. Measured 2026-08-31 against macOS at a negotiated MTU of 517:
  // a 514-byte notification is delivered to the central as a **zero-length** value — not
  // truncated, not refused, empty — while 510 arrives intact. Every notification in an hour of
  // capture tops out at 510.
  //
  // That cost the whole fragmentation path silently: the first fragment is the only record
  // built right up to `cap`, so every fragmented frame lost its head, core saw an orphan
  // continuation and discarded it, and the board still counted `frag=21`. Losing the largest
  // frames is exactly the bug fragmentation exists to fix.
  //
  // Empirical, not derived — I have no first-principles account of the missing four bytes, so
  // the margin is set from the measurement and named as such.
  uint16_t cap = (mtu > 7) ? (uint16_t)(mtu - 7) : 16;
  if (cap > BLE_BUF) cap = BLE_BUF;
  return cap;
}

// notify() returns false when NimBLE has no mbufs left. That return was discarded and `tail`
// had already advanced, so those frames were counted in `fwd` and dropped without a trace.
static uint32_t frameRetryAt = 0;
static uint32_t frameRetryMs = 4;
static bool frameRetryWaiting = false;
static volatile uint32_t txok = 0, txrec = 0;
static void frame_notify_progress() { frameRetryWaiting = false; frameRetryMs = 4; }
static bool emit(const uint8_t* p, int n) {
  // AGENT C5-TX: no-argument notify() schedules a characteristic update and
  // cannot report mbuf failure. Snapshot each payload for this exact peer so
  // successful handoff owns the bytes and backpressure leaves the ring intact.
  const uint16_t peer = connH;
#if WLC_HAS_154
  if (peer != 0xFFFF && frameChar->notify(p, (size_t)n, peer)) {
    txok++;
    if (is154) { linkBytes154 += (uint32_t)n; linkSends154++; }
    return true;
  }
#else
  if (peer != 0xFFFF && frameChar->notify(p, (size_t)n, peer)) { txok++; return true; } // touch build edits this line
#endif
  nfail++;
  frameRetryAt = millis() + frameRetryMs;
  frameRetryWaiting = true;
  frameRetryMs = frameRetryMs < 64 ? frameRetryMs * 2 : 64;
  return false;
}
// One oversized frame as a run of fragment records, each owning a whole notification. The top
// two bits of the length word are a record type; the low 14 hold the bytes in this record:
//
//   0x0000 whole frame        (unchanged — what every frame that fits still looks like)
//   0x4000 first fragment     (payload opens with the u16 total frame length)
//   0x8000 middle fragment
//   0xc000 last fragment
//
// A two-bit type rather than MORE/FIRST flags, because with flags a *last* fragment carries
// neither and is indistinguishable from a whole frame — which is exactly what the reassembly
// test caught. The first fragment's declared total is what makes a lost middle detectable
// rather than silently concatenated into a shorter frame that still parses.
//
// Nothing else shares a notification with a fragment. That is what keeps an older core safe:
// it reads a flagged length as absurd, breaks out of that batch, and so loses exactly the
// oversized frames it was already losing and not one small frame more.
static bool emit_fragments(const uint8_t* p, uint16_t total, uint16_t cap) {
  static uint8_t fb[BLE_BUF];
  if (cap < 8) { bdrop++; return true; }     // link too small to carry it; don't spin on it
  uint16_t off = 0;
  bool first = true;
  while (off < total) {
    uint16_t room = cap - 2 - (first ? 2 : 0);
    uint16_t n = (uint16_t)(total - off);
    if (n > room) n = room;
    bool more = (uint16_t)(off + n) < total;
    uint16_t rec = n + (first ? 2 : 0);
    uint16_t w = rec | (first ? 0x4000 : (more ? 0x8000 : 0xc000));
    int o = 0;
    fb[o++] = w & 0xff; fb[o++] = (w >> 8) & 0xff;
    if (first) { fb[o++] = total & 0xff; fb[o++] = (total >> 8) & 0xff; }
    memcpy(fb + o, p + off, n); o += n;
    // A mid-run failure is recoverable: the ring slot is untouched, so the next pass restarts
    // the run, and core discards its half-built partial when the second FIRST arrives.
    if (!emit(fb, o)) return false;
    off += n; first = false;
  }
  return true;
}

static bool frames_wanted() {
#if WLC_HAS_154
  if (is154) return subscribed && owner154 != 0xFFFF && owner154 == connH;
#endif
  return subscribed && isRun;
}
// Called after controls on every loop; a failed send never blocks Stop or status work.
static void drain_frame_notifications(uint32_t now) {
  if (frames_wanted() && frameChar) {
    if (frameRetryWaiting && (int32_t)(now - frameRetryAt) < 0) return;
    static uint8_t batch[BLE_BUF];
    uint16_t cap = notify_cap();
    int blen = 0, budget = 96;
    uint32_t cursor = rtail, batchEnd = rtail;
    uint32_t batchRecords = 0;
    bool failed = false;
    const uint8_t* rec = nullptr;
    uint16_t fl;
    while ((fl = pool_peek_cursor(&cursor, &rec)) != 0 && budget-- > 0) {
      if ((uint32_t)fl + 2 > (uint32_t)cap) {
        if (blen > 0) {
          if (!emit(batch, blen)) { failed = true; break; }
          rtail = batchEnd; txrec += batchRecords; frame_notify_progress();
          blen = 0; batchRecords = 0;
        }
        if (!emit_fragments(rec, fl, cap)) { failed = true; break; }
        fragged++; txrec++; cursor = pool_after(cursor, fl); rtail = cursor;
        frame_notify_progress();
        continue;
      }
      if (blen + 2 + fl > cap) {
        if (!emit(batch, blen)) { failed = true; break; }
        rtail = batchEnd; txrec += batchRecords; frame_notify_progress();
        blen = 0; batchRecords = 0;
      }
      batch[blen++] = fl & 0xff; batch[blen++] = (fl >> 8) & 0xff;
      memcpy(batch + blen, rec, fl); blen += fl;
      cursor = pool_after(cursor, fl); batchEnd = cursor; batchRecords++;
    }
    // No duplicate immediate retry of the same refused batch in this loop pass.
    if (blen > 0 && !failed && emit(batch, blen)) {
      rtail = batchEnd; txrec += batchRecords; frame_notify_progress();
    }
  } else {
    rtail = rhead;
    frame_notify_progress();
  }
}

void loop() {
  uint32_t now = millis();
  led_tick(now);

  FtmRequest request = {};
  bool haveRequest = false, cancel = false;
  uint16_t cancelId = 0;
  portENTER_CRITICAL(&ftmMux);
  if (ftmHasQueued) { request = ftmQueued; ftmHasQueued = false; haveRequest = true; }
  if (ftmCancelQueued) { cancelId = ftmCancelId; ftmCancelQueued = false; cancel = true; }
  portEXIT_CRITICAL(&ftmMux);
  if (cancel) {
    portENTER_CRITICAL(&ftmMux);
    bool ending = ftmActive && cancelId == ftmActiveId;
    if (ending) ftmActive = false;
    portEXIT_CRITICAL(&ftmMux);
    if (ending) {
      esp_wifi_ftm_end_session();
      ftm_make_result(cancelId, ftmActiveMac, ftmActiveChannel, 131, 0, 0, 0, 0);
    }
  }
  if (ftmActive && now - ftmStarted > 15000) {
    portENTER_CRITICAL(&ftmMux);
    bool ending = ftmActive;
    if (ending) ftmActive = false;
    portEXIT_CRITICAL(&ftmMux);
    if (ending) {
      esp_wifi_ftm_end_session();
      ftm_make_result(ftmActiveId, ftmActiveMac, ftmActiveChannel, 130, 0, 0, 0, 0);
    }
  }
  if (haveRequest) {
#if WLC_HAS_154
    const bool radioTaken = is154 || want154;
#else
    const bool radioTaken = false;
#endif
    if (ftmActive || isRun || wantRun || radioTaken) {
      ftm_make_result(request.id, request.mac, request.channel, 128, 0, 0, 0, 0);
    } else if (!((request.channel >= 1 && request.channel <= 14) ||
                 (request.channel >= 36 && request.channel <= 177))) {
      ftm_make_result(request.id, request.mac, request.channel, 129, 0, 0, 0, 0);
    } else {
      wifi_ftm_initiator_cfg_t cfg = {};
      memcpy(cfg.resp_mac, request.mac, 6);
      cfg.channel = request.channel;
      cfg.frm_count = 16;
      cfg.burst_period = 0;
      cfg.use_get_report_api = true;
      portENTER_CRITICAL(&ftmMux);
      ftmActive = true; ftmStarted = now; ftmActiveId = request.id;
      memcpy(ftmActiveMac, request.mac, 6);
      ftmActiveChannel = request.channel;
      portEXIT_CRITICAL(&ftmMux);
      const esp_err_t err = esp_wifi_ftm_initiate_session(&cfg);
      if (err != ESP_OK) {
        portENTER_CRITICAL(&ftmMux);
        ftmActive = false;
        portEXIT_CRITICAL(&ftmMux);
        ftm_make_result(request.id, request.mac, request.channel, 132, 0, 0, 0, 0);
      }
    }
  }
  if (ftmResultCount && ftmChar) {
    uint8_t result[24];
    portENTER_CRITICAL(&ftmMux);
    memcpy(result, ftmResults[ftmResultHead], sizeof(result));
    portEXIT_CRITICAL(&ftmMux);
    ftmChar->setValue(result, sizeof(result));
    if (ftmChar->notify()) {
      portENTER_CRITICAL(&ftmMux);
      ftmResultHead = (ftmResultHead + 1) % 4;
      --ftmResultCount;
      portEXIT_CRITICAL(&ftmMux);
    }
  }

  if (pendN >= 0) {
    int k = pendN; for (int i = 0; i < k; i++) activeCh[i] = pendCh[i];
    activeN = k; pendN = -1; chIdx = 0;
  }
  // Dead man's switch. The phone has been gone for the whole grace window, so stop — expressed
  // as `wantRun = false` rather than a driver call so it goes through the one reconcile below,
  // in the same order as every other stop. `discAt` is cleared so a board that reconnects and is
  // started again is not immediately stopped by a stale timestamp.
  //
  // Unsigned arithmetic makes the millis() rollover at ~49 days a non-event: the subtraction
  // wraps to the true elapsed value.
  if (wantRun && discAt != 0 && (uint32_t)(now - discAt) >= LINK_LOSS_GRACE_MS) {
    wantRun = false;
    discAt  = 0;
    linkStops++;
  }

#if WLC_HAS_154
  portENTER_CRITICAL(&mux154);
  const bool newPlan = pend154Ready;
  if (newPlan) { plan154 = pend154; pend154Ready = false; }
  portEXIT_CRITICAL(&mux154);
  if (newPlan) { idx154 = 0; if (is154) tune_154(now); }
  if (want154 && lost154 != 0 && (uint32_t)(now - lost154) >= LINK_LOSS_GRACE_MS) {
    want154 = false; lost154 = 0; linkStops++;
  }
  // Every start is a fresh run with its counters at 0, so a start while listening closes first.
  // Otherwise give the radio back before the Wi-Fi start below can ask for it.
  if (is154 && (!want154 || opened154 != gen154)) {
    close_154();
    if (!want154) err154 = wifi_back_154() ? E154_NONE : E154_WIFI_BACK;
  }
#endif

  // Reconcile what the phone asked for. Every wifi driver call in this sketch is reached from
  // here, so the start order — filter, then channel+width, then promiscuous — is stated once.
  // `!listening_154()`: a start command can land between the check above and this line, and
  // Wi-Fi is stopped until the listener closes. The next pass takes it.
  if (wantRun != isRun && !ftmActive && !listening_154()) {
    isRun = wantRun;
    if (isRun) {
      appliedFilt = wantFilt;
      wifi_promiscuous_filter_t f = { .filter_mask = appliedFilt };
      esp_wifi_set_promiscuous_filter(&f);
      esp_wifi_set_promiscuous(true);
      appliedWidth = wantWidth;
      if (activeN > 0) chIdx = 0;
      uint8_t want = (activeN > 0) ? activeCh[chIdx] : cur_ch;
      if (esp_wifi_set_channel(want, (wifi_second_chan_t)appliedWidth) == ESP_OK) cur_ch = want;
      else chfail++;
      lastHop = now;                       // a whole dwell on the channel we just landed on
    } else {
      esp_wifi_set_promiscuous(false);     // the poke block is gated on isRun, so TX stops with it
    }
  }
  if (isRun) {
    if (wantFilt != appliedFilt) {
      appliedFilt = wantFilt;
      wifi_promiscuous_filter_t f = { .filter_mask = appliedFilt };
      esp_wifi_set_promiscuous_filter(&f);
    }
    // A width change only takes effect through a set_channel, and deferring it to the next hop
    // would leave a board holding a single channel on the old width for as long as it holds it.
    if (wantWidth != appliedWidth) {
      appliedWidth = wantWidth;
      if (esp_wifi_set_channel(cur_ch, (wifi_second_chan_t)appliedWidth) != ESP_OK) chfail++;
    }
  }

  if (isRun && activeN > 0 && now - lastHop >= HOP_MS) {
    lastHop = now;
    chIdx = (chIdx + 1) % activeN;
    uint8_t want = activeCh[chIdx];
    // 20/40 only — the C5 has no wider option to pass here.
    if (esp_wifi_set_channel(want, (wifi_second_chan_t)appliedWidth) == ESP_OK) cur_ch = want;
    else chfail++;   // e.g. HT40 on a channel with no partner: skipped, and said so
  }

#if WLC_HAS_154
  if (want154 && !is154 && !isRun && !ftmActive) {
    err154 = open_154(now);
    if (err154 != E154_NONE) { want154 = false; wifi_back_154(); }   // say so once; do not retry
  }
  if (is154 && plan154.count > 1 && now - hop154 >= plan154.dwell_ms) {
    idx154 = (idx154 + 1) % plan154.count;
    tune_154(now);
  }
#endif

  // ANQP poke: while dwelling on cur_ch, send a GAS request to one due co-channel Passpoint AP.
  // Sparse (one per check, each AP every POKE_EACH_MS) so it barely dents our own sniffing.
  // Gated on `isRun` as well: run=0 is no transmission whatever poke says. A stop deliberately
  // does *not* clear `pokeEnable` — that is the phone's standing request, and clearing it would
  // lose the setting across a stop/start the phone never asked to change.
  if (isRun && pokeEnable && now - lastPokeChk >= 100) {
    lastPokeChk = now;
    for (int i = 0; i < ppN; i++) {
      if (ppap[i].ch == cur_ch && now - ppap[i].lastPoke >= POKE_EACH_MS) {
        ppap[i].tok = alloc_tok();
        uint8_t body[96]; int blen = build_gas(body, ppap[i].tok, ppap[i].qset != 0);
        // `data[0]` is a flexible member, so request and payload are one allocation.
        uint8_t buf[sizeof(wifi_action_tx_req_t) + sizeof(body)];
        memset(buf, 0, sizeof(buf));
        wifi_action_tx_req_t* req = (wifi_action_tx_req_t*)buf;
        req->ifx = WIFI_IF_STA;
        memcpy(req->dest_mac, ppap[i].bssid, 6);
        req->type = WIFI_OFFCHAN_TX_REQ;
        req->channel = cur_ch;
        req->sec_channel = WIFI_SECOND_CHAN_NONE;
        // Shorter than the hop dwell on purpose. The response arrives in tens of milliseconds and
        // the promiscuous path picks it up regardless; a long hold here would stall the sweep.
        req->wait_time_ms = 250;
        req->no_ack = false;                 // let the MAC do its job — this is the difference
        req->rx_cb = NULL;                   // the promiscuous callback already sees the reply
        req->data_len = blen;
        memcpy(req->data, body, blen);
        if (esp_wifi_action_tx_req(req) == ESP_OK) { poked++; ppap[i].lastPoke = now; ppap[i].qset ^= 1; }
        break;
      }
    }
  }

  drain_frame_notifications(now);

  if (now - lastStat >= 2000) {
    lastStat = now;
    // 448, not 256. Measured worst case — every uint32 counter at 4294967295 — was 363 bytes with
    // NUL before `linkstop=` was added, and that field adds at most 19 more, so 382. `fw=` with a
    // 7-character SHA adds 11, so 393. The same measurement puts the *pre-0x04* line at 307, so
    // 256 was already 51 bytes short of its own worst case before a field was added. snprintf
    // truncates from the tail in silence, and the tail is where `ch=` and `sub=` live. A
    // realistic line is ~236.
    //
    // `fw=` leads, ahead even of the control state, for the same reason the control state leads
    // everything else: the front of the line is the part no truncation can reach, and the whole
    // point of the field is to be readable from a board that may be misbehaving. `run=` is the
    // driver's actual state; `filt=`/`width=` are the *commanded* values, so that a write made
    // while stopped reads back immediately instead of after the next start.
    const uint32_t lastpair = rxlastpair;
#if WLC_HAS_154
    // Read back, not assumed: a listener whose radio could acknowledge is shut down on the spot.
    if (is154 && can_ack_154()) {
      close_154(); want154 = false; wifi_back_154(); err154 = E154_ACK_ON;
    }
    Wlc154Status st = {};
    st.running = is154;
    st.run = gen154;
    st.error = err154;
    if (is154) {
      st.channel = plan154.channels[idx154];
      st.channels = plan154.count;
      st.dwell_ms = plan154.dwell_ms;
      st.received = rx154;
      st.dropped = drop154;
      st.bad_checksum = ieee802154_ll_get_crc_error_cnt();     // cleared by the driver at start
      st.cut_by_link  = ieee802154_ll_get_rx_abort_coex_cnt();
      const uint32_t ran = now - started154;
      st.link_permille = wlc_permille(
          wlc_ble_floor_us(linkBytes154, linkSends154, ran, linkInterval), ran);
      st.can_ack = can_ack_154();
    }
    char sig[256];
    int sigLen = wlc_154_status(sig, sizeof(sig) - 1, st);
    if (sigLen < 0 || sigLen >= int(sizeof(sig)) - 1) sigLen = 0;
    sig[sigLen] = ' '; sig[sigLen + 1] = 0;                    // separates it from the next key
#define WLC_SIG_FMT "%s"
#else
#define WLC_SIG_FMT ""   // an image without the listener sends the line it always sent, byte for byte
#endif
#ifdef WLC_FW_VERSION
    // Images that state a version (the all-in-one and touch builds) also say which product and
    // build they are, right after fw= so a truncated notification still carries them. The app's
    // firmware update check reads these. Measured at 477 bytes with 8-digit traffic counters,
    // under the 510-byte notification at MTU 513. Without WLC_FW_VERSION this compiles to the
    // stable sniffer's line unchanged.
    char msg[640];
    snprintf(msg, sizeof(msg),
             "fw=%s product=%s build=%s version=%s " WLC_SIG_FMT "rxlast=%lu/%lu rxobserved=%lu rxcontract=2 rxerr=%lu rxlen=%lu run=%d poke=%d filt=%lx width=%u "
#else
    char msg[576]; // Includes explicit RX-contract/refusal counters and the sig= block.
    snprintf(msg, sizeof(msg),
             "fw=%s " WLC_SIG_FMT "rxlast=%lu/%lu rxobserved=%lu rxcontract=2 rxerr=%lu rxlen=%lu run=%d poke=%d filt=%lx width=%u "
#endif
             "cap=%lu fwd=%lu txok=%lu txrec=%lu evt=%lu gasResp=%lu gasMine=%lu pp=%d poked=%lu ddrop=%lu rdrop=%lu "
             "odrop=%lu bdrop=%lu nfail=%lu frag=%lu poolmax=%lu chfail=%lu heap=%lu mtu=%u "
             "2.4=%lu 5G=%lu ch=%u sub=%d linkstop=%lu",
             WLC_FW_GIT,
#ifdef WLC_FW_VERSION
             WLC_FW_PRODUCT, WLC_FW_BUILD_DATE, WLC_FW_VERSION,
#endif
#if WLC_HAS_154
             sig,
#endif
             (unsigned long)(lastpair >> 16), (unsigned long)(lastpair & 0xffff), (unsigned long)rxobserved, (unsigned long)rxerr, (unsigned long)rxlen,
             isRun ? 1 : 0, pokeEnable ? 1 : 0, (unsigned long)wantFilt, (unsigned)wantWidth,
             (unsigned long)captured, (unsigned long)fwd, (unsigned long)txok, (unsigned long)txrec, (unsigned long)events, (unsigned long)gasResp,
             (unsigned long)gasMine,
             ppN, (unsigned long)poked, (unsigned long)ddrop, (unsigned long)dropped,
             (unsigned long)odrop, (unsigned long)bdrop, (unsigned long)nfail, (unsigned long)fragged,
             (unsigned long)poolmax, (unsigned long)chfail,
             (unsigned long)esp_get_free_heap_size(), (unsigned)notify_cap() + 3,
             (unsigned long)cap24, (unsigned long)cap5, cur_ch, subscribed?1:0,
             (unsigned long)linkStops);
#if WLC_HAS_154
    // While the listener runs, the Wi-Fi half of the line is all stopped counters and a Wi-Fi
    // `ch=` nobody is on. A shorter line keeps every 802.15.4 field inside a small notification.
    if (is154) {
      snprintf(msg, sizeof(msg),
               "fw=%s %srun=0 txok=%lu nfail=%lu poolmax=%lu heap=%lu mtu=%u sub=%d linkstop=%lu",
               WLC_FW_GIT, sig, (unsigned long)txok, (unsigned long)nfail, (unsigned long)poolmax,
               (unsigned long)esp_get_free_heap_size(), (unsigned)notify_cap() + 3,
               subscribed ? 1 : 0, (unsigned long)linkStops);
    }
#endif
    // HWCDC's default TX ring is 256 bytes, smaller than the BLE status. Keep
    // a complete, compact USB line so bounded logging remains readable.
    char usb[128];
    int usbLen = snprintf(usb, sizeof(usb),
        "fw=%s rxcontract=2 run=%d ch=%u cap=%lu rxerr=%lu rxlen=%lu\n",
        WLC_FW_GIT, isRun ? 1 : 0, cur_ch, (unsigned long)captured,
        (unsigned long)rxerr, (unsigned long)rxlen);
#if WLC_HAS_154
    if (is154) {
      usbLen = snprintf(usb, sizeof(usb), "fw=%s zrun=1 zch=%u zrx=%lu zdrop=%lu zcrc=%lu zcut=%lu zack=%d\n",
          WLC_FW_GIT, st.channel, (unsigned long)st.received, (unsigned long)st.dropped,
          (unsigned long)st.bad_checksum, (unsigned long)st.cut_by_link, st.can_ack ? 1 : 0);
    }
#endif
    if (usbLen > 0 && usbLen < int(sizeof(usb)) && Serial.availableForWrite() >= usbLen) {
      Serial.write((const uint8_t*)usb, size_t(usbLen));
    }
    if (subscribed && statChar) { statChar->setValue((uint8_t*)msg, strlen(msg)); statChar->notify(); }
  }
  delay(1); // RTOS fairness; never spin on exhausted notification buffers.

}
