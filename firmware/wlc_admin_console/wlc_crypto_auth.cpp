/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_crypto_auth.h"
#include "wlc_json.h"
#include "wlc_serial_mux.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include <sodium.h>

#if defined(WLC_HOST_TEST)
  #include <openssl/evp.h>
  #include <openssl/hmac.h>
  #include <openssl/sha.h>
  #include <unistd.h>
#else
  #include <Arduino.h>
  #include <esp_mac.h>
  #include <esp_random.h>
  #include <esp_timer.h>
  #include <mbedtls/aes.h>
  #include <mbedtls/md.h>
  #include <mbedtls/pkcs5.h>
  #include <mbedtls/sha256.h>
#endif

namespace wlc {

namespace {

const char kBase64Table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void append_u32_be(std::vector<uint8_t>& buf, uint32_t v) {
  buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_u64_be(uint8_t* dst, uint64_t v) {
  for (int i = 7; i >= 0; --i) {
    dst[i] = static_cast<uint8_t>(v & 0xFF);
    v >>= 8;
  }
}

bool read_u32_be(const std::vector<uint8_t>& buf, size_t& off, uint32_t& out) {
  if (off + 4 > buf.size()) return false;
  out = (static_cast<uint32_t>(buf[off]) << 24) |
        (static_cast<uint32_t>(buf[off + 1]) << 16) |
        (static_cast<uint32_t>(buf[off + 2]) << 8) |
        static_cast<uint32_t>(buf[off + 3]);
  off += 4;
  return true;
}

}  // namespace

uint64_t monotonic_ms() {
#if defined(WLC_HOST_TEST)
  using namespace std::chrono;
  return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
#else
  return static_cast<uint64_t>(esp_timer_get_time() / 1000ULL);
#endif
}

uint64_t monotonic_sec() {
  return monotonic_ms() / 1000ULL;
}

void random_bytes(uint8_t* out, size_t len) {
  if (!out || len == 0) return;
#if defined(WLC_HOST_TEST)
  randombytes_buf(out, len);
#else
  esp_fill_random(out, len);
#endif
}

std::string device_serial_hex() {
#if defined(WLC_HOST_TEST)
  return "deadbeef0001";
#else
  uint8_t mac[6]{};
  esp_efuse_mac_get_default(mac);
  return hex_encode(mac, 6);
#endif
}

std::string default_boot_id_hex() {
  static std::string boot_id;
  if (boot_id.empty()) {
    uint8_t raw[16]{};
    random_bytes(raw, sizeof(raw));
    boot_id = hex_encode(raw, sizeof(raw));
  }
  return boot_id;
}

void secure_zero(void* ptr, size_t len) {
  if (!ptr || len == 0) return;
  sodium_memzero(ptr, len);
}

bool constant_time_eq(const void* a, const void* b, size_t len) {
  if (!a || !b) return false;
  if (len == 0) return true;
  return sodium_memcmp(a, b, len) == 0;
}

bool constant_time_eq_str(const std::string& a, const std::string& b) {
  volatile uint8_t diff = static_cast<uint8_t>(a.size() != b.size());
  size_t n = std::min(a.size(), b.size());
  for (size_t i = 0; i < n; ++i) {
    diff = static_cast<uint8_t>(diff | (static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i])));
  }
  return diff == 0;
}

std::string hex_encode(const uint8_t* data, size_t len) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0x0F]);
    out.push_back(kHex[data[i] & 0x0F]);
  }
  return out;
}

bool hex_decode(const std::string& hex, std::vector<uint8_t>& out) {
  if ((hex.size() % 2) != 0) return false;
  out.clear();
  out.reserve(hex.size() / 2);
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (size_t i = 0; i < hex.size(); i += 2) {
    int hi = nibble(hex[i]);
    int lo = nibble(hex[i + 1]);
    if (hi < 0 || lo < 0) return false;
    out.push_back(static_cast<uint8_t>((hi << 4) | lo));
  }
  return true;
}

std::string base64_encode(const uint8_t* data, size_t len, bool pad) {
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    uint32_t b0 = data[i];
    uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0;
    uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0;
    uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
    out.push_back(kBase64Table[(triple >> 18) & 0x3F]);
    out.push_back(kBase64Table[(triple >> 12) & 0x3F]);
    if (i + 1 < len) {
      out.push_back(kBase64Table[(triple >> 6) & 0x3F]);
    } else if (pad) {
      out.push_back('=');
    }
    if (i + 2 < len) {
      out.push_back(kBase64Table[triple & 0x3F]);
    } else if (pad) {
      out.push_back('=');
    }
  }
  return out;
}

bool base64_decode(const std::string& in, std::vector<uint8_t>& out) {
  out.clear();
  if (in.empty()) return true;
  auto val = [](unsigned char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  uint32_t buf = 0;
  int bits = 0;
  bool seen_pad = false;
  for (char raw_c : in) {
    if (raw_c == '\r' || raw_c == '\n' || raw_c == ' ' || raw_c == '\t') continue;
    if (raw_c == '=') {
      seen_pad = true;
      continue;
    }
    if (seen_pad) return false;
    int v = val(static_cast<unsigned char>(raw_c));
    if (v < 0) return false;
    buf = (buf << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFF));
    }
  }
  return true;
}

bool crypto_init() {
  return sodium_init() >= 0;
}

bool sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
#if defined(WLC_HOST_TEST)
  unsigned int out_len = 0;
  EVP_MD_CTX* ctx = EVP_MD_CTX_new();
  if (!ctx) return false;
  bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
            EVP_DigestUpdate(ctx, data, len) == 1 &&
            EVP_DigestFinal_ex(ctx, out, &out_len) == 1 &&
            out_len == 32;
  EVP_MD_CTX_free(ctx);
  return ok;
#else
  return mbedtls_sha256(data, len, out, 0) == 0;
#endif
}

bool hmac_sha256(const uint8_t* key, size_t key_len, const uint8_t* data, size_t data_len, uint8_t out[32]) {
#if defined(WLC_HOST_TEST)
  unsigned int out_len = 0;
  return HMAC(EVP_sha256(), key, static_cast<int>(key_len), data, data_len, out, &out_len) != nullptr && out_len == 32;
#else
  const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!md) return false;
  return mbedtls_md_hmac(md, key, key_len, data, data_len, out) == 0;
#endif
}

bool pbkdf2_hmac_sha256(const std::string& password, const uint8_t* salt, size_t salt_len,
                        uint32_t iterations, uint8_t* out, size_t out_len) {
  if (!salt || salt_len == 0 || !out || out_len == 0 || iterations == 0) return false;
#if defined(WLC_HOST_TEST)
  return PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                           salt, static_cast<int>(salt_len),
                           static_cast<int>(iterations), EVP_sha256(),
                           static_cast<int>(out_len), out) == 1;
#else
  return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,
                                       reinterpret_cast<const unsigned char*>(password.data()),
                                       password.size(), salt, salt_len,
                                       iterations, static_cast<uint32_t>(out_len), out) == 0;
#endif
}

AesCtrStream::~AesCtrStream() {
  reset();
}

void AesCtrStream::reset() {
  secure_zero(key_, sizeof(key_));
  secure_zero(counter_, sizeof(counter_));
  secure_zero(stream_block_, sizeof(stream_block_));
  key_len_ = 0;
  nc_off_ = 0;
  initialized_ = false;
}

bool AesCtrStream::init(const uint8_t* key, size_t key_len, const uint8_t iv[16]) {
  reset();
  if (!key || (key_len != 16 && key_len != 32) || !iv) return false;
  memcpy(key_, key, key_len);
  key_len_ = key_len;
  memcpy(counter_, iv, 16);
  initialized_ = true;
  return true;
}

bool AesCtrStream::crypt(const uint8_t* in, uint8_t* out, size_t len) {
  if (!initialized_) return false;
  if (len == 0) return true;
#if defined(WLC_HOST_TEST)
  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx) return false;
  const EVP_CIPHER* ecb = (key_len_ == 32) ? EVP_aes_256_ecb() : EVP_aes_128_ecb();
  if (EVP_EncryptInit_ex(ctx, ecb, nullptr, key_, nullptr) != 1 ||
      EVP_CIPHER_CTX_set_padding(ctx, 0) != 1) {
    EVP_CIPHER_CTX_free(ctx);
    return false;
  }
  for (size_t i = 0; i < len; ++i) {
    if (nc_off_ == 0) {
      int outl = 0;
      if (EVP_EncryptUpdate(ctx, stream_block_, &outl, counter_, 16) != 1 || outl != 16) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
      }
      for (int c = 15; c >= 0; --c) {
        if (++counter_[c] != 0) break;
      }
    }
    out[i] = in[i] ^ stream_block_[nc_off_];
    nc_off_ = (nc_off_ + 1) & 0x0F;
  }
  EVP_CIPHER_CTX_free(ctx);
  return true;
#else
  mbedtls_aes_context aes;
  mbedtls_aes_init(&aes);
  bool ok = (mbedtls_aes_setkey_enc(&aes, key_, static_cast<unsigned int>(key_len_ * 8)) == 0) &&
            (mbedtls_aes_crypt_ctr(&aes, len, &nc_off_, counter_, stream_block_, in, out) == 0);
  mbedtls_aes_free(&aes);
  return ok;
#endif
}

bool openssh_chachapoly_seal(const uint8_t key[64], uint64_t seqnr,
                             const uint8_t* pkt_len_be4,
                             const uint8_t* payload, size_t payload_len,
                             std::vector<uint8_t>& out_cipher_and_tag) {
  const uint8_t* k1 = key;       // payload & poly1305 key
  const uint8_t* k2 = key + 32;  // 4-byte packet length key
  uint8_t nonce[8];
  write_u64_be(nonce, seqnr);

  out_cipher_and_tag.resize(4 + payload_len + 16);
  // Encrypt 4-byte length with K2 at block counter 0
  if (crypto_stream_chacha20_xor_ic(out_cipher_and_tag.data(), pkt_len_be4, 4, nonce, 0, k2) != 0) {
    return false;
  }
  // Generate 32-byte Poly1305 key with K1 at block counter 0
  uint8_t poly_key[64]{};
  uint8_t zeros[64]{};
  crypto_stream_chacha20_xor_ic(poly_key, zeros, 32, nonce, 0, k1);
  // Encrypt payload with K1 starting at block counter 1
  if (payload_len > 0) {
    if (crypto_stream_chacha20_xor_ic(out_cipher_and_tag.data() + 4, payload, payload_len, nonce, 1, k1) != 0) {
      secure_zero(poly_key, sizeof(poly_key));
      return false;
    }
  }
  crypto_onetimeauth_poly1305(out_cipher_and_tag.data() + 4 + payload_len,
                              out_cipher_and_tag.data(),
                              4 + payload_len,
                              poly_key);
  secure_zero(poly_key, sizeof(poly_key));
  return true;
}

bool openssh_chachapoly_decrypt_len(const uint8_t key[64], uint64_t seqnr,
                                    const uint8_t enc_len[4],
                                    uint8_t dec_len_out[4]) {
  const uint8_t* k2 = key + 32;
  uint8_t nonce[8];
  write_u64_be(nonce, seqnr);
  return crypto_stream_chacha20_xor_ic(dec_len_out, enc_len, 4, nonce, 0, k2) == 0;
}

bool openssh_chachapoly_open(const uint8_t key[64], uint64_t seqnr,
                             const uint8_t enc_len[4],
                             const uint8_t* enc_payload, size_t payload_len,
                             const uint8_t tag[16],
                             std::vector<uint8_t>& out_plain_payload) {
  const uint8_t* k1 = key;
  uint8_t nonce[8];
  write_u64_be(nonce, seqnr);

  uint8_t poly_key[64]{};
  uint8_t zeros[64]{};
  crypto_stream_chacha20_xor_ic(poly_key, zeros, 32, nonce, 0, k1);

  crypto_onetimeauth_poly1305_state st;
  crypto_onetimeauth_poly1305_init(&st, poly_key);
  crypto_onetimeauth_poly1305_update(&st, enc_len, 4);
  if (payload_len > 0) {
    crypto_onetimeauth_poly1305_update(&st, enc_payload, payload_len);
  }
  uint8_t computed_tag[16]{};
  crypto_onetimeauth_poly1305_final(&st, computed_tag);
  secure_zero(poly_key, sizeof(poly_key));

  bool tag_ok = constant_time_eq(computed_tag, tag, 16);
  secure_zero(computed_tag, sizeof(computed_tag));
  if (!tag_ok) return false;

  out_plain_payload.resize(payload_len);
  if (payload_len > 0) {
    if (crypto_stream_chacha20_xor_ic(out_plain_payload.data(), enc_payload, payload_len, nonce, 1, k1) != 0) {
      return false;
    }
  }
  return true;
}

bool generate_ed25519_keypair(Ed25519Keypair& kp) {
  if (!crypto_init()) return false;
  if (crypto_sign_ed25519_keypair(kp.pk.data(), kp.sk.data()) != 0) {
    kp.clear();
    return false;
  }
  kp.valid = true;
  return true;
}

bool ed25519_sign(const uint8_t* msg, size_t msg_len, const uint8_t sk[64], uint8_t sig_out[64]) {
  return crypto_sign_ed25519_detached(sig_out, nullptr, msg, msg_len, sk) == 0;
}

bool ed25519_verify(const uint8_t* msg, size_t msg_len, const uint8_t pk[32], const uint8_t sig[64]) {
  return crypto_sign_ed25519_verify_detached(sig, msg, msg_len, pk) == 0;
}

bool x25519_keypair(uint8_t pk_out[32], uint8_t sk_out[32]) {
  random_bytes(sk_out, 32);
  return crypto_scalarmult_curve25519_base(pk_out, sk_out) == 0;
}

bool x25519_shared_secret(const uint8_t my_sk[32], const uint8_t peer_pk[32], uint8_t shared_out[32]) {
  if (crypto_scalarmult_curve25519(shared_out, my_sk, peer_pk) != 0) {
    return false;
  }
  // Reject all-zero low-order shared secret per RFC 7748 / RFC 8731
  uint8_t acc = 0;
  for (int i = 0; i < 32; ++i) acc |= shared_out[i];
  return acc != 0;
}

bool aead_chacha20poly1305_encrypt(const uint8_t key[32], const uint8_t nonce[12],
                                   const uint8_t* aad, size_t aad_len,
                                   const uint8_t* pt, size_t pt_len,
                                   std::vector<uint8_t>& ct_out) {
  ct_out.resize(pt_len + crypto_aead_chacha20poly1305_ietf_ABYTES);
  unsigned long long ct_len = 0;
  if (crypto_aead_chacha20poly1305_ietf_encrypt(ct_out.data(), &ct_len, pt, pt_len, aad, aad_len, nullptr, nonce, key) != 0) {
    ct_out.clear();
    return false;
  }
  ct_out.resize(static_cast<size_t>(ct_len));
  return true;
}

bool aead_chacha20poly1305_decrypt(const uint8_t key[32], const uint8_t nonce[12],
                                   const uint8_t* aad, size_t aad_len,
                                   const uint8_t* ct, size_t ct_len,
                                   std::vector<uint8_t>& pt_out) {
  if (ct_len < crypto_aead_chacha20poly1305_ietf_ABYTES) return false;
  pt_out.resize(ct_len - crypto_aead_chacha20poly1305_ietf_ABYTES);
  unsigned long long pt_len = 0;
  if (crypto_aead_chacha20poly1305_ietf_decrypt(pt_out.data(), &pt_len, nullptr, ct, ct_len, aad, aad_len, nonce, key) != 0) {
    pt_out.clear();
    return false;
  }
  pt_out.resize(static_cast<size_t>(pt_len));
  return true;
}

std::vector<uint8_t> openssh_ed25519_wire_blob(const uint8_t pk[32]) {
  std::vector<uint8_t> wire;
  wire.reserve(4 + 11 + 4 + 32);
  append_u32_be(wire, 11);
  const char* algo = "ssh-ed25519";
  wire.insert(wire.end(), algo, algo + 11);
  append_u32_be(wire, 32);
  wire.insert(wire.end(), pk, pk + 32);
  return wire;
}

std::string format_openssh_ed25519_pubkey(const uint8_t pk[32], const std::string& comment) {
  std::vector<uint8_t> wire = openssh_ed25519_wire_blob(pk);
  std::string out = "ssh-ed25519 " + base64_encode(wire.data(), wire.size(), true);
  if (!comment.empty()) {
    out += " " + comment;
  }
  return out;
}

std::string format_ssh_sha256_fingerprint(const uint8_t pk[32]) {
  std::vector<uint8_t> wire = openssh_ed25519_wire_blob(pk);
  uint8_t digest[32]{};
  sha256(wire.data(), wire.size(), digest);
  return "SHA256:" + base64_encode(digest, sizeof(digest), false);
}

bool parse_openssh_ed25519_line(const std::string& line, AuthorizedKey& out) {
  auto skip_ws = [&](size_t p) {
    while (p < line.size() && (line[p] == ' ' || line[p] == '\t' || line[p] == '\r' || line[p] == '\n')) ++p;
    return p;
  };
  auto find_ws = [&](size_t p) {
    while (p < line.size() && line[p] != ' ' && line[p] != '\t' && line[p] != '\r' && line[p] != '\n') ++p;
    return p;
  };
  size_t p0 = skip_ws(0);
  size_t e0 = find_ws(p0);
  if (e0 == p0) return false;
  std::string type = line.substr(p0, e0 - p0);
  if (type != "ssh-ed25519") return false;

  size_t p1 = skip_ws(e0);
  size_t e1 = find_ws(p1);
  if (e1 == p1) return false;
  std::string b64 = line.substr(p1, e1 - p1);

  size_t p2 = skip_ws(e1);
  std::string comment = (p2 < line.size()) ? line.substr(p2) : "";
  while (!comment.empty() && (comment.back() == '\r' || comment.back() == '\n')) comment.pop_back();

  std::vector<uint8_t> wire;
  if (!base64_decode(b64, wire)) return false;
  size_t off = 0;
  uint32_t tlen = 0;
  if (!read_u32_be(wire, off, tlen) || tlen != 11 || off + tlen > wire.size()) return false;
  if (std::memcmp(wire.data() + off, "ssh-ed25519", 11) != 0) return false;
  off += tlen;
  uint32_t klen = 0;
  if (!read_u32_be(wire, off, klen) || klen != 32 || off + klen != wire.size()) return false;

  out.key_type = type;
  std::memcpy(out.pk.data(), wire.data() + off, 32);
  out.comment = comment;
  out.raw_line = line;
  return true;
}

std::vector<AuthorizedKey> parse_authorized_keys(const std::vector<std::string>& lines) {
  std::vector<AuthorizedKey> out;
  for (const auto& line : lines) {
    // Trim leading spaces
    size_t start = line.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) continue;
    if (line[start] == '#') continue;
    AuthorizedKey k;
    if (parse_openssh_ed25519_line(line.substr(start), k)) {
      out.push_back(std::move(k));
    }
  }
  return out;
}

std::string hash_password_pbkdf2(const std::string& password, uint32_t iterations) {
  if (password.empty()) return "";
  uint8_t salt[16]{};
  uint8_t dk[32]{};
  random_bytes(salt, sizeof(salt));
  if (!pbkdf2_hmac_sha256(password, salt, sizeof(salt), iterations, dk, sizeof(dk))) {
    return "";
  }
  std::string out = "pbkdf2_sha256$" + std::to_string(iterations) + "$" +
                    hex_encode(salt, sizeof(salt)) + "$" +
                    hex_encode(dk, sizeof(dk));
  secure_zero(dk, sizeof(dk));
  return out;
}

bool verify_password_pbkdf2(const std::string& password, const std::string& stored_hash) {
  if (stored_hash.empty() || password.empty()) return false;
  // Format: pbkdf2_sha256$iterations$salt_hex$hash_hex
  std::vector<std::string> parts;
  size_t start = 0;
  while (true) {
    size_t pos = stored_hash.find('$', start);
    if (pos == std::string::npos) {
      parts.push_back(stored_hash.substr(start));
      break;
    }
    parts.push_back(stored_hash.substr(start, pos - start));
    start = pos + 1;
  }
  if (parts.size() != 4 || parts[0] != "pbkdf2_sha256") return false;
  uint32_t iterations = static_cast<uint32_t>(std::strtoul(parts[1].c_str(), nullptr, 10));
  if (iterations < 1000 || iterations > 1000000) return false;
  std::vector<uint8_t> salt, expected;
  if (!hex_decode(parts[2], salt) || !hex_decode(parts[3], expected)) return false;
  if (salt.size() < 8 || expected.size() != 32) return false;

  uint8_t computed[32]{};
  bool ok = pbkdf2_hmac_sha256(password, salt.data(), salt.size(), iterations, computed, sizeof(computed));
  if (ok) {
    ok = constant_time_eq(computed, expected.data(), 32);
  }
  secure_zero(computed, sizeof(computed));
  return ok;
}

bool LoginRateLimiter::is_locked_out(const std::string& key, uint64_t now_ms, uint64_t* remaining_ms_out) const {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = entries_.find(key);
  if (it == entries_.end()) return false;
  if (now_ms < it->second.lockout_until_ms) {
    if (remaining_ms_out) *remaining_ms_out = it->second.lockout_until_ms - now_ms;
    return true;
  }
  return false;
}

void LoginRateLimiter::record_failure(const std::string& key, uint64_t now_ms) {
  std::lock_guard<std::mutex> lk(mu_);
  if (entries_.find(key) == entries_.end() && entries_.size() >= 64) {
    // Pass 1: purge unlocked entries idle for more than 120 s.
    for (auto it = entries_.begin(); it != entries_.end();) {
      if (now_ms >= it->second.lockout_until_ms &&
          now_ms >= it->second.last_failure_ms &&
          (now_ms - it->second.last_failure_ms) > 120000) {
        it = entries_.erase(it);
      } else {
        ++it;
      }
    }
    // Pass 2: if still at capacity, evict the oldest unlocked entry; only if every
    // tracked key is actively locked out, evict the one whose lockout expires soonest.
    if (entries_.size() >= 64) {
      auto best = entries_.end();
      bool best_locked = true;
      for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        bool locked = (now_ms < it->second.lockout_until_ms);
        if (best == entries_.end()) {
          best = it;
          best_locked = locked;
          continue;
        }
        if (best_locked && !locked) {
          best = it;
          best_locked = false;
        } else if (!best_locked && !locked) {
          if (it->second.last_failure_ms < best->second.last_failure_ms) best = it;
        } else if (best_locked && locked) {
          if (it->second.lockout_until_ms < best->second.lockout_until_ms ||
              (it->second.lockout_until_ms == best->second.lockout_until_ms &&
               it->second.last_failure_ms < best->second.last_failure_ms)) {
            best = it;
          }
        }
      }
      if (best != entries_.end()) entries_.erase(best);
    }
  }
  auto& e = entries_[key];
  e.consecutive_failures += 1;
  e.last_failure_ms = now_ms;
  if (e.consecutive_failures >= 3) {
    uint32_t exp = std::min<uint32_t>(e.consecutive_failures - 3, 5);
    uint64_t backoff_ms = 1000ULL << exp;  // 1s, 2s, 4s, 8s, 16s, 32s
    if (backoff_ms > 30000ULL) backoff_ms = 30000ULL;
    e.lockout_until_ms = now_ms + backoff_ms;
  }
}

void LoginRateLimiter::record_success(const std::string& key) {
  std::lock_guard<std::mutex> lk(mu_);
  entries_.erase(key);
}

void LoginRateLimiter::clear_all() {
  std::lock_guard<std::mutex> lk(mu_);
  entries_.clear();
}

void BleAuthSession::reset() {
  handshake_started_ = false;
  authenticated_.store(false, std::memory_order_release);
  role_.clear();
  transcript_.clear();
  secure_zero(c2s_key_, sizeof(c2s_key_));
  secure_zero(s2c_key_, sizeof(s2c_key_));
  tx_seq_ = 0;
  last_rx_seq_ = 0;
  rx_seen_ = false;
}

bool BleAuthSession::begin_handshake(const std::vector<uint8_t>& client_x25519_pk,
                                     const std::vector<uint8_t>& client_nonce,
                                     const Ed25519Keypair& host_kp,
                                     const std::string& serial,
                                     std::vector<uint8_t>& out_srv_x25519_pk,
                                     std::vector<uint8_t>& out_srv_nonce,
                                     std::vector<uint8_t>& out_host_sig) {
  reset();
  if (!host_kp.valid || client_x25519_pk.size() != 32 || client_nonce.size() < 8 || client_nonce.size() > 32) {
    return false;
  }
  uint8_t srv_pk[32]{};
  uint8_t srv_sk[32]{};
  uint8_t shared[32]{};
  if (!x25519_keypair(srv_pk, srv_sk)) return false;
  bool ok = x25519_shared_secret(srv_sk, client_x25519_pk.data(), shared);
  secure_zero(srv_sk, sizeof(srv_sk));
  if (!ok) {
    secure_zero(shared, sizeof(shared));
    return false;
  }

  out_srv_x25519_pk.assign(srv_pk, srv_pk + 32);
  out_srv_nonce.resize(16);
  random_bytes(out_srv_nonce.data(), out_srv_nonce.size());

  const char* kTag = "WLC-BLE-AUTH-v1";
  transcript_.clear();
  transcript_.insert(transcript_.end(), kTag, kTag + std::strlen(kTag));
  transcript_.insert(transcript_.end(), client_x25519_pk.begin(), client_x25519_pk.end());
  transcript_.insert(transcript_.end(), client_nonce.begin(), client_nonce.end());
  transcript_.insert(transcript_.end(), out_srv_x25519_pk.begin(), out_srv_x25519_pk.end());
  transcript_.insert(transcript_.end(), out_srv_nonce.begin(), out_srv_nonce.end());
  transcript_.insert(transcript_.end(), serial.begin(), serial.end());

  out_host_sig.resize(64);
  if (!ed25519_sign(transcript_.data(), transcript_.size(), host_kp.sk.data(), out_host_sig.data())) {
    secure_zero(shared, sizeof(shared));
    reset();
    return false;
  }

  // Derive c2s_key_ and s2c_key_ = SHA256(shared || transcript || dir_tag)
  std::vector<uint8_t> kdf_buf;
  kdf_buf.reserve(32 + transcript_.size() + 4);
  kdf_buf.insert(kdf_buf.end(), shared, shared + 32);
  kdf_buf.insert(kdf_buf.end(), transcript_.begin(), transcript_.end());
  kdf_buf.push_back('C');
  kdf_buf.push_back('2');
  kdf_buf.push_back('S');
  sha256(kdf_buf.data(), kdf_buf.size(), c2s_key_);

  kdf_buf[kdf_buf.size() - 3] = 'S';
  kdf_buf[kdf_buf.size() - 2] = '2';
  kdf_buf[kdf_buf.size() - 1] = 'C';
  sha256(kdf_buf.data(), kdf_buf.size(), s2c_key_);

  secure_zero(shared, sizeof(shared));
  secure_zero(kdf_buf.data(), kdf_buf.size());
  handshake_started_ = true;
  return true;
}

bool BleAuthSession::verify_client_ed25519(const std::vector<AuthorizedKey>& authorized_keys,
                                           const std::vector<uint8_t>& client_pk32,
                                           const std::vector<uint8_t>& client_sig64) {
  if (!handshake_started_ || client_pk32.size() != 32 || client_sig64.size() != 64) {
    reset();
    return false;
  }
  bool key_allowed = false;
  for (const auto& ak : authorized_keys) {
    if (constant_time_eq(ak.pk.data(), client_pk32.data(), 32)) {
      key_allowed = true;
      break;
    }
  }
  if (!key_allowed) {
    reset();
    return false;
  }

  std::vector<uint8_t> msg = transcript_;
  const char* suffix = "CLIENT";
  msg.insert(msg.end(), suffix, suffix + 6);
  if (!ed25519_verify(msg.data(), msg.size(), client_pk32.data(), client_sig64.data())) {
    reset();
    return false;
  }
  role_ = "admin";
  authenticated_.store(true, std::memory_order_release);
  return true;
}

bool BleAuthSession::decrypt_handshake_envelope(uint64_t seq, const std::vector<uint8_t>& ct, std::string& out_plaintext) const {
  if (!handshake_started_) return false;
  uint8_t nonce[12]{};
  nonce[0] = 'C'; nonce[1] = '2'; nonce[2] = 'S'; nonce[3] = 'H';
  write_u64_be(nonce + 4, seq);
  std::vector<uint8_t> pt;
  if (!aead_chacha20poly1305_decrypt(c2s_key_, nonce, nullptr, 0, ct.data(), ct.size(), pt)) {
    return false;
  }
  out_plaintext.assign(reinterpret_cast<const char*>(pt.data()), pt.size());
  secure_zero(pt.data(), pt.size());
  return true;
}

void BleAuthSession::mark_authenticated(const std::string& role) {
  role_ = role;
  authenticated_.store(true, std::memory_order_release);
}

bool BleAuthSession::encrypt_s2c(const std::string& plaintext, uint64_t& seq_out, std::vector<uint8_t>& ct_out) {
  if (!authenticated_.load(std::memory_order_acquire)) return false;
  seq_out = ++tx_seq_;
  uint8_t nonce[12]{};
  nonce[0] = 'S'; nonce[1] = '2'; nonce[2] = 'C'; nonce[3] = 0x01;
  write_u64_be(nonce + 4, seq_out);
  return aead_chacha20poly1305_encrypt(s2c_key_, nonce, nullptr, 0,
                                       reinterpret_cast<const uint8_t*>(plaintext.data()),
                                       plaintext.size(), ct_out);
}

void reset_ble_console_session(BleAuthSession& session,
                               std::string& pending_wire,
                               std::mutex& rx_mu,
                               std::string& rx_buf) {
  session.reset();
  pending_wire.clear();
  std::lock_guard<std::mutex> rx_lk(rx_mu);
  rx_buf.clear();
}

bool begin_ble_console_handshake(BleAuthSession& session,
                                 std::string& pending_wire,
                                 std::mutex& rx_mu,
                                 std::string& rx_buf,
                                 const std::vector<uint8_t>& client_x25519_pk,
                                 const std::vector<uint8_t>& client_nonce,
                                 const Ed25519Keypair& host_kp,
                                 const std::string& serial,
                                 std::vector<uint8_t>& out_srv_x25519_pk,
                                 std::vector<uint8_t>& out_srv_nonce,
                                 std::vector<uint8_t>& out_host_sig) {
  reset_ble_console_session(session, pending_wire, rx_mu, rx_buf);
  return session.begin_handshake(client_x25519_pk, client_nonce, host_kp, serial,
                                 out_srv_x25519_pk, out_srv_nonce, out_host_sig);
}

std::string switch_ble_console_port(std::mutex& rx_mu,
                                    std::string& active_port,
                                    std::string& rx_buf,
                                    const std::string& requested_port,
                                    SerialMux* mux) {
  std::string old_port;
  std::string chosen;
  size_t dropped = 0;
  {
    std::lock_guard<std::mutex> lk(rx_mu);
    if (!requested_port.empty() && requested_port != active_port) {
      if (!rx_buf.empty()) {
        old_port = active_port;
        dropped = rx_buf.size();
        rx_buf.clear();
      }
      active_port = requested_port;
    }
    chosen = active_port;
  }
  if (dropped > 0 && !old_port.empty() && mux) {
    mux->record_rx_drop(old_port, dropped);
  }
  return chosen;
}

bool flush_ble_console_rx_once(BleAuthSession& session,
                               std::mutex& rx_mu,
                               std::string& rx_buf,
                               const std::string& active_port,
                               std::string& pending_wire,
                               const std::function<bool(const std::string&)>& send_fn) {
  if (pending_wire.empty()) {
    std::string chunk;
    std::string port_snap;
    {
      std::lock_guard<std::mutex> lk(rx_mu);
      if (rx_buf.empty()) return false;
      size_t take = std::min<size_t>(rx_buf.size(), 240);
      chunk = rx_buf.substr(0, take);
      rx_buf.erase(0, take);
      port_snap = active_port;
    }
    uint64_t seq = 0;
    std::vector<uint8_t> ct;
    if (!session.encrypt_s2c(chunk, seq, ct)) return false;
    JsonValue env = JsonValue::make_object();
    env.set("seq", JsonValue::make_int(static_cast<int64_t>(seq)));
    env.set("port", JsonValue::make_string(port_snap));
    env.set("ct", JsonValue::make_string(base64_encode(ct.data(), ct.size())));
    pending_wire = env.dump();
  }
  if (!send_fn(pending_wire)) {
    return false;
  }
  pending_wire.clear();
  return true;
}

bool BleAuthSession::decrypt_c2s(uint64_t seq, const std::vector<uint8_t>& ct, std::string& pt_out) {
  if (!authenticated_.load(std::memory_order_acquire)) return false;
  if (rx_seen_ && seq <= last_rx_seq_) return false;
  uint8_t nonce[12]{};
  nonce[0] = 'C'; nonce[1] = '2'; nonce[2] = 'S'; nonce[3] = 0x01;
  write_u64_be(nonce + 4, seq);
  std::vector<uint8_t> pt;
  if (!aead_chacha20poly1305_decrypt(c2s_key_, nonce, nullptr, 0, ct.data(), ct.size(), pt)) {
    return false;
  }
  last_rx_seq_ = seq;
  rx_seen_ = true;
  pt_out.assign(reinterpret_cast<const char*>(pt.data()), pt.size());
  secure_zero(pt.data(), pt.size());
  return true;
}

}  // namespace wlc
