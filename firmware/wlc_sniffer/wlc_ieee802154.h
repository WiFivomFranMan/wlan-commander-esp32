#pragma once
// IEEE 802.15.4 (Zigbee, Thread) listener: the parts that need no radio.
//
// Record packing, command parsing, the channel list and the status text live here, with no Arduino
// or ESP-IDF include, so `scripts/check-c5-ieee802154.py` compiles this exact file on the host and
// core's parser is tested against bytes this code packed. The driver calls are in the sketch.
//
// An image that does not copy this file beside the sketch simply has no 802.15.4 mode: the sketch
// tests `__has_include`. The all-in-one and touch images are in that position today, and their
// status line therefore carries no `sig=`.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// ---- the record -----------------------------------------------------------------------------
//
// Travels as an ordinary whole-frame record on the frame characteristic, `[u16 LE length][payload]`,
// so batching, back-pressure and retry are the ones the Wi-Fi path already uses. The payload:
//
//    0      marker 0xE1. A radiotap header starts with 0x00, so byte 0 alone tells the two apart.
//    1      header length H, 21 today. A later image may append fields; a reader skips to H.
//    2      kind: 1 = IEEE 802.15.4 frame
//    3      flags: bit 0 = the radio checked the frame's checksum and it passed
//    4      channel, 11..26
//    5      received level, int8, dBm as the chip reports it (nobody has calibrated it)
//    6      link quality, 0..255
//    7      MAC frame length M without its checksum, 1..125. Always equals record length - H.
//    8..11  sequence, u32 LE. Counts every frame the radio handed over, sent or not, so a gap is
//           a frame this board received and had no room for.
//   12..19  arrival time, u64 LE, microseconds since the board started (start-of-frame delimiter)
//   20      run, the low byte of zgen=. A record still in flight from the previous run says so.
//    H..    the MAC frame, checksum removed
static constexpr uint8_t  WLC_SIG_MARKER        = 0xE1;
static constexpr uint8_t  WLC_SIG_HEADER_BYTES  = 21;
static constexpr uint8_t  WLC_SIG_KIND_154      = 1;
static constexpr uint8_t  WLC_SIG_FLAG_FCS_OK   = 0x01;
static constexpr uint8_t  WLC_154_CH_MIN        = 11;
static constexpr uint8_t  WLC_154_CH_MAX        = 26;
static constexpr int      WLC_154_CHANNELS      = 16;
static constexpr uint8_t  WLC_154_FCS_BYTES     = 2;
static constexpr uint8_t  WLC_154_MAX_PSDU      = 127;

// The driver hands over `[length][MAC frame][RSSI][LQI]`: the length counts the two checksum
// bytes, and those two bytes hold RSSI and LQI instead. So the MAC frame is length - 2, and the
// tail must never be forwarded as if it were a checksum.
constexpr int wlc_154_mac_length(uint8_t driver_length) {
  return (driver_length > WLC_154_FCS_BYTES && driver_length <= WLC_154_MAX_PSDU)
      ? driver_length - WLC_154_FCS_BYTES : 0;
}

// Those last two bytes: the level and link quality of this very frame. The driver's own
// `frame_info` is not refreshed for a frame it finds while stopping to change channel, so it can
// hold another frame's level and channel. The frame and the channel register cannot.
inline int8_t  wlc_154_rssi(const uint8_t* frame) { return static_cast<int8_t>(frame[frame[0] - 1]); }
inline uint8_t wlc_154_lqi(const uint8_t* frame)  { return frame[frame[0]]; }

constexpr bool wlc_154_channel_ok(uint8_t ch) { return ch >= WLC_154_CH_MIN && ch <= WLC_154_CH_MAX; }

// The channel register holds MHz above 2402: 3 is channel 11 (2405 MHz), 78 is channel 26. 0 = not
// on a channel.
constexpr uint8_t wlc_154_channel_from_register(uint8_t mhz) {
  return (mhz >= 3 && mhz <= 78 && (mhz - 3) % 5 == 0)
      ? static_cast<uint8_t>((mhz - 3) / 5 + WLC_154_CH_MIN) : 0;
}

// Writes the 21-byte header. `mac_length` is wlc_154_mac_length()'s nonzero answer.
inline int wlc_154_pack_header(uint8_t* out, uint8_t channel, int8_t rssi, uint8_t lqi,
                               uint8_t mac_length, uint32_t sequence, uint64_t time_us,
                               uint8_t run) {
  out[0] = WLC_SIG_MARKER;
  out[1] = WLC_SIG_HEADER_BYTES;
  out[2] = WLC_SIG_KIND_154;
  out[3] = WLC_SIG_FLAG_FCS_OK;  // the driver delivers no frame whose checksum failed
  out[4] = channel;
  out[5] = static_cast<uint8_t>(rssi);
  out[6] = lqi;
  out[7] = mac_length;
  for (int i = 0; i < 4; ++i) out[8 + i]  = static_cast<uint8_t>(sequence >> (8 * i));
  for (int i = 0; i < 8; ++i) out[12 + i] = static_cast<uint8_t>(time_us >> (8 * i));
  out[20] = run;
  return WLC_SIG_HEADER_BYTES;
}

// ---- commands -------------------------------------------------------------------------------
//
//   0x0A  [u16 LE dwell ms][channel]…   channel list and dwell. 1..16 channels, each 11..26.
//   0x0B  [0|1]                         stop / start listening
//
// Anything malformed is a no-op that leaves the previous settings in force.
// The settings in force are always readable back from the status line (zn=, zdwell=).
static constexpr uint8_t  WLC_CMD_154_SETUP     = 0x0A;
static constexpr uint8_t  WLC_CMD_154_RUN       = 0x0B;
static constexpr uint16_t WLC_154_DWELL_DEFAULT = 500;
static constexpr uint16_t WLC_154_DWELL_MIN     = 20;
static constexpr uint16_t WLC_154_DWELL_MAX     = 60000;

struct Wlc154Plan {
  uint8_t  channels[WLC_154_CHANNELS];
  uint8_t  count;
  uint16_t dwell_ms;
};

inline Wlc154Plan wlc_154_default_plan() {
  Wlc154Plan p = {};
  for (int i = 0; i < WLC_154_CHANNELS; ++i) p.channels[i] = WLC_154_CH_MIN + i;
  p.count = WLC_154_CHANNELS;
  p.dwell_ms = WLC_154_DWELL_DEFAULT;
  return p;
}

// `d` includes the opcode. Returns false, touching nothing, unless the whole write is usable: one
// bad channel refuses the list, because a board listening to half of what was asked for looks like
// a board that heard nothing on the rest.
inline bool wlc_154_parse_setup(const uint8_t* d, size_t n, Wlc154Plan* out) {
  if (n < 4 || d[0] != WLC_CMD_154_SETUP) return false;
  const uint16_t dwell = static_cast<uint16_t>(d[1] | (d[2] << 8));
  if (dwell < WLC_154_DWELL_MIN || dwell > WLC_154_DWELL_MAX) return false;
  Wlc154Plan p = {};
  p.dwell_ms = dwell;
  uint32_t seen = 0;
  for (size_t i = 3; i < n; ++i) {
    if (!wlc_154_channel_ok(d[i])) return false;
    const uint32_t bit = 1u << (d[i] - WLC_154_CH_MIN);
    if (seen & bit) continue;
    seen |= bit;
    p.channels[p.count++] = d[i];
  }
  *out = p;
  return true;
}

// ---- the radio time the Bluetooth link takes ------------------------------------------------
//
// One 2.4 GHz front end serves both, and 802.15.4 receive has the lowest priority on this chip
// (ESP-IDF 5.5.5, docs/en/api-guides/coexist.rst). So while this board talks to the phone it is
// deaf. Nothing on the chip reports that time, so this computes the least it can have been, from
// what was sent: 2M PHY, 251-byte link packets, no retransmissions, one exchange per connection
// interval. The true figure is higher, and the status line and docs call it "at least".
//
//   interval exchange (2M): 44 us empty packet, 150 us gap, 44 us reply           = 238 us
//   data packet (2M):       (11 + payload) * 4 us, 150 us gap, 44 us reply, 150 us gap
inline uint64_t wlc_ble_floor_us(uint64_t value_bytes, uint32_t notifications,
                                 uint32_t elapsed_ms, uint16_t interval_1250us) {
  const uint64_t link_bytes = value_bytes + 7ull * notifications;  // 3 ATT + 4 L2CAP each
  uint64_t packets = (link_bytes + 250) / 251;
  if (packets < notifications) packets = notifications;
  const uint64_t events = interval_1250us
      ? (uint64_t)elapsed_ms * 1000 / ((uint64_t)interval_1250us * 1250) : 0;
  return events * 238 + link_bytes * 4 + packets * (11 * 4 + 150 + 44 + 150);
}

// Tenths of a percent, 0..1000.
inline unsigned wlc_permille(uint64_t part_us, uint32_t elapsed_ms) {
  if (!elapsed_ms) return 0;
  const uint64_t p = part_us / elapsed_ms;  // us per ms is already per mille
  return p > 1000 ? 1000u : (unsigned)p;
}

// ---- status ---------------------------------------------------------------------------------
struct Wlc154Status {
  bool     running;
  uint32_t run;              // counts start commands since power-on, so a reader can tell the
                             // answer to its own start from a line about an earlier one
  uint8_t  channel;          // where the radio is now, 0 when not running
  uint8_t  channels;         // how many channels it is hopping
  uint16_t dwell_ms;
  uint32_t received;         // frames the radio handed over
  uint32_t dropped;          // of those, no room left to queue them for the phone
  uint32_t bad_checksum;     // hardware count; these frames are never handed over
  uint32_t cut_by_link;      // hardware count: receptions the coexistence arbiter broke off
  unsigned link_permille;    // wlc_ble_floor_us(), at least
  bool     can_ack;          // read back from the radio; must be false
  uint32_t error;            // 0, or why the last start or stop failed
};

// The capability token is sent whether or not the mode is running: it is how the app learns the
// board has a receiver at all. `sig=` follows the contract in 72-radio-signal-sources.md.
inline int wlc_154_status(char* out, size_t cap, const Wlc154Status& s) {
  if (!s.running) {
    return snprintf(out, cap, "sig=ieee802154 zrun=0 zgen=%lu zerr=%lu",
                    (unsigned long)s.run, (unsigned long)s.error);
  }
  return snprintf(out, cap,
      "sig=ieee802154 zrun=1 zgen=%lu zerr=%lu zch=%u zn=%u zdwell=%u zrx=%lu zdrop=%lu "
      "zcrc=%lu zcut=%lu zlink=%u zack=%d",
      (unsigned long)s.run, (unsigned long)s.error, s.channel, s.channels, s.dwell_ms, (unsigned long)s.received, (unsigned long)s.dropped,
      (unsigned long)s.bad_checksum, (unsigned long)s.cut_by_link, s.link_permille,
      s.can_ack ? 1 : 0);
}
