/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ssh_server.h"

#if WLC_TARGET_S3
#include <esp_heap_caps.h>
#endif

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>

#if WLC_TARGET_HOST
  #include <arpa/inet.h>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <sys/select.h>
  #include <sys/socket.h>
  #include <unistd.h>
#else
  #include <Arduino.h>
  #include <freertos/FreeRTOS.h>
  #include <freertos/task.h>
  #include <lwip/inet.h>
  #include <lwip/netdb.h>
  #include <lwip/sockets.h>
  #include <sys/select.h>
#endif

namespace wlc {

namespace {

constexpr uint8_t SSH_MSG_DISCONNECT = 1;
constexpr uint8_t SSH_MSG_IGNORE = 2;
constexpr uint8_t SSH_MSG_UNIMPLEMENTED = 3;
constexpr uint8_t SSH_MSG_DEBUG = 4;
constexpr uint8_t SSH_MSG_SERVICE_REQUEST = 5;
constexpr uint8_t SSH_MSG_SERVICE_ACCEPT = 6;
constexpr uint8_t SSH_MSG_EXT_INFO = 7;
constexpr uint8_t SSH_MSG_KEXINIT = 20;
constexpr uint8_t SSH_MSG_NEWKEYS = 21;
constexpr uint8_t SSH_MSG_KEX_ECDH_INIT = 30;
constexpr uint8_t SSH_MSG_KEX_ECDH_REPLY = 31;
constexpr uint8_t SSH_MSG_USERAUTH_REQUEST = 50;
constexpr uint8_t SSH_MSG_USERAUTH_FAILURE = 51;
constexpr uint8_t SSH_MSG_USERAUTH_SUCCESS = 52;
constexpr uint8_t SSH_MSG_USERAUTH_PK_OK = 60;
constexpr uint8_t SSH_MSG_GLOBAL_REQUEST = 80;
constexpr uint8_t SSH_MSG_REQUEST_FAILURE = 82;
constexpr uint8_t SSH_MSG_CHANNEL_OPEN = 90;
constexpr uint8_t SSH_MSG_CHANNEL_OPEN_CONFIRMATION = 91;
constexpr uint8_t SSH_MSG_CHANNEL_OPEN_FAILURE = 92;
constexpr uint8_t SSH_MSG_CHANNEL_WINDOW_ADJUST = 93;
constexpr uint8_t SSH_MSG_CHANNEL_DATA = 94;
constexpr uint8_t SSH_MSG_CHANNEL_EXTENDED_DATA = 95;
constexpr uint8_t SSH_MSG_CHANNEL_EOF = 96;
constexpr uint8_t SSH_MSG_CHANNEL_CLOSE = 97;
constexpr uint8_t SSH_MSG_CHANNEL_REQUEST = 98;
constexpr uint8_t SSH_MSG_CHANNEL_SUCCESS = 99;
constexpr uint8_t SSH_MSG_CHANNEL_FAILURE = 100;

constexpr uint32_t kMaxSshPacketLen = 35000;
constexpr uint32_t kLocalWindowInit = 65536;
constexpr uint32_t kLocalMaxPacket = 8192;
// Other programs recognise a console by this line as well. Never change it.
const char* kServerBanner = "SSH-2.0-WLANCommander_1.0";

void close_sock(int fd) {
  if (fd >= 0) {
#if WLC_TARGET_HOST
    ::close(fd);
#else
    ::lwip_close(fd);
#endif
  }
}

// Reads for a moment until the client has closed its side, then closes. Closing a socket that still
// has unread bytes sends a RST instead of a FIN, and the client reports "Connection reset" in place
// of a clean end of session. This closes without shutdown() on purpose. It was tried on a board with
// several sessions; keep it that way.
void graceful_close_sock(int fd) {
  if (fd < 0) return;
  const uint64_t deadline = monotonic_ms() + 500;
  uint8_t scratch[256];
  while (monotonic_ms() < deadline) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    struct timeval tv{0, 50000};
    int r = ::select(fd + 1, &rfds, nullptr, nullptr, &tv);
    if (r < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (r == 0) continue;
    ssize_t n = ::recv(fd, scratch, sizeof(scratch), 0);
    if (n <= 0) break;
  }
  close_sock(fd);
}

void write_u32_be_to(uint8_t* dst, uint32_t v) {
  dst[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
  dst[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
  dst[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
  dst[3] = static_cast<uint8_t>(v & 0xFF);
}

uint32_t read_u32_be_from(const uint8_t* src) {
  return (static_cast<uint32_t>(src[0]) << 24) |
         (static_cast<uint32_t>(src[1]) << 16) |
         (static_cast<uint32_t>(src[2]) << 8) |
         static_cast<uint32_t>(src[3]);
}

class WireWriter {
 public:
  void u8(uint8_t v) { buf_.push_back(v); }
  void bool_u8(bool b) { buf_.push_back(b ? 1 : 0); }
  void u32(uint32_t v) {
    uint8_t b[4];
    write_u32_be_to(b, v);
    buf_.insert(buf_.end(), b, b + 4);
  }
  void bytes(const uint8_t* p, size_t len) {
    if (len > 0) buf_.insert(buf_.end(), p, p + len);
  }
  void str(const std::string& s) {
    u32(static_cast<uint32_t>(s.size()));
    bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
  }
  void raw_str(const std::vector<uint8_t>& v) {
    u32(static_cast<uint32_t>(v.size()));
    bytes(v.data(), v.size());
  }
  void mpint_unsigned(const uint8_t* raw, size_t len) {
    size_t i = 0;
    while (i < len && raw[i] == 0) ++i;
    if (i == len) {
      u32(0);
      return;
    }
    bool need_zero = (raw[i] & 0x80) != 0;
    uint32_t total = static_cast<uint32_t>(len - i + (need_zero ? 1 : 0));
    u32(total);
    if (need_zero) u8(0);
    bytes(raw + i, len - i);
  }
  const std::vector<uint8_t>& data() const { return buf_; }
  std::vector<uint8_t> take() { return std::move(buf_); }

 private:
  std::vector<uint8_t> buf_;
};

class WireReader {
 public:
  WireReader(const uint8_t* p, size_t len) : p_(p), len_(len) {}
  size_t remaining() const { return len_ - off_; }
  bool u8(uint8_t& out) {
    if (remaining() < 1) return false;
    out = p_[off_++];
    return true;
  }
  bool bool_u8(bool& out) {
    uint8_t b = 0;
    if (!u8(b)) return false;
    out = (b != 0);
    return true;
  }
  bool u32(uint32_t& out) {
    if (remaining() < 4) return false;
    out = read_u32_be_from(p_ + off_);
    off_ += 4;
    return true;
  }
  bool skip(size_t n) {
    if (remaining() < n) return false;
    off_ += n;
    return true;
  }
  bool str(std::string& out) {
    uint32_t l = 0;
    if (!u32(l) || l > remaining()) return false;
    out.assign(reinterpret_cast<const char*>(p_ + off_), l);
    off_ += l;
    return true;
  }
  bool bytes_vec(std::vector<uint8_t>& out) {
    uint32_t l = 0;
    if (!u32(l) || l > remaining()) return false;
    out.assign(p_ + off_, p_ + off_ + l);
    off_ += l;
    return true;
  }

 private:
  const uint8_t* p_;
  size_t len_;
  size_t off_ = 0;
};

std::vector<std::string> split_csv(const std::string& csv) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (pos <= csv.size()) {
    size_t comma = csv.find(',', pos);
    if (comma == std::string::npos) {
      if (pos < csv.size()) out.push_back(csv.substr(pos));
      break;
    }
    out.push_back(csv.substr(pos, comma - pos));
    pos = comma + 1;
  }
  return out;
}

std::string pick_first_match(const std::string& client_csv, const std::vector<std::string>& server_supported) {
  for (const auto& c : split_csv(client_csv)) {
    for (const auto& s : server_supported) {
      if (c == s) return c;
    }
  }
  return "";
}

bool csv_contains(const std::string& csv, const std::string& needle) {
  for (const auto& item : split_csv(csv)) {
    if (item == needle) return true;
  }
  return false;
}

std::vector<std::string> tokenize_shell_args(const std::string& cmd) {
  std::vector<std::string> tokens;
  std::string cur;
  bool in_single = false;
  bool in_double = false;
  bool has_token = false;

  for (size_t i = 0; i < cmd.size(); ++i) {
    char c = cmd[i];
    if (in_single) {
      if (c == '\'') {
        in_single = false;
      } else {
        cur.push_back(c);
      }
      has_token = true;
    } else if (in_double) {
      if (c == '"') {
        in_double = false;
      } else if (c == '\\' && i + 1 < cmd.size()) {
        cur.push_back(cmd[++i]);
      } else {
        cur.push_back(c);
      }
      has_token = true;
    } else {
      if (std::isspace(static_cast<unsigned char>(c))) {
        if (has_token) {
          tokens.push_back(cur);
          cur.clear();
          has_token = false;
        }
      } else if (c == '\'') {
        in_single = true;
        has_token = true;
      } else if (c == '"') {
        in_double = true;
        has_token = true;
      } else if (c == '\\' && i + 1 < cmd.size()) {
        cur.push_back(cmd[++i]);
        has_token = true;
      } else {
        cur.push_back(c);
        has_token = true;
      }
    }
  }
  if (has_token) tokens.push_back(cur);
  return tokens;
}

enum class CipherSuite {
  None,
  ChaCha20Poly1305,
  Aes256CtrHmacSha256,
  Aes128CtrHmacSha256,
};

struct DirectionCrypto {
  CipherSuite suite = CipherSuite::None;
  uint8_t chacha_key[64]{};
  AesCtrStream aes_ctr;
  uint8_t mac_key[32]{};
  uint32_t seqnr = 0;

  ~DirectionCrypto() {
    secure_zero(chacha_key, sizeof(chacha_key));
    secure_zero(mac_key, sizeof(mac_key));
  }
};

class SshSessionRunner {
 public:
  SshSessionRunner(int fd, std::string peer_ip, const SshServerDeps& deps, const std::atomic<bool>& server_running)
      : fd_(fd), peer_ip_(std::move(peer_ip)), deps_(deps), server_running_(server_running) {}

  ~SshSessionRunner() {
    detach_serial_listener();
  }

  void run() {
    int one = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    if (!exchange_banners()) return;
    if (!perform_kex(true)) return;
    if (!perform_userauth()) return;
    run_connection_loop();
    await_peer_channel_close(2000);
  }

 private:
  int fd_;
  std::string peer_ip_;
  const SshServerDeps& deps_;
  const std::atomic<bool>& server_running_;

  std::string client_banner_;
  std::string server_banner_ = kServerBanner;
  std::vector<uint8_t> server_kexinit_payload_;
  std::vector<uint8_t> client_kexinit_payload_;
  std::vector<uint8_t> session_id_;

  DirectionCrypto tx_crypto_;
  DirectionCrypto rx_crypto_;
  CipherSuite negotiated_c2s_ = CipherSuite::None;
  CipherSuite negotiated_s2c_ = CipherSuite::None;
  bool client_wants_ext_info_ = false;

  // Userauth state
  std::string authed_user_;
  std::string authed_role_;
  std::string user_target_port_;

  // Channel state (single session channel)
  bool ch_open_ = false;
  uint32_t ch_local_id_ = 0;
  uint32_t ch_remote_id_ = 0;
  uint32_t ch_remote_window_ = 0;
  uint32_t ch_remote_max_pkt_ = 32768;
  uint32_t ch_local_window_ = kLocalWindowInit;
  bool ch_eof_sent_ = false;
  bool ch_close_sent_ = false;
  bool ch_remote_eof_ = false;
  bool ch_remote_close_ = false;

  enum class Mode { Idle, Shell, Picocom };
  Mode mode_ = Mode::Idle;
  std::string active_port_;
  bool shell_menu_armed_ = false;
  enum class LockStep { None, Choice, Pin, PinAgain };
  LockStep lock_step_ = LockStep::None;
  std::string screen_pin_, screen_pin_again_;
  int serial_listener_id_ = -1;
  std::mutex serial_rx_mu_;
  std::string serial_rx_pending_;

  bool send_all(const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len && server_running_.load()) {
      ssize_t n = ::send(fd_, data + sent, len - sent, 0);
      if (n > 0) {
        sent += static_cast<size_t>(n);
      } else if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd_, &wfds);
        struct timeval tv{0, 25000};
        ::select(fd_ + 1, nullptr, &wfds, nullptr, &tv);
      } else {
        return false;
      }
    }
    return sent == len;
  }

  bool recv_exact_timeout(uint8_t* dst, size_t len, int timeout_ms) {
    size_t got = 0;
    uint64_t deadline = monotonic_ms() + static_cast<uint64_t>(timeout_ms);
    while (got < len && server_running_.load()) {
      fd_set rfds;
      FD_ZERO(&rfds);
      FD_SET(fd_, &rfds);
      struct timeval tv{0, 25000};
      int r = ::select(fd_ + 1, &rfds, nullptr, nullptr, &tv);
      if (r < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      if (r == 0) {
        if (monotonic_ms() >= deadline) return false;
        continue;
      }
      ssize_t n = ::recv(fd_, dst + got, len - got, 0);
      if (n > 0) {
        got += static_cast<size_t>(n);
      } else if (n == 0) {
        return false;
      } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
        return false;
      }
    }
    return got == len;
  }

  bool socket_readable_within(int wait_ms) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd_, &rfds);
    struct timeval tv{wait_ms / 1000, (wait_ms % 1000) * 1000};
    int r = ::select(fd_ + 1, &rfds, nullptr, nullptr, &tv);
    return r > 0 && FD_ISSET(fd_, &rfds);
  }

  bool exchange_banners() {
    std::string out = server_banner_ + "\r\n";
    if (!send_all(reinterpret_cast<const uint8_t*>(out.data()), out.size())) return false;

    for (int line_idx = 0; line_idx < 8; ++line_idx) {
      std::string line;
      bool saw_nl = false;
      while (line.size() < 255) {
        uint8_t c = 0;
        if (!recv_exact_timeout(&c, 1, 10000)) return false;
        if (c == '\n') {
          saw_nl = true;
          break;
        }
        if (c == '\0') return false;
        if (c != '\r') line.push_back(static_cast<char>(c));
      }
      if (!saw_nl) return false;
      if (line.rfind("SSH-2.0-", 0) == 0) {
        client_banner_ = line;
        return true;
      }
    }
    return false;
  }

  bool send_packet(const std::vector<uint8_t>& payload) {
    if (payload.empty() || payload.size() > kMaxSshPacketLen) return false;

    if (tx_crypto_.suite == CipherSuite::ChaCha20Poly1305) {
      // Pad (1 + payload_len + pad_len) to multiple of 8, pad_len >= 4
      size_t rem = (1 + payload.size()) % 8;
      uint8_t pad_len = static_cast<uint8_t>((8 - rem) % 8);
      if (pad_len < 4) pad_len = static_cast<uint8_t>(pad_len + 8);
      uint32_t pkt_len = static_cast<uint32_t>(1 + payload.size() + pad_len);

      uint8_t len_be[4];
      write_u32_be_to(len_be, pkt_len);
      std::vector<uint8_t> plain(pkt_len);
      plain[0] = pad_len;
      std::memcpy(plain.data() + 1, payload.data(), payload.size());
      random_bytes(plain.data() + 1 + payload.size(), pad_len);

      std::vector<uint8_t> sealed;
      if (!openssh_chachapoly_seal(tx_crypto_.chacha_key, tx_crypto_.seqnr, len_be,
                                   plain.data(), plain.size(), sealed)) {
        return false;
      }
      tx_crypto_.seqnr += 1;
      return send_all(sealed.data(), sealed.size());
    }

    size_t block = (tx_crypto_.suite == CipherSuite::None) ? 8 : 16;
    size_t unpadded = 4 + 1 + payload.size();
    uint8_t pad_len = static_cast<uint8_t>((block - (unpadded % block)) % block);
    if (pad_len < 4) pad_len = static_cast<uint8_t>(pad_len + block);
    uint32_t pkt_len = static_cast<uint32_t>(1 + payload.size() + pad_len);

    std::vector<uint8_t> pkt(4 + pkt_len);
    write_u32_be_to(pkt.data(), pkt_len);
    pkt[4] = pad_len;
    std::memcpy(pkt.data() + 5, payload.data(), payload.size());
    random_bytes(pkt.data() + 5 + payload.size(), pad_len);

    if (tx_crypto_.suite == CipherSuite::None) {
      tx_crypto_.seqnr += 1;
      return send_all(pkt.data(), pkt.size());
    }

    // AES-CTR + non-ETM hmac-sha2-256: MAC over (uint32_be(seqnr) || unencrypted pkt)
    std::vector<uint8_t> mac_in(4 + pkt.size());
    write_u32_be_to(mac_in.data(), tx_crypto_.seqnr);
    std::memcpy(mac_in.data() + 4, pkt.data(), pkt.size());
    uint8_t mac[32]{};
    hmac_sha256(tx_crypto_.mac_key, 32, mac_in.data(), mac_in.size(), mac);

    std::vector<uint8_t> enc(pkt.size() + 32);
    if (!tx_crypto_.aes_ctr.crypt(pkt.data(), enc.data(), pkt.size())) return false;
    std::memcpy(enc.data() + pkt.size(), mac, 32);
    tx_crypto_.seqnr += 1;
    return send_all(enc.data(), enc.size());
  }

  bool recv_packet(std::vector<uint8_t>& out_payload, int timeout_ms = 10000) {
    out_payload.clear();

    if (rx_crypto_.suite == CipherSuite::ChaCha20Poly1305) {
      uint8_t enc_len[4];
      if (!recv_exact_timeout(enc_len, 4, timeout_ms)) return false;
      uint8_t dec_len[4];
      if (!openssh_chachapoly_decrypt_len(rx_crypto_.chacha_key, rx_crypto_.seqnr, enc_len, dec_len)) {
        return false;
      }
      uint32_t pkt_len = read_u32_be_from(dec_len);
      if (pkt_len < 5 || pkt_len > kMaxSshPacketLen) return false;

      std::vector<uint8_t> rest(pkt_len + 16);
      if (!recv_exact_timeout(rest.data(), rest.size(), timeout_ms)) return false;

      std::vector<uint8_t> plain;
      if (!openssh_chachapoly_open(rx_crypto_.chacha_key, rx_crypto_.seqnr,
                                   enc_len, rest.data(), pkt_len, rest.data() + pkt_len, plain)) {
        return false;
      }
      rx_crypto_.seqnr += 1;
      uint8_t pad_len = plain[0];
      if (pad_len < 4 || static_cast<size_t>(pad_len) + 1 > plain.size()) return false;
      size_t payload_len = plain.size() - 1 - pad_len;
      out_payload.assign(plain.begin() + 1, plain.begin() + 1 + payload_len);
      return true;
    }

    if (rx_crypto_.suite == CipherSuite::None) {
      uint8_t len_be[4];
      if (!recv_exact_timeout(len_be, 4, timeout_ms)) return false;
      uint32_t pkt_len = read_u32_be_from(len_be);
      if (pkt_len < 5 || pkt_len > kMaxSshPacketLen || ((4 + pkt_len) % 8) != 0) return false;
      std::vector<uint8_t> body(pkt_len);
      if (!recv_exact_timeout(body.data(), body.size(), timeout_ms)) return false;
      rx_crypto_.seqnr += 1;
      uint8_t pad_len = body[0];
      if (pad_len < 4 || static_cast<size_t>(pad_len) + 1 > body.size()) return false;
      out_payload.assign(body.begin() + 1, body.end() - pad_len);
      return true;
    }

    // AES-CTR + non-ETM hmac-sha2-256: decrypt first 16B block to inspect packet_length
    uint8_t blk0_enc[16], blk0_dec[16];
    if (!recv_exact_timeout(blk0_enc, 16, timeout_ms)) return false;
    if (!rx_crypto_.aes_ctr.crypt(blk0_enc, blk0_dec, 16)) return false;

    uint32_t pkt_len = read_u32_be_from(blk0_dec);
    if (pkt_len < 12 || pkt_len > kMaxSshPacketLen || ((4 + pkt_len) % 16) != 0) return false;

    size_t rem_ct = (4 + pkt_len) - 16;
    std::vector<uint8_t> tail(rem_ct + 32);
    if (!recv_exact_timeout(tail.data(), tail.size(), timeout_ms)) return false;

    std::vector<uint8_t> plain(4 + pkt_len);
    std::memcpy(plain.data(), blk0_dec, 16);
    if (rem_ct > 0) {
      if (!rx_crypto_.aes_ctr.crypt(tail.data(), plain.data() + 16, rem_ct)) return false;
    }

    std::vector<uint8_t> mac_in(4 + plain.size());
    write_u32_be_to(mac_in.data(), rx_crypto_.seqnr);
    std::memcpy(mac_in.data() + 4, plain.data(), plain.size());
    uint8_t expected_mac[32]{};
    hmac_sha256(rx_crypto_.mac_key, 32, mac_in.data(), mac_in.size(), expected_mac);
    if (!constant_time_eq(expected_mac, tail.data() + rem_ct, 32)) {
      return false;
    }

    rx_crypto_.seqnr += 1;
    uint8_t pad_len = plain[4];
    if (pad_len < 4 || static_cast<size_t>(pad_len) + 5 > plain.size()) return false;
    out_payload.assign(plain.begin() + 5, plain.end() - pad_len);
    return true;
  }

  std::vector<uint8_t> derive_key_rfc4253(const std::vector<uint8_t>& k_mpint,
                                          const uint8_t h[32],
                                          char letter,
                                          size_t needed_len) const {
    std::vector<uint8_t> seed;
    seed.reserve(k_mpint.size() + 32 + 1 + session_id_.size());
    seed.insert(seed.end(), k_mpint.begin(), k_mpint.end());
    seed.insert(seed.end(), h, h + 32);
    seed.push_back(static_cast<uint8_t>(letter));
    seed.insert(seed.end(), session_id_.begin(), session_id_.end());

    std::vector<uint8_t> out;
    uint8_t digest[32]{};
    sha256(seed.data(), seed.size(), digest);
    out.insert(out.end(), digest, digest + 32);

    while (out.size() < needed_len) {
      std::vector<uint8_t> next_in;
      next_in.reserve(k_mpint.size() + 32 + out.size());
      next_in.insert(next_in.end(), k_mpint.begin(), k_mpint.end());
      next_in.insert(next_in.end(), h, h + 32);
      next_in.insert(next_in.end(), out.begin(), out.end());
      sha256(next_in.data(), next_in.size(), digest);
      out.insert(out.end(), digest, digest + 32);
    }
    out.resize(needed_len);
    return out;
  }

  static CipherSuite suite_from_name(const std::string& name) {
    if (name == "chacha20-poly1305@openssh.com") return CipherSuite::ChaCha20Poly1305;
    if (name == "aes256-ctr") return CipherSuite::Aes256CtrHmacSha256;
    if (name == "aes128-ctr") return CipherSuite::Aes128CtrHmacSha256;
    return CipherSuite::None;
  }

  bool perform_kex(bool send_kexinit_first) {
    if (send_kexinit_first) {
      WireWriter w;
      w.u8(SSH_MSG_KEXINIT);
      uint8_t cookie[16];
      random_bytes(cookie, sizeof(cookie));
      w.bytes(cookie, sizeof(cookie));
      w.str("curve25519-sha256,curve25519-sha256@libssh.org");
      w.str("ssh-ed25519");
      w.str("chacha20-poly1305@openssh.com,aes256-ctr,aes128-ctr");
      w.str("chacha20-poly1305@openssh.com,aes256-ctr,aes128-ctr");
      w.str("hmac-sha2-256");
      w.str("hmac-sha2-256");
      w.str("none");
      w.str("none");
      w.str("");
      w.str("");
      w.bool_u8(false);
      w.u32(0);
      server_kexinit_payload_ = w.take();
      if (!send_packet(server_kexinit_payload_)) return false;

      if (!recv_packet(client_kexinit_payload_)) return false;
      if (client_kexinit_payload_.empty() || client_kexinit_payload_[0] != SSH_MSG_KEXINIT) return false;
    }

    // Parse client KEXINIT
    WireReader r(client_kexinit_payload_.data(), client_kexinit_payload_.size());
    uint8_t msg = 0;
    if (!r.u8(msg) || msg != SSH_MSG_KEXINIT || !r.skip(16)) return false;
    std::string kex_algos, host_algos, enc_c2s, enc_s2c, mac_c2s, mac_s2c, comp_c2s, comp_s2c;
    if (!r.str(kex_algos) || !r.str(host_algos) ||
        !r.str(enc_c2s) || !r.str(enc_s2c) ||
        !r.str(mac_c2s) || !r.str(mac_s2c) ||
        !r.str(comp_c2s) || !r.str(comp_s2c)) {
      return false;
    }
    client_wants_ext_info_ = csv_contains(kex_algos, "ext-info-c");

    std::string kex_chosen = pick_first_match(kex_algos, {"curve25519-sha256", "curve25519-sha256@libssh.org"});
    std::string host_chosen = pick_first_match(host_algos, {"ssh-ed25519"});
    std::string c2s_chosen = pick_first_match(enc_c2s, {"chacha20-poly1305@openssh.com", "aes256-ctr", "aes128-ctr"});
    std::string s2c_chosen = pick_first_match(enc_s2c, {"chacha20-poly1305@openssh.com", "aes256-ctr", "aes128-ctr"});
    if (kex_chosen.empty() || host_chosen.empty() || c2s_chosen.empty() || s2c_chosen.empty()) {
      return false;
    }
    if (c2s_chosen != "chacha20-poly1305@openssh.com" && pick_first_match(mac_c2s, {"hmac-sha2-256"}).empty()) return false;
    if (s2c_chosen != "chacha20-poly1305@openssh.com" && pick_first_match(mac_s2c, {"hmac-sha2-256"}).empty()) return false;
    if (pick_first_match(comp_c2s, {"none"}).empty() || pick_first_match(comp_s2c, {"none"}).empty()) return false;

    negotiated_c2s_ = suite_from_name(c2s_chosen);
    negotiated_s2c_ = suite_from_name(s2c_chosen);

    // Wait for SSH_MSG_KEX_ECDH_INIT
    std::vector<uint8_t> pkt;
    if (!recv_packet(pkt)) return false;
    WireReader kr(pkt.data(), pkt.size());
    uint8_t kmsg = 0;
    std::vector<uint8_t> q_c;
    if (!kr.u8(kmsg) || kmsg != SSH_MSG_KEX_ECDH_INIT || !kr.bytes_vec(q_c) || q_c.size() != 32) {
      return false;
    }

    uint8_t q_s[32]{};
    uint8_t d_s[32]{};
    uint8_t shared[32]{};
    if (!x25519_keypair(q_s, d_s)) return false;
    bool shared_ok = x25519_shared_secret(d_s, q_c.data(), shared);
    secure_zero(d_s, sizeof(d_s));
    if (!shared_ok) {
      secure_zero(shared, sizeof(shared));
      return false;
    }

    if (!deps_.cfg) {
      secure_zero(shared, sizeof(shared));
      return false;
    }
    Ed25519Keypair hk = deps_.cfg->host_keypair();
    if (!hk.valid) {
      hk.clear();
      secure_zero(shared, sizeof(shared));
      return false;
    }
    std::vector<uint8_t> k_s = openssh_ed25519_wire_blob(hk.pk.data());

    WireWriter kw;
    kw.mpint_unsigned(shared, 32);
    std::vector<uint8_t> k_mpint = kw.take();
    secure_zero(shared, sizeof(shared));

    // Exchange hash H = SHA256(V_C || V_S || I_C || I_S || K_S || Q_C || Q_S || K)
    WireWriter hw;
    hw.str(client_banner_);
    hw.str(server_banner_);
    hw.raw_str(client_kexinit_payload_);
    hw.raw_str(server_kexinit_payload_);
    hw.raw_str(k_s);
    hw.raw_str(q_c);
    hw.u32(32);
    hw.bytes(q_s, 32);
    hw.bytes(k_mpint.data(), k_mpint.size());
    std::vector<uint8_t> h_input = hw.take();

    uint8_t h[32]{};
    sha256(h_input.data(), h_input.size(), h);
    if (session_id_.empty()) {
      session_id_.assign(h, h + 32);
    }

    uint8_t sig_raw[64]{};
    bool sign_ok = ed25519_sign(h, 32, hk.sk.data(), sig_raw);
    hk.clear();
    if (!sign_ok) {
      secure_zero(k_mpint.data(), k_mpint.size());
      return false;
    }
    WireWriter sw;
    sw.str("ssh-ed25519");
    sw.u32(64);
    sw.bytes(sig_raw, 64);
    std::vector<uint8_t> sig_blob = sw.take();

    WireWriter reply;
    reply.u8(SSH_MSG_KEX_ECDH_REPLY);
    reply.raw_str(k_s);
    reply.u32(32);
    reply.bytes(q_s, 32);
    reply.raw_str(sig_blob);
    if (!send_packet(reply.take())) {
      secure_zero(k_mpint.data(), k_mpint.size());
      return false;
    }

    // Send NEWKEYS (still using current tx_crypto_)
    WireWriter nk;
    nk.u8(SSH_MSG_NEWKEYS);
    if (!send_packet(nk.take())) {
      secure_zero(k_mpint.data(), k_mpint.size());
      return false;
    }

    // Activate tx_crypto_ keys
    auto activate_dir = [&](DirectionCrypto& dc, CipherSuite suite, char iv_ch, char enc_ch, char mac_ch) {
      dc.suite = suite;
      if (suite == CipherSuite::ChaCha20Poly1305) {
        auto k = derive_key_rfc4253(k_mpint, h, enc_ch, 64);
        std::memcpy(dc.chacha_key, k.data(), 64);
        secure_zero(k.data(), k.size());
      } else {
        size_t klen = (suite == CipherSuite::Aes256CtrHmacSha256) ? 32 : 16;
        auto iv = derive_key_rfc4253(k_mpint, h, iv_ch, 16);
        auto ek = derive_key_rfc4253(k_mpint, h, enc_ch, klen);
        auto mk = derive_key_rfc4253(k_mpint, h, mac_ch, 32);
        dc.aes_ctr.init(ek.data(), klen, iv.data());
        std::memcpy(dc.mac_key, mk.data(), 32);
        secure_zero(iv.data(), iv.size());
        secure_zero(ek.data(), ek.size());
        secure_zero(mk.data(), mk.size());
      }
    };

    activate_dir(tx_crypto_, negotiated_s2c_, 'B', 'D', 'F');

    // RFC 8308: send EXT_INFO immediately after NEWKEYS if client sent ext-info-c
    if (client_wants_ext_info_) {
      WireWriter ext;
      ext.u8(SSH_MSG_EXT_INFO);
      ext.u32(1);
      ext.str("server-sig-algs");
      ext.str("ssh-ed25519");
      if (!send_packet(ext.take())) {
        secure_zero(k_mpint.data(), k_mpint.size());
        return false;
      }
    }

    // Receive client NEWKEYS
    std::vector<uint8_t> c_nk;
    if (!recv_packet(c_nk) || c_nk.empty() || c_nk[0] != SSH_MSG_NEWKEYS) {
      secure_zero(k_mpint.data(), k_mpint.size());
      return false;
    }
    activate_dir(rx_crypto_, negotiated_c2s_, 'A', 'C', 'E');
    secure_zero(k_mpint.data(), k_mpint.size());
    return true;
  }

  std::string allowed_auth_methods() const {
    if (deps_.cfg && std::strcmp(deps_.cfg->loop_state().security_tier, "gobag_rescue") == 0) {
      return "publickey,password";
    }
    return "publickey";
  }

  void send_auth_failure() {
    WireWriter w;
    w.u8(SSH_MSG_USERAUTH_FAILURE);
    w.str(allowed_auth_methods());
    w.bool_u8(false);
    send_packet(w.take());
  }

  bool perform_userauth() {
    const uint64_t deadline_ms =
        monotonic_ms() + static_cast<uint64_t>(std::max<uint32_t>(100, deps_.userauth_timeout_ms));
    auto remaining_timeout_ms = [&]() -> int {
      uint64_t now = monotonic_ms();
      if (now >= deadline_ms) return 0;
      return static_cast<int>(std::min<uint64_t>(15000ULL, deadline_ms - now));
    };

    // Expect SSH_MSG_SERVICE_REQUEST "ssh-userauth"
    std::vector<uint8_t> pkt;
    for (int pre_msgs = 0; pre_msgs < 16; ++pre_msgs) {
      int wait_ms = remaining_timeout_ms();
      if (wait_ms <= 0 || !recv_packet(pkt, wait_ms)) return false;
      if (pkt.empty()) return false;
      if (pkt[0] == SSH_MSG_IGNORE || pkt[0] == SSH_MSG_DEBUG) {
        if (pre_msgs == 15) return false;
        continue;
      }
      if (pkt[0] == SSH_MSG_SERVICE_REQUEST) {
        WireReader r(pkt.data() + 1, pkt.size() - 1);
        std::string svc;
        if (!r.str(svc) || svc != "ssh-userauth") return false;
        WireWriter w;
        w.u8(SSH_MSG_SERVICE_ACCEPT);
        w.str("ssh-userauth");
        if (!send_packet(w.take())) return false;
        break;
      }
      return false;
    }

    int pk_probes = 0;
    int total_packets = 0;
    for (int attempts = 0; attempts < 16; ++attempts) {
      if (++total_packets > 48) return false;
      int wait_ms = remaining_timeout_ms();
      if (wait_ms <= 0 || !recv_packet(pkt, wait_ms)) return false;
      if (pkt.empty()) return false;
      uint8_t msg = pkt[0];
      if (msg == SSH_MSG_IGNORE || msg == SSH_MSG_DEBUG) {
        --attempts;
        continue;
      }
      if (msg == SSH_MSG_DISCONNECT) return false;
      if (msg != SSH_MSG_USERAUTH_REQUEST) return false;

      WireReader r(pkt.data() + 1, pkt.size() - 1);
      std::string user, service, method;
      if (!r.str(user) || !r.str(service) || !r.str(method)) return false;
      if (service != "ssh-connection") {
        send_auth_failure();
        continue;
      }

      uint64_t now_ms = monotonic_ms();
      std::string rl_key = "ssh:" + peer_ip_;
      if (deps_.rate_limiter && deps_.rate_limiter->is_locked_out(rl_key, now_ms)) {
        send_auth_failure();
        continue;
      }

      if (method == "none") {
        send_auth_failure();
        continue;
      }

      if (method == "publickey") {
        bool has_sig = false;
        std::string alg;
        std::vector<uint8_t> blob;
        if (!r.bool_u8(has_sig) || !r.str(alg) || !r.bytes_vec(blob)) {
          send_auth_failure();
          continue;
        }
        if (alg != "ssh-ed25519") {
          send_auth_failure();
          continue;
        }
        // Extract raw 32-byte pk from blob = string("ssh-ed25519") || string(pk32)
        WireReader br(blob.data(), blob.size());
        std::string inner_alg;
        std::vector<uint8_t> pk;
        if (!br.str(inner_alg) || inner_alg != "ssh-ed25519" || !br.bytes_vec(pk) || pk.size() != 32 || br.remaining() != 0) {
          send_auth_failure();
          continue;
        }
        bool key_allowed = false;
        if (deps_.cfg) {
          for (const auto& ak : deps_.cfg->parsed_authorized_keys()) {
            if (constant_time_eq(ak.pk.data(), pk.data(), 32)) {
              key_allowed = true;
              break;
            }
          }
        }
        if (!key_allowed) {
          if (has_sig && deps_.rate_limiter) deps_.rate_limiter->record_failure(rl_key, now_ms);
          send_auth_failure();
          continue;
        }
        if (!has_sig) {
          if (++pk_probes > 16) return false;
          WireWriter ok;
          ok.u8(SSH_MSG_USERAUTH_PK_OK);
          ok.str(alg);
          ok.raw_str(blob);
          if (!send_packet(ok.take())) return false;
          --attempts;  // pk probe does not consume auth retry budget (bounded by pk_probes)
          continue;
        }

        std::vector<uint8_t> sig_blob;
        if (!r.bytes_vec(sig_blob)) {
          send_auth_failure();
          continue;
        }
        WireReader sr(sig_blob.data(), sig_blob.size());
        std::string sig_alg;
        std::vector<uint8_t> sig_raw;
        if (!sr.str(sig_alg) || sig_alg != "ssh-ed25519" || !sr.bytes_vec(sig_raw) || sig_raw.size() != 64 || sr.remaining() != 0) {
          send_auth_failure();
          continue;
        }

        WireWriter sw;
        sw.raw_str(session_id_);
        sw.u8(SSH_MSG_USERAUTH_REQUEST);
        sw.str(user);
        sw.str(service);
        sw.str("publickey");
        sw.bool_u8(true);
        sw.str(alg);
        sw.raw_str(blob);
        std::vector<uint8_t> signed_msg = sw.take();

        if (!ed25519_verify(signed_msg.data(), signed_msg.size(), pk.data(), sig_raw.data())) {
          if (deps_.rate_limiter) deps_.rate_limiter->record_failure(rl_key, now_ms);
          send_auth_failure();
          continue;
        }

        if (deps_.rate_limiter) deps_.rate_limiter->record_success(rl_key);
        authed_user_ = user;
        authed_role_ = "admin";
        if (user.rfind("tty", 0) == 0) {
          user_target_port_ = "/dev/" + user;
        }
        WireWriter succ;
        succ.u8(SSH_MSG_USERAUTH_SUCCESS);
        return send_packet(succ.take());
      }

      if (method == "password") {
        bool is_change = false;
        std::string password;
        if (!r.bool_u8(is_change) || is_change || !r.str(password)) {
          send_auth_failure();
          continue;
        }
        std::string resolved_role;
        bool ok = deps_.cfg && deps_.cfg->verify_password_for_user(user, password, resolved_role);
        secure_zero(&password[0], password.size());
        if (!ok) {
          if (deps_.rate_limiter) deps_.rate_limiter->record_failure(rl_key, now_ms);
          send_auth_failure();
          continue;
        }
        if (deps_.rate_limiter) deps_.rate_limiter->record_success(rl_key);
        authed_user_ = user;
        authed_role_ = resolved_role;
        if (user.rfind("tty", 0) == 0) {
          user_target_port_ = "/dev/" + user;
        }
        WireWriter succ;
        succ.u8(SSH_MSG_USERAUTH_SUCCESS);
        return send_packet(succ.take());
      }

      send_auth_failure();
    }
    return false;
  }

  void attach_serial_listener(const std::string& port_path) {
    detach_serial_listener();
    std::string old_port;
    size_t dropped_on_switch = 0;
    {
      std::lock_guard<std::mutex> lk(serial_rx_mu_);
      if (!serial_rx_pending_.empty() && active_port_ != port_path) {
        old_port = active_port_;
        dropped_on_switch = serial_rx_pending_.size();
        serial_rx_pending_.clear();
      } else if (active_port_ != port_path) {
        serial_rx_pending_.clear();
      }
      active_port_ = port_path;
    }
    if (dropped_on_switch > 0 && !old_port.empty() && deps_.mux) {
      deps_.mux->record_rx_drop(old_port, dropped_on_switch);
    }
    if (!deps_.mux) return;
    serial_listener_id_ = deps_.mux->add_rx_listener([this](const std::string& port, const uint8_t* data, size_t len) {
      if (len == 0) return;
      size_t dropped = 0;
      {
        std::lock_guard<std::mutex> lk(serial_rx_mu_);
        if (port != active_port_) return;
        constexpr size_t kMaxPendingBytes = 16384;
        size_t room = (serial_rx_pending_.size() < kMaxPendingBytes) ? (kMaxPendingBytes - serial_rx_pending_.size()) : 0;
        size_t keep = std::min(len, room);
        if (keep > 0) {
          serial_rx_pending_.append(reinterpret_cast<const char*>(data), keep);
        }
        dropped = len - keep;
      }
      if (dropped > 0 && deps_.mux) {
        deps_.mux->record_rx_drop(port, dropped);
      }
    });
  }

  void detach_serial_listener() {
    if (serial_listener_id_ >= 0 && deps_.mux) {
      deps_.mux->remove_rx_listener(serial_listener_id_);
      serial_listener_id_ = -1;
    }
  }

  bool send_channel_data(const uint8_t* data, size_t len, bool is_stderr = false, size_t* out_sent = nullptr) {
    if (out_sent) *out_sent = 0;
    if (!ch_open_ || ch_close_sent_ || ch_eof_sent_ || len == 0) {
      if (out_sent) *out_sent = len;
      return true;
    }
    size_t off = 0;
    while (off < len) {
      size_t chunk = std::min<size_t>(len - off, std::min<size_t>(ch_remote_max_pkt_, 4096));
      if (ch_remote_window_ == 0) break;
      chunk = std::min<size_t>(chunk, ch_remote_window_);
      WireWriter w;
      if (is_stderr) {
        w.u8(SSH_MSG_CHANNEL_EXTENDED_DATA);
        w.u32(ch_remote_id_);
        w.u32(1);  // SSH_EXTENDED_DATA_STDERR
      } else {
        w.u8(SSH_MSG_CHANNEL_DATA);
        w.u32(ch_remote_id_);
      }
      w.u32(static_cast<uint32_t>(chunk));
      w.bytes(data + off, chunk);
      if (!send_packet(w.take())) return false;
      ch_remote_window_ -= static_cast<uint32_t>(chunk);
      off += chunk;
      if (out_sent) *out_sent = off;
    }
    return true;
  }

  bool send_channel_str(const std::string& s, bool is_stderr = false) {
    return send_channel_data(reinterpret_cast<const uint8_t*>(s.data()), s.size(), is_stderr);
  }

  void close_channel_with_exit(uint32_t exit_code) {
    if (!ch_open_) return;
    if (!ch_eof_sent_) {
      WireWriter es;
      es.u8(SSH_MSG_CHANNEL_REQUEST);
      es.u32(ch_remote_id_);
      es.str("exit-status");
      es.bool_u8(false);
      es.u32(exit_code);
      send_packet(es.take());

      WireWriter eof;
      eof.u8(SSH_MSG_CHANNEL_EOF);
      eof.u32(ch_remote_id_);
      send_packet(eof.take());
      ch_eof_sent_ = true;
    }
    if (!ch_close_sent_) {
      WireWriter cls;
      cls.u8(SSH_MSG_CHANNEL_CLOSE);
      cls.u32(ch_remote_id_);
      send_packet(cls.take());
      ch_close_sent_ = true;
    }
  }

  void flush_pending_serial_rx() {
    if (mode_ == Mode::Idle || !ch_open_) return;
    std::string chunk;
    {
      std::lock_guard<std::mutex> lk(serial_rx_mu_);
      if (serial_rx_pending_.empty() || ch_remote_window_ == 0) return;
      chunk.swap(serial_rx_pending_);
    }
    size_t sent = 0;
    bool ok = send_channel_data(reinterpret_cast<const uint8_t*>(chunk.data()), chunk.size(), false, &sent);
    if (ok && sent < chunk.size()) {
      std::string unsent = chunk.substr(sent);
      std::string drop_port;
      size_t dropped = 0;
      {
        std::lock_guard<std::mutex> lk(serial_rx_mu_);
        drop_port = active_port_;
        constexpr size_t kMaxPendingBytes = 16384;
        if (unsent.size() + serial_rx_pending_.size() <= kMaxPendingBytes) {
          serial_rx_pending_.insert(0, unsent);
        } else {
          size_t keep_new = (unsent.size() < kMaxPendingBytes) ? (kMaxPendingBytes - unsent.size()) : 0;
          dropped = serial_rx_pending_.size() - keep_new;
          serial_rx_pending_.resize(keep_new);
          if (unsent.size() > kMaxPendingBytes) {
            dropped += unsent.size() - kMaxPendingBytes;
            unsent.resize(kMaxPendingBytes);
          }
          serial_rx_pending_.insert(0, unsent);
        }
      }
      if (dropped > 0 && !drop_port.empty() && deps_.mux) {
        deps_.mux->record_rx_drop(drop_port, dropped);
      }
    }
  }

  void send_shell_banner() {
    // Other programs recognise a console by the product name in this text, because a host name can
    // be anything. Keep it, on every board (tests/host_console_tests checks it).
    std::string out = "\r\n=== WLAN Commander Console (" + std::string(WLC_PRODUCT_NAME) + ") ===\r\n";
    out += "Attached: " + active_port_ + " | Role: " + authed_role_ +
           " | Ctrl-] menu (b=Break, l=Log, i=LED, 1..9=Port, q=Quit)\r\n";
    const auto ports = deps_.mux ? deps_.mux->list_ports() : std::vector<SerialPortInfo>{};
    if (ports.size() > 1) {
      out += "Ports:";
      for (size_t i = 0; i < ports.size() && i < 9; ++i) {
        out += "  [" + std::to_string(i + 1) + "] " + ports[i].path + " " + std::to_string(ports[i].baud) +
               (ports[i].path == active_port_ ? " (this one)" : ports[i].online ? "" : " (offline)");
      }
      out += "\r\nTo switch the port, press Ctrl-] and then its number.\r\n";
    }
    send_channel_str(out + "\r\n");
  }

  // ----- The lock of the board's screen -----
  bool may_set_screen_lock() const { return deps_.has_screen && deps_.cfg && authed_role_ == "admin"; }

  std::string screen_lock_words() const {
    const std::string mode = deps_.cfg->active().screen_lock;
    return mode == "none" ? "none" : mode == "pin" ? "with PIN" : "no PIN set yet";
  }

  void end_lock_step() {
    lock_step_ = LockStep::None;
    for (std::string* p : {&screen_pin_, &screen_pin_again_}) {
      if (!p->empty()) secure_zero(&(*p)[0], p->size());
      p->clear();
    }
  }

  void set_screen_lock(const std::string& mode) {
    std::string err;
    const bool ok = deps_.cfg->set_screen_lock(mode, screen_pin_, err);
    end_lock_step();
    if (ok) {
      send_channel_str("\r\n[Screen lock: " + screen_lock_words() + "]\r\n");
    } else if (err == "change_waits_for_keep") {
      send_channel_str("\r\n[Not changed: another change is waiting to be kept. Try again in 90 seconds.]\r\n");
    } else {
      send_channel_str("\r\n[Not changed: " + err + "]\r\n");
    }
  }

  void ask_screen_lock() {
    lock_step_ = LockStep::Choice;
    send_channel_str("\r\n--- Screen lock, now: " + screen_lock_words() + " ---\r\n"
                     "  [1] New PIN, 4 to 8 digits\r\n"
                     "  [2] No lock: anybody at the screen can change the board and read its ports\r\n"
                     "  Any other key: leave it as it is\r\n> ");
  }

  void screen_lock_key(unsigned char c) {
    if (lock_step_ == LockStep::Choice) {
      if (c == '2') {
        set_screen_lock("none");
      } else if (c == '1') {
        lock_step_ = LockStep::Pin;
        send_channel_str("\r\nNew PIN, then Enter: ");
      } else {
        end_lock_step();
        send_channel_str("\r\n[Not changed]\r\n");
      }
      return;
    }
    std::string& pin = lock_step_ == LockStep::Pin ? screen_pin_ : screen_pin_again_;
    if (c >= '0' && c <= '9') {
      if (pin.size() < 8) {
        pin.push_back(static_cast<char>(c));
        send_channel_str("*");
      }
    } else if (c == 0x7F || c == 0x08) {
      if (!pin.empty()) {
        pin.pop_back();
        send_channel_str("\b \b");
      }
    } else if (c != '\r' && c != '\n') {
      end_lock_step();
      send_channel_str("\r\n[Not changed]\r\n");
    } else if (pin.size() < 4) {
      end_lock_step();
      send_channel_str("\r\n[Not changed: a PIN has 4 to 8 digits]\r\n");
    } else if (lock_step_ == LockStep::Pin) {
      lock_step_ = LockStep::PinAgain;
      send_channel_str("\r\nOnce more: ");
    } else if (screen_pin_ != screen_pin_again_) {
      end_lock_step();
      send_channel_str("\r\n[Not changed: the two PINs are not the same]\r\n");
    } else {
      set_screen_lock("pin");
    }
  }

  void send_shell_menu() {
    std::string out = "\r\n--- WLAN Commander menu (active: " + active_port_ + ") ---\r\n";
    if (deps_.mux) {
      auto ports = deps_.mux->list_ports();
      for (size_t i = 0; i < ports.size() && i < 9; ++i) {
        out += "  [" + std::to_string(i + 1) + "] " + ports[i].path +
               " (" + std::to_string(ports[i].baud) + "bps" +
               (ports[i].online ? "" : ", offline") + ")\r\n";
      }
    }
    if (may_set_screen_lock()) out += "  [v] Screen lock: " + screen_lock_words() + "\r\n";
    out += std::string("  [b] Send 250ms BREAK | ") + (authed_role_ == "admin" ? "[l] Tail Flight Log | " : "") + "[i] Identify LED | [q] Quit | [Ctrl-]] Send 0x1D\r\n> ";
    send_channel_str(out);
  }

  void handle_shell_input(const std::string& data) {
    for (unsigned char uc : data) {
      if (lock_step_ != LockStep::None) {
        screen_lock_key(uc);
        continue;
      }
      if (shell_menu_armed_) {
        shell_menu_armed_ = false;
        if (uc == 0x1D) {
          uint8_t b = 0x1D;
          if (deps_.mux) deps_.mux->write_to_port(active_port_, &b, 1);
          continue;
        }
        if (uc == 'q' || uc == 'Q') {
          send_channel_str("\r\n[Disconnected]\r\n");
          close_channel_with_exit(0);
          return;
        }
        if (uc == 'b' || uc == 'B') {
          bool ok = deps_.mux && deps_.mux->send_break(active_port_, 250);
          send_channel_str(ok ? "\r\n[Sent 250ms BREAK]\r\n" : "\r\n[BREAK failed]\r\n");
          continue;
        }
        if ((uc == 'l' || uc == 'L') && authed_role_ == "admin") {
          if (deps_.flight_log) deps_.flight_log->flush();
          std::string tail = deps_.flight_log ? deps_.flight_log->read_tail(4096) : "";
          send_channel_str("\r\n--- Flight Recorder Tail ---\r\n" + tail + "\r\n----------------------------\r\n");
          continue;
        }
        if (uc == 'i' || uc == 'I') {
          if (deps_.on_identify) deps_.on_identify(10000);
          send_channel_str("\r\n[Locator LED blink 10s]\r\n");
          continue;
        }
        if ((uc == 'v' || uc == 'V') && may_set_screen_lock()) {
          ask_screen_lock();
          continue;
        }
        if (uc >= '1' && uc <= '9' && deps_.mux) {
          size_t idx = static_cast<size_t>(uc - '1');
          auto ports = deps_.mux->list_ports();
          if (idx < ports.size()) {
            attach_serial_listener(ports[idx].path);
            send_channel_str("\r\n[Switched to " + active_port_ + "]\r\n");
          } else {
            send_channel_str("\r\n[There is no port " + std::string(1, static_cast<char>(uc)) + "]\r\n");
          }
          continue;
        }
        send_shell_menu();
        continue;
      }

      if (uc == 0x1D) {  // Ctrl-]
        shell_menu_armed_ = true;
        send_shell_menu();
        continue;
      }

      if (deps_.mux) {
        deps_.mux->write_to_port(active_port_, &uc, 1);
      }
    }
  }

  void handle_exec_command(const std::string& cmd, bool want_reply, uint32_t& exit_status_out, bool& stay_streaming_out) {
    stay_streaming_out = false;
    exit_status_out = 0;

    auto send_reply = [&](bool ok) {
      if (want_reply) {
        WireWriter r;
        r.u8(ok ? SSH_MSG_CHANNEL_SUCCESS : SSH_MSG_CHANNEL_FAILURE);
        r.u32(ch_remote_id_);
        send_packet(r.take());
      }
    };

    // Contract 1: /proc/sys/kernel/hostname or wlc-identity-probe
    if (cmd.find("/proc/sys/kernel/hostname") != std::string::npos ||
        cmd.find("wlc-identity-probe") != std::string::npos) {
      send_reply(true);
      std::string body = deps_.rpc ? deps_.rpc->format_identity_probe() : "";
      send_channel_str(body);
      return;
    }

    // Contract 2: /etc/wlan-commander-release
    if (cmd.find("/etc/wlan-commander-release") != std::string::npos) {
      send_reply(true);
      std::string body = deps_.rpc ? deps_.rpc->format_release_info() : "";
      send_channel_str(body);
      return;
    }

    // Contract 3: picocom --baud <baud> -- '<path>'
    uint32_t pico_baud = 0;
    std::string pico_port;
    if (parse_picocom_exec_command(cmd, pico_baud, pico_port)) {
      std::string resolved = deps_.mux ? deps_.mux->resolve_port_or_default(pico_port, "") : "";
      if (resolved.empty() || !deps_.mux->has_port(pico_port)) {
        send_reply(false);
        send_channel_str("picocom: unknown port '" + pico_port + "'\r\n", true);
        exit_status_out = 1;
        return;
      }
      SerialPortInfo pinfo;
      deps_.mux->get_port_info(pico_port, pinfo);
      if (pico_baud > 0) {
        if (!deps_.mux->set_port_params(pico_port, pico_baud, pinfo.data_bits, pinfo.parity,
                                        pinfo.stop_bits, pinfo.hw_flow, pinfo.autobaud, pinfo.paste_guard_ms)) {
          send_reply(false);
          send_channel_str("picocom: invalid baud rate\r\n", true);
          exit_status_out = 1;
          return;
        }
      }
      send_reply(true);
      attach_serial_listener(pico_port);
      mode_ = Mode::Picocom;
      stay_streaming_out = true;
      return;
    }

    // Contract 4: wlc-console-ctl '<json>'
    std::string trimmed = cmd;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(trimmed.begin());
    if (trimmed.rfind("wlc-console-ctl", 0) == 0) {
      auto tokens = tokenize_shell_args(trimmed);
      std::string json_arg = (tokens.size() >= 2) ? tokens[1] : "{\"cmd\":\"info\"}";
      send_reply(true);
      RpcContext rctx;
      rctx.transport = RpcTransport::SshExec;
      rctx.authenticated = true;
      rctx.role = authed_role_;
      rctx.now_ms = monotonic_ms();
      std::string resp = deps_.rpc ? deps_.rpc->handle_json(json_arg, rctx) : "{\"ok\":false}";
      send_channel_str(resp + "\n");
      return;
    }

    send_reply(true);
    send_channel_str("WLAN Commander Console: unsupported command\n", true);
    exit_status_out = 127;
  }

  // RFC 4254 section 5.3: a channel is closed only once BOTH sides have sent
  // SSH_MSG_CHANNEL_CLOSE. Tearing the TCP connection down straight after our own
  // CLOSE leaves the client's reply unread in the socket; the stack answers it with a
  // RST and OpenSSH exits 255 even though every byte of output was delivered.
  void await_peer_channel_close(int timeout_ms) {
    if (!ch_close_sent_ || ch_remote_close_) return;
    const uint64_t deadline = monotonic_ms() + static_cast<uint64_t>(timeout_ms);
    while (monotonic_ms() < deadline) {
      if (!socket_readable_within(50)) continue;
      std::vector<uint8_t> pkt;
      if (!recv_packet(pkt, 1000) || pkt.empty()) return;
      if (pkt[0] == SSH_MSG_DISCONNECT) return;
      if (pkt[0] == SSH_MSG_CHANNEL_CLOSE) {
        ch_remote_close_ = true;
        return;
      }
      // Anything else (window adjust, EOF, a global request) is moot now.
    }
  }

  void run_connection_loop() {
    while (server_running_.load() && !ch_close_sent_) {
      if (deps_.mux) deps_.mux->poll_all();
      flush_pending_serial_rx();

      // Also check periodic Commit-Confirm timer if needed
      if (deps_.cfg) {
        bool rb = false, reboot = false;
        deps_.cfg->tick_confirm_timer(monotonic_ms(), rb, reboot);
      }

      if (!socket_readable_within(20)) {
        continue;
      }

      std::vector<uint8_t> pkt;
      if (!recv_packet(pkt, 5000)) break;
      if (pkt.empty()) break;

      uint8_t msg = pkt[0];
      if (msg == SSH_MSG_DISCONNECT) break;
      if (msg == SSH_MSG_IGNORE || msg == SSH_MSG_DEBUG || msg == SSH_MSG_UNIMPLEMENTED) continue;

      if (msg == SSH_MSG_GLOBAL_REQUEST) {
        WireReader r(pkt.data() + 1, pkt.size() - 1);
        std::string req_name;
        bool want_reply = false;
        if (r.str(req_name) && r.bool_u8(want_reply) && want_reply) {
          WireWriter f;
          f.u8(SSH_MSG_REQUEST_FAILURE);
          send_packet(f.take());
        }
        continue;
      }

      if (msg == SSH_MSG_KEXINIT) {
        // Rekey request
        client_kexinit_payload_ = pkt;
        WireWriter w;
        w.u8(SSH_MSG_KEXINIT);
        uint8_t cookie[16];
        random_bytes(cookie, sizeof(cookie));
        w.bytes(cookie, sizeof(cookie));
        w.str("curve25519-sha256,curve25519-sha256@libssh.org");
        w.str("ssh-ed25519");
        w.str("chacha20-poly1305@openssh.com,aes256-ctr,aes128-ctr");
        w.str("chacha20-poly1305@openssh.com,aes256-ctr,aes128-ctr");
        w.str("hmac-sha2-256");
        w.str("hmac-sha2-256");
        w.str("none");
        w.str("none");
        w.str("");
        w.str("");
        w.bool_u8(false);
        w.u32(0);
        server_kexinit_payload_ = w.take();
        if (!send_packet(server_kexinit_payload_)) break;
        if (!perform_kex(false)) break;
        continue;
      }

      if (msg == SSH_MSG_CHANNEL_OPEN) {
        WireReader r(pkt.data() + 1, pkt.size() - 1);
        std::string ctype;
        uint32_t sender_ch = 0, init_win = 0, max_pkt = 0;
        if (!r.str(ctype) || !r.u32(sender_ch) || !r.u32(init_win) || !r.u32(max_pkt)) break;
        if (ctype != "session" || ch_open_) {
          WireWriter f;
          f.u8(SSH_MSG_CHANNEL_OPEN_FAILURE);
          f.u32(sender_ch);
          f.u32(ch_open_ ? 4 : 3);  // RESOURCE_SHORTAGE or UNKNOWN_CHANNEL_TYPE
          f.str("session limit or unsupported channel");
          f.str("");
          send_packet(f.take());
          continue;
        }
        ch_open_ = true;
        ch_local_id_ = 0;
        ch_remote_id_ = sender_ch;
        ch_remote_window_ = init_win;
        ch_remote_max_pkt_ = std::max<uint32_t>(512, max_pkt);
        ch_local_window_ = kLocalWindowInit;

        WireWriter ok;
        ok.u8(SSH_MSG_CHANNEL_OPEN_CONFIRMATION);
        ok.u32(ch_remote_id_);
        ok.u32(ch_local_id_);
        ok.u32(ch_local_window_);
        ok.u32(kLocalMaxPacket);
        if (!send_packet(ok.take())) break;
        continue;
      }

      if (msg == SSH_MSG_CHANNEL_WINDOW_ADJUST) {
        WireReader r(pkt.data() + 1, pkt.size() - 1);
        uint32_t ch = 0, add = 0;
        if (!r.u32(ch) || !r.u32(add) || !ch_open_ || ch != ch_local_id_) continue;
        if (add == 0) continue;
        if (add > UINT32_MAX - ch_remote_window_) break;
        ch_remote_window_ += add;
        continue;
      }

      if (msg == SSH_MSG_CHANNEL_REQUEST) {
        WireReader r(pkt.data() + 1, pkt.size() - 1);
        uint32_t ch = 0;
        std::string req_type;
        bool want_reply = false;
        if (!r.u32(ch) || !r.str(req_type) || !r.bool_u8(want_reply) || !ch_open_) continue;

        auto send_chan_reply = [&](bool ok) {
          if (want_reply) {
            WireWriter w;
            w.u8(ok ? SSH_MSG_CHANNEL_SUCCESS : SSH_MSG_CHANNEL_FAILURE);
            w.u32(ch_remote_id_);
            send_packet(w.take());
          }
        };

        if (req_type == "pty-req" || req_type == "window-change" || req_type == "env") {
          send_chan_reply(true);
          continue;
        }

        if (req_type == "break") {
          uint32_t break_ms = 250;
          if (r.remaining() >= 4) r.u32(break_ms);
          if (break_ms == 0) break_ms = 250;
          std::string target = active_port_;
          if (target.empty() && deps_.cfg && deps_.mux) {
            target = deps_.mux->resolve_port_or_default(user_target_port_, deps_.cfg->active().default_port);
          }
          bool ok = deps_.mux && !target.empty() && deps_.mux->send_break(target, break_ms);
          send_chan_reply(ok);
          continue;
        }

        if (req_type == "shell") {
          std::string def_port = deps_.cfg ? deps_.cfg->active().default_port : "/dev/ttyS1";
          std::string target = deps_.mux ? deps_.mux->resolve_port_or_default(user_target_port_, def_port) : def_port;
          attach_serial_listener(target);
          mode_ = Mode::Shell;
          send_chan_reply(true);
          send_shell_banner();
          continue;
        }

        if (req_type == "exec") {
          std::string command;
          if (!r.str(command)) {
            send_chan_reply(false);
            close_channel_with_exit(1);
            break;
          }
          uint32_t exit_code = 0;
          bool stay_streaming = false;
          handle_exec_command(command, want_reply, exit_code, stay_streaming);
          if (!stay_streaming) {
            close_channel_with_exit(exit_code);
            break;
          }
          continue;
        }

        send_chan_reply(false);
        continue;
      }

      if (msg == SSH_MSG_CHANNEL_DATA) {
        WireReader r(pkt.data() + 1, pkt.size() - 1);
        uint32_t ch = 0;
        std::string data;
        if (!r.u32(ch) || !r.str(data) || !ch_open_) continue;

        if (ch_local_window_ > data.size()) {
          ch_local_window_ -= static_cast<uint32_t>(data.size());
        } else {
          ch_local_window_ = 0;
        }
        if (ch_local_window_ < kLocalWindowInit / 2) {
          uint32_t adj = kLocalWindowInit - ch_local_window_;
          ch_local_window_ += adj;
          WireWriter w;
          w.u8(SSH_MSG_CHANNEL_WINDOW_ADJUST);
          w.u32(ch_remote_id_);
          w.u32(adj);
          send_packet(w.take());
        }

        if (mode_ == Mode::Shell) {
          handle_shell_input(data);
        } else if (mode_ == Mode::Picocom && deps_.mux && !active_port_.empty()) {
          deps_.mux->write_to_port(active_port_, reinterpret_cast<const uint8_t*>(data.data()), data.size());
        }
        continue;
      }

      if (msg == SSH_MSG_CHANNEL_EOF) {
        ch_remote_eof_ = true;
        if (mode_ == Mode::Picocom || mode_ == Mode::Shell) {
          close_channel_with_exit(0);
          break;
        }
        continue;
      }

      if (msg == SSH_MSG_CHANNEL_CLOSE) {
        ch_remote_close_ = true;
        if (ch_open_ && !ch_close_sent_) {
          WireWriter cls;
          cls.u8(SSH_MSG_CHANNEL_CLOSE);
          cls.u32(ch_remote_id_);
          send_packet(cls.take());
          ch_close_sent_ = true;
        }
        break;
      }
    }
  }
};

#if !WLC_TARGET_HOST
struct EspClientArg {
  SshServer* srv;
  int fd;
  std::string peer_ip;
};
#endif

}  // namespace

bool parse_picocom_exec_command(const std::string& cmd, uint32_t& out_baud, std::string& out_port) {
  out_baud = 0;
  out_port.clear();
  auto tokens = tokenize_shell_args(cmd);
  if (tokens.empty()) return false;

  size_t idx = 0;
  if (tokens[0] == "exec" && tokens.size() > 1) idx = 1;
  const std::string& bin = tokens[idx];
  bool is_picocom = (bin == "picocom") || (bin.size() >= 8 && bin.compare(bin.size() - 8, 8, "/picocom") == 0);
  if (!is_picocom) return false;

  for (size_t i = idx + 1; i < tokens.size(); ++i) {
    const std::string& t = tokens[i];
    if (t == "--") {
      if (i + 1 < tokens.size()) {
        out_port = tokens[i + 1];
      }
      break;
    }
    if ((t == "--baud" || t == "-b") && i + 1 < tokens.size()) {
      out_baud = static_cast<uint32_t>(std::strtoul(tokens[++i].c_str(), nullptr, 10));
      continue;
    }
    if (t.rfind("--baud=", 0) == 0) {
      out_baud = static_cast<uint32_t>(std::strtoul(t.substr(7).c_str(), nullptr, 10));
      continue;
    }
    if (t.rfind("/dev/", 0) == 0) {
      out_port = t;
    }
  }
  return !out_port.empty() && out_port.rfind("/dev/", 0) == 0;
}

bool enable_ssh_socket_keepalive(int fd) {
  if (fd < 0) return false;
  int yes = 1;
  if (::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof(yes)) != 0) return false;
  int idle_sec = 30;
  int intvl_sec = 10;
  int cnt = 3;
#if defined(TCP_KEEPIDLE)
  (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle_sec, sizeof(idle_sec));
#elif defined(TCP_KEEPALIVE)
  (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle_sec, sizeof(idle_sec));
#else
  (void)idle_sec;
#endif
#if defined(TCP_KEEPINTVL)
  (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl_sec, sizeof(intvl_sec));
#else
  (void)intvl_sec;
#endif
#if defined(TCP_KEEPCNT)
  (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
#else
  (void)cnt;
#endif
  return true;
}

SshServer::SshServer(SshServerDeps deps) : deps_(std::move(deps)) {}

SshServer::~SshServer() {
  stop();
}

bool SshServer::start(const std::string& bind_ip, uint16_t port) {
  if (running_.load()) return true;

  int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;

  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

  struct sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (bind_ip.empty() || bind_ip == "0.0.0.0") {
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
  } else {
    if (inet_pton(AF_INET, bind_ip.c_str(), &addr.sin_addr) != 1) {
      close_sock(fd);
      return false;
    }
  }

  if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
    close_sock(fd);
    return false;
  }

  if (::listen(fd, 4) != 0) {
    close_sock(fd);
    return false;
  }

  struct sockaddr_in bound{};
  socklen_t blen = sizeof(bound);
  if (::getsockname(fd, reinterpret_cast<struct sockaddr*>(&bound), &blen) == 0) {
    bound_port_.store(ntohs(bound.sin_port));
  } else {
    bound_port_.store(port);
  }

  listen_fd_.store(fd);
  running_.store(true);
  accept_active_.store(true);

#if WLC_TARGET_HOST
  accept_thread_ = std::thread([this]() {
    accept_loop();
    accept_active_.store(false);
  });
#else
  TaskHandle_t th = nullptr;
  BaseType_t ok = xTaskCreate(
      [](void* arg) {
        auto* self = static_cast<SshServer*>(arg);
        self->accept_loop();
        self->accept_active_.store(false);
        vTaskDelete(nullptr);
      },
      "wlc_ssh_srv",
      WLC_TARGET_S3 ? 3584 : 6144,  // measured on the S3: 1.4 KB
      this,
      4,
      &th);
  if (ok != pdPASS) {
    accept_active_.store(false);
    running_.store(false);
    int lfd = listen_fd_.exchange(-1);
    if (lfd >= 0) close_sock(lfd);
    return false;
  }
  accept_task_handle_ = th;
#endif
  return true;
}

void SshServer::stop() {
  if (!running_.exchange(false)) return;
#if WLC_TARGET_HOST
  if (accept_thread_.joinable()) accept_thread_.join();
  int fd = listen_fd_.exchange(-1);
  if (fd >= 0) close_sock(fd);
  std::vector<std::thread> to_join;
  {
    std::lock_guard<std::mutex> lk(threads_mu_);
    to_join.swap(client_threads_);
  }
  for (auto& t : to_join) {
    if (t.joinable()) t.join();
  }
#else
  uint64_t accept_deadline = monotonic_ms() + 300;
  while (accept_active_.load() && monotonic_ms() < accept_deadline) {
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  int fd = listen_fd_.exchange(-1);
  if (fd >= 0) close_sock(fd);
  uint64_t deadline = monotonic_ms() + 1000;
  while (active_sessions_.load() > 0 && monotonic_ms() < deadline) {
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  accept_task_handle_ = nullptr;
#endif
}

void SshServer::handle_client_socket(int client_fd, std::string peer_ip) {
  {
    SshSessionRunner runner(client_fd, std::move(peer_ip), deps_, running_);
    runner.run();
  }
  graceful_close_sock(client_fd);
  active_sessions_.fetch_sub(1);
}

#if WLC_TARGET_S3
constexpr uint32_t kSessionStack = 8704;  // measured: 6.7 KB
// Internal memory that Wi-Fi, Bluetooth and the web page need for themselves at a busy moment.
constexpr size_t kReserveBytes = 13 * 1024;

// The stack of a session that has just ended comes back a little later. So a visitor who comes in a
// busy moment waits for room instead of taking the last memory from the others.
static bool wait_for_room(const std::atomic<bool>& running) {
  for (int i = 0; i < 80 && running.load(); i++) {
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= kSessionStack + kReserveBytes &&
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= kSessionStack + 512) {
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  return false;
}
#elif !WLC_TARGET_HOST
constexpr uint32_t kSessionStack = 10240;
static bool wait_for_room(const std::atomic<bool>&) { return true; }
#endif

void SshServer::accept_loop() {
  while (running_.load()) {
    int lfd = listen_fd_.load();
    if (lfd < 0) break;

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(lfd, &rfds);
    struct timeval tv{0, 100000};
    int r = ::select(lfd + 1, &rfds, nullptr, nullptr, &tv);
    if (r <= 0 || !running_.load()) continue;

    struct sockaddr_in peer{};
    socklen_t plen = sizeof(peer);
    int cfd = ::accept(lfd, reinterpret_cast<struct sockaddr*>(&peer), &plen);
    if (cfd < 0) continue;

    // A session that is just ending needs a moment, and programs come back at once: wait for its place
    // instead of turning them away. Others wait meanwhile in the queue of the listening socket.
    for (int i = 0; i < 60 && active_sessions_.load() >= kMaxConcurrentSessions && running_.load(); i++) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (active_sessions_.load() >= kMaxConcurrentSessions) {
      close_sock(cfd);
      continue;
    }

    (void)enable_ssh_socket_keepalive(cfd);

    char ip_buf[32]{};
    inet_ntop(AF_INET, &peer.sin_addr, ip_buf, sizeof(ip_buf));
    std::string peer_ip(ip_buf);

    active_sessions_.fetch_add(1);
#if WLC_TARGET_HOST
    std::lock_guard<std::mutex> lk(threads_mu_);
    client_threads_.emplace_back([this, cfd, peer_ip]() {
      handle_client_socket(cfd, peer_ip);
    });
#else
    if (!wait_for_room(running_)) {
      close_sock(cfd);
      active_sessions_.fetch_sub(1);
      continue;
    }
    auto* arg = new std::pair<SshServer*, std::pair<int, std::string>>(this, {cfd, peer_ip});
    if (xTaskCreate(
            [](void* p) {
              auto* data = static_cast<std::pair<SshServer*, std::pair<int, std::string>>*>(p);
              SshServer* self = data->first;
              int fd = data->second.first;
              std::string ip = std::move(data->second.second);
              delete data;
              self->handle_client_socket(fd, std::move(ip));
              vTaskDelete(nullptr);
            },
            "wlc_ssh_cli",
            kSessionStack,
            arg,
            4,
            nullptr) != pdPASS) {
      delete arg;
      close_sock(cfd);
      active_sessions_.fetch_sub(1);
    }
#endif
  }
}

}  // namespace wlc
