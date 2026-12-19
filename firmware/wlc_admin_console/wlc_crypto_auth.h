/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_platform.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace wlc {

struct Ed25519Keypair {
  std::array<uint8_t, 32> pk{};
  std::array<uint8_t, 64> sk{};
  bool valid = false;

  void clear() {
    secure_zero(pk.data(), pk.size());
    secure_zero(sk.data(), sk.size());
    valid = false;
  }
};

struct AuthorizedKey {
  std::string key_type;  // "ssh-ed25519"
  std::array<uint8_t, 32> pk{};
  std::string comment;
  std::string raw_line;
};

struct LoginRateEntry {
  uint32_t consecutive_failures = 0;
  uint64_t lockout_until_ms = 0;
  uint64_t last_failure_ms = 0;
};

class LoginRateLimiter {
 public:
  bool is_locked_out(const std::string& key, uint64_t now_ms, uint64_t* remaining_ms_out = nullptr) const;
  void record_failure(const std::string& key, uint64_t now_ms);
  void record_success(const std::string& key);
  void clear_all();

 private:
  std::map<std::string, LoginRateEntry> entries_;
};

// Hash helpers
bool sha256(const uint8_t* data, size_t len, uint8_t out[32]);
bool hmac_sha256(const uint8_t* key, size_t key_len, const uint8_t* data, size_t data_len, uint8_t out[32]);
bool pbkdf2_hmac_sha256(const std::string& password, const uint8_t* salt, size_t salt_len, uint32_t iterations, uint8_t* out, size_t out_len);

// AES-CTR helper (persistent CTR context for SSH streams)
class AesCtrStream {
 public:
  AesCtrStream() = default;
  ~AesCtrStream();
  AesCtrStream(const AesCtrStream&) = delete;
  AesCtrStream& operator=(const AesCtrStream&) = delete;

  bool init(const uint8_t* key, size_t key_len, const uint8_t iv[16]);
  bool crypt(const uint8_t* in, uint8_t* out, size_t len);
  void reset();

 private:
  bool initialized_ = false;
  uint8_t key_[32]{};
  size_t key_len_ = 0;
  uint8_t counter_[16]{};
  uint8_t stream_block_[16]{};
  size_t nc_off_ = 0;
};

// OpenSSH chacha20-poly1305@openssh.com stream packet helper
bool openssh_chachapoly_seal(const uint8_t key[64], uint64_t seqnr,
                             const uint8_t* pkt_len_be4,
                             const uint8_t* payload, size_t payload_len,
                             std::vector<uint8_t>& out_cipher_and_tag);

bool openssh_chachapoly_decrypt_len(const uint8_t key[64], uint64_t seqnr,
                                    const uint8_t enc_len[4],
                                    uint8_t dec_len_out[4]);

bool openssh_chachapoly_open(const uint8_t key[64], uint64_t seqnr,
                             const uint8_t enc_len[4],
                             const uint8_t* enc_payload, size_t payload_len,
                             const uint8_t tag[16],
                             std::vector<uint8_t>& out_plain_payload);

// X25519 / Ed25519 / AEAD primitives
bool crypto_init();
bool generate_ed25519_keypair(Ed25519Keypair& kp);
bool ed25519_sign(const uint8_t* msg, size_t msg_len, const uint8_t sk[64], uint8_t sig_out[64]);
bool ed25519_verify(const uint8_t* msg, size_t msg_len, const uint8_t pk[32], const uint8_t sig[64]);

bool x25519_keypair(uint8_t pk_out[32], uint8_t sk_out[32]);
bool x25519_shared_secret(const uint8_t my_sk[32], const uint8_t peer_pk[32], uint8_t shared_out[32]);

bool aead_chacha20poly1305_encrypt(const uint8_t key[32], const uint8_t nonce[12],
                                   const uint8_t* aad, size_t aad_len,
                                   const uint8_t* pt, size_t pt_len,
                                   std::vector<uint8_t>& ct_out);
bool aead_chacha20poly1305_decrypt(const uint8_t key[32], const uint8_t nonce[12],
                                   const uint8_t* aad, size_t aad_len,
                                   const uint8_t* ct, size_t ct_len,
                                   std::vector<uint8_t>& pt_out);

// OpenSSH Ed25519 formatting & authorized_keys parsing
std::vector<uint8_t> openssh_ed25519_wire_blob(const uint8_t pk[32]);
std::string format_openssh_ed25519_pubkey(const uint8_t pk[32], const std::string& comment = "wlc-console");
std::string format_ssh_sha256_fingerprint(const uint8_t pk[32]);
bool parse_openssh_ed25519_line(const std::string& line, AuthorizedKey& out);
std::vector<AuthorizedKey> parse_authorized_keys(const std::vector<std::string>& lines);

// Salted PBKDF2-HMAC-SHA256 password storage ("pbkdf2_sha256$iter$salt_hex$hash_hex")
constexpr uint32_t kDefaultPbkdf2Iterations = 10000;
std::string hash_password_pbkdf2(const std::string& password, uint32_t iterations = kDefaultPbkdf2Iterations);
bool verify_password_pbkdf2(const std::string& password, const std::string& stored_hash);

// BLE 5.0 Authenticated Session (X25519 + Ed25519/Password + ChaCha20-Poly1305)
class BleAuthSession {
 public:
  BleAuthSession() = default;
  void reset();

  // Step 1: client provides X25519 ephemeral pk + 16B nonce; server replies with its X25519 pk, nonce, Ed25519 host sig
  bool begin_handshake(const std::vector<uint8_t>& client_x25519_pk,
                       const std::vector<uint8_t>& client_nonce,
                       const Ed25519Keypair& host_kp,
                       const std::string& serial,
                       std::vector<uint8_t>& out_srv_x25519_pk,
                       std::vector<uint8_t>& out_srv_nonce,
                       std::vector<uint8_t>& out_host_sig);

  // Step 2a: verify client Ed25519 signature over (transcript || "CLIENT")
  bool verify_client_ed25519(const std::vector<AuthorizedKey>& authorized_keys,
                             const std::vector<uint8_t>& client_pk32,
                             const std::vector<uint8_t>& client_sig64);

  // Step 2b: verify client password delivered encrypted inside ChaCha20-Poly1305 envelope under rx_key
  bool decrypt_handshake_envelope(uint64_t seq, const std::vector<uint8_t>& ct, std::string& out_plaintext) const;
  void mark_authenticated(const std::string& role);

  bool handshake_started() const { return handshake_started_; }
  bool is_authenticated() const { return authenticated_; }
  const std::string& role() const { return role_; }

  bool encrypt_s2c(const std::string& plaintext, uint64_t& seq_out, std::vector<uint8_t>& ct_out);
  bool decrypt_c2s(uint64_t seq, const std::vector<uint8_t>& ct, std::string& pt_out);

 private:
  bool handshake_started_ = false;
  bool authenticated_ = false;
  std::string role_;
  std::vector<uint8_t> transcript_;
  uint8_t c2s_key_[32]{};
  uint8_t s2c_key_[32]{};
  uint64_t tx_seq_ = 0;
  uint64_t last_rx_seq_ = 0;
  bool rx_seen_ = false;
};

}  // namespace wlc
